"""What one SPURS workload's passes wait for, from a PS3_TIMELINE dump.

    python scripts/diag/tl_wid.py <timeline.csv> <run.err> [--wid 4] [--min-pass-us 2000]

For each pass of the workload (D dispatch .. E end) longer than --min-pass-us: its wall
time; each lane's run time inside it (L events: duration, recorded at the run's end) and
so the lanes' busy share; gaps where a lane had left and later rejoined (j) inside the
pass, and the kicks (K) or SPU ready-count writes (r) that preceded each rejoin; then what
started the pass: the kick before its dispatch, which thread made it, and how long before;
and where the pass sits in the frame (the user command U and the flip prepare F).
Thread names come from the run's log ([THREAD n] / [hostthread] / sys_ppu_thread_create).
"""
import argparse, bisect, collections, re, statistics

ap = argparse.ArgumentParser()
ap.add_argument("csv"); ap.add_argument("log")
ap.add_argument("--wid", type=int, default=4)
ap.add_argument("--min-pass-us", type=int, default=2000)
a = ap.parse_args()

names, gname = {}, {}
for l in open(a.log, errors="replace"):
    m = re.search(r"\[THREAD (\d+)\].*hosttid=(\d+)", l)
    if m: names[int(m.group(2))] = "g" + m.group(1)
    m = re.search(r"\[hostthread\] (\S+) hosttid=(\d+)", l)
    if m: names[int(m.group(2))] = m.group(1)
    m = re.search(r'sys_ppu_thread_create tid=(\d+) name="([^"]*)"', l)
    if m: gname["g" + m.group(1)] = m.group(2)
for l in open(a.csv, errors="replace"):
    m = re.match(r"#thread (\d+) (.*)", l)
    if m and int(m.group(1)) not in names and m.group(2).strip() != "?":
        names[int(m.group(1))] = m.group(2).strip()
def who(t):
    n = names.get(t, f"t{t}")
    return gname.get(n, n)

ev = []
for l in open(a.csv, errors="replace"):
    if l.startswith("#"): continue
    us, tid, k, x, y = l.strip().split(",")
    ev.append((int(us), int(tid), k, int(x), int(y)))
ev.sort()
W = a.wid
times = [e[0] for e in ev]
def last_before(t, pred, limit=200000):
    i = bisect.bisect_left(times, t) - 1
    while i >= 0 and t - ev[i][0] <= limit:
        if pred(ev[i]): return ev[i]
        i -= 1
    return None

passes = []
open_d = None
for e in ev:
    if e[2] == "D" and e[3] == W: open_d = e
    elif e[2] == "E" and e[3] == W and open_d:
        passes.append((open_d, e)); open_d = None
long_ = [(d, e) for d, e in passes if e[0] - d[0] >= a.min_pass_us]
print(f"wid{W}: {len(passes)} passes, {len(long_)} of at least {a.min_pass_us} us")

walls, busy_share, gap_tot, pre_kick = [], [], [], []
kicker = collections.Counter(); rejoin_by = collections.Counter(); in_frame = []
us_list = [e[0] for e in ev if e[2] == "U"]; fl = [e[0] for e in ev if e[2] == "F" and e[4] == 0]
for d, e in long_:
    t0, t1 = d[0], e[0]
    wall = t1 - t0; walls.append(wall)
    runs = collections.defaultdict(list)            # lane -> [(start, end)]
    for x in ev[bisect.bisect_left(times, t0):bisect.bisect_right(times, t1 + 50)]:
        if x[2] == "L" and (x[3] >> 8) == W and x[4] < 10_000_000:
            s = max(t0, x[0] - x[4]); runs[x[3] & 255].append((s, min(x[0], t1)))
    lane_busy = {ln: sum(b - s for s, b in r) for ln, r in runs.items()}
    if lane_busy:
        busy_share.append(statistics.mean(lane_busy.values()) / wall)
    # gaps inside the pass, per lane, and what preceded the rejoin
    g = 0
    for ln, r in runs.items():
        r.sort()
        for (s0, e0), (s1, e1) in zip(r, r[1:]):
            if s1 - e0 < 20: continue
            g += s1 - e0
            k = last_before(s1, lambda z: (z[2] == "K" and z[3] == W) or (z[2] == "r" and z[3] == W), s1 - e0 + 1)
            rejoin_by[(k[2], who(k[1])) if k else ("none", "")] += 1
    gap_tot.append(g / max(1, len(runs)))
    k = last_before(t0, lambda z: z[2] == "K" and z[3] == W)
    if k:
        pre_kick.append(t0 - k[0]); kicker[who(k[1])] += 1
    u = last_before(t0, lambda z: z[2] == "U", 60000)
    f = last_before(t0, lambda z: z[2] == "F" and z[4] == 0, 60000)
    nu = next((x for x in us_list if x > t0), None)
    in_frame.append((t0 - u[0] if u else None, t0 - f[0] if f else None, (nu - t1) if nu else None))

