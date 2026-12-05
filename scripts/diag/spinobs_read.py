r"""Read the spin-wait observer's output (src/gt5p_spinobs.cpp) over a measured window.

  spinobs_read.py <err log> <gt5.map> [--clk TAG.clk.csv | --replay-clock TAG.clock.csv] [--from MS --to MS] [--json OUT]

The observer prints cumulative counters every period, only rows that changed. This reader rebuilds the cumulative
table at every snapshot, chooses the first snapshot at or after the window start and the last at or before its end
(window in guest race-clock ms with --clk: ext_clock rec-quiet output, armed at the first observed zero as
scripts/diag/cwake_live.py does; replay ms with --replay-clock; whole run otherwise), and prints their difference.
The covered span is reported in the clock's own units: snapshots are about a period apart, so the covered window
is inside the requested one, never extrapolated.

Rows: kind pause (gt5p_spin_pause, all patched loops: calls, episodes reaching the back edge, tier calls, episodes
reaching yield/timer), entry (func_00C3503C: entries by path 0 exit / 1 patched / 2 unpatched C3508C), busy
(func_00C3508C: entries, ended episodes, iterations, episodes by iteration bucket, TSC ticks entry->exit, max).
Sites are resolved to lifted function names through the map (exact .pdata begin = symbol address)."""
import argparse
import bisect
import csv
import json
import re
import sys

ROW = re.compile(r'\[spinobs\] row (\d+) kind (\d) tid (\d+) name (\S+) site ([0-9A-F]+) caller ([0-9A-F]{8}) hd ([0-9A-F]{8}) '
                 r'wid (-?\d+) path (\d) c((?: \d+){10})')
SNAP = re.compile(r'\[spinobs\] snap (\d+) unix_ms ([\d.]+) rows (\d+) overflow (\d+) tsc (\d+)')
KIND = {1: 'pause', 2: 'entry', 3: 'busy'}


def load_map(path):
    syms = {}
    for line in open(path, errors='replace'):
        m = re.match(r'\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s', line)
        if m:
            syms.setdefault(int(m.group(2), 16) - 0x140000000, m.group(1))
    return syms


def demangle(s):
    m = re.match(r'\?(func_[0-9A-F]{8})@@', s)
    return m.group(1) if m else s


def snapshots(path):
    snaps, cur, meta = [], {}, {}
    for line in open(path, errors='replace'):
        m = SNAP.search(line)
        if m:
            if meta:
                snaps.append((meta, {k: dict(v) for k, v in cur.items()}))
            meta = {'seq': int(m.group(1)), 'unix_ms': float(m.group(2)), 'rows': int(m.group(3)),
                    'overflow': int(m.group(4)), 'tsc': int(m.group(5))}
            continue
        m = ROW.search(line)
        if m and meta:
            i = int(m.group(1))
            cur[i] = {'kind': KIND[int(m.group(2))], 'tid': int(m.group(3)), 'name': m.group(4), 'site': int(m.group(5), 16),
                      'caller': m.group(6), 'hd': m.group(7), 'wid': int(m.group(8)), 'path': int(m.group(9)),
                      'c': [int(x) for x in m.group(10).split()]}
    if meta:
        snaps.append((meta, {k: dict(v) for k, v in cur.items()}))
    return snaps


