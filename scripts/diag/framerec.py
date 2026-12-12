"""Per-frame chain from a GT5P_FRAMEREC record (src/gt5p_framerec.cpp, include/ps3emu/framerec.h).

    python scripts/diag/framerec.py <rec.csv> <run.err> [--exe EXE] [--frames N] [--late MS]

A frame here is one cycle of the FIFO walker (the "present" thread) between its arrivals at the
title's user command 0 (event 'u'): the title's frame thread (gFKsE) waits on a condition the
delivered command signals, so the walker's arrival gates the next build. Within a cycle:

  walker start wait   'u' -> the first 'I' (the walker waiting for the title's new commands);
                      split at the user command's delivery ('U') and gFKsE's wake (its blocking
                      syscall/HLE ending after 'U')
  walker idle waits   other 'i'..'I' spans: the walker's outer kick-event waits, split by where it
                      stood (IO >= 16 MB: an SPU-written ring; below: the main ring). An idle wait is
                      the walker finding nothing to do, not a proven stall on a producer's data
  walker submit       'S' 0..3: waiting for the replay thread (S0->S1) and the GPU fence (S1->S2)
  walker residual     the rest of the cycle: recording draws and walking, but also message pumping,
                      waits the record does not log, and preemption (wall time, not thread CPU)
  replay              'R' 0 -> the next Present return; Present 'P' 0 -> 1
  gFKsE               its blocking waits inside the cycle (from 'Y'/'H' durations)

Edges are matched by thread and order, not by timestamp proximity: S3 -> the next R0 on the replay
thread (fence value), R0 -> P0 -> P1 -> R1 on that thread, 'u' -> the next 'U' (command value).
Unmatched or ambiguous edges are counted and listed, not dropped. Durations are wall time; the
walker's busy time is CPU-bound work or preemption (thread CPU is not recorded per span).

Exception: --w4-decomp selects the most recent preceding positive ready event for each W4
dispatch by timestamp. This is a candidate association, not a recorded release/dispatch token
or per-item dependency. Its ambiguity counters do not establish causal uniqueness.
"""
import argparse, bisect, collections, hashlib, re, statistics, sys

ap = argparse.ArgumentParser()
ap.add_argument("rec"); ap.add_argument("err")
ap.add_argument("--exe", default="")
ap.add_argument("--map", default="", help="the exe's map: names SPU image ids (from the record's #image lines)")
ap.add_argument("--frames", type=int, default=0, help="print this many frames in full")
ap.add_argument("--late", type=float, default=20.0, help="a late frame interval (ms)")
ap.add_argument("--main-ring", type=lambda x: int(x, 0), default=0x1000000,
                help="walker offsets below this are the main command ring (default 16 MB)")
ap.add_argument("--w4-decomp", action="store_true",
                help="heuristic decomposition using the latest preceding ready event (not proven release identity)")
a = ap.parse_args()

err = open(a.err, errors="replace").read()
host2g, gname = {}, {}
for m in re.finditer(r"\[THREAD (\d+)\].*?hosttid=(\d+)", err): host2g[m.group(2)] = "g" + m.group(1)
for m in re.finditer(r'sys_ppu_thread_create tid=(\d+) name="([^"]*)"', err): gname["g" + m.group(1)] = m.group(2)
for m in re.finditer(r"\[hostthread\] (\S+) hosttid=(\d+)", err): host2g.setdefault(m.group(2), m.group(1))

meta, names, ev = {}, {}, []
for line in open(a.rec):
    if line.startswith("#"):
        p = line.split()
        if p[0] == "#thread":
            g = host2g.get(p[1]); names[p[1]] = gname.get(g, g) if g else p[2]
            meta.setdefault("threads", []).append((p[1], names[p[1]], int(p[3]), int(p[4])))
        elif p[0] == "#env": meta.setdefault("env", []).append(p[1])
        elif p[0] == "#image": meta.setdefault("images", {})[int(p[1])] = int(p[2], 16)
        else: meta[p[0][1:]] = p[1:]
        continue
    q, tid, seq, k, x, y, z = line.rstrip("\n").split(",")[:7]   # GT5P_FRAMEREC_CPU adds an 8th
    ev.append((int(q), tid, int(seq), k, int(x), int(y), int(z)))
