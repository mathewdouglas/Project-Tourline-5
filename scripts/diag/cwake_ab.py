"""Primary and secondary metrics of an uninstrumented replay screen (completion-wake prototype, or any same-exe A/B).

  cwake_ab.py <pv dir> <tag> [<tag>...]

Only the replay route's own outputs are read (scripts/test/gt5boot.ps1 -Route replay -FrameTest -Cpu): no in-process
recorder is needed, so the screen runs with the prototype's switch as its only difference.
  primary    replay clock / wall and process CPU per replay second over the route's CPU sample window
             (<tag>.cpu.json sample_start_ms..sample_end_ms, mapped to replay ms through <tag>.clock.csv);
             whole-run replay clock over the clock log;
  secondary  FPS, median / p99 frame interval and late share from <tag>.frames.txt, the [cwake] counters last
             printed in <tag>.err (state, steps by outcome, spurious, watch signals, fallback reasons), and anomaly
             lines (PSO FAIL, CMD_CHECK, access violation, FATAL, script-error, stall dumps).
"""
import bisect
import csv
import json
import math
import os
import re
import sys


def interp(xs, ys, x):
    i = bisect.bisect_left(xs, x)
    if i <= 0:
        return ys[0]
    if i >= len(xs):
        return ys[-1]
    x0, x1, y0, y1 = xs[i - 1], xs[i], ys[i - 1], ys[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0) if x1 != x0 else y0


def run(pv, tag):
    p = lambda ext: os.path.join(pv, tag + ext)
    rows = list(csv.DictReader(open(p('.clock.csv'))))
    ux = [float(r['unix_ms']) for r in rows]; rp = [float(r['replay_ms']) for r in rows]
    if (len(ux) < 2 or not all(math.isfinite(v) for v in ux + rp)
            or any(b < a for a, b in zip(ux, ux[1:]))
            or any(b < a for a, b in zip(rp, rp[1:]))):
        raise ValueError(f'{tag}: replay clock observations must be finite and monotonic')
    cj = json.load(open(p('.cpu.json'), encoding='utf-8-sig'))
    t0, t1 = float(cj['sample_start_ms']), float(cj['sample_end_ms'])
    r0, r1 = interp(ux, rp, t0), interp(ux, rp, t1)
    covered = ux[0] <= t0 and t1 <= ux[-1]
    if not covered or t1 <= t0 or r1 <= r0:
        raise ValueError(f'{tag}: CPU window must be covered by an advancing replay clock; no clamped metrics')
    ft = open(p('.frames.txt')).read().strip().splitlines()[0]
    g = lambda rx: (float(m.group(1)) if (m := re.search(rx, ft)) else float('nan'))
    err = open(p('.err'), errors='replace').read() if os.path.exists(p('.err')) else ''
    cw = [l for l in err.splitlines() if l.startswith('[cwake] state=')]
    bad = len(re.findall(r'PSO FAIL|\[CMD_CHECK\]|ACCESS VIOLATION|Access violation|FATAL|script-error|\[stall\]', err))
    return {'tag': tag, 'sample_s': (t1 - t0) / 1e3, 'clock_wall': (r1 - r0) / (t1 - t0) if t1 > t0 else 0.0,
            'cpu_per_replay_s': float(cj['process_cpu_seconds']) / ((r1 - r0) / 1e3) if r1 > r0 else float('nan'),
            'cores': float(cj['process_cpu_seconds']) / ((t1 - t0) / 1e3), 'covered': covered,
            'whole_clock': (rp[-1] - rp[0]) / (ux[-1] - ux[0]), 'fps': g(r'([\d.]+) FPS'), 'p50': g(r'median ([\d.]+) ms'),
            'p99': g(r'p99 ([\d.]+) ms'), 'late': g(r'late \(>20 ms\) ([\d.]+)%'), 'cwake': cw[-1] if cw else '', 'anomalies': bad}


def main():
    pv = sys.argv[1]
    out = [run(pv, t) for t in sys.argv[2:]]
    print('| run | sample s | clock/wall | CPU s per replay s | cores | whole clock | FPS | p50 / p99 ms | late % | anomalies |')
    print('|---|---|---|---|---|---|---|---|---|---|')
    for r in out:
        print(f"| {r['tag']} | {r['sample_s']:.1f}{'' if r['covered'] else ' (clock log short)'} | {r['clock_wall']:.3f} | "
              f"{r['cpu_per_replay_s']:.2f} | {r['cores']:.2f} | {r['whole_clock']:.3f} | {r['fps']:.1f} | {r['p50']:.1f} / {r['p99']:.1f} | "
              f"{r['late']:.1f} | {r['anomalies']} |")
    for r in out:
        if r['cwake']:
            print(f"{r['tag']}: {r['cwake']}")


if __name__ == '__main__':
    main()
