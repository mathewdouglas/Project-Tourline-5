"""Read an extprof capture against the build's map.
  python scripts/diag/extprof.py OUT.txt BUILD.map FRAMES [--top N] [--thread NAME] [--raw REGEX]
A sample that finds its thread inside a system call says where it stopped, not where its cycles went, so
those are left out and each thread's exact cycles are shared over the samples that found it running (its
kernel time is spread the same way). --waits keeps them, with the cycles since the look before.
Prints Mcycles a frame by thread, by class of work and by function. --raw lists the hottest addresses in
functions that match. --under EXE (a capture made with THREADS): for each lifted SPU image, the support code
that ran for it, found by the nearest return address into lifted code. Classes for lifted SPU code come from its symbol names (gt5p_<image>_spu_func_<addr>)."""
import argparse, bisect, collections, re
a = argparse.ArgumentParser(); a.add_argument("out"); a.add_argument("map"); a.add_argument("frames", type=float)
a.add_argument("--top", type=int, default=60); a.add_argument("--thread"); a.add_argument("--raw"); a.add_argument("--waits", action="store_true", help="keep samples of threads found waiting"); a.add_argument("--under", metavar="EXE")
a = a.parse_args()
syms = {}
for l in open(a.map, errors="replace"):
    m = re.match(r"\s*([0-9a-f]{4}):[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s*(.*)", l)
    if m and int(m[3], 16) >= 0x140001000: syms.setdefault(int(m[3], 16) - 0x140000000, (m[2], m[4].split()[-1] if m[4].split() else ""))
ad = sorted(syms)
def name(rva):
    i = bisect.bisect_right(ad, rva) - 1
    return syms[ad[i]] if i >= 0 else ("?", "")
def cls(n, o):
    m = re.match(r"(?:gt5p_)?(?:audio_)?([bj][0-9A-F]{8}|wwsjob|wwstask)_?.*(?:spu_func|w6reg|region)", n)
    if m: return "spu:" + m[1]
    if "spu_func" in n: return "spu:" + n.split("_spu_func")[0]
    if re.match(r"\??func_[0-9A-F]{8}", n) or "ppu_recomp" in o: return "ppu lifted"
    if re.match(r"gt5p_(w4|cull|skin|native_w4|carbatch)", n) or "native_w4" in o or "native_cull" in o: return "spu native W4"
    if "audio_native" in o or "native_mixer" in o or "native_j" in o: return "spu native audio"
    if "native_eiger" in o or "native_scene" in o: return "spu native other"
    if re.match(r"spu_|spurs|sn_", n) or re.search(r"spu_|spurs|cellSpurs", o): return "spu runtime"
    if re.search(r"rsx_|cellGcm|gcm", o + n): return "rsx host"
    return "other: " + o.split(":")[-1]
th, S, tot = {}, [], 0
for l in open(a.out):
    f = l.rstrip("\n").split(",")
    if f[0] == "T": th[f[1]] = f[2] or "-"
    elif f[0] == "P": print(f"{f[1]} s, {int(f[3])} samples, {int(f[2])/1e6/a.frames:.1f} Mcycles a frame")
    elif f[0] == "S": S.append((f[1], int(f[2], 16), int(f[3], 16), f[4], int(f[5]), int(f[6])))
if not a.waits:
    total, run = collections.Counter(), collections.Counter()
    for x in S: total[x[0]] += x[4]
    # A system call stub: 32 bytes, its return address at +0x14 (ntdll, win32u).
    live = [x for x in S if not (x[3].lower() in ("ntdll.dll", "win32u.dll") and x[1] % 32 in (0x14, 4) and x[1] > 0x100000 - 0x100000 * (x[3][0] == "w"))]
    for x in live: run[x[0]] += x[5]
    S = [x[:4] + (x[5] * total[x[0]] / run[x[0]],) for x in live]
