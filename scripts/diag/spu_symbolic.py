"""Symbolic replay of a lifted-SPU routine from a captured state (reverse-engineering aid).

Runs the routine concretely (addresses, control, streams) from one SPUCAP1 record while
carrying, for every float lane, the expression that produced it, so the arithmetic of a
software-pipelined block can be read in its exact operation order:

    python scripts/diag/spu_symbolic.py <disassembly> <capture> [--state N] [--const lo:hi]
        [--stores N] [--leaf-regions r3,r8,...]

<disassembly> is a private listing ("ADDR:  WORD  mnemonic  operands", as written to
scratch/re/); the capture comes from spu_capture_patch.py. Only the instruction subset
used by the routines studied so far is implemented; anything else stops the replay with
its address. Concrete float values are approximate (double-rounded); they never steer
control here. Output goes to stdout; it is derived from game data: keep it in scratch/.
"""
import argparse, re, struct, sys

ap = argparse.ArgumentParser()
ap.add_argument("dis"); ap.add_argument("cap")
ap.add_argument("--state", type=int, default=0)
ap.add_argument("--const", default="11000:12000", help="hex lo:hi: loads in this range are constants")
ap.add_argument("--stores", type=int, default=16, help="print this many stores")
ap.add_argument("--skip-stores", type=int, default=0)
ap.add_argument("--max-steps", type=int, default=2000000)
ap.add_argument("--model", default="", help="1 (or a vertex->halfword permutation a,b,c,d): compare the skinning model")
ap.add_argument("--wlanes", action="store_true")
ap.add_argument("--blocks", action="store_true", help="print each indirect transfer with the stream registers")
ap.add_argument("--summary", default="", help="BASE:N (hex): last writer and leaf ranges of N 16-byte slots")
ap.add_argument("--let", default="", help="ADDR.W (hex address, word 0-3): print that stored word's last value with named subexpressions")
a = ap.parse_args()

prog = {}
for line in open(a.dis, encoding="latin-1"):
    m = re.match(r"^([0-9A-F]{8}):\s+[0-9A-F]{8}\s+(\S+)\s*(.*)$", line.strip())
    if m:
        prog[int(m.group(1), 16)] = (m.group(2), [x.strip() for x in m.group(3).split(",")] if m.group(3) else [])

# ---- capture
with open(a.cap, "rb") as f:
    for k in range(a.state + 1):
        hdr = f.read(24)
        if len(hdr) < 24: sys.exit("no such state")
        magic, addr, pc, image, calls = struct.unpack("<8s4I", hdr)
        gpr = f.read(128 * 16); ls = bytearray(f.read(0x40000))
entry = addr
clo, chi = (int(x, 16) for x in a.const.split(":"))

# ---- expressions (hash-consed)
EX, EXI = [], {}
def mk(*t):
    # products commute exactly: put the two multiplicands in a canonical order
    if t[0] in ("fm", "fma", "fms", "fnms") and t[1] > t[2]:
        t = (t[0], t[2], t[1]) + t[3:]
    i = EXI.get(t)
    if i is None:
        i = len(EX); EX.append(t); EXI[t] = i
    return i

# a register / memory quad: 16 cells (byte, sym) ; sym = (expr, byte-in-word) or None
def quad_from_bytes(b, syms=None):
    return [(b[i], None if syms is None else syms[i]) for i in range(16)]

R = []
for r in range(128):
    w = struct.unpack_from("<4I", gpr, r * 16)
    b = b"".join(struct.pack(">I", x) for x in w)
    syms = [None] * 16
    R.append(quad_from_bytes(b, syms))
# initial register words that are floats used arithmetically get named on first use
def reg_leaf_init():
    for r in range(128):
        for wi in range(4):
            e = mk("R", r, wi)
            for k in range(4):
                c = R[r][wi * 4 + k]
                R[r][wi * 4 + k] = (c[0], (e, k))