hz = int(meta["qpc_hz"][0])
ms = lambda d: d * 1000.0 / hz
ev.sort(key=lambda e: (e[0], e[1], e[2]))
dropped = sum(t[3] for t in meta.get("threads", []))
# A thread whose buffer filled lost every later event: analyse only up to the first such moment.
full = [t[0] for t in meta.get("threads", []) if t[3] > 0]
if full:
    last = {}
    for e in ev:
        if e[1] in full: last[e[1]] = e[0]
    cut = min(last.values())
    n0 = len(ev); ev = [e for e in ev if e[0] <= cut]
    print(f"buffers filled on {len(full)} thread(s) ({', '.join(names.get(t, t) for t in full)}): "
          f"analysis cut {ms(int(meta['armed'][1]) - cut) / 1000:.1f} s before the window's end ({n0 - len(ev)} events after it ignored)")
print(f"record: {len(ev)} events, {len(meta.get('threads', []))} threads, {dropped} dropped, "
      f"{meta.get('noslot', ['?'])[0]} without a slot; window {ms(int(meta['armed'][1]) - int(meta['armed'][0])):.0f} ms")
if a.exe:
    print(f"exe {a.exe}: sha256 {hashlib.sha256(open(a.exe, 'rb').read()).hexdigest()[:16]}")
env = dict(x.split("=", 1) for x in meta.get("env", []) if "=" in x)
print("settings: " + ", ".join(f"{k}={env[k]}" for k in sorted(env) if k.split("_")[0] in ("GT5P", "RSX", "SPU", "SPURS")
                                   and not k.startswith(("GT5P_FRAMEREC", "PAD_"))))

by = collections.defaultdict(list)
for e in ev: by[(e[3], names.get(e[1], e[1]))].append(e)
th = lambda k: collections.Counter(names.get(e[1], e[1]) for e in ev if e[3] == k)
walker = th("u").most_common(1)[0][0]
replay = th("R").most_common(1)[0][0]
print(f"walker thread: {walker}; replay thread: {replay}")

# clocks: vblank rate, presents, flips
V = [e for e in ev if e[3] == "V"]
if len(V) > 2:
    print(f"vblank: {(len(V) - 1) / ms(V[-1][0] - V[0][0]) * 1000:.3f} Hz over {ms(V[-1][0] - V[0][0]) / 1000:.1f} s")
P1 = [e for e in ev if e[3] == "P" and e[4] == 1]
Fq = [e for e in ev if e[3] == "F"]
fl = [e for e in ev if e[3] == "f"]
span = ms(ev[-1][0] - ev[0][0]) / 1000
print(f"presents {len(P1)} ({len(P1) / span:.2f}/s), flip requests {len(Fq)}, walker flips {len(fl)}; "
      f"Present sync interval(s): {sorted(set(e[5] for e in P1))}; HRESULTs: {sorted(set(e[6] for e in P1))}")

# walker cycles
W = [e for e in ev if names.get(e[1]) == walker]
us = [i for i, e in enumerate(W) if e[3] == "u" and e[4] == 0]
U = sorted(e[0] for e in ev if e[3] == "U" and e[4] == 0)
gf = sorted((e[0] - int(e[6] * hz / 1e6), e[0], e[3], e[4], e[5]) for e in ev
            if names.get(e[1]) == "gFKsE" and e[3] in "YH")       # (start, end, kind, num, arg)
