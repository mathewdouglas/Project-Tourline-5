"""Critical-path attribution of frame time from a GT5P_FRAMEREC record.

    python scripts/diag/critpath.py <rec.csv> [--map EXE.map] [--late MS] [--depth N] [--paths N] [--json OUT]
    python scripts/diag/critpath.py <rec.csv> --window 5 7 --w4

Windowing selects complete cycles by start time relative to the first u(0).
The entire trace is still used to find preceding releases. W4 capacity is
an independent accounting of those same cycles, never added to attribution.

A frame is one cycle of the FIFO walker between its arrivals at the title's user command 0 ('u'),
as in scripts/diag/framerec.py: the walker's cycle is the frame interval. Every moment of a cycle
is given to exactly one cause, so the causes add up to the cycle:

  walker busy             the walker's own work (recording draws, walking commands; wall time, so
                          preemption is included)
  walker waits            split by what ended them, then followed back up the chain:
    new commands          'u' -> first 'I': the user command's delivery ('u' -> 'U'), gFKsE's wake
                          (its blocking call spanning 'U' ending) and then gFKsE until the walker woke
    main ring             idle waits below --main-ring: given to gFKsE (running / blocked in a call)
    SPU ring              idle waits at IO >= --main-ring: the park before it ('k'), the SPU PUT that
                          covered the parked word ('w', same park number) and its writer's lane run
                          ('l' on the writer's thread). The producer is then followed back:
                            lane running          the producing lane run was active
                            lane start            between the pass's dispatch 'D' and the run's 'l'
                            release -> dispatch   between the latest ready event before 'D' and 'D'
                            ready, not dispatched the ready event came before the wait began
                            before the release    followed into the releaser: an SPU ready write
                                                  ('r' new > old: the lane run around it on that
                                                  thread, recursively) or a PPU store ('K' > 0:
                                                  that thread, running or blocked)
    replay / GPU fence    submit stages S0 -> S1 and S1 -> S2
  unattributed            SPU-ring waits with no park or no covering PUT before they ended

Limits (printed with the result):
  - "lane running" is wall time of the lane run that wrote the word. A run that was already going
    for the whole wait includes any time it spent inside polling the job list for its next job or
    in SPU-side waits; the record has no job-level events (GT5P_CHAIN_REC has them for W4/W5).
  - The release before a dispatch is the latest ready event for that workload at or before the
    dispatch: a candidate association, not a recorded token (as in framerec.py --w4-decomp).
  - gFKsE's blocking calls are those over 20 us ('Y'/'H'); shorter ones count as running.
  - Durations are wall time. With a GT5P_FRAMEREC_CPU=1 record each cause also gets the CPU its
    thread used over that span (interpolated between the thread's own events; exact for the walker's
    busy time, whose ends are events), and "off CPU" is the difference: preemption, or waits shorter
    than the record logs.
"""
import argparse, bisect, collections, json, math, re, statistics, sys

ap = argparse.ArgumentParser()
ap.add_argument("rec")
ap.add_argument("--map", default="", help="the exe's map: names SPU images (from the record's #image lines)")
ap.add_argument("--late", type=float, default=20.0, help="a late frame interval (ms)")
ap.add_argument("--depth", type=int, default=8, help="how far to follow releases back")
ap.add_argument("--paths", type=int, default=40, help="how many attribution paths to print")
ap.add_argument("--main-ring", type=lambda x: int(x, 0), default=0x1000000)
ap.add_argument("--json", default="", help="write per-path and per-resource totals here")
ap.add_argument("--window", nargs=2, type=float, metavar=("START", "END"),
                help="cycle starts in [START, END) seconds from the first walker u(0)")
ap.add_argument("--w4", action="store_true", help="account for four W4 lanes across the selected cycles")
a = ap.parse_args()
if a.window and (not all(map(math.isfinite, a.window)) or not 0 <= a.window[0] < a.window[1]):
    ap.error("window requires 0 <= START < END")

