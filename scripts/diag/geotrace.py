"""Read a GT5P_GEOTRACE file (src/gt5p_geotrace.cpp) and relate SPU job output to draws.

    python scripts/diag/geotrace.py <trace.bin> [--car-image N] [--top N] [--index-size 2|4]

What the trace can and cannot show (read this before quoting a result):

* Record order. rec() reserves an array slot before it reads QPC, so file order is not
  time order across threads. Events are sorted by (qpc, file index); within one host
  thread slot order and time order should agree, and the report counts where they do not.
* Draw/vertex pairing. The backend emits D (indexed) or A (arrays) and then V on the same
  host thread; other threads' events can land between them. Each draw is paired with the
  next V of its own thread; unpaired draws are counted.
* Provenance is by address, not by byte ownership. The command bytes are checked at the
  draw command's FIFO address only. Index ranges (index EA + first*size, count*size; the
  trace has no index type, so --index-size, default 2) are *sampled* at their start, end and
  every page boundary, reporting whether one put, several puts or no put was the last writer
  there; a later sub-page write could replace an unsampled middle, so this is sampled
  coverage, not proof that one put wrote every byte. The vertex check is one
  address (attribute 0 at the draw's base); the referenced vertex range needs the index
  values, which are not recorded. A match says the last write seen at that address came
  from that put, not that every byte the draw reads did; "no SPU put seen" in a short
  window does not prove static or PPU-written data.
* Batch links are candidates. A put is linked to the latest car batch entry (B) on the
  same SPU context before it. With buffered or delayed puts that is an assumption; the
  trace has no job, pass or generation id. The report counts puts that follow their
  candidate's kept count (K, consistent with in-order completion) and those that do not.
* Lag is time from the producing put to the draw call. It is not by itself evidence of
  whether a producer is on the frame's critical path.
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
ap.add_argument("--index-size", type=int, default=2, choices=(2, 4))
a = ap.parse_args()

raw = open(a.trace, "rb").read()
if raw[:8] != b"GEOTRC1\0":
    sys.exit("not a geotrace file")
n, dropped, hz_lo, hz_hi = struct.unpack_from("<4I", raw, 8)
hz = hz_lo | (hz_hi << 32)
REC = struct.Struct("<QIBBHIIIII")
off = 24
# (qpc, thread, kind, pad, image, a, b, c, d, ctx, seq)
ev0 = [REC.unpack_from(raw, off + i * REC.size) + (i,) for i in range(n)]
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

Q, TH, K, IMG, A, B, C, D, CTX, SEQ = 0, 1, 2, 4, 5, 6, 7, 8, 9, 10

# --- ordering ---------------------------------------------------------------------------
inv_global = sum(1 for i in range(1, n) if ev0[i][Q] < ev0[i - 1][Q])
ev = sorted(ev0, key=lambda e: (e[Q], e[SEQ]))
pos = {e[SEQ]: i for i, e in enumerate(ev)}           # file index -> sorted index
def per_key_inversions(key):
    last, bad = {}, 0
    for e in ev0:                                      # file (slot) order
        k = e[key]
        if k in last and e[Q] < last[k]:
            bad += 1
        last[k] = e[Q]
    return bad
inv_thread = per_key_inversions(TH)
inv_ctx = per_key_inversions(CTX)

t0 = ev[0][Q] if ev else 0
def ms(q): return (q - t0) * 1000.0 / hz
kinds = collections.Counter(chr(e[K]) for e in ev)
print(f"{n} events ({dropped} dropped) over {ms(ev[-1][Q]) if ev else 0:.0f} ms: " +
      ", ".join(f"{k} {v}" for k, v in sorted(kinds.items())))
print(f"ordering: {inv_global} adjacent timestamp inversions in file order (slot taken before QPC);"
      f" events sorted by (qpc, file index). In slot order, per host thread: {inv_thread} inversions,"
      f" per SPU context (non-zero ctx): {inv_ctx}")
print(f"flips: {kinds['F']}")

car_img = a.car_image
if car_img < 0:
    imgs = collections.Counter(e[IMG] for e in ev if e[K] == ord('B'))
    car_img = imgs.most_common(1)[0][0] if imgs else -1
print(f"car body image id: {car_img}")

# --- puts, indexed by 4 KB page ---------------------------------------------------------
PG = 12
puts_by_page = collections.defaultdict(list)
put_img = collections.Counter()
for i, e in enumerate(ev):
    if e[K] != ord('P') or not e[B]:
        continue
    put_img[e[IMG]] += 1
    for p in range(e[A] >> PG, ((e[A] + e[B] - 1) >> PG) + 1):
        puts_by_page[p].append((i, e[A], e[A] + e[B]))   # sorted index is time order
print("puts by image: " + ", ".join(f"img {k}: {v}" for k, v in put_img.most_common(10)))

def producer(ea, before):
    """Sorted index of the latest put before sorted index `before` that wrote ea, or None."""
    if not ea:
        return None
    lst = puts_by_page.get(ea >> PG)
    if not lst:
        return None
    j = bisect.bisect_left(lst, (before, 0, 0)) - 1
    while j >= 0:
        i, s, e = lst[j]
        if s <= ea < e:
            return i
        j -= 1
    return None

def range_cover(lo, hi, before):
    """How [lo, hi) is covered by the latest writes before `before`, sampled at the range's
    start, end and every 4 KB page boundary inside it: ('one', put) when one put is the last
    writer at every sample and covers the whole range, ('several', puts) when the samples
    have different last writers, ('partial', puts) when some samples have none, ('none',)."""
    if hi <= lo:
        return ("none",)
    pts = [lo, hi - 1] + [p << PG for p in range((lo >> PG) + 1, ((hi - 1) >> PG) + 1)]
    owners = [producer(x, before) for x in pts]
    got = {o for o in owners if o is not None}
    if not got:
        return ("none",)
    if None in owners:
        return ("partial", got)
    if len(got) == 1:
        (o,) = got
        e = ev[o]
        return ("one", o) if e[A] <= lo and hi <= e[A] + e[B] else ("several", got)
    return ("several", got)

# --- candidate batch links -------------------------------------------------------------
batches_by_ctx = collections.defaultdict(list)          # ctx -> [sorted index of B]
kept_by_batch = {}                                       # B index -> (K index, kept)
for i, e in enumerate(ev):
    if e[K] == ord('B'):
        batches_by_ctx[e[CTX]].append(i)
for i, e in enumerate(ev):
    if e[K] == ord('K'):
        lst = batches_by_ctx.get(e[CTX], [])
        j = bisect.bisect_left(lst, i) - 1
        if j >= 0 and lst[j] not in kept_by_batch:
            kept_by_batch[lst[j]] = (i, e[C])
link_kind = collections.Counter()
def batch_of(pi):
    """Candidate batch of a car put: the latest B on its context before it."""
    e = ev[pi]
    lst = batches_by_ctx.get(e[CTX])
    if not lst:
        link_kind["no batch on the context before the put"] += 1
        return None
    j = bisect.bisect_left(lst, pi) - 1
    if j < 0:
        link_kind["put before the window's first batch on its context (edge)"] += 1
        return None
    b = lst[j]
    k = kept_by_batch.get(b)
    if k is None:
        link_kind["candidate batch has no kept count (window edge or unhooked path)"] += 1
    elif k[0] < pi:
        link_kind["put after its candidate's kept count (in-order completion)"] += 1
    else:
        link_kind["put between candidate B and its K (inside the batch)"] += 1
    return b

# --- draws -----------------------------------------------------------------------------
next_v = {}                                              # draw sorted index -> V sorted index
pending = {}                                             # thread -> draw awaiting its V
unpaired_draws = 0; orphan_v = 0
for i, e in enumerate(ev):
    if e[K] in (ord('D'), ord('A')):
        if e[TH] in pending:
            unpaired_draws += 1
        pending[e[TH]] = i
    elif e[K] == ord('V'):
        d = pending.pop(e[TH], None)
        if d is None:
            orphan_v += 1
        else:
            next_v[d] = i
unpaired_draws += len(pending)

draws = [i for i, e in enumerate(ev) if e[K] in (ord('D'), ord('A'))]
stats = collections.Counter()
cmd_sites = collections.Counter(); idx_sites = collections.Counter(); vtx_sites = collections.Counter()
cmd_img = collections.Counter(); idx_img = collections.Counter(); vtx_img = collections.Counter()
idx_cover = collections.Counter()
draw_batches = collections.Counter(); batch_draws = collections.defaultdict(set)
lag_cmd = collections.defaultdict(list); lag_idx = collections.defaultdict(list)
same_ctx = collections.Counter()
for di in draws:
    e = ev[di]
    vi = next_v.get(di)
    v = ev[vi] if vi is not None else None
    pc = producer(io2ea(e[A]), di)
    pi = None
    if e[K] == ord('D') and e[B]:
        lo = e[B] + e[C] * a.index_size
        cov = range_cover(lo, lo + e[D] * a.index_size, di)
        idx_cover[(cov[0], ev[cov[1]][IMG] if cov[0] == "one" else None)] += 1
        if cov[0] == "one":
            pi = cov[1]
        elif cov[0] in ("several", "partial"):
            pi = max(cov[1])                                  # the most recent, for site stats
    pv = producer(v[A], di) if v and v[A] else None
    stats["draws"] += 1
    stats["indexed" if e[K] == ord('D') else "arrays"] += 1
    if v is None:
        stats["no V record paired (vertex check skipped)"] += 1
    if pc is not None:
        stats["command address last written by an SPU put"] += 1
        cmd_img[ev[pc][IMG]] += 1; cmd_sites[(ev[pc][IMG], ev[pc][D] & 0x3FFFF)] += 1
        lag_cmd[ev[pc][IMG]].append(ms(e[Q]) - ms(ev[pc][Q]))
    if pi is not None:
        idx_img[ev[pi][IMG]] += 1; idx_sites[(ev[pi][IMG], ev[pi][D] & 0x3FFFF)] += 1
        lag_idx[ev[pi][IMG]].append(ms(e[Q]) - ms(ev[pi][Q]))
    if pv is not None:
        stats["vertex attribute 0 address last written by an SPU put"] += 1
        vtx_img[ev[pv][IMG]] += 1; vtx_sites[(ev[pv][IMG], ev[pv][D] & 0x3FFFF)] += 1
    if pc is not None and pi is not None:
        same_ctx["command and index puts on the same SPU context" if ev[pc][CTX] == ev[pi][CTX] else "different contexts"] += 1
    bs = set()
    for p in (pc, pi, pv):
        if p is not None and ev[p][IMG] == car_img:
            b = batch_of(p)
            if b is not None:
                bs.add(b)
    draw_batches[len(bs)] += 1
    for b in bs:
        batch_draws[b].add(di)

print(f"\ndraw/V pairing per host thread: {len(next_v)} paired, {unpaired_draws} draws without a V, {orphan_v} V without a draw")
print("draws:")
for k2, v2 in stats.items():
    print(f"  {k2}: {v2}")
for k2, v2 in same_ctx.items():
    print(f"  {k2}: {v2}")
print(f"\nindex ranges (size {a.index_size}), by how the latest writes cover them (kind, image when one put):")
for k2, v2 in idx_cover.most_common(a.top):
    print(f"  {k2}: {v2}")
def show(title, c):
    print(f"\n{title}:")
    for k2, v2 in c.most_common(a.top):
        print(f"  {k2}: {v2}")
show("command-address puts by image", cmd_img)
show("command-address put sites (image, LS pc)", cmd_sites)
show("index puts by image (one put, or the latest of several)", idx_img)
show("index put sites (image, LS pc)", idx_sites)
show("vertex-address puts by image", vtx_img)
show("vertex-address put sites (image, LS pc)", vtx_sites)
print("\ncandidate car batches per draw (via its command, index or vertex put): " +
      ", ".join(f"{k2}: {v2}" for k2, v2 in sorted(draw_batches.items())))
print("candidate link checks (per car put looked up):")
for k2, v2 in link_kind.most_common():
    print(f"  {k2}: {v2}")
nb = sum(len(v2) for v2 in batches_by_ctx.values())
dpb = collections.Counter(len(s) for s in batch_draws.values())
print(f"car batches: {nb} entries; {len(batch_draws)} candidate-linked to a draw; draws per linked batch: " +
      ", ".join(f"{k2}: {v2}" for k2, v2 in sorted(dpb.items())[:12]))
kept0 = sum(1 for b, (_, kk) in kept_by_batch.items() if kk == 0)
print(f"batches with a kept count: {len(kept_by_batch)}, of which kept nothing: {kept0}; "
      f"unlinked with kept > 0: {sum(1 for b, (_, kk) in kept_by_batch.items() if kk and b not in batch_draws)}")
def pct(v, p):
    v = sorted(v)
    return v[min(len(v) - 1, int(p * len(v)))] if v else 0
print("put -> draw-call lag ms by producing image (not a critical-path measure):")
for img in sorted(set(lag_cmd) | set(lag_idx)):
    lc, li = lag_cmd.get(img, []), lag_idx.get(img, [])
    print(f"  img {img}: commands n={len(lc)} p10 {pct(lc, .1):.2f} median {pct(lc, .5):.2f} p90 {pct(lc, .9):.2f}; "
          f"indices n={len(li)} median {pct(li, .5):.2f} p90 {pct(li, .9):.2f}")
