"""Per-frame cost of a few wrapped functions, from a narrow GT5P_PPROF dump
(GT5P_PPROF_NARROW=1, src/gt5p_pprof.cpp; build: scripts/diag/pprof_patch.py --all --range ...).

    python scripts/diag/pprof_narrow.py <dump.csv> --log <run.err> [--names names.txt]
                                        [--thread gFKsE] [--root 004CD73C]

Clocks: span and frame times are QueryPerformanceCounter ticks. Thread CPU is
GetThreadTimes over the aligned window (registration .. close); per-span CPU is the
thread's cycle count (QueryThreadCycleTime), converted with that thread's own cycles per
CPU-second over the same window, never assumed equal to any clock. GetThreadTimes is
updated at the scheduler tick, so a thread's window CPU carries an error of about two
ticks (~31 ms at the default 15.6 ms; less if the timer resolution is raised); the
report prints it as a share of the window CPU.

Frames: on the producing thread, each return from sys_cond_wait (syscall 107; the frame
build waits there for the walker to reach the frame's user command) starts a frame; the
build phase runs until the thread next enters sys_cond_wait. Root spans (GT5P_PPROF_ROOTS)
are placed inside the build phase they fall in.

Categories: each wrapped function's calls per frame; inclusive time (outermost calls
only, so recursion is not counted twice); self time (inclusive minus the wrapped functions
it called, which therefore includes all unwrapped code below it). Self times add up
without double counting; inclusive times of nested categories do not. Probe cost
(calibrated at arming) is subtracted from self and inclusive times. Wall minus CPU of a
category is time its thread was not running inside it (waiting or preempted).
"""
import argparse, collections, re, statistics, sys

ap = argparse.ArgumentParser()
ap.add_argument("csv")
ap.add_argument("--log", default="")
ap.add_argument("--names", default="")
ap.add_argument("--thread", default="gFKsE")
ap.add_argument("--root", default="004CD73C")
ap.add_argument("--top", type=int, default=40)
a = ap.parse_args()

names = {}
if a.names:
    for l in open(a.names, encoding="utf-8", errors="replace"):
        m = re.match(r"func_([0-9A-F]{8})\s+(.*)", l.strip())
        if m: names[int(m.group(1), 16)] = m.group(2).replace("(not virtual / unknown)", "").strip()

cal = None; qpcf = None; th = {}; F = collections.defaultdict(dict); E = collections.defaultdict(list)
L = collections.defaultdict(list); lost = {}
for l in open(a.csv, encoding="utf-8", errors="replace"):
    r = l.rstrip("\n").split(",")
    if r[0] == "N": qpcf = int(r[2]); narrow = r[1] == "1"
    elif r[0] == "C": cal = dict(self=float(r[1]), parent=float(r[2]), total=float(r[3]), plain=float(r[4]), secs=float(r[5]), win=int(r[6]))
    elif r[0] == "T":
        th[int(r[1])] = dict(name=r[2], t0=int(r[3]), tend=int(r[4]), q0=int(r[5]), q1=int(r[6]), stale=int(r[7]),
                             ft0=int(r[11]), ft1=int(r[12]))
    elif r[0] == "F":
        v = [int(x) for x in r[4:]]
        F[int(r[1])][(int(r[2]), int(r[3], 16))] = dict(calls=v[0], incl=v[1], excl=v[2], cpu=v[4], desc=v[5], kids=v[6], cpux=v[7] if len(v) > 7 else 0)
    elif r[0] == "E":
        E[int(r[1])].append(((int(r[2]), int(r[3], 16)), (int(r[4]), int(r[5], 16)), int(r[6]), int(r[7])))
    elif r[0] == "L":
        L[int(r[1])].append((int(r[4]), r[2], int(r[3], 16), int(r[5])))
    elif r[0] == "X": lost[int(r[1])] = int(r[2])
if not cal or not qpcf: sys.exit("not a narrow dump (no N/C line)")
if not narrow: sys.exit("dump was not taken with GT5P_PPROF_NARROW=1")

if a.log:
    hn, gn = {}, {}
    for l in open(a.log, errors="replace"):
        m = re.search(r"\[THREAD (\d+)\].*hosttid=(\d+)", l)
        if m: hn[int(m.group(2))] = "g" + m.group(1)
        m = re.search(r'sys_ppu_thread_create tid=(\d+) name="([^"]*)"', l)
        if m: gn["g" + m.group(1)] = m.group(2)
    for h, t in th.items():
        if not t["name"] and h in hn: t["name"] = gn.get(hn[h], hn[h])

hz = float(qpcf)
pin = max(0.0, cal["self"] - cal["plain"]); pout = max(0.0, cal["parent"] - 1.0)
arm = max(t["tend"] for t in th.values()) - cal["win"] if th else 0
print(f"window {cal['secs']:.2f} s (QPC {hz/1e6:.3f} MHz); probe {cal['total']/hz*1e9:.0f} ns a call "
      f"({pin/hz*1e9:.0f} inside the span, {pout/hz*1e9:.0f} charged to the caller)")

