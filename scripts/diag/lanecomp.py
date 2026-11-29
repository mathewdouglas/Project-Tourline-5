"""What SPU lane threads spend their time on, by semantic class, from GT5P_SAMPLE=<n>
per-thread tables (src/gt5p_present.cpp; use GT5P_SAMPLE_GRAIN=16).

    python scripts/diag/lanecomp.py build/gt5.map <run.err> [--rounds 14-17] [--image b0196FF40]
                                    [--regions regions.txt] [--top 25]

Per sampled thread and round the sampler records its CPU share and a fixed-rate sample
of where it was (so samples cover blocked time too; a sample in a DLL, such as the CRT
memcpy, is charged to its caller in the executable). For the threads whose busiest
samples are in the given body image (the workload's lanes), this sums samples by class:

  body:<region>   lifted code of the body, by local-store region (--regions: lines
                  "lo-hi name", hex LS addresses; else by lifted function)
  native:*        native kernels hooked into the body (gt5p_cull_*, nc_*, gt5p_carbatch*, ...)
  other image     lifted code of another SPU image (the job manager, other bodies)
  dma             spu_wrch/rdch/MFC/DMA code, including the memcpy it calls
  dispatch        drain/trampoline/indirect-branch/lookup (lifted call and return)
  lockline        lock-line, GETLLAR/PUTLLC, coherency
  sched/wait      SPURS lane pool, events, waits (the thread is idle or blocked)
  other           anything else (named)

It prints, per thread, the CPU share the sampler measured against the share of samples
outside sched/wait (the two should agree if busy samples are CPU), then the composition.
"""
import argparse, bisect, collections, re, sys

ap = argparse.ArgumentParser()
ap.add_argument("map"); ap.add_argument("log")
ap.add_argument("--rounds", default="")
ap.add_argument("--image", default="b0196FF40")
ap.add_argument("--regions", default="")
ap.add_argument("--top", type=int, default=25)
a = ap.parse_args()

syms = []
for line in open(a.map, errors="replace"):
    m = re.match(r"\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s", line)
    if m: syms.append((int(m.group(2), 16) - 0x140000000, m.group(1)))
syms.sort(); addrs = [x for x, _ in syms]
def name(rva):
    i = bisect.bisect_right(addrs, rva & ~1) - 1
    return syms[i][1] if i >= 0 else "?"

regions = []
if a.regions:
    for l in open(a.regions):
        l = l.split("#")[0].strip()
        if not l: continue
        rng, nm = l.split(None, 1); lo, hi = (int(x, 16) for x in rng.split("-"))
        regions.append((lo, hi, nm.strip()))
def region(ls):
    for lo, hi, nm in regions:
        if lo <= ls < hi: return nm
    return f"fn {ls:05X}"

def cls(nm):
    m = re.match(r"gt5p_(b[0-9A-F]{8})_spu_func_([0-9A-F]{8})", nm)
    if m:
        img, ls = m.group(1), int(m.group(2), 16)
        return f"body:{region(ls)}" if img == a.image else f"image {img}"
    if re.match(r"(gt5p_cull_|nc_|gt5p_carbatch|gt5p_rain|gt5p_spu_native|gt5p_native)", nm): return "native:" + nm
    if re.match(r"(spu_wrch|spu_rdch|mfc_|spu_dma|spu_mfc|spu_getllar_dma|spu_put|spu_get)", nm) or "memcpy" in nm or "memmove" in nm: return "dma/copy:" + nm
    if re.match(r"(spu_drain|spu_indirect|spu_lookup|spu_trampoline|spu_call|spu_ret|spu_tail|spu_ib_)", nm): return "dispatch"
    if re.search(r"(lockline|llar|putllc|coh|ef_line|atomic)", nm): return "lockline"
    if re.search(r"(spurs_pool_lane|spurs_lane|Wait|Sleep|NtWait|Rtl.*Wait|SwitchToThread|spurs_group|_wait)", nm): return "sched/wait:" + nm
    if re.match(r"(spurs_|spu_workload|spu_run|cellSpurs)", nm): return "spurs:" + nm
    return "other:" + nm

rsel = None
if a.rounds:
    lo, hi = (int(x) for x in a.rounds.split("-")); rsel = range(lo, hi + 1)
cur = None
per = collections.defaultdict(lambda: dict(samples=0, cpu=[], b=collections.Counter()))
for l in open(a.log, errors="replace"):
    if "[ps-sample]" not in l: continue
    m = re.search(r"round=(\d+) tid=(\d+) cpu=(\d+)% (\d+) samples", l)
    if m:
        r = int(m.group(1)); t = int(m.group(2))
        cur = t if (rsel is None or r in rsel) and t != 0 else None
        if cur:
            per[cur]["samples"] += int(m.group(4)); per[cur]["cpu"].append(int(m.group(3)))
        continue
    m = re.search(r"\+0x([0-9A-F]+)\s+(\d+)", l)
    if m and cur:
        per[cur]["b"][int(m.group(1), 16)] += int(m.group(2))

def summarize(t, d):
    c = collections.Counter(); fine = collections.Counter()
    for rva, n in d["b"].items():
        nm = name(rva); k = cls(nm)
        c[k.split(":")[0] if not k.startswith(("body:", "native:")) else k] += n
        fine[k] += n
    return c, fine

lanes = []
for t, d in per.items():
    tot = sum(d["b"].values())
    if not tot: continue
    c, fine = summarize(t, d)
    body = sum(v for k, v in c.items() if k.startswith("body:"))
    if body > 0.1 * tot: lanes.append((t, d, c, fine, tot))
if not lanes: sys.exit(f"no thread with >10% of its samples in {a.image}")
agg = collections.Counter(); aggf = collections.Counter(); atot = 0
for t, d, c, fine, tot in lanes:
    busy = tot - sum(v for k, v in c.items() if k.startswith("sched/wait"))
    print(f"tid {t}: CPU {sum(d['cpu'])/len(d['cpu']):.0f}% (sampler), samples {tot}, not waiting {100*busy/tot:.0f}%")
    agg.update(c); aggf.update(fine); atot += tot
print(f"\n{len(lanes)} lane threads, {atot} samples; composition (% of all samples, then % of non-wait samples):")
busy = atot - sum(v for k, v in agg.items() if k.startswith("sched/wait"))
groups = collections.Counter()
for k, v in agg.items():
    g = "body (lifted)" if k.startswith("body:") else "native kernels" if k.startswith("native:") else k
    groups[g] += v
for g, v in groups.most_common():
    print(f"  {100*v/atot:5.1f}%  {100*v/busy if not g.startswith('sched') else 0:5.1f}%  {g}")
print("\nfiner (top):")
for k, v in aggf.most_common(a.top):
    print(f"  {100*v/atot:5.1f}%  {100*v/busy:5.1f}%  {k}")
