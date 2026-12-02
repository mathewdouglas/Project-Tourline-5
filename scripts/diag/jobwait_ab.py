"""Aligned window and whole-run metrics for a set of runs of the job-list wait recorder (src/gt5p_jobwait.cpp).

  jobwait_ab.py <pv dir> <tag> [<tag>...]

Per run, from <tag>.jw (the recorder dump, written in both modes), <tag>.clock.csv and <tag>.frames.csv/.txt (the
replay route's own logs):
  window   replay ms at the controller's two edges, wall between them (QPC), clock/wall, process CPU per replay
           second (GetProcessTimes at the edges), frames presented in the window (frames.csv rows whose unix ms
           fall between the edge times, mapped through clock.csv), GPU frame spans sampled in the window
           (RSX_GPU_TIME counter delta and the per-frame values the controller saw);
  whole    the route's replay clock over its whole clock log and its frame summary line.
"""
import bisect
import csv
import os
import re
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jobwait_read as R  # noqa: E402


def interp(xs, ys, x):
    i = bisect.bisect_left(xs, x)
    if i <= 0:
        return ys[0]
    if i >= len(xs):
        return ys[-1]
    x0, x1, y0, y1 = xs[i - 1], xs[i], ys[i - 1], ys[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0) if x1 != x0 else y0


def run(pv, tag):
    D = R.load(os.path.join(pv, tag + '.jw'))
    H = D['H']
    wall = (int(H['qpc1']) - int(H['qpc0'])) / int(H['qpf'])
    rep = (int(H['end_ms']) - int(H['start_ms'])) / 1e3
    cpu = (int(H['proc1_100ns']) - int(H['proc0_100ns'])) / 1e7
    rows = list(csv.DictReader(open(os.path.join(pv, tag + '.clock.csv'))))
    ux = [float(r['unix_ms']) for r in rows]; rp = [float(r['replay_ms']) for r in rows]
    # replay ms -> unix ms (clock is monotonic in valid runs)
    t0 = interp(rp, ux, int(H['start_ms'])); t1 = interp(rp, ux, int(H['end_ms']))
    fr = [float(l.split(',')[0]) for l in open(os.path.join(pv, tag + '.frames.csv')) if l.strip()]
    nfr = sum(1 for t in fr if t0 <= t < t1)
    gms = [g[2] for g in D['G']]
    txt = open(os.path.join(pv, tag + '.frames.txt')).read().strip().splitlines()[0]
    m = re.search(r'([\d.]+) FPS', txt)
    return {'tag': tag, 'mode': H['mode'], 'window_ms': (int(H['start_ms']), int(H['end_ms'])), 'wall_s': wall,
            'clock_wall': rep / wall, 'cpu_per_replay_s': cpu / rep, 'cores': cpu / wall,
            'fps_window': nfr / ((t1 - t0) / 1e3) if t1 > t0 else 0.0, 'frames_window': nfr,
            'gpu_frames': int(H['gpu_n1']) - int(H['gpu_n0']), 'gpu_samples': len(gms),
            'gpu_ms_mean': statistics.mean(gms) if gms else 0.0, 'gpu_ms_p95': R.pct(gms, 95) if gms else 0.0,
            'whole_clock': (rp[-1] - rp[0]) / (ux[-1] - ux[0]), 'whole_fps': float(m.group(1)) if m else 0.0}


def main():
    pv = sys.argv[1]
    out = [run(pv, t) for t in sys.argv[2:]]
    print('| run | mode | window clock/wall | window FPS | CPU s per replay s | cores | GPU frames (sampled) | GPU span mean / p95 ms | whole clock | whole FPS |')
    print('|---|---|---|---|---|---|---|---|---|---|')
    for r in out:
        print(f"| {r['tag']} | {r['mode']} | {r['clock_wall']:.3f} | {r['fps_window']:.1f} | {r['cpu_per_replay_s']:.2f} | {r['cores']:.2f} | "
              f"{r['gpu_frames']} ({r['gpu_samples']}) | {r['gpu_ms_mean']:.2f} / {r['gpu_ms_p95']:.2f} | {r['whole_clock']:.3f} | {r['whole_fps']:.1f} |")


if __name__ == '__main__':
    main()
