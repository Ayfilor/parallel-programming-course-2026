#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "aggregator.hpp"

namespace {

class student_aggregator : public lab3::aggregator {
public:
    explicit student_aggregator(lab3::kit&) : timer_([this] { run(); }) {}

    ~student_aggregator() override {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (timer_.joinable()) timer_.join();
    }

    void search(std::shared_ptr<const lab3::search> s,
                std::function<void(lab3::answer)> done) override {
        auto at = s->deadline - std::chrono::milliseconds(15);
        const auto now = lab3::clock::now();
        if (at < now) at = now;
        {
            std::lock_guard<std::mutex> lk(mu_);
            items_.emplace(at, item{std::move(s), std::move(done)});
        }
        cv_.notify_all();
    }

private:
    struct item {
        std::shared_ptr<const lab3::search> s;
        std::function<void(lab3::answer)> done;
    };

    static void finish(item& it) {
        std::vector<lab3::answer::route_result> results(
            it.s->routes.size(), lab3::answer::route_result::unpriced());
        it.done(lab3::answer::of(*it.s, std::move(results)));
    }

    void run() {
        std::unique_lock<std::mutex> lk(mu_);
        while (!stop_) {
            if (items_.empty()) {
                cv_.wait(lk);
                continue;
            }
            cv_.wait_until(lk, items_.begin()->first);
            if (stop_) break;
            const auto now = lab3::clock::now();
            while (!items_.empty() && items_.begin()->first <= now) {
                item it = std::move(items_.extract(items_.begin()).mapped());
                lk.unlock();
                finish(it);
                lk.lock();
            }
        }
    }

    std::mutex mu_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::multimap<lab3::clock::time_point, item> items_;
    std::thread timer_;
};

LAB3_REGISTER("student", student_aggregator);

}