R0 = [e for e in ev if names.get(e[1]) == replay and e[3] == "R" and e[4] == 0]
R1 = [e for e in ev if names.get(e[1]) == replay and e[3] == "R" and e[4] == 1]
P0 = [e for e in ev if names.get(e[1]) == replay and e[3] == "P" and e[4] == 0]
P1r = [e for e in ev if names.get(e[1]) == replay and e[3] == "P" and e[4] == 1]
unmatched = collections.Counter()
rows = []
for k in range(len(us) - 1):
    i0, i1 = us[k], us[k + 1]
    tu, tn = W[i0][0], W[i1][0]
    seg = W[i0:i1]
    # the start wait: 'u' .. first 'I'
    firstI = next((e for e in seg[1:] if e[3] == "I"), None)
    if not firstI: unmatched["no walker wake after u"] += 1; continue
    jU = bisect.bisect_left(U, tu)
    tU = U[jU] if jU < len(U) and U[jU] < firstI[0] + int(hz) else None
    if tU is None: unmatched["u without a delivery U"] += 1
    # gFKsE: its blocking call that ends first after the delivery (its wake)
    wake = next((g for g in gf if tU is not None and g[1] >= tU and g[0] <= tU), None)
    if tU is not None and not wake: unmatched["no gFKsE wait spanning U"] += 1
    ring_main = ring_spu = 0.0; nwait = 0
    open_i = None
    for e in seg[1:]:
        if e[3] == "i": open_i = e
        elif e[3] == "I" and open_i is not None:
            if e is not firstI:
                d = ms(e[0] - open_i[0]); nwait += 1
                if open_i[4] < a.main_ring: ring_main += d
                else: ring_spu += d
            open_i = None
    Sl = [e for e in seg if e[3] == "S"]
    if [e[4] for e in Sl] not in ([], [0, 1, 2, 3]):
        unmatched["submit stages not exactly 0,1,2,3 once"] += 1
    S = {e[4]: e for e in Sl}
    sub_replay = ms(S[1][0] - S[0][0]) if 0 in S and 1 in S else None
    sub_fence = ms(S[2][0] - S[1][0]) if 1 in S and 2 in S else None
    if 3 not in S: unmatched["cycle without a submit"] += 1
    # the replay this cycle started (by fence value), and its Present
    rr = next((r for r in R0 if 3 in S and r[5] == S[3][6] and r[0] >= S[3][0]), None)
    if 3 in S and not rr: unmatched["submit without its replay"] += 1
    rp0 = next((p for p in P0 if rr and p[0] >= rr[0]), None) if rr else None
    rp1 = next((p for p in P1r if rp0 and p[0] >= rp0[0]), None) if rp0 else None
    # gFKsE's blocking spans can nest (an HLE call making syscalls): their union, clipped to the cycle
    iv = sorted((max(g[0], tu), min(g[1], tn)) for g in gf if g[1] > tu and g[0] < tn and g[1] - g[0] > 2 * hz / 1000)
    gwait, cur = 0, None
    for s0, s1 in iv:
        if cur and s0 <= cur[1]: cur[1] = max(cur[1], s1)
        else:
            if cur: gwait += cur[1] - cur[0]
            cur = [s0, s1]
    if cur: gwait += cur[1] - cur[0]
    # the walker's drain-point counts for this cycle ('C' events emitted at the next 'u')
    cnt = collections.Counter()
    for e in W[i1 + 1:i1 + 1 + 20]:
        if e[3] != "C": break
        cnt[e[4]] += e[5]
    start_wait = ms(firstI[0] - tu)
    sub = (sub_replay or 0) + (sub_fence or 0)
    cyc = ms(tn - tu)
    rows.append(dict(t=ms(tu - ev[0][0]), cycle=cyc, start_wait=start_wait,
                     to_U=ms(tU - tu) if tU else None, U_to_wake=ms(wake[1] - tU) if wake else None,
                     ring_spu=ring_spu, ring_main=ring_main, waits=nwait, sub_replay=sub_replay, sub_fence=sub_fence,
                     busy=cyc - start_wait - ring_spu - ring_main - sub,
                     replay=ms(rp0[0] - rr[0]) if rp0 else None, present=ms(rp1[0] - rp0[0]) if rp1 else None,
                     g_wait=ms(gwait), g_busy=cyc - ms(gwait),
                     **{f"c{k}": cnt.get(k, 0) for k in range(11)}))

