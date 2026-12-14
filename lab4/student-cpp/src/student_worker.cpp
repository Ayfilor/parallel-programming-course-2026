#include "broker.hpp"
#include <charconv>
#include <chrono>
#include <thread>
#include <unordered_map>
#include <unordered_set>

static bool validateRow(const std::vector<std::string>& fields, std::int64_t& amount) {
    // 1. Field count
    if (fields.size() != 4) return false;

    // 2. Required text fields
    constexpr auto whitespace = " \t\r\n\v\f";
    if (fields[0].find_first_not_of(whitespace) == std::string::npos ||
        fields[1].find_first_not_of(whitespace) == std::string::npos) return false;

    // 3. Order status
    const auto& status = fields[3];
    if (status != "PAID" && status != "PENDING" && status != "CANCELLED") return false;

    // 4. Non-negative integer amount
    const auto& text = fields[2];
    if (text.empty() || text.front() == '-') return false;
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, amount);
    return error == std::errc{} && ptr == end; // Reject partial numbers like 120abc.
}

int partition(const std::string& category, int partitions) {
    std::uint32_t hash = 0;
    for (unsigned char byte : category) {
        hash = hash * 349u + byte; // MagicNumber Alert!
    }
    hash ^= hash >> 8; // Mix the second byte into the low bits for even numbers up to 8.
    return static_cast<int>(hash % partitions);
}

using Totals = std::unordered_map<std::string, std::int64_t>;

static void map1(const Chunk& chunk, int partitions, Broker& broker) {
    for (const auto& row : chunk.rows) {
        const auto fields = split(row, ',');
        if (fields[3] != "PAID") continue;

        const auto& orderId = fields[0];
        const auto& category = fields[1];
        const auto amount = std::stoll(fields[2]);
        broker.append(partition(category, partitions), orderId, category, amount);
    }
}

static void map2(const Chunk& chunk, int partitions, Broker& broker) {
    Totals chunkTotals;
    for (const auto& row : chunk.rows) {
        const auto fields = split(row, ',');
        if (fields[3] != "PAID") continue;

        chunkTotals[fields[1]] += std::stoll(fields[2]);
    }

    for (const auto& [category, total] : chunkTotals) {
        const auto key = chunk.id + ":" + category;
        broker.append(partition(category, partitions), key, category, total);
    }
}

static void map3_4(const Chunk& chunk, int partitions, Broker& broker) {
    Totals chunkTotals;
    for (const auto& row : chunk.rows) {
        const auto fields = split(row, ',');
        std::int64_t amount;
        if (!validateRow(fields, amount)) {
            broker.dlq(row);
            continue;
        }
        if (fields[3] != "PAID") continue;

        chunkTotals[fields[1]] += amount;
    }

    for (const auto& [category, total] : chunkTotals) {
        const auto key = chunk.id + ":" + category;
        broker.append(partition(category, partitions), key, category, total);
    }
}

void map(const Chunk& chunk, int partitions, int level, Broker& broker) {
    if (level == 1)      map1(chunk, partitions, broker);
    else if (level == 2) map2(chunk, partitions, broker);
    else                 map3_4(chunk, partitions, broker);

    broker.ack(chunk.tag);
}

static Totals reduce1_2_3(int partition, Broker& broker) {
    Totals totals;
    int nextOffset = broker.offset(partition);
    while (true) {
        const auto batch = broker.read(partition, nextOffset, 64);
        if (batch.state == State::WAIT) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (batch.state == State::END) return totals;

        for (const auto& record : batch.records) {
            nextOffset = record.offset + 1;
            totals[record.category] += record.value;
        }
        broker.commit(partition, nextOffset);
    }
}

static Totals reduce4(int partition, Broker& broker) { // deduplicatated impl
    Totals totals;
    std::unordered_set<std::string> seenKeys; // new
    int nextOffset = broker.offset(partition);
    while (true) {
        const auto batch = broker.read(partition, nextOffset, 64);
        if (batch.state == State::WAIT) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (batch.state == State::END) return totals;

        for (const auto& record : batch.records) {
            nextOffset = record.offset + 1;
            if (!seenKeys.insert(record.key).second) continue; // new
            totals[record.category] += record.value;
        }
        broker.commit(partition, nextOffset);
    }
}

void reduce(int partition, int level, Broker& broker) {
    Totals totals;
    if (level == 4) totals = reduce4(partition, broker);
    else            totals = reduce1_2_3(partition, broker);

    for (const auto& [category, total] : totals) {
        if (total != 0) broker.result(partition, category, total);
    }
}
