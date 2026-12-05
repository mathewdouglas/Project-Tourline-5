#!/usr/bin/env python3
"""Effective CPU mask and CPU time of every SPURS lane of a running engine, read from outside (no engine change).

    python scripts/diag/lane_affinity.py watch RUN.err OUT.csv [--every 2]    until the process ends
    python scripts/diag/lane_affinity.py read OUT.csv [--from-ms A --to-ms B] masks per workload/lane and CPU seconds between

Thread ids come from the engine's own [hostthread] lines; masks from GetThreadGroupAffinity, so a setting that names one mask
and a thread that has another are told apart. Also listed: the present, sound-chain and SPURS kernel threads the log names.
"""
import argparse
import collections
import csv
import ctypes
import ctypes.wintypes as wt
import pathlib
import re
import time

K = ctypes.WinDLL('kernel32', use_last_error=True)


class GROUP_AFFINITY(ctypes.Structure):
    _fields_ = [('Mask', ctypes.c_size_t), ('Group', wt.WORD), ('Reserved', wt.WORD * 3)]


K.OpenThread.restype = wt.HANDLE
K.OpenThread.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
K.GetThreadGroupAffinity.argtypes = [wt.HANDLE, ctypes.POINTER(GROUP_AFFINITY)]
K.GetThreadTimes.argtypes = [wt.HANDLE] + [ctypes.POINTER(wt.FILETIME)] * 4
K.GetThreadPriority.argtypes = [wt.HANDLE]
K.GetProcessIdOfThread.argtypes = [wt.HANDLE]
K.CloseHandle.argtypes = [wt.HANDLE]
LINE = re.compile(r'\[hostthread\] (\S+) hosttid=(\d+)(?: wid=(\d+) lane=(\d+))?')


def watch(err, out, every):
    handles, pid = {}, None
    with open(out, 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['unix_ms', 'name', 'wid', 'lane', 'tid', 'group', 'mask', 'priority', 'cpu_s'])
        idle = 0
        while idle < 4:
            for m in LINE.finditer(pathlib.Path(err).read_text(errors='replace')):
                tid = int(m[2])
                if tid in handles:
                    if m[3]:  # one thread can be named twice: the lane line says most
                        handles[tid] = (handles[tid][0], m[1], m[3], m[4])
                    continue
                h = K.OpenThread(0x0040, False, tid)  # query information
                if not h:
                    continue
                p = K.GetProcessIdOfThread(h)
                if pid is None:
                    pid = p
                if p != pid:
                    K.CloseHandle(h)
                    continue
                handles[tid] = (h, m[1], m[3] or '', m[4] or '')
            now, alive = int(time.time() * 1000), 0
            for tid, (h, name, wid, lane) in handles.items():
                ga, t = GROUP_AFFINITY(), [wt.FILETIME() for _ in range(4)]
                if not K.GetThreadGroupAffinity(h, ga) or not K.GetThreadTimes(h, *[ctypes.byref(x) for x in t]):
                    continue
                if t[1].dwLowDateTime or t[1].dwHighDateTime:
                    continue  # ended
                cpu = sum((x.dwHighDateTime << 32 | x.dwLowDateTime) for x in t[2:]) / 1e7
                w.writerow([now, name, wid, lane, tid, ga.Group, f'{ga.Mask:X}', K.GetThreadPriority(h), f'{cpu:.3f}'])
                alive += 1
            f.flush()
            idle = 0 if alive or not handles else idle + 1
            time.sleep(every)


def read(path, lo, hi):
    rows = [r for r in csv.DictReader(open(path)) if lo <= int(r['unix_ms']) <= hi]
    masks, cpu = collections.defaultdict(collections.Counter), collections.defaultdict(list)
    for r in rows:
        k = (r['name'], int(r['wid'] or -1), int(r['lane'] or -1))
        masks[k][r['mask'] + ('' if r['group'] == '0' else '/g' + r['group'])] += 1
        cpu[k].append((r['tid'], float(r['cpu_s'])))
    for k in sorted(masks):
        used = collections.defaultdict(list)
        for t, c in cpu[k]:
            used[t].append(c)
        print(k[0], *(f'w{k[1]} lane {k[2]}' if k[1] >= 0 else '').split(' '), '| cpu s %.2f' % sum(v[-1] - v[0] for v in used.values()), '| samples by mask', dict(masks[k]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cmd', choices=('watch', 'read'))
    ap.add_argument('files', nargs='+')
    ap.add_argument('--every', type=float, default=2)
    ap.add_argument('--from-ms', type=float, default=0)
    ap.add_argument('--to-ms', type=float, default=9e18)
    a = ap.parse_args()
    if a.cmd == 'watch':
        watch(a.files[0], a.files[1], a.every)
    else:
        read(a.files[0], a.from_ms, a.to_ms)


if __name__ == '__main__':
    main()