meta, names, ev = {}, {}, []
for line in open(a.rec):
    if line.startswith("#"):
        p = line.split()
        if p[0] == "#thread":
            names[p[1]] = p[2]; meta.setdefault("threads", []).append((p[1], p[2], int(p[3]), int(p[4])))
        elif p[0] == "#env": meta.setdefault("env", []).append(p[1])
        elif p[0] == "#image": meta.setdefault("images", {})[int(p[1])] = int(p[2], 16)
        else: meta[p[0][1:]] = p[1:]
        continue
    f = line.rstrip("\n").split(",")
    ev.append((int(f[0]), f[1], int(f[2]), f[3], int(f[4]), int(f[5]), int(f[6]), int(f[7]) if len(f) > 7 else -1))
hz = int(meta["qpc_hz"][0])
tsc = float(meta["tsc_hz"][0]) if "tsc_hz" in meta else 0.0
has_cpu = tsc > 0 and ev and ev[0][7] >= 0
ms = lambda d: d * 1000.0 / hz
ev.sort(key=lambda e: (e[0], e[1], e[2]))
dropped = sum(t[3] for t in meta.get("threads", []))
if a.w4 and (dropped or not has_cpu or meta.get("quiesce", ["0"])[-1] != "0"):
    sys.exit("W4 capacity needs a drop-free CPU record")
full = [t[0] for t in meta.get("threads", []) if t[3] > 0]
if full:
    last = {}
    for e in ev:
        if e[1] in full: last[e[1]] = e[0]
    cut = min(last.values()); ev = [e for e in ev if e[0] <= cut]
    print(f"buffers filled on {len(full)} thread(s): analysis cut at the first ({dropped} events dropped)")
nm = lambda tid: names.get(tid, tid)
cnt = lambda k: collections.Counter(nm(e[1]) for e in ev if e[3] == k)
walker = cnt("u").most_common(1)[0][0]
print(f"record {a.rec}: {len(ev)} events, {len(meta.get('threads', []))} threads, {dropped} dropped; "
      f"window {ms(int(meta['armed'][1]) - int(meta['armed'][0])):.0f} ms" +
      (f", {meta['at'][1]} s after {meta['at'][0]}" if "at" in meta else ""))
print(f"walker thread: {walker}")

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

# ---- per-thread structures
bythr = collections.defaultdict(list)
for e in ev: bythr[e[1]].append(e)
for lst in bythr.values(): lst.sort(key=lambda e: e[2])
seqidx = {tid: [e[2] for e in lst] for tid, lst in bythr.items()}
thr_q = {tid: [e[0] for e in lst] for tid, lst in bythr.items()}

def cyc_at(tid, t):
    """The thread's CPU cycle count at time t, interpolated between its own events."""
    qs, lst = thr_q[tid], bythr[tid]
    i = bisect.bisect_right(qs, t)
    if i == 0: return lst[0][7]
    if i >= len(qs): return lst[-1][7]
    a_, b_ = lst[i - 1], lst[i]
    if b_[0] == a_[0]: return a_[7]
    return a_[7] + (b_[7] - a_[7]) * (t - a_[0]) / (b_[0] - a_[0])

def cpu_ticks(tid, t0, t1):
    """CPU used by the thread over [t0, t1], in QPC ticks."""
    if not has_cpu or tid is None or t1 <= t0: return 0.0
    return max(0.0, (cyc_at(tid, t1) - cyc_at(tid, t0)) / tsc * hz)
tid_of = {}
for tid in bythr: tid_of.setdefault(nm(tid), tid)

def enclosing_run(tid, seq):
    """The 'l' event of the lane run open on this thread at this event (by the thread's own order)."""
    lst = bythr[tid]; i = bisect.bisect_right(seqidx[tid], seq) - 1
    for b in range(i, -1, -1):
        if lst[b][3] == "L": return None
        if lst[b][3] == "l": return lst[b]
    return None

D_map, D_dup = {}, set()
for e in ev:
    if e[3] == "D":
        if (e[4], e[5]) in D_map: D_dup.add((e[4], e[5]))
        else: D_map[(e[4], e[5])] = e
rel = collections.defaultdict(list)      # wid -> [(t, kind, tid, seq)]
for e in ev:
    if e[3] == "K" and e[5] > 0: rel[e[4]].append((e[0], "K", e[1], e[2]))
    elif e[3] == "r" and (e[5] & 0xFF) > (e[5] >> 8): rel[e[4]].append((e[0], "r", e[1], e[2]))
