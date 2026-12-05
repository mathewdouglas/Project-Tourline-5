"""Read a bounded WPR trace of a GT5 run (scripts/diag/etw_capture.ps1) from xperf text dumps, window only.

Make the inputs with xperf itself; the ETL is never dumped whole (A, B = window in us of trace time):
  xperf -i trace.etl -o win.txt  -quiet -a dumper -range A B
  xperf -i trace.etl -o samp.txt -quiet -a dumper -range A B -stacktimeshifting
        -provider {ce1dbfb4-137e-4da6-87b0-3f59aa102cbc} {def2fe46-7bd6-4b80-bd94-f57fe20d0ce3}
  xperf -i trace.etl -o defs.txt -quiet -a dumper -range A <end> -provider {def2fe46-7bd6-4b80-bd94-f57fe20d0ce3}
  xperf -i trace.etl -o proc.txt -quiet -tle -tti -a process -thread -image
  xperf -i trace.etl -o tracestats.txt -quiet -a tracestats

  etw_m128.py win.txt samp.txt defs.txt proc.txt tracestats.txt gt5.exe gt5.map run.err --pid N --from-us A --to-us B
              [--capture capture.json] [--cpus 2,3,4,5] [--target TID ...] [--probe FN ...] [--json out.json]

Attribution (gt5.exe):
  - The exe, map and trace must agree: map "Timestamp is" == PE TimeDateStamp == the trace's image record; trace image
    size == PE SizeOfImage; with --capture, exe and map SHA-256 as recorded at capture. Otherwise the reader refuses.
  - A code address belongs to the function whose .pdata range [Begin, End) contains it, following chained unwind
    entries to the primary entry. Its name is every map symbol at exactly that start (aliases are kept, joined '|').
    A range whose start has no map symbol is 'unnamed@<rva>'. An address in no .pdata range is 'no-unwind' and is
    NOT charged to the preceding symbol (leaf functions without unwind data, padding, data, or a bad frame).
  - A sampled leaf IP is looked up as is. Every caller frame is a return address and is looked up at address - 1, so
    a call that ends its function is charged to that function, not to the next one.
Stacks:
  - Sample stacks are xperf's own association (-stacktimeshifting: kernel and user parts joined after the event).
  - CSwitch / ReadyThread stacks (resume and readier sites) are resolved here from StackWalkRef keys, in LOG ORDER: a
    reference takes the next StackWalkDef (Delete or Rundown) of its key that follows it in the stream. A reference's
    TimeStamp is its event's time, but it is logged when the stack is captured (user parts later), so pairing by event
    time is wrong when the key is recycled in between (m128-etw2: 22% of sample stacks differed from xperf that way).
    More than one reference of one kind for the same (event time, thread) is ambiguous: counted, not used. The same
    resolution is cross-checked against xperf's own on the samples and the agreement is reported.
Identity: guest PPU threads from the run log's 'sys_ppu_thread_create tid=N name=...' followed by '[THREAD N] host
  thread started ... hosttid=H'; runtime threads from '[hostthread] <name> hosttid=H'. A host id bound more than once in
  the log, or with more than one thread instance in the trace, is reported; a thread's role is also read from its own
  stacks and contradictions are listed.
Nothing here is a speed-up estimate.
"""
import argparse
import bisect
import collections
import hashlib
import json
import re
import struct
import sys

PID_RE = re.compile(r'\((\s*\d+)\)\s*$')
KERNEL_MIN = 0xFFFF000000000000


def pid_of(field):
    m = PID_RE.search(field)
    return int(m.group(1)) if m else -1


# ---------------------------------------------------------------- PE / map

class PE:
    def __init__(self, path):
        with open(path, 'rb') as f:
            b = f.read(4096)
        o = struct.unpack_from('<I', b, 0x3C)[0]
        if b[o:o + 4] != b'PE\0\0':
            raise SystemExit(f'{path}: not a PE file')
        nsec = struct.unpack_from('<H', b, o + 6)[0]
        self.timestamp = struct.unpack_from('<I', b, o + 8)[0]
        optsz = struct.unpack_from('<H', b, o + 20)[0]
        opt = o + 24
        if struct.unpack_from('<H', b, opt)[0] != 0x20B:
            raise SystemExit(f'{path}: not PE32+')
        self.image_base = struct.unpack_from('<Q', b, opt + 24)[0]
        self.size_of_image = struct.unpack_from('<I', b, opt + 56)[0]
        exc_rva, exc_size = struct.unpack_from('<II', b, opt + 112 + 3 * 8)
        self.sections = []
        s = opt + optsz
        for i in range(nsec):
            name, vsize, va, rawsz, rawptr = struct.unpack_from('<8sIIII', b, s + 40 * i)
            self.sections.append((va, max(vsize, rawsz), rawptr))
        self.f = open(path, 'rb')
        self.begin, self.end, self.primary = [], [], []
        if exc_size:
            raw = self.read(exc_rva, exc_size)
            ents = sorted(e for e in (struct.unpack_from('<III', raw, i) for i in range(0, len(raw) - 11, 12)) if e[0] or e[1])
            for bgn, end, uw in ents:
                self.begin.append(bgn); self.end.append(end); self.primary.append(self._root(bgn, uw))

    def read(self, rva, n):
        for va, sz, rawptr in self.sections:
            if va <= rva < va + sz:
                self.f.seek(rawptr + rva - va)
                return self.f.read(n)
        raise ValueError(f'rva {rva:#x} in no section')

    def _root(self, bgn, uw):
        for _ in range(32):
            h = self.read(uw & ~1, 4)
            if not (h[0] >> 3) & 4:          # UNW_FLAG_CHAININFO
                return bgn
            ncodes = h[2]
            off = (uw & ~1) + 4 + 2 * (ncodes + (ncodes & 1))
            bgn, _, uw = struct.unpack('<III', self.read(off, 12))
        return bgn

    def lookup(self, rva):
        i = bisect.bisect_right(self.begin, rva) - 1
        if i >= 0 and rva < self.end[i]:
            return self.primary[i]
        return None


