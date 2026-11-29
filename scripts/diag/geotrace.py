"""Read a GT5P_GEOTRACE file (src/gt5p_geotrace.cpp) and map SPU job output to draws.

    python scripts/diag/geotrace.py <trace.bin> [--car-image N] [--top N]

For each draw the FIFO walker recorded (D/A), finds the latest SPU DMA put (P) before
it that wrote (a) the FIFO bytes holding the draw command, (b) its index array, (c) its
first vertex array, and so which SPU context, body image and put site produced each.
A put is tied to the latest car batch entry ('B', from the 0xAB00 hook) on the same SPU
context before it, giving many-to-many links between batches and draws. Reports counts
and distributions; no one-to-one mapping is assumed.
"""
import argparse
import bisect
import collections
import struct
import sys

ap = argparse.ArgumentParser()
ap.add_argument("trace")
ap.add_argument("--top", type=int, default=12)
ap.add_argument("--car-image", type=int, default=-1, help="image id of b0196FF40 (default: the one its B events carry)")
a = ap.parse_args()

raw = open(a.trace, "rb").read()
if raw[:8] != b"GEOTRC1\0":
    sys.exit("not a geotrace file")
n, dropped, hz_lo, hz_hi = struct.unpack_from("<4I", raw, 8)
hz = hz_lo | (hz_hi << 32)
REC = struct.Struct("<QIBBHIIIII")
off = 24
ev = [REC.unpack_from(raw, off + i * REC.size) for i in range(n)]
off += n * REC.size
iomap = {}
if raw[off:off + 8] == b"IOMAP\0\0\0":
    (np_,) = struct.unpack_from("<I", raw, off + 8)
    for i in range(np_):
        p, ea = struct.unpack_from("<II", raw, off + 12 + 8 * i)
        iomap[p] = ea
def io2ea(io):
    base = iomap.get(io >> 20, 0)
    return base + (io & 0xFFFFF) if base else 0

t0 = ev[0][0] if ev else 0
def ms(q): return (q - t0) * 1000.0 / hz
kinds = collections.Counter(chr(e[2]) for e in ev)
print(f"{n} events ({dropped} dropped) over {ms(ev[-1][0]) if ev else 0:.0f} ms: " +
      ", ".join(f"{k} {v}" for k, v in sorted(kinds.items())))
flips = [e[0] for e in ev if e[2] == ord('F')]
print(f"flips: {len(flips)}")

car_img = a.car_image
if car_img < 0:
    imgs = collections.Counter(e[4] for e in ev if e[2] == ord('B'))
    car_img = imgs.most_common(1)[0][0] if imgs else -1
print(f"car body image id: {car_img}")

# puts by 4 KB page of the bytes they wrote: (qpc, ea, end, index)
PG = 12
puts_by_page = collections.defaultdict(list)
put_img = collections.Counter()
for i, (q, th, k, _, img, A, B, C, D, ctx) in enumerate(ev):
    if k != ord('P') or not B:
        continue
    put_img[img] += 1
    for p in range(A >> PG, ((A + B - 1) >> PG) + 1):
        puts_by_page[p].append((q, A, A + B, i))
for v in puts_by_page.values():
    v.sort()
print("puts by image: " + ", ".join(f"img {k}: {v}" for k, v in put_img.most_common(10)))

def producer(ea, q):
    """The latest put before q that wrote ea (index into ev), or None."""
    if not ea:
        return None
    lst = puts_by_page.get(ea >> PG)
    if not lst:
        return None
    j = bisect.bisect_left(lst, (q, 0, 0, 0)) - 1
    while j >= 0:
        pq, s, e, i = lst[j]
        if s <= ea < e:
            return i
        j -= 1
    return None

# the latest car batch entry on each SPU context, by time
batches_by_ctx = collections.defaultdict(list)
for i, e in enumerate(ev):
    if e[2] == ord('B'):
        batches_by_ctx[e[9]].append((e[0], i))
kept_after = {}
for i, e in enumerate(ev):
    if e[2] == ord('K'):
        lst = batches_by_ctx.get(e[9], [])
        j = bisect.bisect_left(lst, (e[0], 0)) - 1
        if j >= 0:
            kept_after[lst[j][1]] = e[6]
