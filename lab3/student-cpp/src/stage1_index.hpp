#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace stage1 {

struct compact_flight {
    int16_t from = 0;
    int16_t to = 0;
    int32_t dep = 0;
    int32_t arr = 0;
    int32_t price = 0;
};

class Index {
public:
    static Index build(const std::string& path);

    int n_airports() const { return n_airports_; }
    int n_airlines() const { return n_airlines_; }
    int n_flights() const { return n_flights_; }

    int airport_id(const std::string& code) const;
    const std::unordered_map<std::string, int>& code_to_id() const { return code_to_id_; }

    const compact_flight& flight(int32_t flight_id) const { return flights_[flight_id]; }
    const std::vector<int32_t>& departures(int airport) const { return by_dep_[airport]; }
    const std::vector<int32_t>& pair_departures(int from, int to) const {
        return by_pair_[static_cast<std::size_t>(from) * static_cast<std::size_t>(n_airports_) + static_cast<std::size_t>(to)];
    }

    std::pair<std::size_t, std::size_t> window(int airport, int32_t t1, int32_t t2) const;
    std::pair<std::size_t, std::size_t> pair_window(int from, int to, int32_t t1, int32_t t2) const;
    std::size_t memory_bytes() const;

private:
    int n_airports_ = 0, n_airlines_ = 0, n_flights_ = 0;
    std::vector<compact_flight> flights_;
    std::vector<std::vector<int32_t>> by_dep_;
    std::vector<std::vector<int32_t>> by_pair_;
    std::unordered_map<std::string, int> code_to_id_;
};

}
