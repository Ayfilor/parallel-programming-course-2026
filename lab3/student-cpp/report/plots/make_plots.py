import csv
import statistics

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

BASE = "report/measurements"
OUT = "report/plots"
THREADS = [1, 2, 4, 8, 16]
THRESHOLDS = [1, 10, 100, 1000, 10000]
QUERIES = {
    "Q1": ("Q1 DYX-CDG", "stage1-speedup-Q1.png"),
    "Q2": ("Q2 WQU-IST", "stage1-speedup-Q2.png"),
    "Q3": ("Q6 BEC-LHR", "stage1-speedup-Q6.png"),
    "Q4": ("light IOU-WPV", "stage1-speedup-light.png"),
}


def median_ms(path, query):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    values = [int(r["ms"]) for r in rows if r["query"] == query and r["run"] != "0"]
    return statistics.median(values)


def save(fig, name):
    fig.tight_layout()
    fig.savefig(f"{OUT}/{name}", dpi=130)
    plt.close(fig)
    print("wrote", name)


for query, (label, filename) in QUERIES.items():
    static = [median_ms(f"{BASE}/stage1-static-t{t}.csv", query) for t in THREADS]
    dynamic = [median_ms(f"{BASE}/stage1-dynamic-t{t}-th1000.csv", query) for t in THREADS]
    static_speedup = [static[0] / ms for ms in static]
    dynamic_speedup = [dynamic[0] / ms for ms in dynamic]

    fig, ax = plt.subplots(figsize=(6, 4))
    ax.plot(THREADS, static_speedup, "o-", label="static")
    ax.plot(THREADS, dynamic_speedup, "s-", label="dynamic T=1000")
    ax.plot(THREADS, THREADS, "k--", label="y = x")
    ax.set_xscale("log", base=2)
    ax.set_xticks(THREADS)
    ax.set_xticklabels([str(t) for t in THREADS])
    ax.set_xlabel("threads")
    ax.set_ylabel("speedup vs own 1-thread run")
    ax.set_title(f"{label}: speedup")
    ax.grid(alpha=0.3)
    ax.legend()
    save(fig, filename)

fig, ax = plt.subplots(figsize=(6, 4))
for query, (label, _) in QUERIES.items():
    if query == "Q4":
        continue
    values = [median_ms(f"{BASE}/stage1-dynamic-t8-th{t}.csv", query) for t in THRESHOLDS]
    ax.plot(THRESHOLDS, values, "o-", label=label)
ax.set_xscale("log")
ax.set_xticks(THRESHOLDS)
ax.set_xticklabels([str(t) for t in THRESHOLDS])
ax.set_xlabel("threshold T (second flights per task)")
ax.set_ylabel("query time, ms")
ax.set_title("dynamic, 8 threads: time vs threshold")
ax.grid(alpha=0.3)
ax.legend()
save(fig, "stage1-threshold.png")


def thread_work(path, query):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    return [int(r["routes"]) for r in rows if r["query"] == query and r["run"] == "1"]


for name, path in [
    ("stage1-threads-simple.png", f"{BASE}/stage1-static-threadstats.csv"),
    ("stage1-threads-fastest.png", f"{BASE}/stage1-dynamic-threadstats.csv"),
]:
    work = thread_work(path, "Q3")
    fig, ax = plt.subplots(figsize=(6, 4))
    ax.bar(range(len(work)), [w / 1e6 for w in work], color="#4c72b0")
    ax.set_xlabel("thread")
    ax.set_ylabel("routes counted, millions")
    ax.set_title("Q6 BEC-LHR, 8 threads: work per thread")
    ax.set_xticks(range(len(work)))
    ax.grid(axis="y", alpha=0.3)
    save(fig, name)