reg_leaf_init()
MEMSYM = {}   # word address -> expr (for stored words)

def word_of(q, wi):
    cells = q[wi * 4: wi * 4 + 4]
    val = (cells[0][0] << 24) | (cells[1][0] << 16) | (cells[2][0] << 8) | cells[3][0]
    s = [c[1] for c in cells]
    if all(x is None for x in s): return val, None
    if all(x is not None for x in s) and len({x[0] for x in s}) == 1 and [x[1] for x in s] == [0, 1, 2, 3]:
        return val, s[0][0]
    return val, mk("BYTES", tuple(s))
def mkquad(words):   # words: list of (val, expr|None)
    q = []
    for v, e in words:
        bb = struct.pack(">I", v & 0xFFFFFFFF)
        for k in range(4): q.append((bb[k], None if e is None else (e, k)))
    return q
def f32(v): return struct.unpack(">f", struct.pack(">I", v))[0]
def u32(x):
    try: return struct.unpack(">I", struct.pack(">f", x))[0]
    except OverflowError: return 0x7F7FFFFF if x > 0 else 0xFF7FFFFF
def const_expr(v): return mk("C", v)
def sym(v, e): return e if e is not None else const_expr(v)

def load(addr):
    addr &= 0x3FFF0
    q = []
    for wi in range(4):
        wa = addr + wi * 4
        v = struct.unpack_from(">I", ls, wa)[0]
        if wa in MEMSYM: e = MEMSYM[wa]
        elif clo <= wa < chi: e = None
        else: e = mk("L", wa)
        bb = struct.pack(">I", v)
        for k in range(4): q.append((bb[k], None if e is None else (e, k)))
    return q
STORES = []
def store(addr, q, pc):
    addr &= 0x3FFF0
    ws = []
    for wi in range(4):
        v, e = word_of(q, wi)
        struct.pack_into(">I", ls, addr + wi * 4, v)
        MEMSYM[addr + wi * 4] = sym(v, e)
        ws.append(sym(v, e))
    STORES.append((pc, addr, ws))

def reg(s): return int(s.lstrip("$r"))
def imm(s): return int(s, 0)
def pref(q): return word_of(q, 0)[0]

def fop(kind, *qs):
    out = []
    for wi in range(4):
        ws = [word_of(q, wi) for q in qs]
        x = [f32(v) for v, _ in ws]
        if kind == "fm": r = x[0] * x[1]
        elif kind == "fma": r = x[0] * x[1] + x[2]
        elif kind == "fms": r = x[0] * x[1] - x[2]
        elif kind == "fnms": r = x[2] - x[0] * x[1]
        elif kind == "frsqest": r = abs(x[0]) ** -0.5 if x[0] else 3.4e38
        elif kind == "fi": r = x[1]
        e = mk(kind, *[sym(v, e) for v, e in ws])
        out.append((u32(r), e))
    return mkquad(out)

def concrete_words(q): return [word_of(q, wi)[0] for wi in range(4)]
def intquad(ws): return mkquad([(w & 0xFFFFFFFF, None) for w in ws])