def demangle(n):
    if n.startswith('?'):
        n = n[1:].split('@@', 1)[0].split('@', 1)[0]
    return n


def obj_class(obj):
    o = obj.lower()
    if 'ppu_recomp_' in o:
        return 'ppu-lifted'
    if o.startswith('ps3recomp_runtime:'):
        return 'runtime:' + o.split(':', 1)[1].replace('.c.obj', '').replace('.cpp.obj', '')
    return obj.replace('.c.obj', '').replace('.cpp.obj', '')


def load_map(path):
    ts = None; names = collections.defaultdict(list); objs = {}
    rx = re.compile(r'^\s*0001:[0-9a-fA-F]+\s+(\S+)\s+([0-9a-fA-F]{16})\s+(?:f\s+)?(?:i\s+)?(\S+)\s*$')
    with open(path, errors='replace') as f:
        for line in f:
            if ts is None:
                m = re.match(r'\s*Timestamp is ([0-9a-fA-F]+)', line)
                if m:
                    ts = int(m.group(1), 16)
            m = rx.match(line)
            if m:
                rva = int(m.group(2), 16) - 0x140000000
                n = demangle(m.group(1))
                if n not in names[rva]:
                    names[rva].append(n)
                objs.setdefault(rva, set()).add(obj_class(m.group(3)))
    return ts, names, objs


def load_images(path, pid):
    mods = []; gt5_ts = None
    with open(path, errors='replace') as f:
        for line in f:
            if ' Image,' not in line:
                continue
            p = [x.strip() for x in line.split(',')]
            if len(p) < 11 or pid_of(p[4]) not in (pid, 4):
                continue
            try:
                lo, hi = int(p[5], 16), int(p[6], 16)
            except ValueError:
                continue
            name = p[10].strip('"')
            mods.append((lo, hi, name))
            if pid_of(p[4]) == pid and name.lower() == 'gt5.exe':
                gt5_ts = int(p[8], 16)
    return sorted(set(mods)), gt5_ts


def thread_instances(path, pid):
    inst = collections.defaultdict(list)
    with open(path, errors='replace') as f:
        for line in f:
            if ' Thread,' not in line:
                continue
            p = [x.strip() for x in line.split(',')]
            if len(p) < 6 or pid_of(p[4]) != pid:
                continue
            inst[int(p[5])].append((p[0], p[1]))
    return inst


class Resolver:
    def __init__(self, mods, pe, mapd):
        self.mods = mods; self.lo = [m[0] for m in mods]
        self.gt5 = next((m for m in mods if m[2].lower() == 'gt5.exe'), None)
        self.pe = pe; self.mts, self.names, self.objs = mapd
        self.cache = {}; self.unnamed_starts = set()

    def module(self, a):
        if a >= KERNEL_MIN:
            return 'kernel'
        i = bisect.bisect_right(self.lo, a) - 1
        if i >= 0 and a < self.mods[i][1]:
            return self.mods[i][2]
        return 'unknown-module'

    def sym(self, a, ret=False):
        """(module, function label, class). ret: a return address, looked up at a - 1."""
        k = (a, ret)
        r = self.cache.get(k)
        if r:
            return r
        mod = self.module(a)
        if self.gt5 and mod.lower() == 'gt5.exe':
            rva = a - self.gt5[0] - (1 if ret else 0)
            start = self.pe.lookup(rva)
            if start is None:
                r = ('gt5.exe', 'no-unwind', 'gt5-no-unwind')
            elif start in self.names:
                cl = sorted(self.objs[start])
                r = ('gt5.exe', '|'.join(self.names[start]), cl[0] if len(cl) == 1 else 'mixed:' + '+'.join(cl))
            else:
                self.unnamed_starts.add(start)
                r = ('gt5.exe', f'unnamed@{start:x}', 'gt5-unnamed')
        elif mod == 'kernel':
            r = ('kernel', 'kernel', 'kernel')
        else:
            r = (mod, mod, 'module:' + mod)
        self.cache[k] = r
        return r


def identities(err):
    """hosttid -> [(line, kind, name, guest tid, guest prio)] in log order."""
    b = collections.defaultdict(list); created = {}
    rx_h = re.compile(r'^\[hostthread\] (\S+) hosttid=(\d+)(?: wid=(\d+) lane=(\d+))?')
    rx_c = re.compile(r'^\[SYS\] sys_ppu_thread_create tid=(\d+) name="([^"]*)".*prio=(-?\d+)')
    rx_s = re.compile(r'^\[THREAD (\d+)\] host thread started.*hosttid=(\d+)')
    with open(err, errors='replace') as f:
        for ln, line in enumerate(f, 1):
            m = rx_c.match(line)
            if m:
                created[int(m.group(1))] = (m.group(2), int(m.group(3))); continue
            m = rx_s.match(line)
            if m:
                g = int(m.group(1)); c = created.get(g)
                b[int(m.group(2))].append((ln, 'ppu', c[0] if c else f'guest{g}', g, c[1] if c else None)); continue
            m = rx_h.match(line)
            if m:
                n = m.group(1) + (f':w{m.group(3)}l{m.group(4)}' if m.group(3) is not None else '')
                b[int(m.group(2))].append((ln, m.group(1), n, None, None))
    return b