def batch_of(pi):
    e = ev[pi]
    lst = batches_by_ctx.get(e[9])
    if not lst:
        return None
    j = bisect.bisect_left(lst, (e[0], 0)) - 1
    return lst[j][1] if j >= 0 else None

draws = [i for i, e in enumerate(ev) if e[2] in (ord('D'), ord('A'))]
stats = collections.Counter()
cmd_sites = collections.Counter(); idx_sites = collections.Counter(); vtx_sites = collections.Counter()
cmd_img = collections.Counter(); idx_img = collections.Counter(); vtx_img = collections.Counter()
draw_batches = collections.Counter(); batch_draws = collections.defaultdict(set)
lag_cmd = []; lag_idx = []
same_ctx = collections.Counter()
for di in draws:
    q, th, k, _, img, A, B, C, D, ctx = ev[di]
    v = ev[di + 1] if di + 1 < n and ev[di + 1][2] == ord('V') else None
    fea = io2ea(A)
    pc = producer(fea, q)
    pi = producer(B, q) if k == ord('D') else None
    pv = producer(v[5], q) if v else None
    stats["draws"] += 1
    stats["indexed" if k == ord('D') else "arrays"] += 1
    if pc is not None:
        stats["command bytes from an SPU put"] += 1
        cmd_img[ev[pc][4]] += 1; cmd_sites[(ev[pc][4], ev[pc][8] & 0x3FFFF)] += 1
        lag_cmd.append(ms(q) - ms(ev[pc][0]))
    if pi is not None:
        stats["indices from an SPU put"] += 1
        idx_img[ev[pi][4]] += 1; idx_sites[(ev[pi][4], ev[pi][8] & 0x3FFFF)] += 1
        lag_idx.append(ms(q) - ms(ev[pi][0]))
    if pv is not None:
        stats["vertices from an SPU put"] += 1
        vtx_img[ev[pv][4]] += 1; vtx_sites[(ev[pv][4], ev[pv][8] & 0x3FFFF)] += 1
    if pc is not None and pi is not None:
        same_ctx["command and index puts on the same SPU context" if ev[pc][9] == ev[pi][9] else "different contexts"] += 1
    bs = set()
    for p in (pc, pi, pv):
        if p is not None and ev[p][4] == car_img:
            b = batch_of(p)
            if b is not None:
                bs.add(b)
    draw_batches[len(bs)] += 1
    for b in bs:
        batch_draws[b].add(di)

print("\ndraws:")
for k2 in ("draws", "indexed", "arrays", "command bytes from an SPU put", "indices from an SPU put", "vertices from an SPU put"):
    print(f"  {k2}: {stats[k2]}")
for k2, v2 in same_ctx.items():
    print(f"  {k2}: {v2}")
def show(title, c):
    print(f"\n{title}:")
    for k2, v2 in c.most_common(a.top):
        print(f"  {k2}: {v2}")
show("command-writing puts by image", cmd_img)
show("command-writing put sites (image, LS pc)", cmd_sites)
show("index-writing puts by image", idx_img)
show("index-writing put sites (image, LS pc)", idx_sites)
show("vertex-writing puts by image", vtx_img)
show("vertex-writing put sites (image, LS pc)", vtx_sites)
print("\ncar batches linked per draw (via its command, index or vertex put): " +
      ", ".join(f"{k2}: {v2}" for k2, v2 in sorted(draw_batches.items())))
nb = sum(len(v2) for v2 in batches_by_ctx.values())
linked = len(batch_draws)
dpb = collections.Counter(len(s) for s in batch_draws.values())
print(f"car batches: {nb} entries; {linked} linked to at least one draw; draws per linked batch: " +
      ", ".join(f"{k2}: {v2}" for k2, v2 in sorted(dpb.items())[:12]))
kept0 = sum(1 for b, kk in kept_after.items() if kk == 0)
print(f"batches with a kept count: {len(kept_after)}, of which kept nothing: {kept0}; "
      f"unlinked batches with kept > 0: {sum(1 for b, kk in kept_after.items() if kk and b not in batch_draws)}")
def pct(v, p):
    v = sorted(v)
    return v[min(len(v) - 1, int(p * len(v)))] if v else 0
print(f"put -> draw lag ms, commands: median {pct(lag_cmd, .5):.2f} p90 {pct(lag_cmd, .9):.2f}; "
      f"indices: median {pct(lag_idx, .5):.2f} p90 {pct(lag_idx, .9):.2f}")
