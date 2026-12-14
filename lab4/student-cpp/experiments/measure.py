"""Run after student-cpp/build.sh. Time the worker while the broker is ready."""
import csv
from pathlib import Path
import random
import re
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
WORKER = HERE.parent / "out" / "worker"
HARNESS = HERE.parents[1] / "harness.py"
SEED = 404
MAPS = 4


def run(level, partitions, trial):
    command = [sys.executable, str(HARNESS), "--level", str(level),
               "--seed", str(SEED), "--map-workers", str(MAPS),
               "--partitions", str(partitions), "--cmd", sys.executable,
               str(Path(__file__).resolve()), "--worker"]
    output = subprocess.check_output(command, text=True)
    if "PASS" not in output:
        raise RuntimeError(output)
    ms = re.search(r"worker_ms=([\d.]+)", output)[1]
    shuffle = re.search(r"shuffle=(\d+)", output)[1]
    return [level, partitions, trial, MAPS, SEED, ms, shuffle]


def measure():
    rng = random.Random(SEED)
    rows = []
    for trial in range(1, 4):
        cases = [(level, p) for level in (1, 2) for p in (1, 2, 4, 8, 16)]
        rng.shuffle(cases)
        for level, p in cases:
            rows.append(run(level, p, trial))
    rows.append(run(4, 4, 1))  # Shuffle count for the traffic chart.
    with (HERE / "runs.csv").open("w", newline="") as file:
        writer = csv.writer(file, lineterminator="\n")
        writer.writerow(["level", "partitions", "trial", "map_workers", "seed", "worker_ms", "shuffle"])
        writer.writerows(sorted(rows))


if __name__ == "__main__":
    if sys.argv[1:2] == ["--worker"]:
        start = time.perf_counter_ns()
        subprocess.run([str(WORKER), *sys.argv[2:]], check=True)
        print(f"worker_ms={(time.perf_counter_ns() - start) / 1e6:.3f}")
    else:
        measure()