def stat(key, sel):
    v = sorted(r[key] for r in sel if r.get(key) is not None)
    if not v: return "-"
    return f"{statistics.mean(v):6.2f} {v[len(v) // 2]:6.2f} {v[min(len(v) - 1, int(.9 * len(v)))]:6.2f}"
late = [r for r in rows if r["cycle"] > a.late]
ok = [r for r in rows if r["cycle"] <= a.late]
print(f"\n{len(rows)} walker cycles ({statistics.mean(r['cycle'] for r in rows):.2f} ms mean = "
      f"{1000 / statistics.mean(r['cycle'] for r in rows):.1f} per s), {len(late)} over {a.late} ms")
print(f"{'ms per cycle (mean median p90)':34s} {'all':>20s} {'late':>20s} {'others':>20s}")
for key, label in [("cycle", "cycle (u -> u)"), ("start_wait", "walker: wait for new commands"),
                   ("to_U", "  u -> delivery U"), ("U_to_wake", "  U -> gFKsE wake"),
                   ("ring_spu", "walker: idle waits at IO >= 16 MB"), ("ring_main", "walker: idle waits in the main ring"),
                   ("waits", "  wait count"), ("sub_replay", "walker: wait for replay (submit)"),
                   ("sub_fence", "walker: wait for GPU fence"), ("busy", "walker: residual (busy, unlogged)"),
                   ("replay", "replay: start -> Present"), ("present", "Present call"),
                   ("g_wait", "gFKsE: blocked >2 ms (union)"), ("g_busy", "gFKsE: the rest")]:
    print(f"{label:34s} {stat(key, rows):>20s} {stat(key, late):>20s} {stat(key, ok):>20s}")
CN = ["get publications", "label writes", "reports", "reference writes", "guest copies", "main-ring wraps",
      "jumps into IO >= 16 MB", "calls", "indexed draws", "array draws", "surface setups"]
print()
print("drain points per cycle (mean median p90 max):")
for k, nm in enumerate(CN):
    v = sorted(r[f"c{k}"] for r in rows)
    if v and v[-1]:
        print(f"  {nm:24s} {statistics.mean(v):8.1f} {v[len(v) // 2]:6d} {v[int(.9 * len(v))]:6d} {v[-1]:6d}")
# SPU-ring waits against the workloads' lane runs: for each wait (outside the main ring), the
# workloads with a lane run in progress when it ended, or one that ended within 0.1 ms before
# (a co-occurrence, not a proven dependency: several workloads overlap).
runs = collections.defaultdict(list)   # wid -> sorted (start, end)
openr = {}
for e in ev:
    if e[3] == "l": openr[(e[1], e[4])] = e[0]
    elif e[3] == "L" and (e[1], e[4]) in openr:
        runs[e[4] >> 8].append((openr.pop((e[1], e[4])), e[0]))
for w in runs: runs[w].sort()
tol = int(hz * 0.0001)
att, att_ms, nw, none_ms = collections.Counter(), collections.Counter(), 0, 0.0
open_i = None
for e in W:
    if e[3] == "i": open_i = e
    elif e[3] == "I" and open_i is not None:
        if open_i[4] >= a.main_ring:
            nw += 1; d = ms(e[0] - open_i[0]); hit = False
            for w, rl in runs.items():
                k = bisect.bisect_right(rl, (e[0] + 1,)) - 1
                while k >= 0 and rl[k][1] >= e[0] - tol:
                    if rl[k][0] <= e[0]: att[w] += 1; att_ms[w] += d; hit = True; break
                    k -= 1
            if not hit: none_ms += d
        open_i = None