for w in rel: rel[w].sort()
relt = {w: [x[0] for x in v] for w, v in rel.items()}

blocks = collections.defaultdict(list)   # thread name -> [(start, end, label)]
for e in ev:
    if e[3] in "YH":
        lab = f"syscall {e[4]}" if e[3] == "Y" else f"HLE {e[4]:08X}"
        blocks[nm(e[1])].append((e[0] - int(e[6] * hz / 1e6), e[0], lab))
for t in blocks: blocks[t].sort()

# ---- attribution
acc = collections.Counter()      # path tuple -> qpc ticks (all cycles)
acc_late = collections.Counter()
cpu = collections.Counter()      # path tuple -> CPU of the path's thread, in qpc ticks
cpu_late = collections.Counter()
cur_acc = cur_cpu = None
stats = collections.Counter()

def leaf(path, t0, t1, tid=None, cpu_override=None):
    if t1 > t0:
        cur_acc[tuple(path)] += t1 - t0
        cur_cpu[tuple(path)] += cpu_override if cpu_override is not None else cpu_ticks(tid, t0, t1)

def attr_ppu(path, thread, t0, t1):
    """A PPU thread over [t0, t1]: its blocking calls (union, labelled by the outermost) and the rest."""
    if t1 <= t0: return
    spans = [(max(s, t0), min(e, t1), lab) for s, e, lab in blocks.get(thread, []) if e > t0 and s < t1]
    tid = tid_of.get(thread)
    t = t0
    for s, e, lab in spans:
        if e <= t: continue
        s = max(s, t)
        leaf(path + [f"{thread} running"], t, s, tid)
        leaf(path + [f"{thread} blocked: {lab}"], s, e, tid)
        t = e
    leaf(path + [f"{thread} running"], t, t1, tid)

def attr_run(path, run, t0, t1, depth):
    """The workload whose lane run 'run' ('l' event) produced what ended a wait over [t0, t1]."""
    if t1 <= t0: return
    wid, pas, ts, rtid = run[4] >> 8, run[5], run[0], run[1]
    if ts <= t0:
        leaf(path + ["lane running"], t0, t1, rtid); return
    leaf(path + ["lane running"], ts, t1, rtid)
    if (wid, pas) in D_dup: stats["duplicate dispatch number"] += 1
    D = D_map.get((wid, pas))
    if D is None:
        stats["no dispatch event for a run"] += 1; leaf(path + ["before the lane run (no dispatch)"], t0, ts); return
    td = D[0]
    if td <= t0:
        leaf(path + ["dispatched, lane not started"], t0, ts); return
    leaf(path + ["lane start after dispatch"], td, ts)
    i = bisect.bisect_right(relt.get(wid, []), td) - 1
    if i < 0:
        stats["no ready event before a dispatch"] += 1; leaf(path + ["before dispatch (no ready event)"], t0, td); return
    tr, kind, rtid, rseq = rel[wid][i]
    if tr <= t0:
        leaf(path + ["ready, not dispatched"], t0, td); return
    leaf(path + ["release -> dispatch"], tr, td)
    if depth <= 0:
        leaf(path + ["before the release (depth limit)"], t0, tr); return
    if kind == "K":
        attr_ppu(path + [f"released by {nm(rtid)}"], nm(rtid), t0, tr); return
    r2 = enclosing_run(rtid, rseq)
    if r2 is None:
        stats["SPU release outside a lane run"] += 1; leaf(path + ["released by SPU (no lane run)"], t0, tr); return
    attr_run(path + [f"released by w{r2[4] >> 8}"], r2, t0, tr, depth - 1)

# walker events, parks and covering PUTs
W = bythr[next(t for t in bythr if nm(t) == walker)]
U = sorted(e[0] for e in ev if e[3] == "U" and e[4] == 0)
wake = {}
for tid, lst in bythr.items():
    for j, e in enumerate(lst):
        if e[3] == "w":
            x = lst[j + 1] if j + 1 < len(lst) and lst[j + 1][3] == "x" else None
            run = enclosing_run(tid, e[2])
            if e[6] not in wake or wake[e[6]][0][0] > e[0]: wake[e[6]] = (e, x, run, tid)
