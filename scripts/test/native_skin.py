"""The car skinning routine's native kernel (src/gt5p_native_skin.c, RET hooks at b0196FF40
0xC740 / 0xC760) against the lifted routine, on captured states and expansions of them.

Capture states first (game-derived data: keep them in scratch/):
    .venv\\Scripts\\python scripts\\diag\\spu_capture_patch.py b0196FF40 C740 C760
    (private build) then a run with GT5P_SPU_CAPTURE=scratch\\pv\\skin.cap
    .venv\\Scripts\\python scripts\\diag\\spu_capture_patch.py --restore b0196FF40

    python scripts/test/native_skin.py [--states F ...] [--seed N] [--per-state K]

Each captured state is replayed as captured and in K expansions: the call cut short at
another group (count, tail), the call started at another group of the same streams
(rebase: any kind first), bone offsets and their address bits changed (index, LS wrap),
special values written into weights, bones, positions and normals (exceptional floats:
NaN, infinities, denormals, signed zeros, large and tiny values; a NaN result must be declined),
outputs placed over the bones or each other (alias: must be declined), and once with an
interrupt pending (must be declined). The lifted routine (-DNC_SKIN_FORCE_OFF) is the
reference, in both arithmetic modes (the plain copy's double-rounded fma and the FMA
copy's fused one): the local store, the end pc and every register but r2 and r4-r79 (dead
after the routine returns: see gt5p_native_skin.c) must be identical, and the native path
must have done calls of both entries. Exit status 1 otherwise.
"""
from pathlib import Path
import argparse, os, random, re, struct, subprocess, sys

root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("--states", nargs="*", default=[str(root / "scratch" / "pv" / "m63-v1.cap"),
                                                 str(root / "scratch" / "pv" / "m63-v0.cap")])
ap.add_argument("--seed", type=int, default=1)
ap.add_argument("--per-state", type=int, default=6)
ap.add_argument("--reps", type=int, default=1)
a = ap.parse_args()
rng = random.Random(a.seed)

REC = 24 + 128 * 16 + 0x40000
def records(path):
    data = Path(path).read_bytes()
    return [bytearray(data[i:i + REC]) for i in range(0, len(data) - REC + 1, REC)]
def reg(rec, r, w=0): return struct.unpack_from("<I", rec, 24 + r * 16 + 4 * w)[0]
def set_reg(rec, r, v): struct.pack_into("<4I", rec, 24 + r * 16, *([v & 0xFFFFFFFF] * 4))
LS0 = 24 + 128 * 16
def hw(rec, p): return struct.unpack_from(">H", rec, LS0 + (p & 0x3FFFE))[0]
def set_hw(rec, p, v): struct.pack_into(">H", rec, LS0 + (p & 0x3FFFE), v & 0xFFFF)
def set_f(rec, p, bits): struct.pack_into(">I", rec, LS0 + (p & 0x3FFFC), bits)

def walk(rec):
    """the groups (kind, shared entries, per-vertex steps, weight quads) as the routine reads them"""
    r4, r5, r6, r7 = (reg(rec, r) for r in (4, 5, 6, 7))
    groups, sp, vp, wp = [], r5, r6, r4
    for g in range(4096):
        c = rec[LS0 + ((r7 + g) & 0x3FFFF)] & 15
        if c in (8, 12, 14) or c & 1: break
        sh, st, start = [], [], (sp, vp, wp)
        if c in (6, 4):
            while True:
                lo = hw(rec, sp); sh.append(sp); sp += 2
                if c == 4: break
                wp += 16
                if not lo & 4 or len(sh) > 64: break
        elif c in (10, 2):
            while True:
                st.append(vp); h3 = hw(rec, vp + 6); vp += 8
                if c == 2: break
                wp += 16
                if not h3 & 4 or len(st) > 64: break
        groups.append((c, sh, st, start))
    return groups, wp

FINITE = [0x00000001, 0x807FFFFF, 0x00400000, 0x00000000, 0x80000000, 0x00800000, 0x80800001,
          0x0DA24260, 0x3F800000, 0xBF800000, 0x5F000000, 0xDF000000, 0x1F000000]
SPECIAL = [0x7FC00000, 0xFFC00000, 0x7F800000, 0xFF800000, 0x00000001, 0x807FFFFF, 0x00000000,
           0x80000000, 0x7F7FFFFF, 0x0DA24260, 0x3F800000, 0xBF800000]

