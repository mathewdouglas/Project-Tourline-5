#!/usr/bin/env python3
"""Compare repeated replay-route runs (scratch/pv/<tag>.*) of one build: whole-window figures and the same
replay-clock segments side by side, so drift can be placed in the scene (same segment slow in every run) or
in the host (different segments, different runs).

    python scripts/diag/replay_aa.py TAG [TAG ...] [--dir scratch/pv] [--seg 5000]

Per run: clock/wall, CPU per replay second, presented FPS over the route's own endpoints. Per replay-clock
segment (default 5 s): clock/wall and presented frames per replay second, from the route's clock samples
(about 50 ms apart) and the engine's frame log, both on the unix-ms clock. Segment endpoints are the clock
samples nearest the boundaries; no wall or CPU figure is averaged across different windows.
"""
import argparse
import bisect
import csv
import json
import pathlib
import re
import statistics


def load(d, tag, seg):
    r = json.loads((d / f'{tag}.replay.json').read_text(encoding='utf-8-sig'))
    f = json.loads((d / f'{tag}.frames.json').read_text(encoding='utf-8-sig'))
    clk = [(float(a), int(b)) for a, b in list(csv.reader(open(d / f'{tag}.clock.csv')))[1:]]
    fr = sorted(float(x[0]) for x in csv.reader(open(d / f'{tag}.frames.csv')) if x)
    segs = []
    lo = r['replay_start_ms']
    while lo + seg <= r['replay_end_ms'] + 50:
        i = min(range(len(clk)), key=lambda k: abs(clk[k][1] - lo))
        j = min(range(len(clk)), key=lambda k: abs(clk[k][1] - (lo + seg)))
        (t0, c0), (t1, c1) = clk[i], clk[j]
        n = bisect.bisect_left(fr, t1) - bisect.bisect_left(fr, t0)
        segs.append(((c1 - c0) / (t1 - t0), n / ((t1 - t0) / 1000), n / ((c1 - c0) / 1000)))
        lo += seg
    err = (d / f'{tag}.err').read_text(errors='replace') if (d / f'{tag}.err').exists() else ''
    pipes = [int(x) for x in re.findall(r'\[present-thread\] 5 s: \d+ frames;.*?caches: (\d+) pipelines', err)]
    return r, f, segs, pipes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tags', nargs='+')
    ap.add_argument('--dir', default='scratch/pv')
    ap.add_argument('--seg', type=int, default=5000)
    a = ap.parse_args()
    d = pathlib.Path(a.dir)
    runs = {t: load(d, t, a.seg) for t in a.tags}
    print(f'{"run":10} {"clock/wall":>10} {"cpu/rep-s":>9} {"fps":>6} {"p99 ms":>6} {"late%":>6} {"walk ms":>7} {"pipelines last 8 lines":>24}')
    for t, (r, f, segs, pipes) in runs.items():
        print(f'{t:10} {r["clock_ratio"]:10.4f} {r["process_cpu_per_sim_second"]:9.3f} {f["fps"]:6.2f} {f["p99_ms"]:6.1f} '
              f'{f["late_percent"]:6.1f} {f["walk_ms"]:7.2f} {str(pipes[-8:]):>24}')
    cr = [r['clock_ratio'] for r, *_ in runs.values()]
    cpu = [r['process_cpu_per_sim_second'] for r, *_ in runs.values()]
    print(f'range: clock {max(cr) - min(cr):.4f} (mean {statistics.mean(cr):.4f}), CPU per replay s '
          f'{(max(cpu) - min(cpu)) / statistics.mean(cpu):.1%} (mean {statistics.mean(cpu):.3f})')
    n = min(len(s) for _, _, s, _ in runs.values())
    print(f'\nper {a.seg / 1000:g} s of replay clock: clock/wall | presented frames per replay second')
    print('segment ' + ' '.join(f'{t[-6:]:>15}' for t in runs) + '   clock range')
    for k in range(n):
        vals = [runs[t][2][k] for t in runs]
        lo = list(runs.values())[0][0]['replay_start_ms'] / 1000 + k * a.seg / 1000
        print(f'{lo:5.0f}s  ' + ' '.join(f'{v[0]:7.3f} {v[2]:6.1f} ' for v in vals) +
              f'  {max(v[0] for v in vals) - min(v[0] for v in vals):.3f}')


if __name__ == '__main__':
    main()