ls0 = bytes(ls)
pc = entry
ret = pref(R[0])
steps = 0
trace_blocks = []
while pc != ret and steps < a.max_steps:
    steps += 1
    if pc not in prog: sys.exit(f"no instruction at {pc:05X}")
    op, o = prog[pc]
    npc = pc + 4
    if op in ("nop", "lnop", "hbr", "hbrr", "hbra"): pass
    elif op in ("fm", "fma", "fms", "fnms", "fi"):
        R[reg(o[0])] = fop(op, *[R[reg(x)] for x in o[1:]])
    elif op == "frsqest":
        R[reg(o[0])] = fop(op, R[reg(o[1])])
    elif op == "shufb":
        A, B, C = R[reg(o[1])], R[reg(o[2])], R[reg(o[3])]
        src = A + B
        out = []
        for i in range(16):
            p = C[i][0]
            if p >= 0xE0: out.append((0x80, None))
            elif p >= 0xC0: out.append((0xFF, None))
            elif p >= 0x80: out.append((0x00, None))
            else: out.append(src[p & 0x1F])
        R[reg(o[0])] = out
    elif op == "selb":
        A, B, C = R[reg(o[1])], R[reg(o[2])], R[reg(o[3])]
        out = []
        for i in range(16):
            m = C[i][0]
            if m == 0xFF: out.append(B[i])
            elif m == 0: out.append(A[i])
            else: out.append(((A[i][0] & ~m | B[i][0] & m) & 0xFF, ("SELB_MIX", 0) and None))
        R[reg(o[0])] = out
    elif op in ("rotqby", "rotqbyi"):
        A = R[reg(o[1])]
        n = (pref(R[reg(o[2])]) if op == "rotqby" else imm(o[2])) & 15
        R[reg(o[0])] = A[n:] + A[:n]
    elif op in ("lqx", "lqd", "lqa"):
        if op == "lqx": ad = pref(R[reg(o[1])]) + pref(R[reg(o[2])])
        elif op == "lqa": ad = imm(o[1])
        else:
            m = re.match(r"(-?0x[0-9A-Fa-f]+|-?\d+)\(\$r(\d+)\)", o[1]); ad = int(m.group(1), 0) + pref(R[int(m.group(2))])
        R[reg(o[0])] = load(ad)
    elif op in ("stqx", "stqd"):
        if op == "stqx": ad = pref(R[reg(o[1])]) + pref(R[reg(o[2])])
        else:
            m = re.match(r"(-?0x[0-9A-Fa-f]+|-?\d+)\(\$r(\d+)\)", o[1]); ad = int(m.group(1), 0) + pref(R[int(m.group(2))])
        store(ad, R[reg(o[0])], pc)
    elif op == "ai":
        ws = concrete_words(R[reg(o[1])])
        if imm(o[2]) == 0: R[reg(o[0])] = list(R[reg(o[1])])   # copy keeps the symbols
        else: R[reg(o[0])] = intquad([w + imm(o[2]) for w in ws])
    elif op == "ori":
        if imm(o[2]) == 0: R[reg(o[0])] = list(R[reg(o[1])])
        else: R[reg(o[0])] = intquad([w | (imm(o[2]) & 0xFFFFFFFF) for w in concrete_words(R[reg(o[1])])])
    elif op == "a": R[reg(o[0])] = intquad([x + y for x, y in zip(concrete_words(R[reg(o[1])]), concrete_words(R[reg(o[2])]))])
    elif op == "or": R[reg(o[0])] = intquad([x | y for x, y in zip(concrete_words(R[reg(o[1])]), concrete_words(R[reg(o[2])]))])
    elif op == "and": R[reg(o[0])] = intquad([x & y for x, y in zip(concrete_words(R[reg(o[1])]), concrete_words(R[reg(o[2])]))])
    elif op == "il": R[reg(o[0])] = intquad([imm(o[1])] * 4)
    elif op == "orbi":
        A = R[reg(o[1])]; R[reg(o[0])] = [((c[0] | imm(o[2])) & 0xFF, None) for c in A]
    elif op == "fsmbi":
        v = imm(o[1]); R[reg(o[0])] = [(0xFF if v >> (15 - i) & 1 else 0, None) for i in range(16)]
    elif op == "roti":
        n = imm(o[2]) & 31
        R[reg(o[0])] = intquad([((w << n) | (w >> (32 - n))) & 0xFFFFFFFF if n else w for w in concrete_words(R[reg(o[1])])])
    elif op == "rot":
        R[reg(o[0])] = intquad([((w << (s & 31)) | (w >> (32 - (s & 31)))) & 0xFFFFFFFF if s & 31 else w
                                for w, s in zip(concrete_words(R[reg(o[1])]), concrete_words(R[reg(o[2])]))])
    elif op == "shlhi":
        n = imm(o[2]) & 31; out = []
        for w in concrete_words(R[reg(o[1])]):
            hi, lo = w >> 16, w & 0xFFFF
            out.append((((hi << n) & 0xFFFF) << 16) | ((lo << n) & 0xFFFF) if n < 16 else 0)
        R[reg(o[0])] = intquad(out)
    elif op == "bi":
        npc = pref(R[reg(o[0])]) & 0x3FFFC; trace_blocks.append(npc)
        if a.blocks:
            r4, r5, r6, r7 = (pref(R[i]) for i in (4, 5, 6, 7))
            hw = lambda x: struct.unpack_from(">H", ls, x & 0x3FFFE)[0]
            print(f"B {npc:05X} r4={r4:05X} r5={r5:05X}:{hw(r5):04X} r6={r6:05X}:{hw(r6):04X},{hw(r6+2):04X},{hw(r6+4):04X},{hw(r6+6):04X}"
                  f" r7={r7:05X}:{ls[r7 & 0x3FFFF]:02X} r24={pref(R[24]):X}")
    elif op == "br":
        npc = imm(o[0]); trace_blocks.append(npc)
    else:
        sys.exit(f"unimplemented {op} at {pc:05X}")
    pc = npc

