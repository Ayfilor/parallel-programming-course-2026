#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "aggregator.hpp"

namespace {

class blocking_aggregator : public lab3::aggregator {
public:
    explicit blocking_aggregator(lab3::kit& k)
        : client_(k.client),
          margin_(std::chrono::milliseconds(std::max(0, k.int_option("margin", 15)))),
          pool_(std::max(1, k.int_option("pool", 64))) {
        for (auto& [airline, limit] : k.limits) {
            auto [it, added] = gates_.try_emplace(airline);
            it->second.limit = limit;
        }
        workers_.reserve(pool_);
        for (int i = 0; i < pool_; i++) workers_.emplace_back([this] { worker(); });
        timer_ = std::thread([this] { timer(); });
    }

    ~blocking_aggregator() override {
        std::vector<std::shared_ptr<state>> live;
        {
            std::lock_guard<std::mutex> lk(timer_mu_);
            timer_stop_ = true;
            for (auto& [at, st] : deadlines_) live.push_back(st);
        }
        timer_cv_.notify_all();
        for (auto& st : live) st->stop.request_stop();
        wake_gates();
        {
            std::lock_guard<std::mutex> lk(queue_mu_);
            queue_stop_ = true;
        }
        queue_cv_.notify_all();
        for (auto& w : workers_)
            if (w.joinable()) w.join();
        if (timer_.joinable()) timer_.join();
    }

    void search(std::shared_ptr<const lab3::search> s,
                std::function<void(lab3::answer)> done) override {
        auto st = std::make_shared<state>();
        st->s = std::move(s);
        st->done = std::move(done);
        for (auto& route : st->s->routes) {
            for (auto& f : route.flights) {
                auto [it, added] = st->index.emplace(f.key(), st->keys.size());
                if (added) st->keys.push_back(f.key());
            }
        }
        st->results.resize(st->keys.size());
        st->remaining = static_cast<int>(st->keys.size());
        {
            std::lock_guard<std::mutex> lk(timer_mu_);
            deadlines_.emplace(st->s->deadline - margin_, st);
        }
        timer_cv_.notify_all();
        {
            std::lock_guard<std::mutex> lk(queue_mu_);
            for (std::size_t i = 0; i < st->keys.size(); i++) queue_.push_back({st, i});
        }
        queue_cv_.notify_all();
    }

private:
    struct state {
        std::shared_ptr<const lab3::search> s;
        std::function<void(lab3::answer)> done;
        std::unordered_map<lab3::price_key, std::size_t> index;
        std::vector<lab3::price_key> keys;
        std::vector<lab3::price_result> results;
        std::mutex mu;
        std::condition_variable cv;
        int in_flight = 0;
        int remaining = 0;
        bool expired = false;
        std::atomic<bool> finished{false};
        std::stop_source stop;
    };

    struct task {
        std::shared_ptr<state> st;
        std::size_t index = 0;
    };

    struct gate {
        int limit = 0;
        int in_flight = 0;
        std::condition_variable cv;
    };

    bool acquire(const std::string& airline, lab3::clock::time_point until, std::stop_token stop) {
        std::unique_lock<std::mutex> lk(gates_mu_);
        auto it = gates_.find(airline);
        if (it == gates_.end()) return false;
        auto& g = it->second;
        if (!g.cv.wait_until(lk, until, [&] { return stop.stop_requested() || g.in_flight < g.limit; }))
            return false;
        if (stop.stop_requested()) return false;
        g.in_flight++;
        return true;
    }

    void release(const std::string& airline) {
        std::lock_guard<std::mutex> lk(gates_mu_);
        auto it = gates_.find(airline);
        if (it == gates_.end()) return;
        it->second.in_flight--;
        it->second.cv.notify_one();
    }

    void wake_gates() {
        std::lock_guard<std::mutex> lk(gates_mu_);
        for (auto& [airline, g] : gates_) g.cv.notify_all();
    }

    void worker() {
        for (;;) {
            task t;
            {
                std::unique_lock<std::mutex> lk(queue_mu_);
                queue_cv_.wait(lk, [&] { return queue_stop_ || !queue_.empty(); });
                if (queue_stop_) return;
                t = std::move(queue_.front());
                queue_.pop_front();
            }
            process(t);
        }
    }