print(f"\nSPU-ring waits: {nw}; workloads running at (or ending just before) the wait's end "
      f"(waits, wait ms per cycle; a wait can count under several):")
for w, n in att.most_common():
    print(f"  w{w}: {n} waits, {att_ms[w] / max(1, len(rows)):.2f} ms per cycle")
print(f"  no workload: {none_ms / max(1, len(rows)):.2f} ms per cycle")
# DMA totals per lane run ('M' gets n / bytes, puts n; 'N' put bytes), right after its 'L'
dma = collections.defaultdict(lambda: [0, 0, 0, 0])
_bt = collections.defaultdict(list)
for e in ev: _bt[e[1]].append(e)
for tid, lst in _bt.items():
    lst.sort(key=lambda e: e[2])
    for j, e in enumerate(lst):
        if e[3] == "M" and j > 0 and lst[j - 1][3] == "L":
            w = lst[j - 1][4] >> 8
            n = lst[j + 1] if j + 1 < len(lst) and lst[j + 1][3] == "N" else None
            d = dma[w]; d[0] += e[4]; d[1] += e[5]; d[2] += e[6]; d[3] += n[4] if n else 0
if dma:
    print("DMA per cycle by workload (from its lane runs): GETs / KiB, PUTs / KiB, mean bytes a transfer")
    for w in sorted(dma):
        d = dma[w]; nc = max(1, len(rows))
        print(f"  w{w}: {d[0] / nc:9.0f} GETs {d[1] / nc / 1024:8.0f} KiB, {d[2] / nc:9.0f} PUTs {d[3] / nc / 1024:8.0f} KiB, "
              f"{(d[1] + d[3]) / max(1, d[0] + d[2]):6.0f} B")
# workload passes per cycle (dispatch 'D' to pass end 'E'), all kept
for w in sorted(runs):
    D = sorted(e[0] for e in ev if e[3] == "D" and e[4] == w)
    E_ = sorted(e[0] for e in ev if e[3] == "E" and e[4] == w)
    if D: print(f"  w{w}: {len(D) / max(1, len(rows)):.2f} passes per cycle, {len(E_)} pass ends; "
                f"lane run time {sum(ms(b - a_) for a_, b in runs[w]) / max(1, len(rows)):.2f} ms per cycle")
# Producer edges ('k' parks, 'w' the covering PUT with the same park number, 'x' its writer):
# per idle wait at IO >= 16 MB, the park it followed, the PUT that covered the parked word and
# who wrote it (thread, image, pc; workload and pass from the lane run around it on that thread).
K = {e[6] >> 2: e for e in W if e[3] == "k"}
wake = {}
bythr = collections.defaultdict(list)
for e in ev: bythr[e[1]].append(e)
for tid, lst in bythr.items():
    lst.sort(key=lambda e: e[2])
    for j, e in enumerate(lst):
        if e[3] in "wW":    # 'w' a covering PUT (wakes the walker), 'W' an atomic line store (record only)
            x = lst[j + 1] if j + 1 < len(lst) and lst[j + 1][3] == "x" else None
            # the lane run on this thread around the PUT
            run = None
            for b in range(j, -1, -1):
                if lst[b][3] == "L": break
                if lst[b][3] == "l": run = lst[b]; break
            if e[6] in wake and wake[e[6]][0][3] == e[3]: unmatched["two writes of one kind for one park"] += 1
            if e[6] not in wake or wake[e[6]][0][0] > e[0]: wake[e[6]] = (e, x, run, tid)
imgname = {}
if a.map and meta.get("images"):
    syms = {}
    for line in open(a.map, errors="replace"):
        m = re.match(r"\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s", line)
        if m: syms[int(m.group(2), 16) - 0x140000000] = m.group(1)
    for iid, rva in meta["images"].items():
        n = syms.get(rva, "?")
        m = re.match(r"gt5p_(?:audio_)?([bj][0-9A-F]{8})", n)
        imgname[iid] = m.group(1) if m else n