def clock_to_unix(path, live):
    rows = list(csv.DictReader(open(path)))
    if live:
        g = [int(r['421850BC']) for r in rows]; u = [float(r['unix_ms']) for r in rows]
        z = next((i for i, x in enumerate(g) if x == 0), None)
        if z is None:
            sys.exit('race zero not observed')
        g, u = g[z:], u[z:]
        if any(b < a for a, b in zip(g, g[1:])):
            sys.exit('race clock reset after arming')
    else:
        g = [float(r['replay_ms']) for r in rows]; u = [float(r['unix_ms']) for r in rows]

    def to_unix(ms):
        i = bisect.bisect_left(g, ms)
        if i == 0 or i >= len(g):
            sys.exit(f'clock does not cover {ms}')
        return u[i - 1] + (ms - g[i - 1]) * (u[i] - u[i - 1]) / (g[i] - g[i - 1])

    def to_clock(t):
        i = bisect.bisect_left(u, t)
        if i == 0 or i >= len(u):
            return None
        return g[i - 1] + (t - u[i - 1]) * (g[i] - g[i - 1]) / (u[i] - u[i - 1])
    return to_unix, to_clock


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('err'); ap.add_argument('map')
    ap.add_argument('--clk'); ap.add_argument('--replay-clock')
    ap.add_argument('--from', dest='a', type=float, default=2000); ap.add_argument('--to', dest='b', type=float, default=32000)
    ap.add_argument('--json')
    o = ap.parse_args()
    syms = load_map(o.map)
    snaps = snapshots(o.err)
    if len(snaps) < 2:
        sys.exit('fewer than two snapshots')
    if o.clk or o.replay_clock:
        to_unix, to_clock = clock_to_unix(o.clk or o.replay_clock, bool(o.clk))
        ua, ub = to_unix(o.a), to_unix(o.b)
        s0 = next((s for s in snaps if s[0]['unix_ms'] >= ua), None)
        s1 = next((s for s in reversed(snaps) if s[0]['unix_ms'] <= ub), None)
        if not s0 or not s1 or s1[0]['unix_ms'] <= s0[0]['unix_ms']:
            sys.exit('no snapshot pair inside the window')
        span = (to_clock(s0[0]['unix_ms']), to_clock(s1[0]['unix_ms']))
    else:
        s0, s1 = snaps[0], snaps[-1]; span = (None, None)
    wall_s = (s1[0]['unix_ms'] - s0[0]['unix_ms']) / 1000
    tsc_hz = (s1[0]['tsc'] - s0[0]['tsc']) / wall_s
    out = {'snap_from': s0[0], 'snap_to': s1[0], 'wall_s': wall_s, 'clock_span_ms': span, 'tsc_hz': tsc_hz,
           'overflow': s1[0]['overflow'], 'rows': []}
    for i, r in sorted(s1[1].items()):
        c0 = s0[1].get(i, {'c': [0] * 10})['c']
        d = [b - a for a, b in zip(c0, r['c'])]
        if r['kind'] == 'busy':
            d[8] = r['c'][8]   # max is not a difference: cumulative maximum to the end snapshot
        if not any(d[:8]):
            continue
        site = demangle(syms.get(r['site'], f'rva {r["site"]:X}')) if r['site'] else '-'
        out['rows'].append(dict(r, site=site, d=d))
    if o.json:
        json.dump(out, open(o.json, 'w'), indent=1)
    span_txt = (f'clock {span[0]:.0f}..{span[1]:.0f} ms' if span[0] is not None else 'whole run')
    print(f'window: snaps {s0[0]["seq"]}..{s1[0]["seq"]}, wall {wall_s:.3f} s, {span_txt}, overflow {out["overflow"]}')
    for r in sorted(out['rows'], key=lambda r: (r['kind'], -r['d'][0])):
        d = r['d']; per = lambda x: x / wall_s
        ident = f"{r['name']:<16} tid {r['tid']:<6} caller {r['caller']} hd {r['hd']} wid {r['wid']:>2}"
        if r['kind'] == 'pause':
            print(f"pause {r['site']:<14} {ident} | calls {per(d[0]):9.0f}/s episodes {per(d[1]):7.0f}/s "
                  f"pause {d[2]} yield {d[3]} timer-steps {d[4]} | reach yield {d[5]} reach timer {d[6]}")
        elif r['kind'] == 'entry':
            print(f"entry path {r['path']} {ident} | entries {per(d[0]):7.0f}/s ({d[0]})")
        else:
            us = d[7] / tsc_hz * 1e6
            print(f"busy  C3508C       {ident} | entries {d[0]} ended {d[1]} iterations {d[2]} "
                  f"eps 0:{d[3]} 1-31:{d[4]} 32-63:{d[5]} >=64:{d[6]} | in C3508C {us / 1e3:.1f} ms "
                  f"({us / max(d[1], 1):.1f} us/episode) max-iter {d[8]}")


if __name__ == '__main__':
    main()