    void process(task& t) {
        auto st = t.st;
        const auto& s = *st->s;
        const auto until = s.deadline - margin_;
        const auto stop = st->stop.get_token();

        {
            std::lock_guard<std::mutex> lk(st->mu);
            if (st->expired || st->finished.load()) return;
            st->in_flight++;
        }

        lab3::price_result result;
        for (;;) {
            auto left = until - lab3::clock::now();
            if (left <= lab3::clock::duration::zero()) break;
            if (stop.stop_requested()) break;
            if (!acquire(st->keys[t.index].airline, until, stop)) break;
            {
                std::lock_guard<std::mutex> lk(st->mu);
                if (st->expired || st->finished.load()) {
                    release(st->keys[t.index].airline);
                    break;
                }
            }
            left = until - lab3::clock::now();
            if (left <= lab3::clock::duration::zero()) {
                release(st->keys[t.index].airline);
                break;
            }
            result = client_.get(st->keys[t.index], s.id,
                                 std::chrono::duration_cast<std::chrono::nanoseconds>(left), stop);
            release(st->keys[t.index].airline);
            if (result.k != lab3::price_result::kind::err) break;
        }

        bool last = false;
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->in_flight--;
            st->results[t.index] = std::move(result);
            if (--st->remaining == 0) last = true;
            st->cv.notify_all();
        }
        if (last) finish(*st);
    }

    lab3::answer build(state& st) {
        const auto& s = *st.s;
        std::vector<lab3::answer::route_result> routes(s.routes.size());
        for (std::size_t i = 0; i < s.routes.size(); i++) {
            int32_t sum = 0;
            bool no_seats = false, unknown = false;
            for (auto& f : s.routes[i].flights) {
                const auto& r = st.results[st.index.at(f.key())];
                if (!r.ok()) {
                    unknown = true;
                    continue;
                }
                const int32_t price = r.price_of(f.id);
                if (price < 0) no_seats = true;
                else sum += price;
            }
            routes[i] = no_seats ? lab3::answer::route_result::no_seats()
                        : unknown  ? lab3::answer::route_result::unpriced()
                                   : lab3::answer::route_result::priced(sum);
        }
        return lab3::answer::of(s, std::move(routes));
    }

    void finish(state& st) {
        if (st.finished.exchange(true)) return;
        lab3::answer a;
        {
            std::lock_guard<std::mutex> lk(st.mu);
            a = build(st);
        }
        st.done(std::move(a));
    }

    void expire(const std::shared_ptr<state>& st) {
        {
            std::lock_guard<std::mutex> lk(st->mu);
            if (st->finished.load()) return;
            st->expired = true;
            st->stop.request_stop();
        }
        wake_gates();
        {
            std::unique_lock<std::mutex> lk(st->mu);
            st->cv.wait(lk, [&] { return st->in_flight == 0; });
        }
        finish(*st);
    }

    void timer() {
        std::unique_lock<std::mutex> lk(timer_mu_);
        while (!timer_stop_) {
            if (deadlines_.empty()) {
                timer_cv_.wait(lk);
                continue;
            }
            timer_cv_.wait_until(lk, deadlines_.begin()->first);
            if (timer_stop_) break;
            auto now = lab3::clock::now();
            std::vector<std::shared_ptr<state>> due;
            while (!deadlines_.empty() && deadlines_.begin()->first <= now) {
                due.push_back(std::move(deadlines_.begin()->second));
                deadlines_.erase(deadlines_.begin());
            }
            lk.unlock();
            for (auto& st : due) expire(st);
            lk.lock();
        }
    }

    lab3::airline_client& client_;
    std::chrono::milliseconds margin_;
    int pool_;

    std::mutex gates_mu_;
    std::map<std::string, gate> gates_;

    std::mutex queue_mu_;
    std::condition_variable queue_cv_;
    std::deque<task> queue_;
    bool queue_stop_ = false;

    std::mutex timer_mu_;
    std::condition_variable timer_cv_;
    std::multimap<lab3::clock::time_point, std::shared_ptr<state>> deadlines_;
    bool timer_stop_ = false;

    std::vector<std::thread> workers_;
    std::thread timer_;
};

LAB3_REGISTER("blocking", blocking_aggregator);

}