if K:
    cls = collections.Counter(); lat = collections.defaultdict(list); gap = []
    who = collections.Counter(); who_ms = collections.Counter()
    open_i = None; last_k = None
    for e in W:
        if e[3] == "k": last_k = e
        elif e[3] == "i": open_i = e
        elif e[3] == "I" and open_i is not None:
            if open_i[4] >= a.main_ring:
                d = ms(e[0] - open_i[0])
                if last_k is None or last_k[4] != open_i[4]:
                    cls["no park at this offset"] += 1; who_ms["(no park)"] += d
                else:
                    seq = last_k[6] >> 2
                    w = wake.get(seq)
                    if w and w[0][0] <= e[0]:
                        cls["covered by an SPU PUT (wakes the walker)" if w[0][3] == "w" else
                            "covered by an SPU atomic store (wakes nothing)"] += 1
                        img = w[1][4] if w[1] else -1
                        wid = (w[2][4] >> 8) if w[2] else -1
                        key = (f"{'PUT' if w[0][3] == 'w' else 'atomic'} w{wid} img {img} {imgname.get(img, '')} pc {w[1][5]:05X}" if w[1]
                               else f"w{wid} (no writer event)")
                        who[key] += 1; who_ms[key] += d
                        lat["park -> PUT"].append(ms(w[0][0] - last_k[0])); gap.append(ms(e[0] - w[0][0]))
                    else:
                        cls["ended without the covering PUT (timeout or another kick)"] += 1; who_ms["(no covering PUT)"] += d
            open_i = None
    nwt = sum(cls.values())
    print(f"\nproducer edges: {len(K)} parks, {len(wake)} covering PUTs; idle waits at IO >= 16 MB: {nwt}")
    for k, v in cls.most_common(): print(f"  {v:7d}  {k}")
    if gap:
        g = sorted(gap); l = sorted(lat["park -> PUT"])
        print(f"  park -> covering PUT ms: median {l[len(l) // 2]:.3f}, p90 {l[int(.9 * len(l))]:.3f}; "
              f"PUT -> walker resumes ms: median {g[len(g) // 2]:.3f}, p90 {g[int(.9 * len(g))]:.3f}, max {g[-1]:.3f}")
    print("  writers of the covering PUTs (waits, wait ms per cycle):")
    for k, v in who.most_common(12): print(f"    {k}: {v}, {who_ms[k] / max(1, len(rows)):.2f}")
    for k in ("(no park)", "(no covering PUT)"):
        if who_ms[k]: print(f"    {k}: {who_ms[k] / max(1, len(rows)):.2f} ms per cycle")
    # Episode grouping: consecutive parks at the same (io, ea) are 1 ms timeout retries of one stall.
    eps = []; cur = None
    open_i = None; last_k = None
    for e in W:
        if e[3] == "k": last_k = e
        elif e[3] == "i": open_i = e
        elif e[3] == "I" and open_i is not None:
            if open_i[4] >= a.main_ring and last_k is not None and last_k[4] == open_i[4]:
                seq = last_k[6] >> 2
                w = wake.get(seq)
                cov = (w is not None and w[0][0] <= e[0])
                d = ms(e[0] - open_i[0])
                addr = (open_i[4], last_k[5])
                if cur is None or cur["addr"] != addr or cur["cov"]:
                    if cur is not None: eps.append(cur)
                    cur = {"addr": addr, "ms": d, "n": 1, "cov": cov, "w": w if cov else None}
                else:
                    cur["ms"] += d; cur["n"] += 1
                    if cov: cur["cov"] = True; cur["w"] = w
            open_i = None
    if cur is not None: eps.append(cur)
    if eps:
        ep_cov = [x for x in eps if x["cov"]]
        ep_unc = [x for x in eps if not x["cov"]]
        ew = collections.Counter(); ew_ms = collections.Counter()
        for x in ep_cov:
            w = x["w"]
            img = w[1][4] if w[1] else -1
            wid = (w[2][4] >> 8) if w[2] else -1
            key = f"w{wid} {imgname.get(img, f'img{img}')} pc {w[1][5]:05X}" if w[1] else f"w{wid}"
            ew[key] += 1; ew_ms[key] += x["ms"]
        print(f"  stall episodes (same io/ea grouped): {len(eps)} total, {len(ep_cov)} covered by PUT "
              f"({100.0 * len(ep_cov) / len(eps):.1f}%, {sum(x['ms'] for x in ep_cov) / max(1, len(rows)):.2f} ms/cyc), "
              f"{len(ep_unc)} uncovered ({sum(x['ms'] for x in ep_unc) / max(1, len(rows)):.2f} ms/cyc)")
        for k, v in ew.most_common(6):
            print(f"    ep {k}: {v} eps, {ew_ms[k] / max(1, len(rows)):.2f} ms/cyc")