us = [i for i, e in enumerate(W) if e[3] == "u" and e[4] == 0]
cycles = []
selected = []
park_ms = collections.Counter()
if a.w4:
    from w4_capacity import measure, park_times
for k in range(len(us) - 1):
    i0, i1 = us[k], us[k + 1]
    tu, tn = W[i0][0], W[i1][0]
    if a.window and not a.window[0] <= (tu - W[us[0]][0]) / hz < a.window[1]:
        continue
    seg = W[i0:i1]
    firstI = next((e for e in seg[1:] if e[3] == "I"), None)
    if not firstI: stats["cycle without a walker wake"] += 1; continue
    if a.w4:
        park_ms.update(park_times(seg, firstI, wake, a.main_ring, hz))
    cur_acc = collections.Counter(); cur_cpu = collections.Counter()
    covered = 0; wtid = W[i0][1]
    wait_cpu = 0.0
    # 1. the start wait
    jU = bisect.bisect_left(U, tu)
    tU = U[jU] if jU < len(U) and U[jU] < firstI[0] else None
    base = ["walker waits: new commands"]
    if tU is None:
        stats["start wait without a delivery"] += 1; attr_ppu(base, "gFKsE", tu, firstI[0])
    else:
        leaf(base + ["user command delivery"], tu, tU)
        wk = next((b for b in blocks.get("gFKsE", []) if b[0] <= tU <= b[1]), None)
        tw = min(wk[1], firstI[0]) if wk else tU
        if not wk: stats["no gFKsE call spanning the delivery"] += 1
        leaf(base + ["gFKsE wake"], tU, tw)
        attr_ppu(base, "gFKsE", tw, firstI[0])
    covered += firstI[0] - tu; wait_cpu += cpu_ticks(wtid, tu, firstI[0])
    # 2. idle waits after the first wake
    open_i = last_k = None
    for e in seg[1:]:
        if e[3] == "k": last_k = e
        elif e[3] == "i": open_i = e
        elif e[3] == "I" and open_i is not None:
            if e is not firstI:
                t0, t1 = open_i[0], e[0]; covered += t1 - t0; wait_cpu += cpu_ticks(wtid, t0, t1)
                if open_i[4] < a.main_ring:
                    attr_ppu(["walker waits: main ring"], "gFKsE", t0, t1)
                elif last_k is None or last_k[4] != open_i[4]:
                    leaf(["walker waits: SPU ring", "no park (unattributed)"], t0, t1)
                else:
                    w = wake.get(last_k[6] >> 2)
                    if not w or w[0][0] > t1:
                        leaf(["walker waits: SPU ring", "no covering PUT (unattributed)"], t0, t1)
                    elif w[2] is None:
                        leaf(["walker waits: SPU ring", "PUT outside a lane run"], t0, t1)
                    else:
                        img = w[1][4] if w[1] else -1
                        tag = f"PUT by w{w[2][4] >> 8} {imgname.get(img, f'img{img}')}"
                        attr_run(["walker waits: SPU ring", tag], w[2], t0, t1, a.depth)
            open_i = None
    # 3. submit waits
    S = {e[4]: e for e in seg if e[3] == "S"}
    for s0, s1, lab in ((0, 1, "replay thread"), (1, 2, "GPU fence")):
        if s0 in S and s1 in S:
            leaf([f"walker waits: {lab}"], S[s0][0], S[s1][0], wtid)
            covered += S[s1][0] - S[s0][0]; wait_cpu += cpu_ticks(wtid, S[s0][0], S[s1][0])
    busy = (tn - tu) - covered
    if busy < 0: stats["cycles whose waits overlap (busy < 0)"] += 1
    leaf(["walker busy (own work)"], 0, max(0, busy), None,
         max(0.0, cpu_ticks(wtid, tu, tn) - wait_cpu) if has_cpu else 0.0)
    late = ms(tn - tu) > a.late
    for p_, v in cur_acc.items():
        acc[p_] += v; cpu[p_] += cur_cpu[p_]
        if late: acc_late[p_] += v; cpu_late[p_] += cur_cpu[p_]
    cycles.append((ms(tn - tu), late, ms(sum(cur_acc.values()))))
    selected.append((tu, tn))

