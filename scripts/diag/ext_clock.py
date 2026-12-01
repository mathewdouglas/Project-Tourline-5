"""Clock, CPU and frames between the same two ext_clock.cpp samples.

    python scripts/diag/ext_clock.py CLK.csv FRAMES.csv [seconds ...]   (default 0 10 20 30: intervals from the race clock's start)
    python scripts/diag/ext_clock.py --whole CLK.csv FRAMES.csv START_MS END_MS   (no clock: CPU and frames only)

CLK.csv's first word is the race clock in ms. Frames (GT5P_FRAME_LOG) carry unix ms on the same clock. The race clock
moves in 16-17 ms steps and samples are 50 ms apart, so a 10 s ratio is good to about 0.2%.
"""
import csv
import json
import pathlib
import sys


def load(clk, frames):
    rows = [list(map(float, r)) for r in list(csv.reader(pathlib.Path(clk).open()))[1:] if len(r) >= 6]
    fr = [float(r[0]) for r in csv.reader(pathlib.Path(frames).open()) if len(r) == 3]
    return rows, fr


def stats(a, b, fr, clock=True):
    wall, cpu = (b[1] - a[1]) / a[2], (b[3] - a[3]) / 1e7
    w = [x for x in fr if a[0] <= x < b[0]]
    d = sorted(y - x for x, y in zip(w, w[1:]))
    out = {'wall_s': round(wall, 3), 'fps': round(len(w) / wall, 2), 'cores': round(cpu / wall, 3),
           'cpu_ms_per_frame': round(1000 * cpu / len(w), 2), 'mcycles_per_frame': round((b[4] - a[4]) / 1e6 / len(w), 1),
           'median_ms': round(d[len(d) // 2], 2), 'p99_ms': round(d[int(.99 * (len(d) - 1))], 1), 'max_ms': round(d[-1], 1),
           'late_pct': round(100 * sum(x > 20 for x in d) / len(d), 2)}
    if clock:
        sim = (b[5] - a[5]) / 1000
        out.update(clock_ratio=round(sim / wall, 4), cpu_s_per_sim_s=round(cpu / sim, 3), frames_per_sim_s=round(len(w) / sim, 2))
    return out


def onset(rows):
    """First sample of the clock running from its reset: a small value that keeps growing at about real time."""
    for i in range(1, len(rows) - 21):
        v, prev, later = rows[i][5], rows[i - 1][5], rows[i + 20][5]
        if 0 < v < 2000 and prev != v and 300 < later - v < 5000:
            return i
    raise SystemExit('no race clock start in the first word')


def main():
    a = sys.argv[1:]
    if a[0] == '--whole':
        rows, fr = load(a[1], a[2])
        s, e = float(a[3]), float(a[4])
        out = stats(next(r for r in rows if r[0] >= s), next(r for r in rows if r[0] >= e), fr, False)
    else:
        rows, fr = load(a[0], a[1])
        i = onset(rows)
        t = [float(x) for x in a[2:]] or [0, 10, 20, 30]
        at = lambda s: next(r for r in rows[i:] if (r[1] - rows[i][1]) / r[2] >= s)
        out = {'onset_unix_ms': rows[i][0], 'onset_word': rows[i][5], 'samples': len(rows)}
        for lo, hi in zip(t, t[1:]):
            out[f'{lo:g}-{hi:g}'] = stats(at(lo), at(hi), fr)
    print(json.dumps(out, indent=1))


if __name__ == '__main__':
    main()