def pct(v, p):
    v = sorted(v); return v[min(len(v) - 1, int(p * len(v)))] if v else float("nan")
def st(v, unit="ms"):
    return f"median {pct(v,.5):.2f}, p10 {pct(v,.1):.2f}, p90 {pct(v,.9):.2f} {unit} (n={len(v)})"
def label(k):
    return f"func_{k[1]:08X} {names.get(k[1], '')}".rstrip() if k[0] == 0 else f"kind{k[0]}:{k[1]:X}"

for h, t in sorted(th.items(), key=lambda kv: -(kv[1]["ft1"] - kv[1]["ft0"])):
    if a.thread and t["name"] != a.thread and str(h) != a.thread and a.thread != "all":
        continue
    cpu_s = (t["ft1"] - t["ft0"]) * 1e-7
    wall_s = (t["tend"] - max(t["t0"], arm)) / hz
    cyc = t["q1"] - t["q0"]
    rate = cyc / cpu_s if cpu_s > 0 else float("nan")       # cycles per CPU-second, this thread
    print(f"\n=== host {h} \"{t['name']}\": {wall_s:.2f} s registered; CPU {cpu_s*1000:.0f} ms (GetThreadTimes, "
          f"{100*cpu_s/wall_s:.0f}% of a core; tick error ~{100*0.0312/max(cpu_s,1e-9):.1f}%); "
          f"{cyc/1e9:.3f} G cycles = {rate/1e9:.3f} G cycles per CPU-second; stale frames {t['stale']}; "
          f"log lost {lost.get(h, 0)}")
    log = sorted(L.get(h, []))
    frames, cur = [], None
    for q, ty, ident, qc in log:
        if ty == "F":
            if cur: frames.append(cur)
            cur = dict(f=q, fq=qc, w=None, wq=None, roots=[], open={})
        elif cur is None:
            continue
        elif ty == "W" and cur["w"] is None:
            cur["w"], cur["wq"] = q, qc
        elif ty == "B":
            cur["open"][ident] = (q, qc)
        elif ty == "E" and ident in cur["open"]:
            b, bq = cur["open"].pop(ident)
            cur["roots"].append((ident, b, q, bq, qc))
    nfr = len(frames)
    if nfr:
        per = [(frames[i + 1]["f"] - frames[i]["f"]) / hz * 1000 for i in range(nfr - 1)]
        bw = [(fr["w"] - fr["f"]) / hz * 1000 for fr in frames if fr["w"]]
        bc = [(fr["wq"] - fr["fq"]) / rate * 1000 for fr in frames if fr["w"]]
        print(f"  frames (sys_cond_wait returns): {nfr}; frame period {st(per)}")
        print(f"  build phase (wake -> next sys_cond_wait): wall {st(bw)}; CPU {st(bc)}")
        root = int(a.root, 16)
        rw, rc, ro, rs = [], [], [], []
        for fr in frames:
            rr = [x for x in fr["roots"] if x[0] == root]
            if not rr or not fr["w"]: continue
            rw.append(sum((x[2] - x[1]) for x in rr) / hz * 1000)
            rc.append(sum((x[4] - x[3]) for x in rr) / rate * 1000)
            ro.append((rr[0][1] - fr["f"]) / hz * 1000)
            rs.append(100 * sum((x[2] - x[1]) for x in rr) / max(1, fr["w"] - fr["f"]))
        if rw:
            print(f"  root func_{root:08X} per frame: wall {st(rw)}; CPU {st(rc)}; starts {st(ro)} into the build; "
                  f"{st(rs, '% of the build')}")
    fn = F.get(h, {})
    nf = max(nfr, 1)
    rows = []
    for k, v in fn.items():
        if k[0] != 0: continue
        incl_w = max(0.0, v["incl"] - v["desc"] * (pin + pout) - v["calls"] * pin)
        self_w = max(0.0, v["excl"] - v["calls"] * pin - v["kids"] * pout)
        incl_c = v["cpu"] / rate if rate == rate else 0
        self_c = v["cpux"] / rate if rate == rate else 0
        rows.append((k, v["calls"] / nf, incl_w / hz * 1000 / nf, incl_c * 1000 / nf, self_w / hz * 1000 / nf, self_c * 1000 / nf))
    tot_self_c = sum(r[5] for r in rows)
    print(f"  categories, per frame ({nf} frames): calls, inclusive wall/CPU ms, self wall/CPU ms "
          f"(self = minus wrapped children; self CPU of all categories {tot_self_c:.2f} ms a frame):")
    for k, c, iw, ic, sw, sc in sorted(rows, key=lambda r: -r[5])[:a.top]:
        print(f"    {c:7.1f}  incl {iw:6.2f} / {ic:6.2f}   self {sw:6.2f} / {sc:6.2f}   {label(k)}")
    probe = sum(v["calls"] * pin + v["kids"] * pout for v in fn.values()) / hz * 1000 / nf
    print(f"  probe cost ~{probe:.3f} ms a frame (calibrated wall)")
