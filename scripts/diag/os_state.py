#!/usr/bin/env python3
"""Read os_state.exe's samples: per named game thread, CPU used and Windows' scheduler state between two clock values.

    python scripts/diag/os_state.py OUT.csv RUN.err [--from-ms 2000 --to-ms 32000] [--top 30]

Names: guest PPU threads from os_state's N rows (the engine's own thread table), host threads from the log's
[hostthread] lines (lanes as w<wid>l<lane>). States are Windows KTHREAD states sampled every period: a share is
a fraction of samples, not an exact time; intervals shorter than the period are missed or misplaced.
The S rows also give the sampler's own CPU, printed so its cost can be judged.
"""
import argparse
import collections
import re

STATE = {0: 'init', 1: 'ready', 2: 'running', 3: 'standby', 4: 'term', 5: 'wait', 6: 'transition', 7: 'dready', 9: 'wait-swap'}
REASON = {0: 'Executive', 6: 'UserRequest', 13: 'WrUserRequest', 15: 'WrQueue', 16: 'WrLpcReceive', 17: 'WrLpcReply',
          21: 'WrResource', 33: 'WrPreempted', 34: 'WrYieldExecution', 37: 'WrAlertByThreadId', 31: 'WrRundown'}


def host_names(err):
    out = {}
    for line in open(err, errors='replace'):
        m = re.search(r'\[hostthread\] (\S+) hosttid=(\d+)(?: wid=(\d+) lane=(\d+))?', line)
        if m:
            out[int(m[2])] = f'{m[1]}:w{m[3]}l{m[4]}' if m[3] else m[1]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('csv')
    ap.add_argument('err')
    ap.add_argument('--from-ms', type=int, default=2000)
    ap.add_argument('--to-ms', type=int, default=32000)
    ap.add_argument('--top', type=int, default=30)
    a = ap.parse_args()
    names, freq, period = host_names(a.err), 1e7, None
    masks = {}
    samples = []  # (qpc, clock, self, {tid: (state, reason, prio, cpu, ctxsw)})
    for line in open(a.csv):
        if line.startswith('#os_state'):
            m = re.search(r'period_ms (\d+) qpc_freq (\d+)', line)
            period, freq = int(m[1]), float(m[2])
        elif line.startswith('N,'):
            _, tid, n, pr = line.rstrip('\n').split(',', 3)
            names.setdefault(int(tid), f'ppu:{n}')
        elif line.startswith('S,'):
            _, q, c, s = line.split(',')
            samples.append((int(q), int(c), int(s), {}))
        elif line.startswith('A,') and samples:
            _, tid, g, m = line.strip().split(',')
            masks.setdefault(int(tid), collections.Counter())[m] += 1
        elif line.startswith('T,') and samples:
            _, tid, st, rs, pr, cpu, cs = line.split(',')
            samples[-1][3][int(tid)] = (int(st), int(rs), int(pr), int(cpu), int(cs))
    # The clock word holds other values before the route starts: keep the last monotone run through the window.
    end = max((i for i, s in enumerate(samples) if a.from_ms <= s[1] <= a.to_ms), default=-1)
    start = end
    while start > 0 and a.from_ms <= samples[start - 1][1] <= samples[start][1]:
        start -= 1
    win = samples[start:end + 1] if end >= 0 else []
    if len(win) < 2:
        raise SystemExit('fewer than two samples inside the clock window')
    wall = (win[-1][0] - win[0][0]) / freq
    sim = (win[-1][1] - win[0][1]) / 1000
    print(f'samples {len(win)} (period {period} ms), wall {wall:.3f} s, clock {sim:.3f} s, ratio {sim / wall:.3f}; '
          f'sampler CPU {(win[-1][2] - win[0][2]) / 1e7:.3f} s ({(win[-1][2] - win[0][2]) / 1e7 / wall:.1%} of a core)')
    first, last = win[0][3], win[-1][3]
    rows = []
    for tid in set(first) & set(last):
        cpu = (last[tid][3] - first[tid][3]) / 1e7
        st = collections.Counter(STATE.get(s[3][tid][0], str(s[3][tid][0])) for s in win if tid in s[3])
        rs = collections.Counter(REASON.get(s[3][tid][1], str(s[3][tid][1])) for s in win
                                 if tid in s[3] and s[3][tid][0] == 5)
        n = sum(st.values())
        rows.append((cpu, tid, names.get(tid, '?'), last[tid][2], n, st, rs, last[tid][4] - first[tid][4]))
    rows.sort(reverse=True)
    tot = sum(r[0] for r in rows)
    print(f'process CPU {tot:.2f} s = {tot / sim:.2f} CPU s per simulated s, {tot / wall:.2f} cores')
    print(f'{"thread":28} {"tid":>6} {"pri":>3} {"cpu/sim-s":>9} {"run%":>5} {"rdy%":>5} {"wait%":>5}  cswitch/s  top wait reasons')
    for cpu, tid, name, pr, n, st, rs, cs in rows[:a.top]:
        rdy = st['ready'] + st['standby'] + st['dready']
        print(f'{name[:28]:28} {tid:>6} {pr:>3} {cpu / sim:9.3f} {100 * st["running"] / n:5.1f} {100 * rdy / n:5.1f} '
              f'{100 * st["wait"] / n:5.1f}  {cs / wall:9.0f}  ' + ', '.join(f'{k} {100 * v / n:.0f}%' for k, v in rs.most_common(2))
              + '  mask ' + '/'.join(m for m, _ in masks.get(tid, collections.Counter()).most_common(2)))


if __name__ == '__main__':
    main()