if a.w4_decomp and K:
    # Exact sequence-linked W4 stall decomposition: park 'k' -> covering PUT 'w' -> lane 'l' (wid=4, pass)
    # -> dispatch 'D' (wid=4, pass) -> immediately preceding release 'r'/'K' on wid=4.
    # Never invents job identity from nearest events; counts matched, ambiguous, and unmatched explicitly.
    D_map, D_amb = {}, set()
    for e in ev:
        if e[3] == "D":
            key = (e[4], e[5])
            if key in D_map: D_amb.add(key)
            else: D_map[key] = e
    def _enclosing_run(tid, seq):
        lst = bythr[tid]
        lo, hi, idx = 0, len(lst) - 1, -1
        while lo <= hi:
            mid = (lo + hi) // 2
            if lst[mid][2] <= seq: idx = mid; lo = mid + 1
            else: hi = mid - 1
        for b in range(idx, -1, -1):
            if lst[b][3] == "L": return None
            if lst[b][3] == "l": return lst[b]
        return None
    rel4 = []
    for e in ev:
        if e[3] == "K" and e[4] == 4 and e[5] > 0:
            rel4.append((e[0], "K", names.get(e[1], e[1])))
        elif e[3] == "r" and e[4] == 4 and (e[5] & 0xFF) > (e[5] >> 8):
            r0 = _enclosing_run(e[1], e[2])
            rel4.append((e[0], "r", f"SPU w{r0[4] >> 8}" if r0 else f"SPU({names.get(e[1], e[1])})"))
    rel4.sort(key=lambda x: x[0])
    rel4_ts = [x[0] for x in rel4]
    dc = {b: collections.Counter() for b in ("all", "late", "ok")}
    dnc = collections.Counter()
    dm = collections.Counter()
    rel_src = collections.Counter()
    seen_p = set()
    for ci in range(len(us) - 1):
        i0, i1 = us[ci], us[ci + 1]
        tu, tn = W[i0][0], W[i1][0]
        seg = W[i0:i1]
        firstI = next((e for e in seg[1:] if e[3] == "I"), None)
        if not firstI: continue
        b = "late" if ms(tn - tu) > a.late else "ok"
        dnc["all"] += 1; dnc[b] += 1
        ceps, cur, open_i, last_k = [], None, None, None
        for e in seg[1:]:
            if e[3] == "k": last_k = e
            elif e[3] == "i": open_i = e
            elif e[3] == "I" and open_i is not None:
                if e is not firstI and open_i[4] >= a.main_ring and last_k is not None and last_k[4] == open_i[4]:
                    seq = last_k[6] >> 2; w = wake.get(seq)
                    cov = (w is not None and w[0][0] <= e[0])
                    d = ms(e[0] - open_i[0]); addr = (open_i[4], last_k[5])
                    if cur is None or cur["addr"] != addr or cur["cov"]:
                        if cur is not None: ceps.append(cur)
                        cur = {"addr": addr, "t0": open_i[0], "t1": e[0], "ms": d, "cov": cov, "w": w if cov else None}
                    else:
                        cur["ms"] += d; cur["t1"] = e[0]
                        if cov: cur["cov"] = True; cur["w"] = w
                open_i = None
        if cur is not None: ceps.append(cur)
        for ep in ceps:
            if not ep["cov"]: dm["unmatched:uncovered"] += 1; continue
            we, xe, run, _ = ep["w"]
            if not run: dm["unmatched:no_lane_run"] += 1; continue
            if (run[4] >> 8) != 4: dm["unmatched:non_w4"] += 1; continue
            pno = run[5]
            if (4, pno) in D_amb: dm["ambiguous:dup_dispatch"] += 1; continue
            D = D_map.get((4, pno))
            if not D: dm["unmatched:no_dispatch"] += 1; continue
            idx = bisect.bisect_right(rel4_ts, D[0]) - 1
            if idx < 0: dm["unmatched:no_release_in_window"] += 1; continue
            # Flag ambiguous if two releases share the exact same QPC timestamp before D
            if idx > 0 and rel4_ts[idx - 1] == rel4_ts[idx]:
                dm["ambiguous:tied_release_qpc"] += 1; continue
            rel = rel4[idx]
            dm["matched"] += 1
            if pno not in seen_p:
                seen_p.add(pno); rel_src[f"{rel[1]}:{rel[2]}"] += 1
            t_park, t_end, t_rel, t_l, t_w = ep["t0"], ep["t1"], rel[0], run[0], we[0]
            span = max(1, t_end - t_park)
            sc = ep["ms"] / ms(span)
            pre = ms(max(0, min(t_rel, t_end) - t_park)) * sc
            dsp = ms(max(0, min(t_l, t_end) - max(t_park, t_rel))) * sc
            ex_ = ms(max(0, min(t_w, t_end) - max(t_park, t_l))) * sc
            wk_ = ms(max(0, t_end - max(t_park, t_w))) * sc
            for grp in ("all", b):
                dc[grp]["tot"] += ep["ms"]; dc[grp]["pre"] += pre; dc[grp]["dsp"] += dsp
                dc[grp]["exec"] += ex_; dc[grp]["wake"] += wk_
                dc[grp]["n_pre" if t_rel > t_park else "n_inf"] += 1
    print("\nW4 candidate stall decomposition (--w4-decomp; latest preceding ready event, NOT a proven release edge):")
    print("  WARNING: no ready-to-dispatch token or per-item job ID; ambiguous=0 does not establish uniqueness.")
    print("  counts: " + ", ".join(f"{k}={v}" for k, v in sorted(dm.items())))
    print("  prior ready-event sources for unique W4 passes (candidates): " + ", ".join(f"{k}={v}" for k, v in rel_src.most_common()))
    for grp in ("all", "late", "ok"):
        n = max(1, dnc[grp]); t = dc[grp]
        print(f"  [{grp:4s} n={dnc[grp]:3d}] total={t['tot']/n:5.2f} ms/c | pre_rel={t['pre']/n:5.2f} ({t['n_pre']:.0f} eps) | "
              f"disp={t['dsp']/n:4.2f} | w4_exec={t['exec']/n:5.2f} ({t['n_inf']:.0f} eps) | wake={t['wake']/n:4.2f}")
if unmatched: print("unmatched edges: " + ", ".join(f"{k} {v}" for k, v in unmatched.items()))
else: print("unmatched edges: none")
for r in rows[:a.frames]:
    print("  " + ", ".join(f"{k} {v:.2f}" if isinstance(v, float) else f"{k} {v}" for k, v in r.items()))