else: S = [x[:5] for x in S]
bt, bc, bf, raw = (collections.Counter() for _ in range(4)); per = collections.defaultdict(collections.Counter)
for tid, rva, cal, mod, cy in S:
    t = th.get(tid, "-")
    if a.thread and not re.search(a.thread, t): continue
    bt[t] += cy; exe = mod.lower().startswith("gt5")
    n, o = name(rva if exe else cal) if (exe or cal) else ("?", "")
    k = cls(n, o); fn = n if exe else f"{mod} < {n}"
    if not exe: k = f"{mod.split('.')[0]} < {k}" if not k.startswith("other") else mod
    bc[k] += cy; bf[(k, fn)] += cy; per[t][k] += cy; tot += cy
    if a.raw and re.search(a.raw, n): raw[(n, rva if exe else cal)] += cy
u = 1e6 * a.frames
print("\nthreads"); [print(f"  {c/u:7.2f} {100*c/tot:5.1f}%  {t:18s} " + ", ".join(f"{k} {x/u:.2f}" for k, x in per[t].most_common(5))) for t, c in bt.most_common(25)]
print("\nclasses"); [print(f"  {c/u:7.2f} {100*c/tot:5.1f}%  {k}") for k, c in bc.most_common(40)]
print("\nfunctions"); [print(f"  {c/u:7.2f} {100*c/tot:5.1f}%  {k:28s} {f}") for (k, f), c in bf.most_common(a.top)]
if a.raw: print("\naddresses"); [print(f"  {c/u:7.3f}  {n}+0x{r-ad[bisect.bisect_right(ad,r)-1]:x}  rva {r:x}") for (n, r), c in raw.most_common(a.top)]
if a.under:
    # Only what follows a call instruction is a return address; the rest is old stack contents.
    import struct
    x = open(a.under, "rb").read(); pe = struct.unpack_from("<I", x, 0x3C)[0]; ns, so = struct.unpack_from("<H", x, pe + 6)[0], struct.unpack_from("<H", x, pe + 20)[0]
    sec = [struct.unpack_from("<IIII", x, pe + 24 + so + 40 * i + 8) for i in range(ns)]
    def after_call(r):
        for vs, va, rs, ro in sec:
            if va <= r < va + rs:
                b = x[r - va + ro - 7:r - va + ro]
                return len(b) == 7 and (b[2] == 0xE8 or any(b[7 - k] == 0xFF and b[8 - k] >> 3 & 7 == 2 for k in (2, 3, 4, 6, 7)))
        return False
    ok, im, fn2, n2 = {}, collections.Counter(), collections.defaultdict(collections.Counter), collections.Counter()
    for l in open(a.out):
        if not l.startswith("D,"): continue
        f = l.rstrip("\n").split(","); r = int(f[2], 16); exe = f[3].lower().startswith("gt5")
        if f[3].lower() in ("ntdll.dll", "win32u.dll") and r % 32 in (0x14, 4): continue
        ch = ([r] if exe else []) + [int(q, 16) for q in f[4:]]; top, who, first = None, "none", exe
        for q in ch:
            if not first:
                if q not in ok: ok[q] = after_call(q)
                if not ok[q]: continue
            n, o = name(q if first else q - 1); first = False
            if top is None: top = n if exe else f"{f[3]} < {n}"
            k = cls(n, o)
            if k.startswith(("spu:", "spu native")): who = k; break
        im[who] += 1; fn2[who][top or f[3]] += 1; n2[top] += 1
    t = sum(im.values()); share = sum(c for th_, c in bt.items() if th_.startswith("spurs-lane")) / u / t if t else 0
    print("\nsupport code by the job it ran for (Mcycles a frame on the job threads)")
    for k, c in im.most_common(16):
        own = sum(y for g, y in fn2[k].items() if cls(g, "") == k)
        print(f"  {c*share:7.2f}  {k:18s} own code {own*share:6.2f}   " + ", ".join(f"{g} {y*share:.2f}" for g, y in fn2[k].most_common(40) if cls(g, "") != k and y * share > .06))
