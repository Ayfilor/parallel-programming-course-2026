#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "stage1_index.hpp"

namespace {

struct Route {
    int32_t price = 0;
    int32_t duration = 0;
    int32_t ids[3] = {0, 0, 0};
    int n = 0;
};

bool better(const Route& a, const Route& b) {
    if (a.price != b.price) return a.price < b.price;
    if (a.duration != b.duration) return a.duration < b.duration;
    return std::lexicographical_compare(a.ids, a.ids + a.n, b.ids, b.ids + b.n);
}

struct Top {
    Route routes[10];
    int n = 0;

    void add(const Route& r) {
        if (n == 10 && !better(r, routes[9])) return;
        int i = n < 10 ? n++ : 9;
        while (i > 0 && better(r, routes[i - 1])) {
            routes[i] = routes[i - 1];
            --i;
        }
        routes[i] = r;
    }
};

class Searcher {
public:
    Searcher(const stage1::Index& ix, int from, int to, Top& top)
        : ix_(ix), from_(from), to_(to), top_(top),
          visited_(static_cast<std::size_t>(ix.n_airports()), 0) {}

    void run(const std::vector<int32_t>& firsts, std::size_t begin, std::size_t end) {
        visited_[static_cast<std::size_t>(from_)] = 1;
        Route r;
        for (std::size_t i = begin; i < end; ++i) {
            const int32_t id = firsts[i];
            const auto& f = ix_.flight(id);
            if (visited_[static_cast<std::size_t>(f.to)]) continue;
            r.ids[0] = id;
            r.n = 1;
            if (f.to == to_) {
                record(r, f.price, f.arr - f.dep);
            } else {
                visited_[static_cast<std::size_t>(f.to)] = 1;
                visit(f.to, f.arr, f.dep, f.price, r);
                visited_[static_cast<std::size_t>(f.to)] = 0;
            }
            r.n = 0;
        }
    }

    int64_t count() const { return count_; }

private:
    void record(const Route& r, int32_t price, int32_t duration) {
        Route x = r;
        x.price = price;
        x.duration = duration;
        ++count_;
        top_.add(x);
    }

    void visit(int airport, int32_t last_arr, int32_t dep_first, int32_t price, Route& r) {
        const int32_t t1 = last_arr + 60, t2 = last_arr + 360;
        const bool to_target = (r.n == 2);
        const std::vector<int32_t>& v =
            to_target ? ix_.pair_departures(airport, to_) : ix_.departures(airport);
        const auto [b, e] =
            to_target ? ix_.pair_window(airport, to_, t1, t2) : ix_.window(airport, t1, t2);
        for (std::size_t i = b; i < e; ++i) {
            const int32_t id = v[i];
            const auto& f = ix_.flight(id);
            if (visited_[static_cast<std::size_t>(f.to)]) continue;
            r.ids[r.n] = id;
            ++r.n;
            const int32_t p = price + f.price;
            if (f.to == to_) {
                record(r, p, f.arr - dep_first);
            } else if (r.n < 3) {
                visited_[static_cast<std::size_t>(f.to)] = 1;
                visit(f.to, f.arr, dep_first, p, r);
                visited_[static_cast<std::size_t>(f.to)] = 0;
            }
            --r.n;
        }
    }

