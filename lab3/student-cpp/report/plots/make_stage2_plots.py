import csv

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

BASE = "report/measurements"
OUT = "report/plots"


def load(name):
    with open(f"{BASE}/{name}") as f:
        return list(csv.DictReader(f))


def col(rows, key):
    return [float(r[key]) for r in rows]


def rate(rows):
    return [int(r["rate"]) for r in rows]


block64 = load("stage2-blocking-pool64.csv")
block200 = load("stage2-blocking-pool200.csv")
block400 = load("stage2-blocking-pool400.csv")
coro = load("stage2-coro.csv")

fig, ax = plt.subplots(figsize=(6, 4))
ax.plot(rate(block64), col(block64, "p99ms"), "o-", label="blocking pool 64")
ax.plot(rate(block200), col(block200, "p99ms"), "s-", label="blocking pool 200")
ax.plot(rate(coro), col(coro, "p99ms"), "^-", label="coro")
ax.axhline(300, color="k", linestyle="--", linewidth=1, label="deadline 300 ms")
for rows, marker in [(block64, "o"), (block200, "s"), (coro, "^")]:
    for r in rows:
        if r["status"] == "fails":
            ax.plot(int(r["rate"]), float(r["p99ms"]), marker, markersize=11,
                    markerfacecolor="none", markeredgecolor="crimson", markeredgewidth=2)
ax.set_xlabel("search rate, searches/s")
ax.set_ylabel("p99, ms")
ax.set_title("Stage 2: p99 latency vs rate")
ax.set_ylim(270, 305)
ax.grid(alpha=0.3)
ax.legend()
fig.tight_layout()
fig.savefig(f"{OUT}/stage2-p99.png", dpi=130)
plt.close(fig)
print("wrote stage2-p99.png")

fig, ax = plt.subplots(figsize=(6, 4))
ax.plot(rate(block64), col(block64, "answered%"), "o-", label="blocking pool 64")
ax.plot(rate(block200), col(block200, "answered%"), "s-", label="blocking pool 200")
ax.plot(rate(coro), col(coro, "answered%"), "^-", label="coro")
ax.axhline(98, color="k", linestyle="--", linewidth=1, label="HOLDS threshold 98%")
for rows, marker in [(block64, "o"), (block200, "s"), (coro, "^")]:
    for r in rows:
        if r["status"] == "fails":
            ax.plot(int(r["rate"]), float(r["answered%"]), marker, markersize=11,
                    markerfacecolor="none", markeredgecolor="crimson", markeredgewidth=2)
ax.annotate("coro first fails: 300/s\norphans=7, answered=98.55%",
            xy=(300, 98.55), xytext=(180, 55),
            arrowprops={"arrowstyle": "->", "color": "crimson"}, color="crimson")
ax.annotate("blocking 200 first fails: 100/s\nanswered=53.73%",
            xy=(100, 53.73), xytext=(115, 35),
            arrowprops={"arrowstyle": "->", "color": "crimson"}, color="crimson")
ax.set_xlabel("search rate, searches/s")
ax.set_ylabel("answered keys, %")
ax.set_title("Stage 2: answered keys vs rate")
ax.set_ylim(0, 105)
ax.grid(alpha=0.3)
ax.legend(loc="lower left")
fig.tight_layout()
fig.savefig(f"{OUT}/stage2-answered.png", dpi=130)
plt.close(fig)
print("wrote stage2-answered.png")

fig, axes = plt.subplots(1, 2, figsize=(10, 4))
axes[0].plot(rate(block64), col(block64, "p99ms"), "o-", label="pool 64")
axes[0].plot(rate(block200), col(block200, "p99ms"), "s-", label="pool 200")
axes[0].plot(rate(block400), col(block400, "p99ms"), "D-", label="pool 400")
axes[0].axhline(300, color="k", linestyle="--", linewidth=1)
axes[0].set_xlabel("search rate, searches/s")
axes[0].set_ylabel("p99, ms")
axes[0].set_title("p99")
axes[0].set_ylim(270, 305)
axes[0].grid(alpha=0.3)
axes[0].legend()
axes[1].plot(rate(block64), col(block64, "answered%"), "o-", label="pool 64")
axes[1].plot(rate(block200), col(block200, "answered%"), "s-", label="pool 200")
axes[1].plot(rate(block400), col(block400, "answered%"), "D-", label="pool 400")
axes[1].axhline(98, color="k", linestyle="--", linewidth=1)
axes[1].set_xlabel("search rate, searches/s")
axes[1].set_ylabel("answered keys, %")
axes[1].set_title("answered")
axes[1].set_ylim(0, 105)
axes[1].grid(alpha=0.3)
axes[1].legend()
fig.suptitle("Blocking pool size: 64, 200 and 400")
fig.tight_layout()
fig.savefig(f"{OUT}/stage2-pool.png", dpi=130)
plt.close(fig)
print("wrote stage2-pool.png")
