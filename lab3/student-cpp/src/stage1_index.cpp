#include "stage1_index.hpp"

#include <algorithm>
#include <stdexcept>

#include "schedule.hpp"

namespace stage1 {
namespace {

std::pair<std::size_t, std::size_t> time_window(const std::vector<int32_t>& v,
                                                const std::vector<compact_flight>& flights,
                                                int32_t t1, int32_t t2) {
    const auto begin = std::lower_bound(v.begin(), v.end(), t1, [&](int32_t id, int32_t t) {
        return flights[static_cast<std::size_t>(id)].dep < t;
    });
    const auto end = std::upper_bound(v.begin(), v.end(), t2, [&](int32_t t, int32_t id) {
        return t < flights[static_cast<std::size_t>(id)].dep;
    });
    return {static_cast<std::size_t>(begin - v.begin()), static_cast<std::size_t>(end - v.begin())};
}

void sort_by_dep(std::vector<int32_t>& v, const std::vector<compact_flight>& flights) {
    std::sort(v.begin(), v.end(), [&](int32_t a, int32_t b) {
        const int32_t da = flights[static_cast<std::size_t>(a)].dep;
        const int32_t db = flights[static_cast<std::size_t>(b)].dep;
        return da != db ? da < db : a < b;
    });
}

}

Index Index::build(const std::string& path) {
    auto sched = lab3::schedule::open(path);

    Index ix;
    ix.n_airports_ = sched.n_airports;
    ix.n_airlines_ = sched.n_airlines;
    ix.n_flights_ = sched.n_flights;

    ix.code_to_id_.reserve(static_cast<std::size_t>(ix.n_airports_));
    for (int a = 0; a < ix.n_airports_; ++a)
        ix.code_to_id_.emplace(sched.airport_code(a), a);

    ix.flights_.resize(static_cast<std::size_t>(ix.n_flights_));
    ix.by_dep_.resize(static_cast<std::size_t>(ix.n_airports_));

    for (int32_t id = 0; id < ix.n_flights_; ++id) {
        const lab3::flight f = sched.get(id);
        const auto from = ix.code_to_id_.find(f.from);
        const auto to = ix.code_to_id_.find(f.to);
        if (from == ix.code_to_id_.end() || to == ix.code_to_id_.end())
            throw std::runtime_error("unknown airport code in flight " + std::to_string(id));
        ix.flights_[static_cast<std::size_t>(id)] = {
            static_cast<int16_t>(from->second), static_cast<int16_t>(to->second), f.dep, f.arr,
            f.base_price};
        ix.by_dep_[static_cast<std::size_t>(from->second)].push_back(id);
    }

    const std::size_t pairs =
        static_cast<std::size_t>(ix.n_airports_) * static_cast<std::size_t>(ix.n_airports_);
    ix.by_pair_.resize(pairs);
    for (int32_t id = 0; id < ix.n_flights_; ++id) {
        const compact_flight& f = ix.flights_[static_cast<std::size_t>(id)];
        ix.by_pair_[static_cast<std::size_t>(f.from) * static_cast<std::size_t>(ix.n_airports_) +
                    static_cast<std::size_t>(f.to)]
            .push_back(id);
    }

    for (auto& v : ix.by_dep_) sort_by_dep(v, ix.flights_);
    for (auto& v : ix.by_pair_) sort_by_dep(v, ix.flights_);
    return ix;
}

int Index::airport_id(const std::string& code) const {
    const auto it = code_to_id_.find(code);
    return it == code_to_id_.end() ? -1 : it->second;
}

std::pair<std::size_t, std::size_t> Index::window(int airport, int32_t t1, int32_t t2) const {
    return time_window(by_dep_[static_cast<std::size_t>(airport)], flights_, t1, t2);
}

std::pair<std::size_t, std::size_t> Index::pair_window(int from, int to, int32_t t1,
                                                       int32_t t2) const {
    return time_window(pair_departures(from, to), flights_, t1, t2);
}

std::size_t Index::memory_bytes() const {
    std::size_t bytes = flights_.capacity() * sizeof(compact_flight);
    for (const auto& v : by_dep_) bytes += v.capacity() * sizeof(int32_t);
    for (const auto& v : by_pair_) bytes += v.capacity() * sizeof(int32_t);
    return bytes;
}

}