    const stage1::Index& ix_;
    int from_, to_;
    Top& top_;
    std::vector<char> visited_;
    int64_t count_ = 0;
};

struct Query {
    std::string from, to;
    int day = 0;
};

struct Result {
    int64_t count = 0;
    Top top;
    int64_t ms = 0;
};

std::vector<int32_t> first_flights(const stage1::Index& ix, int from, int day) {
    const auto [b, e] = ix.window(from, day * 1440, day * 1440 + 1439);
    const auto& v = ix.departures(from);
    return std::vector<int32_t>(v.begin() + static_cast<std::ptrdiff_t>(b),
                                v.begin() + static_cast<std::ptrdiff_t>(e));
}

Result solve_seq(const stage1::Index& ix, const Query& q) {
    Result res;
    const int from = ix.airport_id(q.from);
    const int to = ix.airport_id(q.to);
    if (from < 0 || to < 0) return res;
    const std::vector<int32_t> firsts = first_flights(ix, from, q.day);
    Searcher searcher(ix, from, to, res.top);
    const auto t0 = std::chrono::steady_clock::now();
    searcher.run(firsts, 0, firsts.size());
    res.ms = static_cast<int64_t>(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    res.count = searcher.count();
    return res;
}

struct Local {
    Top top;
    int64_t count = 0;
    int64_t ms = 0;
};

Result solve_static(const stage1::Index& ix, const Query& q, int threads, std::ofstream* stats,
                    std::size_t qi, int run) {
    Result res;
    const int from = ix.airport_id(q.from);
    const int to = ix.airport_id(q.to);
    if (from < 0 || to < 0) return res;
    const std::vector<int32_t> firsts = first_flights(ix, from, q.day);

    std::vector<Local> locals(static_cast<std::size_t>(threads));
    std::vector<std::thread> workers;
    const std::size_t n = firsts.size();
    const auto t0 = std::chrono::steady_clock::now();
    for (int t = 0; t < threads; ++t) {
        const std::size_t b = n * static_cast<std::size_t>(t) / static_cast<std::size_t>(threads);
        const std::size_t e = n * static_cast<std::size_t>(t + 1) / static_cast<std::size_t>(threads);
        if (b == e) continue;
        workers.emplace_back([&, t, b, e] {
            Searcher searcher(ix, from, to, locals[static_cast<std::size_t>(t)].top);
            const auto s0 = std::chrono::steady_clock::now();
            searcher.run(firsts, b, e);
            locals[static_cast<std::size_t>(t)].ms = static_cast<int64_t>(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0)
                    .count());
            locals[static_cast<std::size_t>(t)].count = searcher.count();
        });
    }
    for (auto& w : workers) w.join();
    res.ms = static_cast<int64_t>(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());

    for (const Local& local : locals) {
        res.count += local.count;
        for (int i = 0; i < local.top.n; ++i) res.top.add(local.top.routes[i]);
    }
    if (stats) {
        for (int t = 0; t < threads; ++t)
            *stats << 'Q' << qi + 1 << ',' << run << ',' << t << ','
                   << locals[static_cast<std::size_t>(t)].count << ','
                   << locals[static_cast<std::size_t>(t)].ms << '\n';
    }
    return res;
}

struct Task {
    int32_t first = 0;
    std::size_t sb = 0, se = 0;
};

void record_route(Top& top, int64_t& count, const int32_t* ids, int n, int32_t price,
                  int32_t duration) {
    Route r;
    r.price = price;
    r.duration = duration;
    r.n = n;
    for (int k = 0; k < n; ++k) r.ids[k] = ids[k];
    ++count;
    top.add(r);
}

void process_leaf(const stage1::Index& ix, int from, int to, const Task& t, Top& top,
                  int64_t& count, std::vector<char>& visited) {
    const auto& f1 = ix.flight(t.first);
    visited[static_cast<std::size_t>(from)] = 1;
    visited[static_cast<std::size_t>(f1.to)] = 1;
    const auto& seconds = ix.departures(f1.to);
    for (std::size_t i = t.sb; i < t.se; ++i) {
        const int32_t id2 = seconds[i];
        const auto& f2 = ix.flight(id2);
        if (visited[static_cast<std::size_t>(f2.to)]) continue;
        int32_t ids[2] = {t.first, id2};
        if (f2.to == to) {
            record_route(top, count, ids, 2, f1.price + f2.price, f2.arr - f1.dep);
            continue;
        }
        if (visited[static_cast<std::size_t>(to)]) continue;
        const auto [b, e] = ix.pair_window(f2.to, to, f2.arr + 60, f2.arr + 360);
        const auto& thirds = ix.pair_departures(f2.to, to);
        for (std::size_t j = b; j < e; ++j) {
            const int32_t id3 = thirds[j];
            const auto& f3 = ix.flight(id3);
            int32_t ids3[3] = {t.first, id2, id3};
            record_route(top, count, ids3, 3, f1.price + f2.price + f3.price, f3.arr - f1.dep);
        }
    }
    visited[static_cast<std::size_t>(f1.to)] = 0;
    visited[static_cast<std::size_t>(from)] = 0;
}

Result solve_dynamic(const stage1::Index& ix, const Query& q, int threads, int threshold,
                     std::ofstream* stats, std::size_t qi, int run) {
    Result res;
    const int from = ix.airport_id(q.from);
    const int to = ix.airport_id(q.to);
    if (from < 0 || to < 0 || from == to) return res;
    const std::vector<int32_t> firsts = first_flights(ix, from, q.day);

    std::deque<Task> queue;
    Local initial;
    for (int32_t first : firsts) {
        const auto& f1 = ix.flight(first);
        if (f1.to == from) continue;
        if (f1.to == to) {
            const int32_t ids[1] = {first};
            record_route(initial.top, initial.count, ids, 1, f1.price, f1.arr - f1.dep);
            continue;
        }
        const auto [b, e] = ix.window(f1.to, f1.arr + 60, f1.arr + 360);
        if (b != e) queue.push_back({first, b, e});
    }

    std::mutex m;
    std::condition_variable cv;
    std::size_t outstanding = queue.size();
    std::vector<Local> locals(static_cast<std::size_t>(threads));
    std::vector<std::thread> workers;
    const auto t0 = std::chrono::steady_clock::now();

    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&, t] {
            Local& local = locals[static_cast<std::size_t>(t)];
            std::vector<char> visited(static_cast<std::size_t>(ix.n_airports()), 0);
            const auto s0 = std::chrono::steady_clock::now();
            while (true) {
                Task task;
                {
                    std::unique_lock<std::mutex> lk(m);
                    cv.wait(lk, [&] { return !queue.empty() || outstanding == 0; });
                    if (outstanding == 0) break;
                    task = queue.front();
                    queue.pop_front();
                }
                if (task.se - task.sb > static_cast<std::size_t>(threshold)) {
                    const std::size_t mid = task.sb + (task.se - task.sb) / 2;
                    {
                        std::lock_guard<std::mutex> lk(m);
                        queue.push_back({task.first, task.sb, mid});
                        queue.push_back({task.first, mid, task.se});
                        ++outstanding;
                    }
                    cv.notify_one();
                } else {
                    process_leaf(ix, from, to, task, local.top, local.count, visited);
                    std::lock_guard<std::mutex> lk(m);
                    --outstanding;
                    if (outstanding == 0) cv.notify_all();
                }
            }
            local.ms = static_cast<int64_t>(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0)
                    .count());
        });
    }
    for (auto& w : workers) w.join();
    res.ms = static_cast<int64_t>(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());

    res.count = initial.count;
    for (int i = 0; i < initial.top.n; ++i) res.top.add(initial.top.routes[i]);
    for (const Local& local : locals) {
        res.count += local.count;
        for (int i = 0; i < local.top.n; ++i) res.top.add(local.top.routes[i]);
    }
    if (stats) {
        for (int t = 0; t < threads; ++t)
            *stats << 'Q' << qi + 1 << ',' << run << ',' << t << ','
                   << locals[static_cast<std::size_t>(t)].count << ','
                   << locals[static_cast<std::size_t>(t)].ms << '\n';
    }
    return res;
}