def st(v):
    v = [x for x in v if x is not None]
    if not v: return "n/a"
    v = sorted(v)
    return f"median {v[len(v) // 2]:.0f}, p10 {v[len(v) // 10]:.0f}, p90 {v[9 * len(v) // 10]:.0f} (n={len(v)})"
print(f"pass wall us: {st(walls)}")
print(f"lane busy share of the pass (mean over lanes): {st([100 * x for x in busy_share])} %")
print(f"per-lane time out of the pass between its runs, us: {st(gap_tot)}")
print("what preceded a lane's rejoin inside a pass: " + ", ".join(f"{k}: {v}" for k, v in rejoin_by.most_common(8)))
print(f"kick before dispatch, us before: {st(pre_kick)}; kicked by: " + ", ".join(f"{k}: {v}" for k, v in kicker.most_common(5)))
print(f"dispatch after the last user command U, us: {st([x[0] for x in in_frame])}")
print(f"dispatch after the last flip prepare, us: {st([x[1] for x in in_frame])}")
print(f"pass end to the next user command U, us: {st([x[2] for x in in_frame])}")

# The frame chain around each long pass: the user command U before it, the kicking
# thread's wake from its wait after U (the end of its first blocking syscall Y after U),
# the event that released the pass (the last kick K or SPU ready write r on this workload
# before its dispatch, and its thread), the pass, and the next U.
trig = collections.Counter(); seg = collections.defaultdict(list)
main = kicker.most_common(1)[0][0] if kicker else None
for d, e in long_:
    t0, t1 = d[0], e[0]
    u = last_before(t0, lambda z: z[2] == "U", 80000)
    r = last_before(t0, lambda z: (z[2] == "K" or z[2] == "r") and z[3] == W, 80000)
    nu = next((x for x in us_list if x > t1), None)
    if not u or not r or not nu: continue
    wake = next((z for z in ev[bisect.bisect_left(times, u[0]):bisect.bisect_left(times, t0)]
                 if z[2] == "Y" and who(z[1]) == main), None)
    trig[(r[2], who(r[1]), f"wid{next((x[3] >> 8 for x in ev[bisect.bisect_left(times, r[0]) - 2000:bisect.bisect_left(times, r[0])][::-1] if x[1] == r[1] and x[2] == 'L'), -1)}" if r[2] == "r" else "")] += 1
    if wake:
        seg["U -> main thread wakes"].append(wake[0] - u[0])
        seg["main wakes -> pass released"].append(r[0] - wake[0])
        # inside the build phase: the main thread's recorded blocking (Y/H over 100 us),
        # and each other workload's lane run time that overlaps it
        b0, b1 = wake[0], r[0]
        blk = 0; wl = collections.Counter(); busy_any = []
        for z in ev[bisect.bisect_left(times, b0):bisect.bisect_right(times, b1 + 200000)]:
            if z[2] in ("Y", "H") and who(z[1]) == main and z[0] - z[4] < b1 and z[0] > b0:
                blk += min(z[0], b1) - max(z[0] - z[4], b0)
            if z[2] == "L" and z[4] < 10_000_000:
                s, en = z[0] - z[4], z[0]
                o = min(en, b1) - max(s, b0)
                if o > 0:
                    wl[z[3] >> 8] += o; busy_any.append((max(s, b0), min(en, b1)))
        seg["build: main thread blocked (Y/H > 100 us)"].append(blk)
        for w_, v in wl.items():
            seg[f"build: wid{w_} lane time"].append(v)
        busy_any.sort(); cov = 0; cur = None
        for s, en in busy_any:
            if cur is None or s > cur[1]: cov += (cur[1] - cur[0]) if cur else 0; cur = [s, en]
            else: cur[1] = max(cur[1], en)
        cov += (cur[1] - cur[0]) if cur else 0
        seg["build: time with any SPU lane running"].append(cov)
    seg["released -> dispatch"].append(t0 - r[0])
    seg["pass"].append(t1 - t0)
    seg["pass end -> next U"].append(nu - t1)
    seg["U -> next U (frame)"].append(nu - u[0])
print(f"\nframe chain around long passes (main thread = {main}):")
print("  released by: " + ", ".join(f"{k}: {v}" for k, v in trig.most_common(6)))
for k, v in seg.items():
    print(f"  {k}: {st(v)}")