print(f"state {a.state}: entry {entry:05X}, {steps} steps, {len(STORES)} stores, ended at {pc:05X}")

def show(e, depth=0, seen=None):
    t = EX[e]
    if t[0] == "C": return f"#{t[1]:08X}" + (f"({f32(t[1]):g})" if 0x30000000 < (t[1] & 0x7FFFFFFF) < 0x50000000 else "")
    if t[0] == "L": return f"L{t[1]:05X}"
    if t[0] == "R": return f"r{t[1]}.{t[2]}"
    if t[0] == "BYTES": return "bytes(" + ",".join("_" if s is None else f"{show(s[0])}[{s[1]}]" for s in t[1]) + ")"
    return f"{t[0]}(" + ", ".join(show(x, depth + 1) for x in t[1:]) + ")"
def leaves(e, acc):
    t = EX[e]
    if t[0] == "L": acc.add(t[1])
    elif t[0] == "BYTES": [leaves(s[0], acc) for s in t[1] if s is not None]
    elif t[0] not in ("C", "R"): [leaves(x, acc) for x in t[1:]]
    return acc
if a.model:
    # The b0196FF40 skinning routine (entries C740/C760/C778) as a group-level model:
    # build each output word's expression from the streams and compare it with the replay.
    g0 = lambda r: struct.unpack_from("<I", gpr, r * 16)[0]
    r3, r4, r5, r6, r7, r8, r9 = (g0(r) for r in (3, 4, 5, 6, 7, 8, 9))
    hw = lambda p: struct.unpack_from(">H", ls0, p & 0x3FFFE)[0]
    L = lambda ad: mk("L", ad & 0x3FFFC)
    def bone(lo, hi):   # three rows (quads of leaf words) of the bone at offset (hi:lo)
        off = (hi << 16) | lo
        return [[L(((r3 + 16 * r + off) & 0x3FFF0) + 4 * c) for c in range(4)] for r in range(3)]
    perm = [int(x) for x in a.model.split(",")] if a.model not in ("1", "") else [1, 0, 3, 2]
    sp, vp, wp, g, M, bad, rigid = r5, r6, r4, 0, None, None, False
    want = {}
    while True:
        c = ls0[(r7 + g) & 0x3FFFF] & 15
        if c in (8, 12, 14): break
        if c == 6 or c == 4:         # shared bones from the r5 stream
            bones, ws = [], []
            while True:
                lo = hw(sp); hi = hw(sp - 2) if sp & 15 else hw(sp + 14)
                bones.append(bone(lo, hi)); ws.append(wp); sp += 2
                if c == 4 or not (lo & 4): break
                wp += 16
            if c == 6:
                wp += 16
                M = [[[None] * 4 for _ in range(3)] for _ in range(4)]
                for j in range(4):
                    for r in range(3):
                        for cc in range(4):
                            e = mk("fm", L(ws[0] + 4 * j), bones[0][r][cc])
                            for k in range(1, len(bones)): e = mk("fma", bones[k][r][cc], L(ws[k] + 4 * j), e)
                            M[j][r][cc] = e
            else:
                M = [bones[0]] * 4
        elif c == 10 or c == 2:      # per-vertex bones from the r6 stream, 4 halfwords a step
            steps = []
            while True:
                h = [hw(vp + 2 * i) for i in range(4)]
                pair = {0: 1, 1: 0, 2: 3, 3: 2}
                steps.append(([bone(h[perm[j]], h[pair[perm[j]]]) for j in range(4)], wp)); vp += 8
                if c == 2 or not (h[3] & 4): break
                wp += 16
            if c == 10:
                wp += 16
                M = [[[None] * 4 for _ in range(3)] for _ in range(4)]
                for j in range(4):
                    for r in range(3):
                        for cc in range(4):
                            e = mk("fm", L(steps[0][1] + 4 * j), steps[0][0][j][r][cc])
                            for b, w in steps[1:]: e = mk("fma", b[j][r][cc], L(w + 4 * j), e)
                            M[j][r][cc] = e
            else:
                M = [steps[0][0][j] for j in range(4)]
        elif c == 0:
            if not rigid: bad = f"group {g}: reuse after a blended group"; break
        else:
            bad = f"group {g}: control {c}"; break
        rigid = c in (4, 0)
        P = []
        for j in range(4):
            pa = r8 + 64 * g + 16 * j
            px, py, pz = L(pa), L(pa + 4), L(pa + 8)
            m = M[j]
            P.append([mk("fma", py, m[r][1], mk("fma", m[r][2], pz, mk("fma", m[r][0], px, m[r][3]))) for r in range(3)])
        for j in range(4):
            pa = r8 + 64 * g + 16 * j
            want[(pa, 0)], want[(pa, 1)], want[(pa, 2)] = P[j]
            if a.wlanes: want[(pa, 3)] = P[j][2] if entry == 0xC740 and ls0[(r7 + g + 1) & 0x3FFFF] & 15 not in (8, 12, 14) else [P[3][0], P[3][1], P[0][1], mk("C", 0)][j]
            if entry == 0xC740: continue   # positions only
            m = M[j]
            m00, m01, m02 = m[0][:3]; m10, m11, m12 = m[1][:3]; m20, m21, m22 = m[2][:3]
            na = r9 + 64 * g + 16 * j
            nx, ny, nz = L(na), L(na + 4), L(na + 8)
            if not rigid:
                def dot(cx, cy, cz): return mk("fma", ny, cy, mk("fma", cz, nz, mk("fm", cx, nx)))
                X = dot(mk("fnms", m21, m12, mk("fm", m22, m11)), mk("fnms", m22, m10, mk("fm", m12, m20)), mk("fms", m21, m10, mk("fm", m20, m11)))
                Y = dot(mk("fms", m21, m02, mk("fm", m22, m01)), mk("fms", m22, m00, mk("fm", m20, m02)), mk("fnms", m00, m21, mk("fm", m01, m20)))
                Z = dot(mk("fms", m12, m01, mk("fm", m11, m02)), mk("fms", m10, m02, mk("fm", m00, m12)), mk("fnms", m10, m01, mk("fm", m00, m11)))
            else:   # one bone for all four vertices: cofactors rounded the other way, z term first
                def dot(cx, cy, cz): return mk("fma", cy, ny, mk("fma", cx, nx, mk("fm", cz, nz)))
                X = dot(mk("fnms", m12, m21, mk("fm", m11, m22)), mk("fms", m12, m20, mk("fm", m10, m22)), mk("fnms", m11, m20, mk("fm", m10, m21)))
                Y = dot(mk("fms", m02, m21, mk("fm", m01, m22)), mk("fnms", m02, m20, mk("fm", m00, m22)), mk("fnms", m00, m21, mk("fm", m01, m20)))
                Z = dot(mk("fnms", m02, m11, mk("fm", m01, m12)), mk("fnms", m00, m12, mk("fm", m02, m10)), mk("fnms", m01, m10, mk("fm", m00, m11)))
            l2 = mk("fma", Z, Z, mk("fma", Y, Y, mk("fm", X, X)))
            rs = mk("fi", l2, mk("frsqest", l2))
            want[(na, 0)], want[(na, 1)], want[(na, 2)], want[(na, 3)] = mk("fm", rs, X), mk("fm", rs, Y), mk("fm", rs, Z), L(na + 12)
        g += 1
    final = {}
    for pcs, ad, ws in STORES:
        for wi in range(4): final[(ad, wi)] = (ws[wi], pcs)
    ok = sum(1 for k, e in want.items() if final.get(k, (None,))[0] == e)
    miss = [k for k, e in want.items() if final.get(k, (None,))[0] != e]
    print(f"model: {g} groups, {ok}/{len(want)} words match" + (f"; stopped: {bad}" if bad else ""))
    for k in miss[:a.stores]:
        f = final.get(k)
        print(f"  {k[0]:05X}.{k[1]} group {(k[0] - (r8 if k[0] < r9 else r9)) // 64} by {f[1] if f else 0:05X}: have {show(f[0])[:300] if f else None}")
        print(f"      want {show(want[k])[:300]}")
    sys.exit(0 if not miss else 1)