std::string hhmm(int32_t minutes) {
    const int m = ((minutes % 1440) + 1440) % 1440;
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02d:%02d", m / 60, m % 60);
    return buf;
}

void print_inspect(const stage1::Index& ix, double build_ms, std::FILE* out) {
    std::vector<std::string> codes(static_cast<std::size_t>(ix.n_airports()));
    for (const auto& [code, id] : ix.code_to_id()) codes[static_cast<std::size_t>(id)] = code;

    auto print_flight = [&](int32_t id) {
        const auto& f = ix.flight(id);
        std::fprintf(out, "  id=%-9d %s -> %-3s dep=%s arr=%s price=%d\n", id,
                     codes[static_cast<std::size_t>(f.from)].c_str(),
                     codes[static_cast<std::size_t>(f.to)].c_str(), hhmm(f.dep).c_str(),
                     hhmm(f.arr).c_str(), f.price);
    };
    auto airport_code = [&](int a) { return codes[static_cast<std::size_t>(a)]; };

    std::fprintf(out, "=== stage1 index ===\n");
    std::fprintf(out, "airports=%d airlines=%d flights=%d\n", ix.n_airports(), ix.n_airlines(),
                 ix.n_flights());
    std::fprintf(out, "build_ms=%.1f\n", build_ms);
    std::fprintf(out, "memory: index=%.1f MB\n", ix.memory_bytes() / 1048576.0);

    std::vector<int> hubs(static_cast<std::size_t>(ix.n_airports()));
    for (int a = 0; a < ix.n_airports(); ++a) hubs[static_cast<std::size_t>(a)] = a;
    std::sort(hubs.begin(), hubs.end(), [&](int a, int b) {
        return ix.departures(a).size() != ix.departures(b).size()
                   ? ix.departures(a).size() > ix.departures(b).size()
                   : a < b;
    });
    std::fprintf(out, "top hubs by departures:\n");
    for (int i = 0; i < std::min<int>(10, static_cast<int>(hubs.size())); ++i) {
        const int a = hubs[static_cast<std::size_t>(i)];
        std::fprintf(out, "  %2d. %s %zu\n", i + 1, airport_code(a).c_str(),
                     ix.departures(a).size());
    }
    std::fprintf(out, "max_departures=%zu min_departures=%zu\n", ix.departures(hubs.front()).size(),
                 ix.departures(hubs.back()).size());

    const int dyx = ix.airport_id("DYX");
    const auto [begin, end] = ix.window(dyx, 1440, 2879);
    std::fprintf(out, "DYX day 1 departures: %zu\n", end - begin);
    const auto& v = ix.departures(dyx);
    for (std::size_t i = begin; i < std::min(end, begin + 5); ++i) print_flight(v[i]);

    std::fprintf(out, "sample flights:\n");
    for (int32_t id : {1406231, 5301638, 8531574}) print_flight(id);
}

