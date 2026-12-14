"""Report race CPU cost from frame CSVs and sampled process CPU time.

Pass the RSX_FRAME_CSV paths. Each sibling .times file has whitespace-separated
QPC milliseconds and cumulative process CPU seconds (kernel plus user). Use
the system QPC epoch for both files. Does not start the game.
"""
import argparse
from bisect import bisect_left
import csv
from math import isfinite
from pathlib import Path
from statistics import mean, quantiles
import sys


def read_cpu(path):
    samples = [tuple(map(float, line.split())) for line in path.read_text().splitlines()]
    if not samples or any(not (isfinite(t) and isfinite(c)) for t, c in samples):
        raise ValueError("missing or non-finite CPU samples")
    for (t, c), (t2, c2) in zip(samples, samples[1:]):
        if t2 <= t or c2 < c:
            raise ValueError("CPU sample time or cumulative counter went backwards")

    def at(t):
        j = bisect_left(samples, (t,))
        if j < len(samples) and samples[j][0] == t:
            return samples[j][1]
        if not 0 < j < len(samples):
            raise ValueError("CPU samples do not span the race window")
        a, b = samples[j - 1]
        x, y = samples[j]
        if x - a > 250:
            raise ValueError("CPU interpolation gap exceeds 250 ms")
        return b + (t - a) * (y - b) / (x - a)
    return at


def measure(path, start=2000, end=10000):
    # Ignore a truncated final CSV record after forced harness shutdown.
    # Require a single continuous interval after the last race-clock reset.
    window = []
    with path.open(newline="") as handle:
        for row in csv.DictReader(handle):
            if None in row.values():
                continue
            clock = float(row["clock_ms"])
            if clock < start:
                window.clear()
            elif clock < end:
                window.append(row)
    if len(window) < 2:
        raise ValueError("no race interval")
    times = [float(row["present_ret_qpc_ms"]) for row in window]
    clocks = [float(row["clock_ms"]) for row in window]
    if clocks[0] > start + 100 or clocks[-1] < end - 100:
        raise ValueError("incomplete race interval")
    for a, b in zip(window, window[1:]):
        if int(b["frame"]) != int(a["frame"]) + 1 or float(b["clock_ms"]) < float(a["clock_ms"]):
            raise ValueError("discontinuous frames or race clock")
    dt = [b - a for a, b in zip(times, times[1:])]
    if not all(isfinite(x) and x > 0 for x in dt):
        raise ValueError("invalid present interval")
    if any(int(row["dxgi_hr"], 0) for row in window):
        raise ValueError("failed present")
    if int(window[-1]["dxgi_present_cnt"]) - int(window[0]["dxgi_present_cnt"]) != len(dt):
        raise ValueError("present count differs from frame count")
    at = read_cpu(path.with_suffix(".times"))
    cpu = at(times[-1]) - at(times[0])
    elapsed = (times[-1] - times[0]) / 1000
    sim = (clocks[-1] - clocks[0]) / 1000
    if sim <= 0 or cpu <= 0:
        raise ValueError("empty CPU or simulation interval")
    return dict(run=path.stem, fps=len(dt)/elapsed, clock=sim/elapsed,
                cpu_ms_frame=1000*cpu/len(dt), cpu_s_sim_s=cpu/sim,
                cores=cpu/elapsed, p99_ms=quantiles(dt, n=100, method="inclusive")[98],
                over25_pct=100*sum(x > 25 for x in dt)/len(dt),
                draws=mean(int(r["draws"]) for r in window),
                new_pipelines=sum(int(r["pso_new_creates"]) for r in window),
                pipeline_ms=sum(float(r["pso_create_ms"]) for r in window))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, nargs="+")
    parser.add_argument("--start", type=int, default=2000, help="inclusive race ms")
    parser.add_argument("--end", type=int, default=10000, help="exclusive race ms")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    for index, path in enumerate(args.csv):
        try:
            result = measure(path, args.start, args.end)
        except (OSError, ValueError) as error:
            parser.error(f"{path}: {error}")
        if not index:
            writer.writerow(result.keys())
        writer.writerow(round(v, 4) if isinstance(v, float) else v for v in result.values())