if a.summary:
    # BASE:N (hex base, count of 16-byte slots): for each slot its last writer, the
    # number of writes, and per word the op at the root and the leaf ranges it reads
    base, n = (int(x, 16) for x in a.summary.split(":"))
    lastw, nw = {}, {}
    for pcs, ad, ws in STORES:
        lastw[ad] = (pcs, ws); nw[ad] = nw.get(ad, 0) + 1
    for i in range(n):
        ad = base + 16 * i
        if ad not in lastw: print(f"{ad:05X} never written"); continue
        pcs, ws = lastw[ad]
        desc = []
        for e in ws:
            lv = sorted(leaves(e, set()))
            t = EX[e]
            desc.append(f"{t[0]}/{len(lv)}" + (f"[{lv[0]:05X}..{lv[-1]:05X}]" if lv else ""))
        print(f"{ad:05X} by {pcs:05X} x{nw[ad]}: " + "  ".join(desc))
    sys.exit(0)
if not a.let:
    for pcs, ad, ws in STORES[a.skip_stores:a.skip_stores + a.stores]:
        print(f"store @{pcs:05X} -> {ad:05X}")
        for wi, e in enumerate(ws): print(f"   [{wi}] {show(e)}")
    sys.exit(0)

# --let ADDR.W: the final value of one stored word, with every compound subexpression
# bound to a name (in evaluation order), so operand order and rounding points are explicit.
want_addr, want_w = a.let.split(".")
want_addr, want_w = int(want_addr, 16), int(want_w)
last = None
for pcs, ad, ws in STORES:
    if ad == want_addr: last = ws[want_w]
names, lines = {}, []
def bind(e):
    t = EX[e]
    if t[0] in ("C", "L", "R"): return show(e)
    if e in names: return names[e]
    args = [bind(x) for x in t[1:]] if t[0] != "BYTES" else [show(e)]
    n = f"t{len(names)}"
    names[e] = n
    lines.append(f"{n} = {t[0]}({', '.join(args)})")
    return n
root = bind(last)
print("\n".join(lines)); print(f"result = {root}")