void print_results(const std::vector<Query>& queries, const std::vector<Result>& results,
                   std::FILE* out) {
    for (std::size_t qi = 0; qi < queries.size(); ++qi) {
        const Query& q = queries[qi];
        const Result& r = results[qi];
        std::fprintf(out, "Q%zu %s %s %d count=%lld ms=%lld\n", qi + 1, q.from.c_str(), q.to.c_str(),
                     q.day, static_cast<long long>(r.count), static_cast<long long>(r.ms));
        for (int i = 0; i < r.top.n; ++i) {
            const Route& rt = r.top.routes[i];
            std::fprintf(out, "  %d %d ", rt.price, rt.duration);
            for (int k = 0; k < rt.n; ++k) std::fprintf(out, "%s%d", k ? "-" : "", rt.ids[k]);
            std::fputc('\n', out);
        }
    }
}

std::FILE* open_out(const std::string& path) {
    if (path.empty()) return stdout;
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) std::perror(path.c_str());
    return f;
}

enum class Mode { none, inspect, seq, par_static, par_dynamic };

}

int main(int argc, char** argv) {
    Mode mode = Mode::none;
    std::string schedule_path = "../data/schedule.bin", out_path, queries_path, csv_path,
                thread_stats_path;
    int repeat = 1, warmup = 0, threads = 1, threshold = 1000;

    auto usage = [] {
        std::fprintf(stderr,
                     "usage: stage1 --inspect | --seq | --par-static | --par-dynamic "
                     "--threads N [--threshold T] --queries FILE [--out FILE] [--csv FILE] "
                     "[--thread-stats FILE] [--repeat N] [--warmup W] [--schedule PATH]\n");
        return 2;
    };

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--inspect") {
            mode = Mode::inspect;
        } else if (a == "--seq") {
            mode = Mode::seq;
        } else if (a == "--par-static") {
            mode = Mode::par_static;
        } else if (a == "--par-dynamic") {
            mode = Mode::par_dynamic;
        } else if (a == "--schedule" && i + 1 < argc) {
            schedule_path = argv[++i];
        } else if (a == "--queries" && i + 1 < argc) {
            queries_path = argv[++i];
        } else if (a == "--out" && i + 1 < argc) {
            out_path = argv[++i];
        } else if (a == "--csv" && i + 1 < argc) {
            csv_path = argv[++i];
        } else if (a == "--thread-stats" && i + 1 < argc) {
            thread_stats_path = argv[++i];
        } else if (a == "--repeat" && i + 1 < argc) {
            repeat = std::stoi(argv[++i]);
        } else if (a == "--warmup" && i + 1 < argc) {
            warmup = std::stoi(argv[++i]);
        } else if (a == "--threads" && i + 1 < argc) {
            threads = std::stoi(argv[++i]);
        } else if (a == "--threshold" && i + 1 < argc) {
            threshold = std::stoi(argv[++i]);
        } else {
            return usage();
        }
    }
    if (mode == Mode::none) return usage();
    if (repeat < 1 || warmup < 0 || threads < 1 || threshold < 1) {
        std::fprintf(stderr, "stage1: --repeat >= 1, --warmup >= 0, --threads >= 1, --threshold >= 1\n");
        return 2;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const stage1::Index ix = stage1::Index::build(schedule_path);
    const double build_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    if (mode == Mode::inspect) {
        std::FILE* out = open_out(out_path);
        if (!out) return 1;
        print_inspect(ix, build_ms, out);
        if (out != stdout) std::fclose(out);
        return 0;
    }

    std::ifstream in(queries_path);
    if (!in) {
        std::perror(queries_path.c_str());
        return 1;
    }
    std::vector<Query> queries;
    for (Query q; in >> q.from >> q.to >> q.day;) queries.push_back(q);

    std::ofstream csv;
    if (!csv_path.empty()) {
        csv.open(csv_path);
        if (!csv) {
            std::perror(csv_path.c_str());
            return 1;
        }
        csv << "mode,threads,threshold,query,run,ms,count\n";
    }
    std::ofstream tstats;
    if (!thread_stats_path.empty()) {
        tstats.open(thread_stats_path);
        if (!tstats) {
            std::perror(thread_stats_path.c_str());
            return 1;
        }
        tstats << "query,run,thread,routes,ms\n";
    }

    const bool is_static = mode == Mode::par_static;
    const bool is_dynamic = mode == Mode::par_dynamic;
    const bool parallel = is_static || is_dynamic;
    const char* mode_name = is_dynamic ? "dynamic" : (is_static ? "static" : "seq");
    const int csv_threads = parallel ? threads : 1;
    const int csv_threshold = is_dynamic ? threshold : 0;
    auto run_query = [&](const Query& q, std::size_t qi, int run) -> Result {
        if (is_dynamic)
            return solve_dynamic(ix, q, threads, threshold, tstats.is_open() ? &tstats : nullptr, qi,
                                 run);
        if (is_static)
            return solve_static(ix, q, threads, tstats.is_open() ? &tstats : nullptr, qi, run);
        return solve_seq(ix, q);
    };

    std::vector<Result> results(queries.size());
    for (std::size_t qi = 0; qi < queries.size(); ++qi) {
        const Query& q = queries[qi];
        for (int w = 0; w < warmup; ++w) {
            const Result r = run_query(q, qi, 0);
            if (csv)
                csv << mode_name << ',' << csv_threads << ',' << csv_threshold << ",Q" << qi + 1
                    << ",0," << r.ms << ',' << r.count << '\n';
        }
        for (int run = 1; run <= repeat; ++run) {
            results[qi] = run_query(q, qi, run);
            if (csv)
                csv << mode_name << ',' << csv_threads << ',' << csv_threshold << ",Q" << qi + 1
                    << ',' << run << ',' << results[qi].ms << ',' << results[qi].count << '\n';
        }
    }

    std::FILE* out = open_out(out_path);
    if (!out) return 1;
    print_results(queries, results, out);
    if (out != stdout) std::fclose(out);
    return 0;
}
