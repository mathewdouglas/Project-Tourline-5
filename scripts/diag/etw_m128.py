"""Read a bounded WPR trace of a GT5 run (scripts/diag/etw_capture.ps1) from xperf text dumps.

Inputs are xperf's own text output, made window-first so the 2+ GB ETL is never dumped whole:
  xperf -i trace.etl -o win.txt  -quiet -a dumper -range <from_us> <to_us>
  xperf -i trace.etl -o defs.txt -quiet -a dumper -range <from_us> <end_us> -provider {def2fe46-7bd6-4b80-bd94-f57fe20d0ce3}
  xperf -i trace.etl -o proc.txt -quiet -tle -tti -a process -thread -image
(defs.txt holds the StackWalkDef records that resolve the window's compressed StackWalkRef keys: a key's addresses are
those of the first definition, Delete or Rundown, at or after the reference.)

  etw_m128.py win.txt defs.txt proc.txt gt5.map run.err --pid N --from-us A --to-us B [--cpus 2,3,4,5]
              [--name TID=NAME ...] [--target TID ...] [--top 25] [--json out.json]

Reports, for the game process only and inside [A, B):
  coverage: event counts, sample rate per CPU, stack resolution, truncated stacks, gt5.exe addresses outside the map;
  per thread: running / ready / waiting time from CSwitch + ReadyThread (state before a thread's first event is
    'unknown'), ready split by how it became ready (unwait = readied from a wait; WrYieldExecution = it yielded the CPU
    itself, e.g. a spin-wait's SwitchToThread, so that ready time is the thread polling, not CPU denial; WrPreempted /
    WrQuantumEnd / WrDispatchInt = taken off the CPU), wait reasons, which threads readied it, CPUs used, and its role
    from its own stacks (log names can belong to an earlier thread with the same reused id);
  holders: for each --target thread, while it is ready (yield-ready kept apart), who runs on each CPU of --cpus;
  sites: for each --target thread, where it resumed after each kind of switch-out (the CSwitch stack is the incoming
    thread's own stack, i.e. its wait/yield/preemption site), and the stacks of the threads that readied it;
  occupancy: every CPU's time split into idle / game role / other process;
  denied-time code: CPU samples on --cpus taken while a --target thread was ready but not yielding, by leaf function
    (what the CPUs it is waiting for are actually executing), and the share of all game samples in the
    spu_lockline_lock wait loop (a global spin lock; --spin-fn names it);
  CPU samples: leaf module / object / function, and inclusive functions from the resolved stacks (gt5.exe via the map);
  GPU: DxgKrnl QueuePacket submit-to-complete per context (queue + execution; with hardware scheduling the trace has
    no DmaPacket start/stop, so GPU execution time alone is reported as unknown), VSync count.
Nothing here is a speed-up estimate.
"""
import argparse
import bisect
import collections
import json
import re
import sys

PID_RE = re.compile(r'\((\s*\d+)\)\s*$')


def pid_of(field):
    m = PID_RE.search(field)
    return int(m.group(1)) if m else -1


def load_map(path):
    rows = []
    rx = re.compile(r'^\s*0001:[0-9a-fA-F]+\s+(\S+)\s+([0-9a-fA-F]{16})\s+(?:f\s+)?(?:i\s+)?(\S+)\s*$')
    with open(path, errors='replace') as f:
        for line in f:
            m = rx.match(line)
            if m:
                rows.append((int(m.group(2), 16) - 0x140000000, m.group(1), m.group(3)))
    rows.sort()
    return [r[0] for r in rows], [r[1] for r in rows], [r[2] for r in rows]


def demangle(n):
    if n.startswith('?'):
        n = n[1:].split('@@', 1)[0].split('@', 1)[0]
    return n


def obj_class(obj):
    o = obj.lower()
    if 'ppu_recomp_' in o:
        return 'ppu-lifted'
    if 'spu' in o and ('lifted' in o or o.split(':')[-1].startswith(('b0', 'j', 'spu_wl', 'spu_job'))):
        return 'spu-lifted'
    if o.startswith('ps3recomp_runtime:'):
        return 'runtime:' + o.split(':', 1)[1].replace('.c.obj', '').replace('.cpp.obj', '')
    return obj.replace('.c.obj', '').replace('.cpp.obj', '')


