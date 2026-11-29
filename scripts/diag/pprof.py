"""Rank a GT5P_PPROF dump (src/gt5p_pprof.cpp) per host thread.

    python scripts/diag/pprof.py <pprof.csv> [--top N] [--min-cpu PCT] [--thread NAME|HOSTID] [--callees ADDR]

Per thread: its real CPU over the window (QueryThreadCycleTime), then a reconciliation:
probe cost (calibrated), lifted exclusive time, HLE/syscall CPU and blocked time, and the
remainder no span accounts for (the code of frames entered before the window, such as a
thread's main loop, and anything not instrumented). Then the top functions by exclusive
time (probe-corrected), by inclusive time minus blocked time, and the HLE/syscall spans
with wall, CPU and blocked time. Times are ms per second of window.

Limits: lifted exclusive time is TSC wall time, so it includes preemption outside HLE and
syscall spans (the reconciliation bounds the total); probe correction uses the calibration
loop's per-call cost, which a real call site may not match exactly; a trampoline fragment
counts under the caller of the function that set it.
"""
import argparse, collections, glob, hashlib, os, re, struct, sys

ap = argparse.ArgumentParser()
ap.add_argument("csv")
ap.add_argument("--top", type=int, default=25)
ap.add_argument("--min-cpu", type=float, default=5.0, help="threads using at least this %% of a core")
ap.add_argument("--thread", default="")
ap.add_argument("--callees", action="append", default=[], help="lifted address: list its callees and callers")
ap.add_argument("--log", default="", help="the run's .err log, to name guest threads by host id")
a = ap.parse_args()

root = os.path.join(os.path.dirname(__file__), "..", "..")
SUFFIX = bytes.fromhex("6759659904250490566427499489741A")
nidname = {}
def addname(n):
    d = hashlib.sha1(n.encode() + SUFFIX).digest()
    nidname[struct.unpack("<I", d[:4])[0]] = n
    nidname[struct.unpack(">I", d[:4])[0]] = n
for p in [os.path.join(root, "src", "gen", "ppu_hle_nids.cpp")]:
    if os.path.exists(p):
        for m in re.finditer(r'0x([0-9A-Fa-f]{8})u?,\s*"([^"]+)"', open(p, encoding="latin-1").read()):
            nidname[int(m.group(1), 16)] = m.group(2)
rt = os.environ.get("PS3RECOMP_DIR", os.path.join(root, "scratch", "runtime"))
for p in glob.glob(os.path.join(rt, "runtime", "ppu", "*.cpp")) + glob.glob(os.path.join(rt, "libs", "*", "*.c")):
    for m in re.finditer(r'ps3_compute_nid\("([^"]+)"\)', open(p, encoding="latin-1").read()):
        addname(m.group(1))
scname = {}
tbl = os.path.join(rt, "runtime", "syscalls", "lv2_syscall_table.h")
if os.path.exists(tbl):
    for m in re.finditer(r"#define\s+SYS_(\w+)\s+(\d+)", open(tbl, encoding="latin-1").read()):
        scname.setdefault(int(m.group(2)), "sys_" + m.group(1).lower())

def label(kind, ident):
    if kind == 0: return f"func_{ident:08X}"
    if kind == 1: return f"hle {nidname.get(ident, f'{ident:08X}')}"
    if kind == 2: return f"sc {ident} {scname.get(ident, '')}".rstrip()
    if kind == 4: return "indirect-call dispatch"
    if kind == 3: return "spurs " + {1: "lockline lock", 2: "group kick", 3: "kernel wake", 4: "line end"}.get(ident, str(ident))
    return f"{kind}:{ident:X}"

cal = None
threads = {}
fns = collections.defaultdict(dict)
edges = collections.defaultdict(list)
for line in open(a.csv, encoding="utf-8", errors="replace"):
    r = line.rstrip("\n").split(",")
    if r[0] == "C":
        cal = dict(self=float(r[1]), parent=float(r[2]), total=float(r[3]), plain=float(r[4]),
                   secs=float(r[5]), tsc_win=int(r[6]))
    elif r[0] == "T":
        threads[int(r[1])] = dict(name=r[2], tsc0=int(r[3]), tsc_end=int(r[4]), q0=int(r[5]), q1=int(r[6]),
                                  stale=int(r[7]), overflow=int(r[8]), lost_fn=int(r[9]), lost_edge=int(r[10]),
                                  ft0=int(r[11]) if len(r) > 12 else None, ft1=int(r[12]) if len(r) > 12 else None)
    elif r[0] == "F":
        h, k, i = int(r[1]), int(r[2]), int(r[3], 16)
        fns[h][(k, i)] = dict(calls=int(r[4]), incl=int(r[5]), excl=int(r[6]), blocked=int(r[7]), cpu=int(r[8]),
                              desc=int(r[9]), kids=int(r[10]))
    elif r[0] == "E":
        edges[int(r[1])].append(((int(r[2]), int(r[3], 16)), (int(r[4]), int(r[5], 16)), int(r[6]), int(r[7])))
if not cal:
    sys.exit("no calibration line")
hostname, gname = {}, {}
if a.log:
    for l in open(a.log, errors="replace"):
        m = re.search(r"\[THREAD (\d+)\].*hosttid=(\d+)", l)
        if m: hostname[int(m.group(2))] = "g" + m.group(1)
        m = re.search(r"\[hostthread\] (\S+) hosttid=(\d+)", l)
        if m: hostname[int(m.group(2))] = m.group(1)
        m = re.search(r'sys_ppu_thread_create tid=(\d+) name="([^"]*)"', l)
        if m: gname["g" + m.group(1)] = m.group(2)
for h, t in threads.items():
    n = hostname.get(h)
    if n and not t["name"]:
        t["name"] = gname.get(n, n)
