"""Generate both charts from runs.csv with Matplotlib."""
import csv
from pathlib import Path
from statistics import mean

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
with (HERE / "runs.csv").open() as source:
    rows = list(csv.DictReader(source))

blue, teal, amber = "#2851AB", "#00776B", "#BB570B"
ink = "#172D45"
plt.rcParams.update({"font.size": 12, "text.color": ink, "axes.labelcolor": ink,
                     "xtick.color": ink, "ytick.color": ink})


def chart(title, subtitle):
    fig, ax = plt.subplots(figsize=(10, 5.3))
    fig.subplots_adjust(left=.1, right=.96, bottom=.16, top=.78)
    fig.text(.055, .902, title, size=19, weight="bold")
    fig.text(.055, .83, subtitle, color="#516479")
    ax.spines[:].set_visible(False)
    ax.tick_params(length=0, pad=9)
    ax.grid(axis="y", color="#DFE6EF")
    ax.set_axisbelow(True)
    return fig, ax


def samples(level, p):
    return [r for r in rows if int(r["level"]) == level and int(r["partitions"]) == p]


fig, ax = chart("Время работы C++-процесса, мс",
                "4 Map-воркера  ·  среднее за 3 запуска  ·  вертикальные отрезки показывают разброс")
ps = sorted({int(r["partitions"]) for r in rows if r["level"] == "1"})
for level, label, color, marker in [(1, "Level 1 без Combiner", blue, "o"),
                                    (2, "Level 2 с Combiner", teal, "s")]:
    values = [[float(r["worker_ms"]) for r in samples(level, p)] for p in ps]
    avg = list(map(mean, values))
    ax.plot(range(len(ps)), avg, color=color, lw=2.6, marker=marker, ms=7, label=label)
    for i, (m, group) in enumerate(zip(avg, values)):
        ax.vlines(i, min(group), max(group), color=color, lw=2)
        ax.annotate(f"{m:.1f}".replace(".", ","), (i, max(group)), xytext=(0, 10),
                    textcoords="offset points", color=color, ha="center", weight="bold")
ax.set_xticks(range(len(ps)), ps)
ax.set_xlabel("Количество партиций P", labelpad=9)
ax.set_ylim(0, 1.18 * max(float(r["worker_ms"]) for r in rows))
ax.legend(loc="center", framealpha=1, edgecolor="white", ncol=2)
fig.savefig(HERE / "scaling.png", dpi=160)

fig, ax = chart("Количество записей в Shuffle", "4 Map-воркера  ·  4 партиции  ·  33 422 оплаченных заказа")
counts = []
for level in (1, 2, 4):
    count, = {int(r["shuffle"]) for r in samples(level, 4)}
    counts.append(count)
bars = ax.bar(range(3), counts, width=.54, color=[blue, teal, amber])
ax.set_xticks(range(3), ["Level 1 · без Combiner", "Level 2 · с Combiner", "Level 4 · с повторами"])
ax.set_ylim(0, max(counts)*1.15)
ax.yaxis.set_major_formatter(lambda n, _: f"{n:,.0f}".replace(",", " "))
ax.bar_label(bars, labels=[f"{n:,}".replace(",", " ") for n in counts], padding=6, weight="bold")
fig.savefig(HERE / "shuffle.png", dpi=160)