def load_images(path, pid):
    mods = []
    with open(path, errors='replace') as f:
        for line in f:
            if ' Image,' not in line:
                continue
            p = [x.strip() for x in line.split(',')]
            try:
                ipid = pid_of(p[4])
            except Exception:
                continue
            if ipid not in (pid, 4):
                continue
            try:
                lo, hi = int(p[5], 16), int(p[6], 16)
            except ValueError:
                continue
            name = p[10].strip('"') if len(p) > 10 else '?'
            mods.append((lo, hi, name))
    mods = sorted(set(mods))
    return mods


class Resolver:
    def __init__(self, mods, mapf):
        self.mods = mods
        self.lo = [m[0] for m in mods]
        self.gt5 = next((m for m in mods if m[2].lower() == 'gt5.exe'), None)
        self.mrva, self.mname, self.mobj = mapf
        self.cache = {}

    def module(self, a):
        i = bisect.bisect_right(self.lo, a) - 1
        if i >= 0 and a < self.mods[i][1]:
            return self.mods[i][2]
        return 'kernel?' if a >= 0xFFFF000000000000 else 'unknown-module'

    def sym(self, a):
        """(module, function, class)."""
        r = self.cache.get(a)
        if r:
            return r
        mod = self.module(a)
        if self.gt5 and mod.lower() == 'gt5.exe':
            rva = a - self.gt5[0]
            i = bisect.bisect_right(self.mrva, rva) - 1
            if i < 0:
                r = ('gt5.exe', 'gt5.exe!<before-map>', 'gt5-unmapped')
            else:
                r = ('gt5.exe', demangle(self.mname[i]), obj_class(self.mobj[i]))
        else:
            r = (mod, mod, 'module:' + mod)
        self.cache[a] = r
        return r