def expansions(rec, k):
    out = []
    groups, wend = walk(rec)
    if not groups: return out
    r3, r4, r7, r8, r9 = (reg(rec, r) for r in (3, 4, 7, 8, 9))
    for i in range(k):
        e = bytearray(rec)
        kind = ["count", "index", "float", "wrap", "alias", "finite", "rebase", "inf"][i % 8]
        if kind == "count" and len(groups) > 1:             # end the call at another group
            g = rng.randrange(1, len(groups))
            e[LS0 + ((r7 + g) & 0x3FFFF)] = rng.choice([8, 12, 14]) | (rng.randrange(16) << 4)
        elif kind in ("index", "wrap"):                     # other bones; address bits from the neighbour halfword
            for c, sh, st, _ in rng.sample(groups, min(8, len(groups))):
                for p in sh:
                    v = hw(e, p)
                    set_hw(e, p, (v & 0xC) | (rng.randrange(0, 0x1000) << 4) if kind == "index" else (v & 0xC) | 0xFFF0)
                for p in st:
                    for lane in range(4):
                        v = hw(e, p + 2 * lane)
                        low = v & 0xC if lane == 3 else (v & 0xC) | rng.randrange(4)
                        set_hw(e, p + 2 * lane, low | ((rng.randrange(0, 0x1000) << 4) if kind == "index" else 0xFFF0))
            if kind == "wrap" and reg(e, 5) & 15:           # the first entry's neighbour halfword (not an entry)
                q = reg(e, 5) - 2
                set_hw(e, q, (hw(e, q) & ~3) | 3)
        elif kind == "rebase" and len(groups) > 1:          # start the call at another group of the streams
            g = rng.randrange(1, len(groups))
            sp, vp, wp = groups[g][3]
            for r, v in ((4, wp), (5, sp), (6, vp), (7, r7 + g), (8, r8 + 64 * g), (9, r9 + 64 * g)): set_reg(e, r, v)
        elif kind in ("float", "finite", "inf"):            # special values in every input kind
            g = rng.randrange(len(groups))
            pool = SPECIAL if kind == "float" else FINITE if kind == "finite" else [0x7F800000, 0xFF800000]
            for _ in range(12 if kind != "inf" else 1):
                where = rng.choice(["w", "b", "p", "n"])
                if where == "w": ad = r4 + 4 * rng.randrange(max(1, (wend - r4) // 4))
                elif where == "b": ad = r3 + 4 * rng.randrange(0, 0x400)
                elif where == "p": ad = r8 + 64 * g + 4 * rng.randrange(16)
                else: ad = r9 + 64 * g + 4 * rng.randrange(16)
                set_f(e, ad, rng.choice(pool))
            if rng.random() < 0.5:                           # a zero normal: frsqest(0)
                for w in range(3): set_f(e, r9 + 64 * g + 4 * w, 0)
        elif kind == "alias":                               # outputs over the bones, or normals over positions
            if rng.random() < 0.5: set_reg(e, 8, r3)
            else: set_reg(e, 9, r8 + 16)
        else:
            continue
        out.append(e)
    return out

recs = []
for path in a.states:
    for rec in records(path):
        recs.append(rec)
        recs.extend(expansions(rec, a.per_state))
scratch = root / "scratch" / "pv"
cap = scratch / "native-skin-expanded.cap"
cap.write_bytes(b"".join(recs))
irq_cap = scratch / "native-skin-irq.cap"
irq_cap.write_bytes(b"".join(recs[:8]))
print(f"{len(recs)} states ({cap})")

bench = [sys.executable, str(root / "scripts" / "test" / "spu_loop_bench.py"), "--image", "b0196FF40", "--reps", str(a.reps)]
env = dict(os.environ, BENCH_IGNORE_REGS="2,4-79")
bad = 0
for mode, extra in (("double", ""), ("fused", ",-mfma")):
    for states, irq in ((cap, False), (irq_cap, True)):
        e = dict(env, **({"BENCH_IRQ_PENDING": "1"} if irq else {}))
        r = subprocess.run(bench + ["--states", str(states),
                                    "--variant", f"lifted=-DNC_SKIN_FORCE_OFF,-DNC_SKIN_TEST{extra}",
                                    "--variant", f"native=-DNC_SKIN_TEST{extra}"],
                           env=e, capture_output=True, text=True)
        out = r.stdout + r.stderr
        same = "results identical" in out and r.returncode == 0
        m = re.findall(r"skin native: (\d+) positions-only, (\d+) with normals, (\d+) groups; declined (.*)", out)
        done = m[-1] if m else None
        tag = f"{mode}{' irq' if irq else ''}"
        print(f"{tag:12s} {'identical' if same else 'DIFFERENT'}; native: {done[0] + ' positions-only, ' + done[1] + ' with normals, ' + done[2] + ' groups; declined ' + done[3] if done else '?'}")
        if not same:
            print(out[-3000:])
            bad = 1
        elif irq:
            if not done or int(done[0]) + int(done[1]) != 0: print("  native ran with an interrupt pending"); bad = 1
        elif not done or int(done[0]) == 0 or int(done[1]) == 0:
            print("  native path not exercised for both entries"); bad = 1

# A stall-and-notify interrupt pending at entry and taken at the lifted routine's k-th hop
# (BENCH_SN_HOPS): the native arms, the "handler" runs at the same hop in both builds, and the
# native resumes from the saved entry registers. With BENCH_SN_POKE the handler changes one input
# word: read before the hop (group 0's positions or normals, the first weights or bones) the
# native must go on lifted; read after it (a later group's), both read the new value.
real = scratch / "native-skin-real.cap"
real.write_bytes(b"".join(rec for path in a.states for rec in records(path)))
cases = [(k, None) for k in (1, 2, 3, 4, 6)] + [(2, "8:0"), (2, "9:4"), (2, "4:0"), (3, "3:0"), (2, "8:280"), (2, "4:200")]
for mode, extra in (("double", ""), ("fused", ",-mfma")):
    resumed_any = 0
    for hops, poke in cases:
        e = dict(env, BENCH_SN_HOPS=str(hops), **({"BENCH_SN_POKE": poke} if poke else {}))
        r = subprocess.run(bench + ["--states", str(real),
                                    "--variant", f"lifted=-DNC_SKIN_FORCE_OFF,-DNC_SKIN_TEST{extra}",
                                    "--variant", f"native=-DNC_SKIN_TEST{extra}"],
                           env=e, capture_output=True, text=True)
        out = r.stdout + r.stderr
        same = "results identical" in out and r.returncode == 0
        m = re.findall(r"skin resume: (.*)", out)
        print(f"{mode:6s} take at hop {hops}{' poke ' + poke if poke else '':12s} {'identical' if same else 'DIFFERENT'}; {m[-1] if m else '?'}")
        if not same:
            print(out[-3000:]); bad = 1
        mm = re.search(r"resumed (\d+)", m[-1]) if m else None
        resumed_any += int(mm.group(1)) if mm else 0
    if not resumed_any:
        print(f"  {mode}: the resume path was never taken"); bad = 1
sys.exit(bad)
