#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <boost/asio.hpp>
#include <boost/asio/experimental/awaitable_operators.hpp>

#include "aggregator.hpp"

namespace {

namespace asio = boost::asio;
using namespace boost::asio::experimental::awaitable_operators;

class coro_aggregator : public lab3::aggregator {
public:
    explicit coro_aggregator(lab3::kit& k)
        : client_(k.client),
          margin_(std::chrono::milliseconds(std::max(0, k.int_option("margin", 15)))),
          work_(asio::make_work_guard(io_)) {
        for (auto& [airline, limit] : k.limits)
            gates_.emplace(airline, std::make_unique<gate>(io_.get_executor(), limit));
        thread_ = std::thread([this] { io_.run(); });
    }

    ~coro_aggregator() override {
        work_.reset();
        io_.stop();
        if (thread_.joinable()) thread_.join();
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
        asio::post(io_, [this, st] {
            if (st->keys.empty()) {
                finish(*st);
                return;
            }
            for (std::size_t i = 0; i < st->keys.size(); i++)
                asio::co_spawn(io_, run_key(st, i), asio::detached);
        });
    }

private:
    struct state {
        std::shared_ptr<const lab3::search> s;
        std::function<void(lab3::answer)> done;
        std::unordered_map<lab3::price_key, std::size_t> index;
        std::vector<lab3::price_key> keys;
        std::vector<lab3::price_result> results;
        std::size_t completed = 0;
        std::atomic<bool> finished{false};
    };

    struct waiter {
        waiter(asio::any_io_executor ex, lab3::clock::time_point until) : timer(std::move(ex), until) {}
        asio::steady_timer timer;
        bool granted = false;
        std::list<std::shared_ptr<waiter>>::iterator where;
    };

    class gate {
    public:
        gate(asio::any_io_executor ex, int limit) : ex_(std::move(ex)), limit_(limit) {}

        asio::awaitable<bool> acquire(lab3::clock::time_point until) {
            if (used_ < limit_) {
                used_++;
                co_return true;
            }
            auto w = std::make_shared<waiter>(co_await asio::this_coro::executor, until);
            w->where = waiters_.insert(waiters_.end(), w);
            boost::system::error_code ec;
            co_await w->timer.async_wait(asio::redirect_error(asio::use_awaitable, ec));
            if (w->granted) co_return true;
            if (w->where != waiters_.end()) waiters_.erase(w->where);
            co_return false;
        }

        void release() {
            if (!waiters_.empty()) {
                auto w = waiters_.front();
                waiters_.pop_front();
                w->where = waiters_.end();
                w->granted = true;
                w->timer.cancel();
            } else {
                used_--;
            }
        }

    private:
        asio::any_io_executor ex_;
        int limit_;
        int used_ = 0;
        std::list<std::shared_ptr<waiter>> waiters_;
    };

    asio::awaitable<void> run_key(std::shared_ptr<state> st, std::size_t i) {
        const auto ex = co_await asio::this_coro::executor;
        const auto until = st->s->deadline - margin_;
        lab3::price_result result;

        for (;;) {
            if (lab3::clock::now() >= until) break;
            gate& g = *gates_.at(st->keys[i].airline);
            if (!co_await g.acquire(until)) break;

            asio::steady_timer timer(ex, until);
            auto r = co_await (client_.async_get(st->keys[i], st->s->id) ||
                               timer.async_wait(asio::use_awaitable));
            g.release();

            if (r.index() == 0) {
                result = std::get<0>(std::move(r));
                if (result.k == lab3::price_result::kind::err) continue;
            }
            break;
        }

        st->results[i] = std::move(result);
        if (++st->completed == st->keys.size()) {
            asio::steady_timer drain(ex, lab3::clock::now() + std::chrono::milliseconds(5));
            co_await drain.async_wait(asio::use_awaitable);
            finish(*st);
        }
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
        st.done(build(st));
    }

    lab3::airline_client& client_;
    std::chrono::milliseconds margin_;
    asio::io_context io_;
    asio::executor_work_guard<asio::io_context::executor_type> work_;
    std::map<std::string, std::unique_ptr<gate>> gates_;
    std::thread thread_;
};

LAB3_REGISTER("coro", coro_aggregator);

}