def main():
    ap = argparse.ArgumentParser()
    for n in ('win', 'samp', 'defs', 'proc', 'tracestats', 'exe', 'map', 'err'):
        ap.add_argument(n)
    ap.add_argument('--pid', type=int, required=True)
    ap.add_argument('--from-us', type=int, required=True); ap.add_argument('--to-us', type=int, required=True)
    ap.add_argument('--capture'); ap.add_argument('--cpus', default='2,3,4,5')
    ap.add_argument('--target', action='append', type=int, default=[])
    ap.add_argument('--probe', action='append', default=[])
    ap.add_argument('--spin-fn', default='spu_lockline_lock')
    ap.add_argument('--top', type=int, default=25); ap.add_argument('--json')
    a = ap.parse_args()
    A, B, PID = a.from_us, a.to_us, a.pid
    cpus = [int(x) for x in a.cpus.split(',') if x]
    out = {'window_us': [A, B], 'seconds': (B - A) / 1e6, 'checks': {}}

    ts_text = open(a.tracestats, errors='replace').read()
    lb = re.search(r'Total # Lost Buffers\s*:\s*(\d+)', ts_text); le = re.search(r'Total # Lost Events\s*:\s*(\d+)', ts_text)
    if not lb or not le:
        sys.exit('tracestats: no lost-buffer/event totals')
    out['checks']['lost_buffers'] = int(lb.group(1)); out['checks']['lost_events'] = int(le.group(1))
    npm = re.search(r'Number of Processors\s*:\s*(\d+)', ts_text)
    ncpu = int(npm.group(1)) if npm else 0
    pe = PE(a.exe); mapd = load_map(a.map)
    mods, trace_ts = load_images(a.proc, PID)
    gt5 = next((m for m in mods if m[2].lower() == 'gt5.exe'), None)
    probs = []
    if mapd[0] != pe.timestamp:
        probs.append(f'map timestamp {mapd[0]} != exe {pe.timestamp:#x}')
    if not gt5:
        probs.append('gt5.exe image not in the trace for this pid')
    else:
        if trace_ts != pe.timestamp:
            probs.append(f'trace image timestamp {trace_ts} != exe {pe.timestamp:#x}')
        if gt5[1] - gt5[0] != pe.size_of_image:
            probs.append(f'trace image size {gt5[1]-gt5[0]:#x} != SizeOfImage {pe.size_of_image:#x}')
    if a.capture:
        cap = json.load(open(a.capture, encoding='utf-8-sig'))
        for key, path in (('exe_sha256', a.exe), ('map_sha256', a.map)):
            h = hashlib.sha256(open(path, 'rb').read()).hexdigest().upper()
            if cap.get(key, '').upper() != h:
                probs.append(f'{key} {h} != capture {cap.get(key)}')
    if probs:
        sys.exit('refusing: ' + '; '.join(probs))
    out['checks']['binaries'] = {'timestamp': f'{pe.timestamp:#x}', 'size_of_image': pe.size_of_image,
                                 'pdata_entries': len(pe.begin), 'capture_hashes_checked': bool(a.capture)}
    res = Resolver(mods, pe, mapd)

    binds = identities(a.err); inst = thread_instances(a.proc, PID)
    names = {}; ident = {}
    for h, lst in binds.items():
        last = lst[-1]; names[h] = last[2]
        ident[h] = {'name': last[2], 'kind': last[1], 'guest_tid': last[3], 'guest_prio': last[4], 'log_line': last[0],
                    'earlier_bindings': [f'{x[2]}@line{x[0]}' for x in lst[:-1]], 'trace_instances': len(inst.get(h, []))}
    role = {}; pnames = {}

    def tname(pid, tid):
        if pid == 0:
            return 'idle'
        if pid == -2:
            return 'unknown (before first switch)'
        if pid != PID:
            return f'other:{pnames.get(pid, pid)}'
        n = names.get(tid, '?')
        if tid in ident and (ident[tid]['earlier_bindings'] or ident[tid]['trace_instances'] > 1):
            n += '(reused-id)'
        return f'{n}/{tid}' + (f'[{role[tid]}]' if tid in role else '')

    counts = collections.Counter()
    state = {}; acc = collections.defaultdict(collections.Counter)
    readied_by = collections.defaultdict(collections.Counter); ran_on = collections.defaultdict(collections.Counter)
    cur = {c: (-2, -2) for c in range(ncpu)}; cur_pri = {}; my_pri = {}; pri_seen = collections.defaultdict(collections.Counter)
    holders = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(collections.Counter)))
    hold_pri = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    targets = set(a.target); ready_targets = {}; ready_iv = collections.defaultdict(list)
    occ = collections.defaultdict(collections.Counter)
    last_t = A
    ref_amb = collections.Counter()
    resume = []; readies = []
    gpu_open = {}; gpu_lat = collections.defaultdict(list); gpu_busy = collections.Counter()
    gpu_open_ctx = collections.Counter(); gpu_open_since = {}; gpu_any = 0; gpu_any_since = None
    vsync = presents = syscalls = 0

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
                        w = cur.get(c, (-1, -1))
                        holders[T][cls][c][w] += dt
                        hp = cur_pri.get(c)
                        rel = 'idle' if w[0] == 0 else 'unknown' if w[0] == -2 or hp is None or tp is None else \
                            'higher' if hp > tp else 'equal' if hp == tp else 'lower'
                        hold_pri[T][cls][rel] += dt
            last_t = t

    def set_state(tid, t, st, reason=''):
        old = state.get(tid)
        if old:
            key = old[0] if old[0] != 'wait' else 'wait:' + old[2]
            acc[tid][key] += clip(old[1], t)
            if old[0] == 'ready':
                acc[tid]['ready:' + old[2]] += clip(old[1], t)
                if tid in targets and old[2] != 'WrYieldExecution':
                    ready_iv[tid].append((old[1], t))
        else:
            acc[tid]['unknown'] += clip(A, t)
        state[tid] = (st, t, reason)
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
            if ev.startswith('StackWalk'):
                continue
            if ts < A or ts >= B:
                continue
            counts[ev] += 1
            if ev == 'CSwitch':
                advance(ts)
                npid, ntid = pid_of(p[2]), int(p[3]); opid, otid = pid_of(p[8]), int(p[9])
                cpu = int(p[16])
                if npid not in pnames:
                    pnames[npid] = p[2].strip().rsplit(' (', 1)[0]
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
                    if ost in ('Ready', 'Standby'):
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
                    readied_by[rtid][(pid_of(p[2]), int(p[3]))] += 1
                    if rtid in targets:
                        readies.append((ts, pid_of(p[2]), int(p[3]), rtid))
            elif ev == 'SysCallEnter':
                if pid_of(p[2]) == PID:
                    syscalls += 1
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
                    if gpu_any == 0:
                        gpu_any_since = ts
                    gpu_any += 1
                elif ev == 'Microsoft-Windows-DxgKrnl/QueuePacket/win:Stop' and len(p) >= 15:
                    ctx = p[9].strip(); seq = p[11].strip()
                    t0 = gpu_open.pop((ctx, seq), None)
                    if t0 is not None:
                        gpu_lat[ctx].append(ts - t0)
                        gpu_open_ctx[ctx] -= 1
                        if gpu_open_ctx[ctx] == 0:
                            gpu_busy[ctx] += clip(gpu_open_since[ctx], ts)
                        gpu_any -= 1
                        if gpu_any == 0:
                            gpu_busy['__union__'] += clip(gpu_any_since, ts)
    advance(B)
    for tid in list(state):
        set_state(tid, B, state[tid][0], state[tid][2])
    for ctx, n in gpu_open_ctx.items():
        if n > 0:
            gpu_busy[ctx] += clip(gpu_open_since[ctx], B)
    if gpu_any > 0:
        gpu_busy['__union__'] += clip(gpu_any_since, B)

    samples = []; cpu_samples = []; per_cpu_samples = collections.Counter(); stack_issues = collections.Counter()
    with open(a.samp, errors='replace') as f:
        for line in f:
            if line.startswith('EndHeader'):
                break
        curs = None
        for line in f:
            p = line.split(',')
            ev = p[0].strip()
            if ev == 'Stack':
                if curs is None:
                    continue
                try:
                    sts, stid, no, addr = int(p[1]), int(p[2]), int(p[3]), int(p[4], 16)
                except (ValueError, IndexError):
                    continue
                if (sts, stid) != (curs[0], curs[1]):
                    stack_issues['stack line for another event'] += 1; continue
                if no != len(curs[3]) + 1:
                    stack_issues['frame numbering break'] += 1; curs[4] = True; continue
                curs[3].append(addr)
                continue
            if curs is not None:
                samples.append(curs); curs = None
            if ev != 'SampledProfile':
                continue
            try:
                ts = int(p[1]); pp = pid_of(p[2]); tid = int(p[3]); ip = int(p[4], 16); cpu = int(p[5])
            except (ValueError, IndexError):
                continue
            if ts < A or ts >= B:
                continue
            per_cpu_samples[cpu] += 1
            if cpu in cpus:
                cpu_samples.append((ts, cpu, pp, ip))
            if pp == PID:
                curs = [ts, tid, cpu, [], False, ip]
        if curs is not None:
            samples.append(curs)

    wanted = {(ts, tid) for ts, tid, _ in resume} | {(ts, rt) for ts, _, rt, _ in readies} | {(s[0], s[1]) for s in samples}
    nref = collections.Counter(); got = {}; pending = collections.defaultdict(list)
    with open(a.defs, errors='replace') as f:
        for line in f:
            if line.startswith('EndHeader'):
                break
        for line in f:
            s_ = line.lstrip()
            if s_.startswith('StackWalkRef/'):
                p = line.split(',')
                try:
                    k = (int(p[1]), int(p[2]), p[0].strip()[-4]); key = int(p[4], 16)
                except ValueError:
                    continue
                if k[:2] in wanted:
                    nref[k] += 1; pending[key].append(k)
            elif s_.startswith('StackWalkDef/'):
                p = line.split(',')
                try:
                    key = int(p[2], 16)
                except ValueError:
                    continue
                if key in pending:
                    fr = [int(x, 16) for x in p[3:] if x.strip()]
                    for k in pending.pop(key):
                        got[k] = fr
    ref_amb.update(k[2] for k, n in nref.items() if n > 1)
    rstat = collections.Counter()

    def resolve(ts, tid, count=True):
        parts = []
        for kind in ('K', 'U'):
            k = (ts, tid, kind)
            n = nref.get(k, 0)
            if n > 1:
                if count:
                    rstat['ambiguous ' + kind] += 1
                return None
            if n == 0:
                parts.append([]); continue
            if k not in got:
                if count:
                    rstat['no definition after reference ' + kind] += 1
                return None
            parts.append(got[k])
        if count:
            rstat['resolved'] += 1
        return parts

    agree = collections.Counter()
    for s in samples:
        r = resolve(s[0], s[1], count=False)
        if r is None:
            agree['own: ambiguous or unresolved'] += 1; continue
        if not r[0] and not r[1]:
            agree['own: no reference'] += 1; continue
        xk = [x for x in s[3] if x >= KERNEL_MIN]; xu = [x for x in s[3] if x < KERNEL_MIN]
        if r[0] + r[1] == s[3]:
            agree['identical'] += 1
        elif r[1] and xu and r[1] != xu:
            agree['USER PART DIFFERS'] += 1
        elif r[1] == xu:
            agree['user part identical, kernel part differs'] += 1
        elif not xu:
            agree['xperf has no user part, own has one'] += 1
        else:
            agree['own has no user part, xperf has one'] += 1

    th_samples = collections.Counter(); leaf_fn = collections.defaultdict(collections.Counter)
    leaf_cls = collections.defaultdict(collections.Counter); incl = collections.defaultdict(collections.Counter)
    quality = collections.defaultdict(collections.Counter); probes = collections.defaultdict(collections.Counter)
    pset = set(a.probe); cross_role = collections.defaultdict(collections.Counter); sample_fns = []
    kcall = collections.defaultdict(collections.Counter); nounw = collections.Counter()
    for ts, tid, cpu, frames, broken, ip in samples:
        th_samples[tid] += 1
        m, fn, cl = res.sym(ip)
        leaf_fn[tid][fn if m == 'gt5.exe' else m] += 1
        leaf_cls[tid][cl] += 1
        if cl == 'gt5-no-unwind':
            nounw[ip - res.gt5[0]] += 1
        if m == 'kernel' and frames and not broken:
            us_ = [x for x in frames if x < KERNEL_MIN]
            g_ = next((res.sym(x, ret=True)[1] for x in us_ if res.module(x).lower() == 'gt5.exe'), None)
            kcall[tid][g_ or (res.module(us_[0]) + ' only' if us_ else '(no user frame)')] += 1
        if broken:
            quality[tid]['stack: numbering break (not scored)'] += 1; sample_fns.append(None); continue
        if not frames:
            quality[tid]['stack: none'] += 1; sample_fns.append(None); continue
        if frames[0] != ip:
            quality[tid]['stack: first frame != sampled IP (not scored)'] += 1; sample_fns.append(None); continue
        if not any(x < KERNEL_MIN for x in frames):
            quality[tid]['stack: kernel only'] += 1; sample_fns.append(None); continue
        quality[tid]['stack: user frames'] += 1
        if res.module([x for x in frames if x < KERNEL_MIN][-1]).lower() != 'ntdll.dll':
            quality[tid]['stack: truncated (outermost not ntdll)'] += 1
        seen = []
        for i, x in enumerate(frames):
            if x >= KERNEL_MIN:
                continue
            mm, ff, cc = res.sym(x, ret=i > 0)
            if cc == 'gt5-no-unwind':
                quality[tid]['frames: gt5 no-unwind'] += 1
            elif cc == 'gt5-unnamed':
                quality[tid]['frames: gt5 unnamed range'] += 1
            lab = ff if mm == 'gt5.exe' else mm
            if lab not in seen:
                seen.append(lab)
        for lab in seen:
            incl[tid][lab] += 1
            if lab in pset:
                probes[tid][lab] += 1
        sample_fns.append(seen)
    marks = [('ppu', 'ppu_thread_entry_trampoline'), ('lane', 'spurs_pool_lane'), ('jobchain', 'jc_thread'),
             ('present', 'present_thread'), ('replay', 'rt_main'), ('spurs-kernel', 'spurs_kernel_thread')]
    for tid in th_samples:
        for rl, fn in marks:
            if incl[tid][fn] >= 0.2 * th_samples[tid]:
                role[tid] = rl; break
    for (ts, tid, cpu, frames, broken, ip), seen in zip(samples, sample_fns):
        if seen is None or role.get(tid) in (None, 'ppu'):
            continue
        for i, x in enumerate(frames):
            if x >= KERNEL_MIN:
                continue
            mm, ff, cc = res.sym(x, ret=i > 0)
            if cc == 'ppu-lifted':
                below = res.sym(frames[i - 1], ret=i - 1 > 0)[1] if i > 0 else '-'
                cross_role[tid][f'{ff} (frame {i}, callee {below})'] += 1
    ident_check = {}
    kind_role = {'ppu': 'ppu', 'spurs-lane': 'lane', 'spurs-jc': 'jobchain', 'present': 'present',
                 'present-replay': 'replay', 'spurs-kernel': 'spurs-kernel'}
    for h, d in ident.items():
        if h in role and kind_role.get(d['kind']) and kind_role[d['kind']] != role[h]:
            ident_check[h] = f"log says {d['kind']} ({d['name']}), stacks say {role[h]}"

    def site(ts, tid):
        r = resolve(ts, tid)
        if r is None:
            return 'stack ambiguous/unresolved'
        if not r[1]:
            return 'no user stack'
        rt = ppu = None
        for x in r[1]:
            m_, f_, c_ = res.sym(x, ret=True)   # a switched-out or readying thread's user frames are return addresses
            if m_ != 'gt5.exe':
                continue
            if c_ == 'ppu-lifted':
                ppu = ppu or f_
                if rt:
                    break
            elif rt is None and f_ != 'ps3_indirect_call':
                rt = f_
        return f'{rt or "-"} <- {ppu or "-"}'

    def cause_class(c):
        return ('after yield' if c.startswith('ready:WrYieldExecution') else 'after wake' if c.startswith('ready:unwait')
                else 'after preemption' if c.startswith('ready:') else 'after wait (no ReadyThread seen)' if c.startswith('wait')
                else c)
    site_tab = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    for ts, tid, cause in resume:
        site_tab[tid][cause_class(cause)][site(ts, tid)] += 1
    ready_tab = collections.defaultdict(collections.Counter)
    for ts, rp, rt, T in readies:
        who = tname(rp, rt) if rp == PID else ('idle/DPC' if rp == 0 else f'other:{pnames.get(rp, rp)}')
        ready_tab[T][(who, site(ts, rt) if rp == PID else '-')] += 1

    W = (B - A) / 1e6
    out['checks']['stack_refs'] = {'ambiguous_refs': dict(ref_amb), 'resolution_for_sites': dict(rstat),
                                   'own_vs_xperf_on_samples': dict(agree), 'sample_stack_issues': dict(stack_issues)}
    print(f'window {A/1e6:.3f}-{B/1e6:.3f} s ({W:.3f} s). xperf tracestats: lost buffers {lb.group(1)}, lost events {le.group(1)}')
    print(f'binaries agree: exe/map/trace timestamp {pe.timestamp:#x}, SizeOfImage {pe.size_of_image:#x}, .pdata entries '
          f'{len(pe.begin)}, capture hashes {"checked" if a.capture else "not given"}')
    print('sample rate per CPU: ' + ' '.join(f'{c}:{n/W:.0f}' for c, n in sorted(per_cpu_samples.items())) + ' /s')
    print('events in window: ' + ', '.join(f'{k} {v}' for k, v in counts.most_common(10)))
    print(f'game SysCallEnter recorded: {syscalls/W:.0f}/s (recorded activity; the recorder\'s own share is not measured)')
    print(f'stack refs: more than one reference for one (event time, thread, kind), not used: {dict(ref_amb)}')
    print(f'site stack resolution: {dict(rstat)}')
    print(f'own ref/def resolution vs xperf -stacktimeshifting on game samples: {dict(agree)}; xperf stack issues {dict(stack_issues)}')

    print('\nidentity (run log binding; reused ids and stack contradictions flagged):')
    for h in sorted(ident, key=lambda x: -th_samples[x]):
        if th_samples[h] < 20:
            continue
        d = ident[h]
        print(f"  {h:6d} {d['name']:16s} {d['kind']:14s} guest tid {str(d['guest_tid']):4s} prio {str(d['guest_prio']):5s} "
              f"line {d['log_line']:6d} trace instances {d['trace_instances']}"
              f"{'  earlier: ' + ','.join(d['earlier_bindings']) if d['earlier_bindings'] else ''}"
              f"{'  !! ' + ident_check[h] if h in ident_check else ''}")
    out['identity'] = {str(h): d for h, d in ident.items() if th_samples[h] >= 20 or h in targets}
    out['identity_contradictions'] = {str(h): v for h, v in ident_check.items()}

    S = B - A
    print(f'\n{"thread":40s} {"prio":6s} {"run%":>6s} {"ready%":>6s} {"(pre)":>6s} {"(wake)":>6s} {"(yld)":>6s} {"wait%":>6s} {"unk%":>5s} {"sum%":>6s} {"samples":>7s}')
    out['threads'] = {}; bad_cons = 0
    tids = sorted(set(acc) | set(th_samples), key=lambda t: -acc[t]['run'])
    for tid in tids:
        c = acc[tid]
        tot = sum(v for k, v in c.items() if not k.startswith('ready:'))
        if tid in acc and abs(tot - S) > 1:
            bad_cons += 1
        run, rdy, unk = c['run'], c['ready'], c['unknown']
        wt = sum(v for k, v in c.items() if k.startswith('wait:'))
        yld = c['ready:WrYieldExecution']; unw = c['ready:unwait']; pre = rdy - yld - unw
        if run + rdy < 0.02 * S and th_samples[tid] < 20:
            continue
        pr = pri_seen.get(tid); prs = '/'.join(str(k) for k, _ in pr.most_common(2)) if pr else '-'
        print(f'{tname(PID, tid)[:40]:40s} p{prs:5s} {100*run/S:6.1f} {100*rdy/S:6.1f} {100*pre/S:6.1f} {100*unw/S:6.1f} '
              f'{100*yld/S:6.1f} {100*wt/S:6.1f} {100*unk/S:5.1f} {100*tot/S:6.1f} {th_samples[tid]:7d}')
        out['threads'][tname(PID, tid)] = {
            'run_s': run / 1e6, 'ready_s': rdy / 1e6, 'ready_preempted_s': pre / 1e6, 'ready_after_wake_s': unw / 1e6,
            'ready_own_yield_s': yld / 1e6, 'wait_s': wt / 1e6, 'unknown_s': unk / 1e6, 'state_sum_s': tot / 1e6,
            'waits': {k[5:]: v / 1e6 for k, v in c.items() if k.startswith('wait:')},
            'priorities_at_switch_in': dict(pr or {}), 'cpus': dict(ran_on.get(tid, {})), 'samples': th_samples[tid],
            'readied_by': {tname(*k): v for k, v in readied_by[tid].most_common(8)},
            'sample_quality': dict(quality[tid]), 'leaf_class': dict(leaf_cls[tid].most_common(12)),
            'leaf_fn': dict(leaf_fn[tid].most_common(a.top)), 'inclusive': dict(incl[tid].most_common(a.top)),
            'probes': dict(probes[tid]), 'cross_role_frames': dict(cross_role[tid].most_common(10))}
    occ_bad = sum(1 for c in occ if abs(sum(occ[c].values()) - S) > 1)
    print(f'state conservation: {len(acc) - bad_cons} of {len(acc)} game threads with events sum to the window (+-1 us); '
          f'CPU occupancy: {len(occ) - occ_bad} of {len(occ)} CPUs sum to the window')
    out['checks']['state_conservation_failures'] = bad_cons; out['checks']['occupancy_conservation_failures'] = occ_bad

    for T in sorted(targets):
        for cls in ('denied', 'yield'):
            hc = holders[T][cls]
            span = sum(hc[cpus[0]].values()) if cpus else 0
            tot = collections.Counter()
            for c in cpus:
                for w, v in hc[c].items():
                    tot[w] += v
            grp = collections.Counter()
            for w, v in tot.items():
                if w[0] == 0:
                    g = 'idle'
                elif w[0] == -2:
                    g = 'unknown (before first switch)'
                elif w[0] != PID:
                    g = 'other process'
                elif w[1] == T:
                    g = 'itself'
                else:
                    rl = role.get(w[1], '?'); nm = names.get(w[1], '')
                    g = 'game ' + rl + (' ' + nm.split(':')[1][:2] if rl == 'lane' and ':' in nm else '')
                grp[g] += v
            hp_ = hold_pri[T][cls]; ht = sum(hp_.values()) or 1
            print(f'\nwhile {tname(PID, T)} is ready ({cls}, {span/1e3:.0f} ms), holders of CPUs {cpus} (CPU-ms, summed over CPUs):')
            print('  by group: ' + ', '.join(f'{g} {v/1e3:.0f}' for g, v in grp.most_common()))
            print('  holder priority vs the waiting thread: ' + ', '.join(f'{k} {100*v/ht:.0f}%' for k, v in hp_.most_common()))
            for w, v in tot.most_common(8):
                print(f'    {tname(*w):44s} {v/1e3:8.1f}')
            out.setdefault('holders', {})[f'{tname(PID, T)}:{cls}'] = {
                'span_s': span / 1e6, 'by_group_s': {g: v / 1e6 for g, v in grp.items()},
                'holder_priority_s': {k: v / 1e6 for k, v in hp_.items()},
                'by_thread_s': {tname(*w): v / 1e6 for w, v in tot.most_common(30)}}
        print('  readied by: ' + ', '.join(f'{tname(*k)} {v}' for k, v in readied_by[T].most_common(6)))
        for cls, tab in site_tab[T].items():
            n = sum(tab.values())
            print(f'  resumed {cls}: {n}; site (leaf-most runtime fn <- leaf-most lifted PPU fn):')
            for k, v in tab.most_common(6):
                print(f'    {100*v/n:5.1f}%  {k}')
        n = sum(ready_tab[T].values())
        print(f'  readied {n} times by (thread, readier site):')
        for (w, st), v in ready_tab[T].most_common(8):
            print(f'    {100*v/n:5.1f}%  {w:40s} {st}')
        out.setdefault('sites', {})[tname(PID, T)] = {c: dict(t.most_common(15)) for c, t in site_tab[T].items()}
        out.setdefault('readiers', {})[tname(PID, T)] = {f'{w} | {st}': v for (w, st), v in ready_tab[T].most_common(20)}
        iv = sorted(ready_iv[T]); st_ = [x[0] for x in iv]
        fn = collections.Counter(); nn = 0
        for ts, cpu, pp, ip in cpu_samples:
            i = bisect.bisect_right(st_, ts) - 1
            if i < 0 or ts >= iv[i][1]:
                continue
            nn += 1
            if pp == 0:
                fn['idle'] += 1
            elif pp != PID:
                fn['other process'] += 1
            else:
                m_, f_, c_ = res.sym(ip)
                fn['game: ' + (f_ if m_ == 'gt5.exe' else m_)] += 1
        print(f'  samples on CPUs {cpus} while it was ready and not yielding: {nn}; leaf:')
        for k, v in fn.most_common(10):
            print(f'    {100*v/max(nn,1):5.1f}%  {k}')
        out.setdefault('denied_time_code', {})[tname(PID, T)] = {'samples': nn, 'leaf': dict(fn.most_common(40))}

    spin_rva = sorted(r for r, ns in res.names.items() if a.spin_fn in ns)
    if spin_rva:
        r0 = spin_rva[0]; i = bisect.bisect_right(pe.begin, r0) - 1
        ext = (pe.begin[i], pe.end[i]) if i >= 0 and pe.begin[i] == r0 else None
        ipc = collections.Counter(); byt = collections.Counter()
        for ts, tid, cpu, frames, broken, ip in samples:
            if a.spin_fn in res.sym(ip)[1].split('|'):
                ipc[ip - res.gt5[0]] += 1; byt[tid] += 1
        tot = sum(ipc.values())
        print(f'\n{a.spin_fn}: ' + (f'.pdata extent rva {ext[0]:#x}-{ext[1]:#x}' if ext else 'no .pdata entry starts at its symbol'))
        print(f'  leaf samples {tot} of {len(samples)} game samples; by IP rva: ' + ', '.join(f'{k:#x} {v}' for k, v in ipc.most_common(6)))
        print('  by thread: ' + ', '.join(f'{tname(PID, t)} {v}' for t, v in byt.most_common(8)))
        out['spin_fn'] = {'fn': a.spin_fn, 'extent_rva': [ext[0], ext[1]] if ext else None, 'leaf_samples': tot,
                          'game_samples': len(samples), 'by_ip_rva': {hex(k): v for k, v in ipc.most_common(20)},
                          'by_thread': {tname(PID, t): v for t, v in byt.most_common(20)}}

    print('\nCPU occupancy (% of each CPU): idle / game / other (top)')
    for c in sorted(occ):
        tot_ = sum(occ[c].values()) or 1
        idle = sum(v for (pp, tt), v in occ[c].items() if pp == 0)
        game = sum(v for (pp, tt), v in occ[c].items() if pp == PID)
        oth = collections.Counter()
        for (pp, tt), v in occ[c].items():
            if pp == -2:
                oth['unknown (before first switch)'] += v
            elif pp not in (0, PID):
                oth[f'{pnames.get(pp, "?")}:{pp}'] += v
        print(f'  cpu{c:2d} idle {100*idle/tot_:5.1f} game {100*game/tot_:5.1f} other {100*sum(oth.values())/tot_:5.1f}  '
              + ', '.join(f'{k} {100*v/tot_:.1f}' for k, v in oth.most_common(3)))
        out.setdefault('occupancy', {})[c] = {'idle': idle / tot_, 'game': game / tot_, 'other': sum(oth.values()) / tot_}

    print('\nGPU (DxgKrnl QueuePacket submit -> complete; execution time alone is not in this trace):')
    for ctx in sorted(gpu_lat, key=lambda c: -len(gpu_lat[c])):
        L = sorted(gpu_lat[ctx])
        print(f'  context {ctx}: {len(L)} packets, p50 {L[len(L)//2]/1e3:.2f} p90 {L[int(len(L)*.9)]/1e3:.2f} ms; '
              f'>=1 outstanding in this context {100*gpu_busy[ctx]/S:.1f}% of window')
        out.setdefault('gpu', {})[ctx] = {'packets': len(L), 'p50_ms': L[len(L)//2] / 1e3, 'outstanding_frac': gpu_busy[ctx] / S}
    print(f'  >=1 packet outstanding in any game context (union): {100*gpu_busy["__union__"]/S:.1f}% of window; '
          f'VSyncDPC {vsync} ({vsync/W:.1f}/s); game Present events {presents}')
    out['gpu_union_outstanding_frac'] = gpu_busy['__union__'] / S

    print('\nper thread (>= 200 samples): leaf / inclusive / quality / cross-role frames')
    for tid in tids:
        if th_samples[tid] < 200:
            continue
        n = th_samples[tid]
        print(f'== {tname(PID, tid)}: {n} samples; ' + ', '.join(f'{k} {v}' for k, v in quality[tid].items()))
        print('   leaf class: ' + ', '.join(f'{k} {100*v/n:.1f}%' for k, v in leaf_cls[tid].most_common(8)))
        print('   leaf fn:    ' + ', '.join(f'{k} {100*v/n:.1f}%' for k, v in leaf_fn[tid].most_common(10)))
        print('   inclusive:  ' + ', '.join(f'{k} {100*v/n:.0f}%' for k, v in incl[tid].most_common(12)))
        if probes[tid]:
            print('   probes:     ' + ', '.join(f'{k} {100*v/n:.1f}%' for k, v in probes[tid].most_common()))
        if cross_role[tid]:
            print('   cross-role: ' + ', '.join(f'{k} {v}' for k, v in cross_role[tid].most_common(4)))
        if kcall[tid]:
            print('   kernel-mode samples, first gt5.exe frame: ' + ', '.join(f'{k} {v}' for k, v in kcall[tid].most_common(6)))
        out['threads'][tname(PID, tid)]['kernel_leaf_first_gt5_frame'] = dict(kcall[tid].most_common(12))
    rv = sorted(res.names)
    hint = lambda x: res.names[rv[bisect.bisect_right(rv, x) - 1]][0] if bisect.bisect_right(rv, x) else '-'
    print(f'\nleaf IPs in gt5.exe outside every .pdata range (not charged to any function): {sum(nounw.values())}; '
          'top rva (preceding map symbol, a hint only): ' + ', '.join(f'{k:#x} {v} ({hint(k)})' for k, v in nounw.most_common(8)))
    out['checks']['no_unwind_leaf'] = {'samples': sum(nounw.values()), 'top': {hex(k): [v, hint(k)] for k, v in nounw.most_common(20)}}
    print(f'cross-role frames (lifted PPU code on non-PPU threads): {sum(sum(v.values()) for v in cross_role.values())}')
    print(f'unnamed .pdata starts seen: {len(res.unnamed_starts)}')
    out['checks']['unnamed_pdata_starts'] = [hex(x) for x in sorted(res.unnamed_starts)[:50]]
    if a.json:
        with open(a.json, 'w') as f:
            json.dump(out, f, indent=1, default=str)


if __name__ == '__main__':
    main()