n = len(cycles); nl = sum(1 for c in cycles if c[1])
if not n: sys.exit("no complete walker cycles")
mean_cyc = statistics.mean(c[0] for c in cycles)
print(f"{n} frames (walker cycles), mean {mean_cyc:.2f} ms = {1000 / mean_cyc:.1f} per s; "
      f"{nl} over {a.late} ms; attributed {statistics.mean(c[2] for c in cycles):.2f} ms per frame")
print("limits: 'lane running' includes in-lane job polling and SPU-side waits; the release before a dispatch is the "
      "latest ready event (a candidate association); PPU calls under 20 us count as running; all wall time.")

def table(title, d, c, nf, top):
    tot = sum(d.values())
    print(f"\n{title} (ms per frame, share of frame time" + (", CPU of that thread, off CPU)" if has_cpu else ")"))
    for p_, v in sorted(d.items(), key=lambda x: -x[1])[:top]:
        cc = (f"  {ms(c[p_]) / nf:7.3f} {ms(v - c[p_]) / nf:7.3f}" if has_cpu else "")
        print(f"  {ms(v) / nf:7.3f}  {100.0 * v / tot:5.1f}%{cc}  " + " > ".join(p_))
    rest = sorted(d.items(), key=lambda x: -x[1])[top:]
    if rest: print(f"  {ms(sum(v for _, v in rest)) / nf:7.3f}  {100.0 * sum(v for _, v in rest) / tot:5.1f}%  ({len(rest)} more paths)")

def resource(p_):
    """What would have to get faster: the last element that names an actor."""
    last = p_[-1]
    if last == "lane running":
        w = next((x for x in reversed(p_[:-1]) if x.startswith(("released by w", "PUT by w"))), "")
        m = re.search(r"w(\d+)", w); return (f"SPU w{m.group(1)} lane running" if m else "SPU lane running",)
    if last.startswith(("lane start", "dispatched, lane", "release -> dispatch", "ready, not dispatched", "before")):
        w = next((x for x in reversed(p_[:-1]) if x.startswith(("released by w", "PUT by w"))), "")
        m = re.search(r"w(\d+)", w)
        return (f"SPURS scheduling ({'w' + m.group(1) if m else '?'}: {last.split(' (')[0]})",)
    if " blocked: " in last: return (last,)
    if last.endswith(" running"): return (f"PPU {last}",)
    return tuple(p_)

res, res_late, rc, rcl = (collections.Counter() for _ in range(4))
for p_, v in acc.items(): res[resource(p_)] += v; rc[resource(p_)] += cpu[p_]
for p_, v in acc_late.items(): res_late[resource(p_)] += v; rcl[resource(p_)] += cpu_late[p_]
table("by resource: what the frame was waiting on", res, rc, n, 30)
if nl: table(f"late frames only (> {a.late} ms, {nl})", res_late, rcl, nl, 20)
table("full attribution paths", acc, cpu, n, a.paths)
if stats:
    print("\nmatching notes: " + ", ".join(f"{k} {v}" for k, v in stats.most_common()))
extra = {}
if a.window:
    extra["window_s"] = a.window
    print(f"cycle starts in [{a.window[0]}, {a.window[1]}) seconds from the first walker u(0)")
if a.w4:
    if len({e[1] for e in ev if e[3] == "u" and e[4] == 0}) != 1 or stats["cycle without a walker wake"]:
        sys.exit("W4 capacity needs one walker with complete wake events")
    extra["w4"] = measure(bythr.values(), selected, hz, tsc)
    extra["w4"]["park_ms"] = {k: v / n for k, v in park_ms.items()}
    print("W4 per selected cycle:", json.dumps(extra["w4"], indent=2))
    print("W4 slot time = CPU + off CPU inside runs + outside runs. Occupancy counts open runs, "
          "including polling. Prior same-address waits are candidate retries only.")
if a.json:
    json.dump({**extra, "frames": n, "late": nl, "mean_ms": mean_cyc,
               "resource_ms": {" > ".join(k): ms(v) / n for k, v in res.items()},
               "resource_cpu_ms": {" > ".join(k): ms(v) / n for k, v in rc.items()} if has_cpu else {},
               "path_ms": {" > ".join(k): ms(v) / n for k, v in acc.items()},
               "notes": dict(stats)}, open(a.json, "w"), indent=1)