def host_names(err):
    names = {}
    rx = re.compile(r'^\[hostthread\] (\S+) hosttid=(\d+)(?: wid=(\d+) lane=(\d+))?')
    with open(err, errors='replace') as f:
        for line in f:
            m = rx.match(line)
            if m:
                n = m.group(1)
                if m.group(3) is not None:
                    n += f':w{m.group(3)}l{m.group(4)}'
                names[int(m.group(2))] = n
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('win'); ap.add_argument('defs'); ap.add_argument('proc'); ap.add_argument('map'); ap.add_argument('err')
    ap.add_argument('--pid', type=int, required=True)
    ap.add_argument('--from-us', type=int, required=True); ap.add_argument('--to-us', type=int, required=True)
    ap.add_argument('--cpus', default='2,3,4,5')
    ap.add_argument('--name', action='append', default=[])
    ap.add_argument('--target', action='append', type=int, default=[])
    ap.add_argument('--top', type=int, default=25)
    ap.add_argument('--probe', action='append', default=[], help='function name: inclusive share per thread')
    ap.add_argument('--json')
    ap.add_argument('--spin-fn', default='spu_lockline_lock')
    a = ap.parse_args()
    A, B, PID = a.from_us, a.to_us, a.pid
    cpus = [int(x) for x in a.cpus.split(',') if x]
    names = host_names(a.err)
    role = {}
    for kv in a.name:
        t, n = kv.split('=', 1); names[int(t)] = n
    resolver = Resolver(load_images(a.proc, PID), load_map(a.map))
    if not resolver.gt5:
        sys.exit('gt5.exe image not found for the pid in proc.txt')

    pnames = {}

    def tname(pid, tid):
        if pid == 0:
            return 'idle'
        if pid != PID:
            return f'other:{pnames.get(pid, pid)}'
        return f'{names.get(tid, "?")}/{tid}' + (f'[{role[tid]}]' if tid in role else '')

    counts = collections.Counter()
    per_cpu_samples = collections.Counter()
    # thread state machine for game threads
    state = {}          # tid -> (state, since, reason)
    acc = collections.defaultdict(collections.Counter)   # tid -> state/reason -> us
    readied_by = collections.defaultdict(collections.Counter)
    ran_on = collections.defaultdict(collections.Counter)
    ready_eps = collections.defaultdict(list)
    cur = {}            # cpu -> (pid, tid)
    holders = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(collections.Counter)))
    targets = set(a.target)
    ready_targets = {}   # tid -> 'yield' | 'denied'
    ready_iv = collections.defaultdict(list)   # tid -> [(start, end)] denied-ready intervals
    cpu_samples = []     # (ts, cpu, pid, ip) on --cpus
    last_t = A
    samples = []        # (ts, tid, ip, cpu)
    refs = collections.defaultdict(dict)   # (ts, tid) -> {'K': key, 'U': key}
    inline = collections.defaultdict(list)  # (ts, tid) -> addrs
    sample_keys = set()
    gpu_open = {}
    gpu_lat = collections.defaultdict(list)
    gpu_busy = collections.Counter()
    gpu_open_ctx = collections.Counter(); gpu_open_since = {}
    vsync = 0; presents = 0
    syscalls = collections.Counter()
    resume = []         # (ts, tid, cause) target CSwitch-in events
    readies = []        # (ts, readier_pid, readier_tid, target)
    occ = collections.defaultdict(collections.Counter)
    cur_pri = {}        # cpu -> priority of the running thread at switch-in
    my_pri = {}         # game tid -> priority at its last switch-out / in
    pri_seen = collections.defaultdict(collections.Counter)
    hold_pri = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))

    def clip(t0, t1):
        return max(0, min(t1, B) - max(t0, A))

    def advance(t):
        nonlocal last_t
        if t > last_t:
            dt = min(t, B) - max(last_t, A)
            if dt > 0:
                for c_, who in cur.items():
                    occ[c_][who] += dt
                for T, cls in ready_targets.items():
                    tp = my_pri.get(T)
                    for c in cpus:
                        holders[T][cls][c][tname(*cur.get(c, (-1, -1)))] += dt
                        hp = cur_pri.get(c)
                        if cur.get(c, (0, 0))[0] == 0:
                            rel = 'idle'
                        elif hp is None or tp is None:
                            rel = 'unknown'
                        else:
                            rel = 'higher' if hp > tp else 'equal' if hp == tp else 'lower'
                        hold_pri[T][cls][rel] += dt
            last_t = t

    def set_state(tid, t, st, reason=''):
        old = state.get(tid)
        if old:
            key = old[0] if old[0] != 'wait' else 'wait:' + old[2]
            acc[tid][key] += clip(old[1], t)
            if old[0] == 'ready':
                acc[tid]['ready:' + old[2]] += clip(old[1], t)
                if st == 'run' and A <= t < B:
                    ready_eps[(tid, old[2] == 'WrYieldExecution')].append(t - old[1])
        else:
            acc[tid]['unknown'] += clip(A, t)
        state[tid] = (st, t, reason)
        if tid in targets and old and old[0] == 'ready' and old[2] != 'WrYieldExecution':
            ready_iv[tid].append((old[1], t))
        if tid in targets:
            if st == 'ready':
                ready_targets[tid] = 'yield' if reason == 'WrYieldExecution' else 'denied'
            else:
                ready_targets.pop(tid, None)

    with open(a.win, errors='replace') as f:
        for line in f:
            if line.startswith('EndHeader'):
                break
        for line in f:
            p = line.split(',')
            ev = p[0].strip()
            if not ev:
                continue
            try:
                ts = int(p[1])
            except (ValueError, IndexError):
                continue
            if ts < A or ts >= B:
                if ev not in ('StackWalkRef/Kernel', 'StackWalkRef/User', 'Stack'):
                    continue
            counts[ev] += 1
            if ev == 'CSwitch':
                advance(ts)
                npid, ntid = pid_of(p[2]), int(p[3]); opid, otid = pid_of(p[8]), int(p[9])
                if npid not in pnames:
                    pnames[npid] = p[2].strip().rsplit(' (', 1)[0]
                cpu = int(p[16])
                cur[cpu] = (npid, ntid)
                try:
                    cur_pri[cpu] = int(p[4])
                    if npid == PID:
                        my_pri[ntid] = int(p[4]); pri_seen[ntid][int(p[4])] += 1
                    if opid == PID:
                        my_pri[otid] = int(p[10])
                except ValueError:
                    pass
                if opid == PID:
                    ost = p[12].strip(); rsn = p[13].strip()
                    if ost == 'Ready' or ost == 'Standby':
                        set_state(otid, ts, 'ready', rsn)
                    else:
                        set_state(otid, ts, 'wait', f'{ost}:{rsn}')
                if npid == PID:
                    if ntid in targets:
                        st = state.get(ntid)
                        resume.append((ts, ntid, (st[0] + ':' + st[2]) if st else 'unknown'))
                    set_state(ntid, ts, 'run'); ran_on[ntid][cpu] += 1
            elif ev == 'ReadyThread':
                advance(ts)
                rpid, rtid = pid_of(p[4]), int(p[5])
                if rpid == PID:
                    st = state.get(rtid)
                    if not st or st[0] == 'wait':
                        set_state(rtid, ts, 'ready', 'unwait')
                    readied_by[rtid][tname(pid_of(p[2]), int(p[3]))] += 1
                    if rtid in targets:
                        readies.append((ts, pid_of(p[2]), int(p[3]), rtid))
            elif ev == 'SampledProfile':
                cpu = int(p[5]); per_cpu_samples[cpu] += 1
                if cpu in cpus:
                    cpu_samples.append((ts, cpu, pid_of(p[2]), int(p[4], 16)))
                if pid_of(p[2]) == PID:
                    samples.append((ts, int(p[3]), int(p[4], 16), cpu))
            elif ev in ('StackWalkRef/Kernel', 'StackWalkRef/User'):
                refs[(ts, int(p[2]))][ev[-4]] = int(p[4], 16)
            elif ev == 'Stack':
                try:
                    inline[(ts, int(p[2]))].append(int(p[4], 16))
                except (ValueError, IndexError):
                    pass
            elif ev == 'SysCallEnter':
                if pid_of(p[2]) == PID:
                    syscalls[int(p[3])] += 1
            elif ev.startswith('Microsoft-Windows-DxgKrnl/'):
                if ev == 'Microsoft-Windows-DxgKrnl/VSyncDPC/win:Info':
                    vsync += 1
                elif ev == 'Microsoft-Windows-DxgKrnl/Present/win:Info' and pid_of(p[2]) == PID:
                    presents += 1
                elif ev == 'Microsoft-Windows-DxgKrnl/QueuePacket/win:Start' and pid_of(p[2]) == PID and len(p) >= 19:
                    ctx = p[9].strip(); seq = p[11].strip()
                    gpu_open[(ctx, seq)] = ts
                    if gpu_open_ctx[ctx] == 0:
                        gpu_open_since[ctx] = ts
                    gpu_open_ctx[ctx] += 1
                elif ev == 'Microsoft-Windows-DxgKrnl/QueuePacket/win:Stop' and len(p) >= 15:
                    ctx = p[9].strip(); seq = p[11].strip()
                    t0 = gpu_open.pop((ctx, seq), None)
                    if t0 is not None:
                        gpu_lat[ctx].append(ts - t0)
                        gpu_open_ctx[ctx] -= 1
                        if gpu_open_ctx[ctx] == 0:
                            gpu_busy[ctx] += clip(gpu_open_since[ctx], ts)
    advance(B)
    for tid in list(state):
        set_state(tid, B, state[tid][0], state[tid][2])
    for ctx, n in gpu_open_ctx.items():
        if n > 0:
            gpu_busy[ctx] += clip(gpu_open_since[ctx], B)

    # stacks for game samples
    need = collections.defaultdict(list)
    for s in samples:
        r = refs.get((s[0], s[1]))
        if r:
            for k in r.values():
                need[k].append(s[0])
    for ts, tid, _ in resume:
        for k in refs.get((ts, tid), {}).values():
            need[k].append(ts)
    for ts, _, rt, _ in readies:
        for k in refs.get((ts, rt), {}).values():
            need[k].append(ts)
    defs = {}
    if need:
        with open(a.defs, errors='replace') as f:
            for line in f:
                if not line.lstrip().startswith('StackWalkDef/'):
                    continue
                p = line.split(',')
                try:
                    ts = int(p[1]); key = int(p[2], 16)
                except ValueError:
                    continue
                if key in need:
                    defs.setdefault(key, []).append((ts, [int(x, 16) for x in p[3:] if x.strip()]))
    for v in defs.values():
        v.sort(key=lambda x: x[0])

    def resolve(key, t):
        lst = defs.get(key)
        if not lst:
            return None
        i = bisect.bisect_left([d[0] for d in lst], t)
        return lst[i][1] if i < len(lst) else None

    th_samples = collections.Counter()
    leaf_mod = collections.defaultdict(collections.Counter)
    leaf_cls = collections.defaultdict(collections.Counter)
    leaf_fn = collections.defaultdict(collections.Counter)
    incl = collections.defaultdict(collections.Counter)
    caller_of_kernel = collections.defaultdict(collections.Counter)
    q = collections.defaultdict(collections.Counter)
    for ts, tid, ip, cpu in samples:
        th_samples[tid] += 1
        m, fn, cls = resolver.sym(ip)
        kern = ip >= 0xFFFF000000000000
        leaf_mod[tid]['kernel' if kern else m] += 1
        leaf_cls[tid]['kernel' if kern else cls] += 1
        leaf_fn[tid][fn if not kern else 'kernel:' + m] += 1
        r = refs.get((ts, tid), {})
        user = resolve(r['U'], ts) if 'U' in r else None
        if user is None and (ts, tid) in inline:
            user = [x for x in inline[(ts, tid)] if x < 0xFFFF000000000000] or None
        if user is None:
            q[tid]['no-user-stack' if not kern else 'kernel-no-user-stack'] += 1
            continue
        q[tid]['user-stack'] += 1
        outer = resolver.module(user[-1]).lower()
        if outer not in ('ntdll.dll',):
            q[tid]['truncated(outer not ntdll)'] += 1
        seen = set()
        for x in user:
            mm, ff, cc = resolver.sym(x)
            if cc == 'gt5-unmapped':
                q[tid]['gt5-frame-unmapped'] += 1
            k = ff if mm == 'gt5.exe' else mm
            if k not in seen:
                seen.add(k); incl[tid][k] += 1
        if kern:
            for x in user:
                mm, ff, cc = resolver.sym(x)
                if mm == 'gt5.exe':
                    caller_of_kernel[tid][ff] += 1; break

    probes = collections.defaultdict(collections.Counter)
    pset = set(a.probe)
    role.clear()
    marks = [('ppu', 'ppu_thread_entry_trampoline'), ('lane', 'spurs_pool_lane'), ('jobchain', 'jc_thread'),
             ('present', 'present_thread'), ('replay', 'rt_main'), ('spurs-kernel', 'spurs_kernel_thread')]
    for tid in th_samples:
        for rl, fn in marks:
            if incl[tid][fn] >= 0.2 * th_samples[tid]:
                role[tid] = rl; break
    if pset:
        for ts, tid, ip, cpu in samples:
            r_ = refs.get((ts, tid), {})
            user = resolve(r_['U'], ts) if 'U' in r_ else None
            if user:
                hit = {resolver.sym(x)[1] for x in user} & pset
                for h in hit:
                    probes[tid][h] += 1
    def site(ts, tid):
        r_ = refs.get((ts, tid), {})
        user = resolve(r_['U'], ts) if 'U' in r_ else None
        if not user:
            return 'no user stack'
        rt = None; ppu = None
        for x in user:
            m_, f_, c_ = resolver.sym(x)
            if m_ != 'gt5.exe':
                continue
            if c_ == 'ppu-lifted':
                ppu = ppu or f_
                if rt:
                    break
            elif rt is None and f_ not in ('ps3_indirect_call',):
                rt = f_
        return f'{rt or "-"} <- {ppu or "-"}'

    def cause_class(c):
        if c.startswith('ready:WrYieldExecution'):
            return 'after yield'
        if c.startswith('ready:unwait'):
            return 'after wake'
        if c.startswith('ready:'):
            return 'after preemption'
        if c.startswith('wait'):
            return 'after wait (no ReadyThread seen)'
        return c
    site_tab = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    for ts, tid, cause in resume:
        if A <= ts < B:
            site_tab[tid][cause_class(cause)][site(ts, tid)] += 1
    ready_tab = collections.defaultdict(collections.Counter)
    for ts, rp, rt, T in readies:
        if A <= ts < B:
            who = tname(rp, rt) if rp == PID else ('idle/DPC' if rp == 0 else f'other:{pnames.get(rp, rp)}')
            ready_tab[T][(who.split('/')[0] if rp == PID else who, site(ts, rt) if rp == PID else '-')] += 1

    W = (B - A) / 1e6
    out = {'window_us': [A, B], 'seconds': W, 'counts': dict(counts.most_common(40)),
           'samples_per_cpu_per_s': {c: round(n / W) for c, n in sorted(per_cpu_samples.items())},
           'game_syscalls_per_s': round(sum(syscalls.values()) / W), 'threads': {}, 'holders': {}, 'gpu': {}}
    tids = sorted(set(acc) | set(th_samples), key=lambda t: -(acc[t]['run'] if t in acc else 0))
    print(f'window {A/1e6:.3f}-{B/1e6:.3f} s ({W:.3f} s); sample rate per CPU: '
          + ' '.join(f'{c}:{n/W:.0f}' for c, n in sorted(per_cpu_samples.items())) + ' /s')
    print('events in window: ' + ', '.join(f'{k} {v}' for k, v in counts.most_common(12)))
    print(f'game syscalls traced: {sum(syscalls.values())/W:.0f}/s  game samples: {len(samples)}  '
          f'stack keys needed {len(need)} resolved {sum(1 for k in need if k in defs)}')
    print()
    print(f'{"thread":34s} {"prio":6s} {"run%":>6s} {"ready%":>6s} {"(yld)":>6s} {"(unw)":>6s} {"(pre)":>6s} {"wait%":>6s} {"unk%":>5s} {"samples":>7s}  denied-ready eps n p50/p90/max ms  top waits')
    for tid in tids:
        c = acc.get(tid, collections.Counter())
        tot = sum(v for k, v in c.items() if not k.startswith('ready:')) or 1
        run, rdy, unk = c['run'], c['ready'], c['unknown']
        wt = sum(v for k, v in c.items() if k.startswith('wait:'))
        if run + rdy < 0.02 * (B - A) and th_samples[tid] < 20:
            continue
        eps = sorted(ready_eps.get((tid, False), []))
        yld = c['ready:WrYieldExecution']; unw = c['ready:unwait']; pre = rdy - yld - unw
        e = (f'{len(eps)}, {eps[len(eps)//2]/1000:.2f}/{eps[int(len(eps)*.9)]/1000:.2f}/{eps[-1]/1000:.1f}' if eps else '-')
        waits = sorted(((k[5:], v) for k, v in c.items() if k.startswith('wait:')), key=lambda x: -x[1])[:3]
        pr = pri_seen.get(tid)
        prs = '/'.join(str(k) for k, _ in pr.most_common(2)) if pr else '-'
        print(f'{tname(PID, tid)[:34]:34s} p{prs:5s} {100*run/tot:6.1f} {100*rdy/tot:6.1f} {100*yld/tot:6.1f} {100*unw/tot:6.1f} {100*pre/tot:6.1f} {100*wt/tot:6.1f} {100*unk/tot:5.1f} {th_samples[tid]:7d}  {e:32s} '
              + '; '.join(f'{k} {100*v/tot:.0f}%' for k, v in waits))
        out['threads'][tname(PID, tid)] = {
            'run_s': run / 1e6, 'ready_s': rdy / 1e6, 'wait_s': wt / 1e6, 'unknown_s': unk / 1e6,
            'ready_by_cause_s': {k[6:]: v / 1e6 for k, v in c.items() if k.startswith('ready:')},
            'probes': dict(probes[tid]),
            'waits': {k[5:]: v / 1e6 for k, v in c.items() if k.startswith('wait:')},
            'ready_episodes': len(eps), 'cpus': dict(ran_on.get(tid, {})), 'samples': th_samples[tid],
            'priorities_at_switch_in': dict(pri_seen.get(tid, {})),
            'readied_by': dict(readied_by[tid].most_common(8)),
            'sample_quality': dict(q[tid]), 'leaf_class': dict(leaf_cls[tid].most_common(12)),
            'leaf_fn': dict(leaf_fn[tid].most_common(a.top)), 'inclusive': dict(incl[tid].most_common(a.top)),
            'kernel_callers': dict(caller_of_kernel[tid].most_common(10))}
    for T in sorted(targets):
        for cls in ('denied', 'yield'):
            hc = holders[T][cls]
            span = sum(hc[cpus[0]].values()) if cpus else 0
            print(f'\nwhile {tname(PID, T)} is ready ({cls}, {span/1e3:.0f} ms): holders of CPUs {cpus}, ms '
                  f'(per CPU column; total = sum over CPUs)')
            tot = collections.Counter()
            for c in cpus:
                for k, v in hc[c].items():
                    tot[k] += v
            for k, v in tot.most_common(16):
                print(f'  {k:40s} {v/1e3:8.1f}   ' + ' '.join(f'c{c}:{hc[c].get(k, 0)/1e3:.0f}' for c in cpus))
            grp = collections.Counter()
            for k, v in tot.items():
                if k == 'idle' or k.startswith('other:'):
                    g = k if k == 'idle' else 'other process'
                elif k.split('/')[-1].isdigit() and int(k.split('/')[-1]) == T:
                    g = 'itself'
                else:
                    tid_ = int(k.split('/')[-1]) if k.split('/')[-1].isdigit() else -1
                    nm = k.split('/')[0]
                    rl = role.get(tid_, '?')
                    if rl == 'lane':
                        g = 'game lane ' + (nm.split(':')[1][:2] if ':' in nm else '?')
                    elif rl == 'ppu':
                        g = 'game guest PPU thread'
                    else:
                        g = 'game ' + rl
                grp[g] += v
            print('  by group (CPU-ms over the 4 CPUs): ' + ', '.join(f'{g} {v/1e3:.0f}' for g, v in grp.most_common()))
            hp_ = hold_pri[T][cls]; ht = sum(hp_.values()) or 1
            print('  holder priority vs the waiting thread: ' + ', '.join(f'{k} {100*v/ht:.0f}%' for k, v in hp_.most_common()))
            out['holders'][f'{tname(PID, T)}:{cls}'] = {'span_s': span / 1e6, 'by_group_s': {g: v / 1e6 for g, v in grp.items()},
                                                       'holder_priority_s': {k: v / 1e6 for k, v in hold_pri[T][cls].items()},
                                                       'by_thread_s': {k: v / 1e6 for k, v in tot.most_common(30)}}
        print('  readied by: ' + ', '.join(f'{k} {v}' for k, v in readied_by[T].most_common(8)))
        print('  ran on CPUs: ' + ', '.join(f'{c}:{n}' for c, n in sorted(ran_on[T].items())))
    for T in sorted(targets):
        for cls, tab in site_tab[T].items():
            n = sum(tab.values())
            print(f'\n{tname(PID, T)} resumed {cls}: {n} times; site (leaf-most runtime fn <- leaf-most lifted PPU fn):')
            for k, v in tab.most_common(10):
                print(f'  {100*v/n:5.1f}%  {k}')
        n = sum(ready_tab[T].values())
        print(f'\n{tname(PID, T)} readied {n} times by (thread, readier site):')
        for (w, st), v in ready_tab[T].most_common(14):
            print(f'  {100*v/n:5.1f}%  {w:34s} {st}')
        out.setdefault('sites', {})[tname(PID, T)] = {c: dict(t.most_common(15)) for c, t in site_tab[T].items()}
        out.setdefault('readiers', {})[tname(PID, T)] = {f'{w} | {st}': v for (w, st), v in ready_tab[T].most_common(20)}
    for T in sorted(targets):
        iv = sorted(ready_iv[T]); st_ = [x[0] for x in iv]
        fn = collections.Counter(); n = 0
        for ts, cpu, pp, ip in cpu_samples:
            i = bisect.bisect_right(st_, ts) - 1
            if i < 0 or ts >= iv[i][1]:
                continue
            n += 1
            if pp == 0:
                fn['idle'] += 1
            elif pp != PID:
                fn['other process'] += 1
            elif ip >= 0xFFFF000000000000:
                fn['game: kernel mode'] += 1
            else:
                m_, f_, c_ = resolver.sym(ip)
                fn['game: ' + (f_ if m_ == 'gt5.exe' else m_)] += 1
        print(f'\nsamples on CPUs {cpus} while {tname(PID, T)} was ready and not yielding: {n}; leaf:')
        for k, v in fn.most_common(18):
            print(f'  {100*v/max(n,1):5.1f}%  {k}')
        out.setdefault('denied_time_code', {})[tname(PID, T)] = {'samples': n, 'leaf': {k: v for k, v in fn.most_common(40)}}
    spin = collections.Counter(); allg = collections.Counter()
    for ts, tid, ip, cpu in samples:
        allg[tid] += 1
        if resolver.sym(ip)[1] == a.spin_fn:
            spin[tid] += 1
    print(f'\n{a.spin_fn} leaf samples (ms of CPU at ~1 kHz): total {sum(spin.values())} of {sum(allg.values())} game samples; '
          + ', '.join(f'{tname(PID, t)} {v}' for t, v in spin.most_common(8)))
    out['spin_fn'] = {'fn': a.spin_fn, 'total': sum(spin.values()), 'game_samples': sum(allg.values()),
                      'by_thread': {tname(PID, t): v for t, v in spin.most_common(20)}}
    print('\nCPU occupancy in the window (% of each CPU): idle / game / other processes (top)')
    for c in sorted(occ):
        tot_ = sum(occ[c].values()) or 1
        idle = sum(v for (pp, tt), v in occ[c].items() if pp == 0)
        game = sum(v for (pp, tt), v in occ[c].items() if pp == PID)
        oth = collections.Counter()
        for (pp, tt), v in occ[c].items():
            if pp not in (0, PID):
                oth[f'{pnames.get(pp, "?")}:{pp}'] += v
        print(f'  cpu{c:2d} idle {100*idle/tot_:5.1f}  game {100*game/tot_:5.1f}  other {100*sum(oth.values())/tot_:5.1f}  '
              + ', '.join(f'{k} {100*v/tot_:.1f}' for k, v in oth.most_common(4)))
        out.setdefault('occupancy', {})[c] = {'idle': idle / tot_, 'game': game / tot_, 'other': sum(oth.values()) / tot_,
                                               'other_top': {k: v / tot_ for k, v in oth.most_common(6)}}
    for ctx in sorted(gpu_lat, key=lambda c: -len(gpu_lat[c])):
        L = sorted(gpu_lat[ctx])
        print(f'\nGPU context {ctx}: {len(L)} packets, submit->complete p50 {L[len(L)//2]/1e3:.2f} p90 {L[int(len(L)*.9)]/1e3:.2f} '
              f'max {L[-1]/1e3:.1f} ms; >=1 packet outstanding {100*gpu_busy[ctx]/(B-A):.1f}% of window')
        out['gpu'][ctx] = {'packets': len(L), 'p50_ms': L[len(L)//2] / 1e3, 'p90_ms': L[int(len(L)*.9)] / 1e3,
                           'outstanding_frac': gpu_busy[ctx] / (B - A)}
    print(f'\nVSyncDPC {vsync} ({vsync/W:.1f}/s); DxgKrnl Present by game {presents}. GPU execution time alone: unknown '
          f'(no DmaPacket start/stop in this trace).')
    out['vsync'] = vsync; out['presents'] = presents
    for tid in tids:
        if tname(PID, tid) not in out['threads'] or th_samples[tid] < 200:
            continue
        t = out['threads'][tname(PID, tid)]
        print(f'\n== {tname(PID, tid)}: {th_samples[tid]} samples; quality ' + ', '.join(f'{k} {v}' for k, v in q[tid].items()))
        print('   leaf class: ' + ', '.join(f'{k} {100*v/th_samples[tid]:.1f}%' for k, v in leaf_cls[tid].most_common(8)))
        print('   leaf fn:    ' + ', '.join(f'{k} {100*v/th_samples[tid]:.1f}%' for k, v in leaf_fn[tid].most_common(10)))
        print('   inclusive:  ' + ', '.join(f'{k} {100*v/th_samples[tid]:.0f}%' for k, v in incl[tid].most_common(14)))
        if probes[tid]:
            print('   probes:     ' + ', '.join(f'{k} {100*v/th_samples[tid]:.1f}%' for k, v in probes[tid].most_common()))
        if caller_of_kernel[tid]:
            print('   kernel time called from: ' + ', '.join(f'{k} {v}' for k, v in caller_of_kernel[tid].most_common(6)))
    if a.json:
        with open(a.json, 'w') as f:
            json.dump(out, f, indent=1, default=str)


if __name__ == '__main__':
    main()