hz = cal["tsc_win"] / cal["secs"]
probe_in = max(0.0, cal["self"] - cal["plain"])
probe_out = max(0.0, cal["parent"] - 1.0)
print(f"window {cal['secs']:.2f} s, TSC {hz / 1e9:.3f} GHz; probe: {cal['total']:.1f} ticks a call against "
      f"{cal['plain']:.1f} plain, {probe_in:.1f} inside the span, {probe_out:.1f} charged to the caller")
def ms(t): return t * 1000.0 / hz / cal["secs"]      # ticks -> ms per second of window

arm = next(iter(threads.values()))["tsc_end"] - cal["tsc_win"] if threads else 0
def thread_cpu(t):
    """The thread's CPU over its part of the window, in TSC ticks for the tables. From
    GetThreadTimes when the dump has it (newer dumps, snapshotted at the window's close);
    older dumps only have QueryThreadCycleTime cycles, which are not guaranteed to be TSC
    ticks (Microsoft documents that they must not be converted to time): marked '(QTC)'."""
    if t["ft0"] is not None and t["ft1"]:
        return (t["ft1"] - t["ft0"]) * 1e-7 * hz, "GetThreadTimes"
    return t["q1"] - t["q0"], "QTC cycles read as ticks, unvalidated"
for h, t in sorted(threads.items(), key=lambda kv: -thread_cpu(kv[1])[0]):
    cpu, cpu_src = thread_cpu(t)
    if a.thread and a.thread not in (t["name"], str(h)):
        continue
    if not a.thread and ms(cpu) < a.min_cpu * 10:
        continue
    F = fns.get(h, {})
    lifted = {k: v for k, v in F.items() if k[0] == 0}
    hle = {k: v for k, v in F.items() if k[0] in (1, 2, 3, 4)}
    probe = sum(v["calls"] * probe_in + v["kids"] * probe_out for v in F.values())
    lif_ex = sum(max(0, v["excl"] - v["calls"] * probe_in - v["kids"] * probe_out) for v in lifted.values())
    hle_ex_cpu = sum(max(0, v["excl"] - v["blocked"] - v["kids"] * probe_out) for v in hle.values())
    hle_block = sum(v["blocked"] for v in hle.values())
    wall = t["tsc_end"] - max(t["tsc0"], arm)
    print(f"\n=== host {h} \"{t['name']}\": CPU {ms(cpu):.0f} ms/s ({100 * cpu / max(1, wall):.0f}% of its "
          f"{ms(wall):.0f} ms/s in the window; {cpu_src})")
    print(f"  probes ~{ms(probe):.0f} ms/s; lifted exclusive (corrected) {ms(lif_ex):.0f}; HLE/syscall CPU "
          f"{ms(hle_ex_cpu):.0f}, blocked {ms(hle_block):.0f} (QTC-derived split, unvalidated); thread CPU minus "
          f"all of these {ms(cpu - probe - lif_ex - hle_ex_cpu):+.0f} (negative: more attributed than the thread ran: "
          f"preemption inside lifted spans or probe-cost error; a small total does not bound per-function errors)")
    print(f"  stale frames {t['stale']}, depth overflows {t['overflow']}, lost functions {t['lost_fn']}, lost edges {t['lost_edge']}")
    def row(k, v, val):
        return (f"    {ms(val):7.2f}  {100 * val / max(1, cpu):5.1f}%  calls/s {v['calls'] / cal['secs']:9.0f}  "
                f"ticks/call {val / max(1, v['calls']):8.0f}  {label(*k)}")
    ex = sorted(lifted.items(), key=lambda kv: -(kv[1]["excl"] - kv[1]["calls"] * probe_in - kv[1]["kids"] * probe_out))
    print("  top exclusive (ms/s, % of thread CPU):")
    for k, v in ex[:a.top]:
        print(row(k, v, max(0, v["excl"] - v["calls"] * probe_in - v["kids"] * probe_out)))
    inc = sorted(F.items(), key=lambda kv: -(kv[1]["incl"] - kv[1]["blocked"] - kv[1]["desc"] * (probe_in + probe_out)))
    print("  top inclusive minus blocked (ms/s; blocked and wall in brackets):")
    for k, v in inc[:a.top]:
        val = max(0, v["incl"] - v["blocked"] - v["desc"] * (probe_in + probe_out) - v["calls"] * probe_in)
        print(row(k, v, val) + f"  [blocked {ms(v['blocked']):.1f}, wall {ms(v['incl']):.1f}]")
    hl = sorted(hle.items(), key=lambda kv: -kv[1]["incl"])
    print("  HLE and syscall spans by wall (ms/s: wall, then a QTC-derived CPU/blocked split that is not validated):")
    for k, v in hl[:a.top]:
        print(f"    wall {ms(v['incl']):7.2f}  cpu {ms(v['cpu']):6.2f}  blocked {ms(v['blocked']):7.2f}  "
              f"calls/s {v['calls'] / cal['secs']:8.0f}  {label(*k)}")
    for want in a.callees:
        w = (0, int(want, 16))
        print(f"  callees of {label(*w)} (ms/s inclusive wall):")
        for p, c, n, inc_t in sorted([e for e in edges[h] if e[0] == w], key=lambda e: -e[3])[:a.top]:
            print(f"    {ms(inc_t):7.2f}  calls/s {n / cal['secs']:8.0f}  {label(*c)}")
        print(f"  callers of {label(*w)}:")
        for p, c, n, inc_t in sorted([e for e in edges[h] if e[1] == w], key=lambda e: -e[3])[:a.top]:
            print(f"    {ms(inc_t):7.2f}  calls/s {n / cal['secs']:8.0f}  {label(*p)}")
