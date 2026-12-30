#!/usr/bin/env python3
"""Registers over whole SPU programs: a post-lift step (run after spu_pm_chain.py).

The lifter writes every SPU register to ctx->gpr[] at every instruction, because a piece of code cannot see who reads
the register next. This looks at the whole program at once: which piece jumps to which, which procedure calls which,
and for every register which of its four words can still be read. Then it writes one C function for each procedure
with the registers in locals (a 32-bit one where only word 0 is read) and ctx->gpr[] only where a call, a return, an
interrupt or native code can read it. The old pieces stay: they are the way out for interrupts, for jumps nobody can
predict and for GT5P_SPU_WHOLE=0.

Loads from the program's own read-only data become constants (shuffle masks above all), when no store to a known address
writes there; the program's entry checks that data once per job and goes back to the old pieces when it differs.

All of local store stays the same, also stack that nobody should read again: W6 reads some.
Test: scripts/test/spu_whole_replay.py, on recorded jobs, before a program is added to TARGETS.

    python scripts/spu_regflow.py            # patch (idempotent)
    python scripts/spu_regflow.py --check    # report, change nothing; exit 1 if a file is not patched
    python scripts/spu_regflow.py --restore  # undo (requires .regflow.orig)
    python scripts/spu_regflow.py --one IMAGE OUT.c [--gen DIR] [--body FILE]    # one program, written elsewhere

GT5P_SPU_WHOLE: 1 (default) on, 0 the old pieces, 3 follows a GT5P_AB test. GT5P_SPU_WHOLE_ONLY=<name,name>: that
value only for these programs, the others stay on.
"""
import re, sys, collections, hashlib
from pathlib import Path

ALL = (1 << 512) - 1
def W(r, mask=15): return mask << (4 * r)          # words of register r: bit 0 = preferred word

FN_RE = re.compile(r"^void (gt5p_\w+?_spu_func_)([0-9A-Fa-f]{8})\(spu_context\* ctx\) \{\s*$")
G = r"ctx->gpr\[(\d+)\]"
IRQ = r"if \(__builtin_expect\(!g_spu_chain_back \|\| g_spu_stack_reset_n \|\| \(ctx->int_enable && \(ctx->event_status & ctx->event_mask\)\), 0\)\) \{ g_spu_trampoline_fn = \w+; return; \} "
TAIL = r"\{ ctx->pc = 0x([0-9A-F]+)u?; (" + IRQ + r")?__attribute__\(\(musttail\)\) return \w+_spu_func_([0-9A-F]{8})\(ctx\); \}"
R = dict(
    ld=re.compile(rf"{G} = spu_ls_read128\(ctx, (.+)\);$"),
    st=re.compile(rf"spu_ls_write128\(ctx, (.+), {G}\);$"),
    linkcall=re.compile(rf"{G} = spu_link\(0x([0-9A-F]+)\); \{{ int32_t _si = \(int32_t\)ctx->image_id; ctx->host_depth\+\+; \w+_spu_func_([0-9A-F]{{8}})\(ctx\); spu_drain_call\(ctx, 0x([0-9A-F]+)\); ctx->host_depth--; spu_img_restore\(ctx, _si\); \}}$"),
    linkjmp=re.compile(rf"{G} = spu_link\(0x([0-9A-F]+)\); \{{ ctx->pc = 0x([0-9A-F]+); g_spu_trampoline_fn = \w+_spu_func_([0-9A-F]{{8}}); return; \}}$"),
    icall=re.compile(rf"\{{ uint32_t _bt = {G}\._u32\[0\]; {G} = spu_link\(0x([0-9A-F]+)\); int32_t _si .*spu_drain_call\(ctx, 0x([0-9A-F]+)\); ctx->host_depth--; spu_img_restore\(ctx, _si\); \}}$"),
    op=re.compile(rf"{G} = spu_(\w+)\((.*)\);$"),
    cond=re.compile(rf"if \({G}\._u(32|16)\[0\] (==|!=) 0\) (.*)$"),
    tail=re.compile(TAIL + "$"),
    goto=re.compile(r"goto loc_([0-9A-F]+);$"),
    label=re.compile(r"loc_([0-9A-F]+):;?$"),
    retn=re.compile(r"SPU_RET_REG\(ctx, (\d+)\);$"),
    ib=re.compile(rf"\{{ const uint32_t _ibt = {G}\._u32\[0\] & 0x3FFFCu; .*g_spu_trampoline_fn = spu_indirect_branch; return; \}}$"),
    ibold=re.compile(rf"\{{ ctx->pc = {G}\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return; \}}$"),
    wrch=re.compile(rf"spu_wrch\(ctx, (\w+), {G}\);$"),
    halt=re.compile(rf"if \((?:\((?:u?int32_t)\))?{G}\._u32\[0\] (\S+) \((?:u?int32_t)\)\((.*?)\)\) \{{ extern void spu_halt.*return; \}}$"),
)
class Bad(Exception): pass

def addr(t):
    m = re.fullmatch(r"(0x[0-9A-Fa-f]+|\d+)u?", t)
    if m: return ("c", int(m.group(1), 0))
    m = re.fullmatch(rf"{G}\._u32\[0\] \+ (-?0x[0-9A-Fa-f]+|-?\d+)", t)
    if m: return ("ri", int(m.group(1)), int(m.group(2), 0))
    m = re.fullmatch(rf"{G}\._u32\[0\] \+ {G}\._u32\[0\]", t)
    if m: return ("rr", int(m.group(1)), int(m.group(2)))
    raise Bad("address " + t)

def parse_stmt(s):
    """One line of a lifted function -> list of IR statements."""
    s = re.sub(r"\s*/\*.*?\*/\s*", " ", s).strip()
    # what the register holds was followed by the lifter already; it is followed here again
    s = re.sub(r"^if \(g_spu_fast\) \{ ctx->pc = 0x[0-9A-F]+; __attribute__\(\(musttail\)\) return \w+\(ctx\); \} (?=\{ const uint32_t _ibt)", "", s)
    if re.fullmatch(r"gt5p_\w+\(ctx\);", s): return [("hook", s)]
    if re.fullmatch(r"ctx->pc = 0x[0-9A-F]+u?; g_spu_trampoline_fn = spu_indirect_branch; return;", s): return [("exit", s)]
    if re.fullmatch(rf"ctx->pc = {G}\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;", s): s = "{ " + s + " }"
    if s in ("", ";"): return []
    if s == "ctx->int_enable = 0;": return [("ie", 0)]
    m = re.match(r"ctx->int_enable = ([01]); (.+)$", s)
    if m: return [("ie", int(m.group(1)))] + parse_stmt(m.group(2))
    if s == "ctx->int_enable = 1;": return [("ie", 1)]
    if s == "SPU_RET(ctx);": return [("ret", 0)]
    if s == "spu_arch_fence();": return [("fence",)]
    if "gt5p_scene_" in s or "gt5p_native_" in s or "_r = gt5p_" in s:
        m = re.search(r"if \(_r > 0\) \{ (?:ctx->pc = 0x([0-9A-F]+)u|SPU_RET\(ctx\));", s)
        if not m: return [("hook", s)]
        return [("hookj", s, int(m.group(1), 16) if m.group(1) else None)]
    if s.startswith("spu_unsupported("): return [("unsup", s)]
    if s.startswith("ctx->stop_code"): return [("stop", s)]
    m = R["label"].match(s)
    if m: return [("label", int(m.group(1), 16))]
    m = R["ld"].match(s)
    if m: return [("ld", int(m.group(1)), addr(m.group(2)))]
    m = R["st"].match(s)
    if m: return [("st", addr(m.group(1)), int(m.group(2)))]
    m = R["linkcall"].match(s)
    if m: return [("op", int(m.group(1)), "link", [("i", int(m.group(2), 16))]), ("call", int(m.group(3), 16), int(m.group(4), 16), int(m.group(1)))]
    m = R["linkjmp"].match(s)
    if m: return [("op", int(m.group(1)), "link", [("i", int(m.group(2), 16))]), ("jmp", int(m.group(4), 16), 1)]
    m = R["icall"].match(s)
    if m: return [("icall", int(m.group(1)), int(m.group(2)), int(m.group(4), 16))]
    m = re.match(rf"{G} = spu_rdch\(ctx, (\w+)\);$", s)
    if m: return [("rdch", int(m.group(1)), m.group(2))]
    m = re.match(rf"{G} = (?:spu_pref_u32|spu_splat_u32|spu_rchcnt)\((.*)\);$", s)
    if m and "ctx" in m.group(2): return [("rchcnt", int(m.group(1)), s)]
    m = R["op"].match(s)
    if m:
        args = []
        for a in [x.strip() for x in m.group(3).split(",")]:
            g = re.fullmatch(G, a)
            if g: args.append(("r", int(g.group(1))))
            elif re.fullmatch(r"-?(0x[0-9A-Fa-f]+|\d+)u?", a): args.append(("i", int(a.rstrip("u"), 0)))
            else: raise Bad("operand " + a)
        return [("op", int(m.group(1)), m.group(2), args)]
    m = R["cond"].match(s)
    if m:
        t = m.group(4)
        if t.startswith("{") and not R["tail"].match(t) and not R["ib"].match(t): t = t[1:-1].strip()
        return [("cj", int(m.group(1)), int(m.group(2)), m.group(3), parse_stmt(t))]
    m = R["tail"].match(s)
    if m: return [("jmp", int(m.group(3), 16), 1 if m.group(2) else 0)]
    m = R["goto"].match(s)
    if m: return [("goto", int(m.group(1), 16))]
    m = R["retn"].match(s)
    if m: return [("ret", int(m.group(1)))]
    m = R["ib"].match(s)
    if m: return [("ib", int(m.group(1)), sorted({int(x, 16) for x in re.findall(r"case 0x([0-9A-F]+)u", s)}), s)]
    m = R["ibold"].match(s)
    if m: return [("ib", int(m.group(1)), [], s)]
    m = R["wrch"].match(s)
    if m: return [("wrch", m.group(1), int(m.group(2)))]
    m = R["halt"].match(s)
    if m: return [("halt", int(m.group(1)), s)]
    raise Bad(s[:200])

def parse_file(path):
    pieces, prefix, bad = {}, None, collections.Counter()
    lines = Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    i = 0
    while i < len(lines):
        m = FN_RE.match(lines[i]); i += 1
        if not m: continue
        prefix = m.group(1); a = int(m.group(2), 16); body = []; st = []; pp = []
        while lines[i].rstrip() != "}":
            body.append(lines[i]); i += 1
        ok = True
        for l in body:
            if l.lstrip().startswith("#"): ok = False; bad["#if"] += 1; break
            try: st += parse_stmt(l)
            except Bad as e: ok = False; bad[str(e)[:120]] += 1; break
        pieces[a] = st if ok else None
    return prefix, pieces, bad

# ---- which words of the sources an instruction needs for the wanted words of its result
LANE = set("""a ai ah ahi sf sfi sfh sfhi and andi andhi andbi or ori orhi orbi xor xori xorhi xorbi nand nor andc orc eqv
 ceq ceqi ceqh ceqhi ceqb ceqbi cgt cgti cgth cgthi cgtb cgtbi clgt clgti clgth clgthi clgtb clgtbi selb fa fs fm fma fms fnms
 fi frest frsqest fcgt fceq fcmgt fcmeq csflt cuflt cflts cfltu shl shli shlh shlhi rot roti roth rothi rotm rotmi rothm rothmi
 rotma rotmai rotmah rotmahi mpy mpyi mpyu mpyui mpya mpyh mpys mpyhh mpyhhu mpyhha mpyhhau xsbh xshw clz cntb cg bg cgx bgx addx sfx
 avgb absdb sumb""".split())
WORD0 = {"fsm", "fsmh", "fsmb"}                                  # result from word 0 of the source
CWX = {"cbd", "chd", "cwd", "cdd", "cbx", "chx", "cwx", "cdx"}
SIZE = {"b": 1, "h": 2, "w": 4, "d": 8}
CONST = {"il", "ila", "ilh", "ilhu", "fsmbi", "link", "quad"}   # quad: a load from the program's own read-only data
def word0(v):
    """Word 0 of a value from Image.consts: a number (every word) or the 16 bytes of a quadword."""
    return int.from_bytes(v[:4], "big") if isinstance(v, bytes) else v if isinstance(v, int) else None
def bytes_words(want, sh, fill):
    """Words of the source holding result word bytes for a left byte shift/rotate by sh."""
    m = 0
    for w in range(4):
        if want >> w & 1:
            for b in range(4):
                p = 4 * w + b + sh
                if fill and not 0 <= p < 16: continue
                m |= 1 << ((p & 15) >> 2)
    return m
def mod16(v):
    """A value from Image.consts modulo 16, None when not known. ("p", k): only that much is known, of word 0."""
    if isinstance(v, tuple): return v[1]
    v = word0(v); return None if v is None else v & 15
def insert_mask(k, p):
    """What cbd, chd, cwd and cdd make for position p."""
    m = bytearray(range(16, 32)); n = SIZE[k]; p &= 16 - n; m[p:p + n] = {1: b"\3", 2: b"\2\3", 4: bytes(range(4)), 8: bytes(range(8))}[n]; return bytes(m)
def shufwords(mask, want):
    """Words of a and b a shufb reads, for an insert mask ('w', 'b', 'h', 'd') or a constant one (a word for all, or 16 bytes)."""
    if isinstance(mask, str): return (3 if mask == "d" else 1), 15
    a = b = 0
    for q in [mask[i] for i in range(16) if want >> (i >> 2) & 1] if isinstance(mask, bytes) else [mask >> sh & 255 for sh in (24, 16, 8, 0)]:
        if not q & 0x80:
            if q & 16: b |= 1 << (q >> 2 & 3)
            else: a |= 1 << (q >> 2 & 3)
    return a, b
def needs(fn, args, want, mask=None):
    """[(reg, words)] an op reads when `want` words of the result are read. All sources whole when not known better."""
    regs = [a[1] for a in args if a[0] == "r"]
    if fn == "shufb" and mask is not None:
        a, b = shufwords(mask, want); return [(r, m) for r, m in ((regs[0], a), (regs[1], b), (regs[2], want)) if m]
    if fn in CONST: return []
    if fn in LANE or fn == "iohl": return [(r, want) for r in regs]
    if fn in WORD0: return [(regs[0], 1)]
    if fn in CWX: return [(r, 1) for r in regs]
    if fn == "gb": return [(regs[0], 15)] if want & 1 else []
    if fn in ("gbb", "gbh", "orx"): return [(regs[0], 15)] if want & 1 else []
    if fn in ("rotqbyi", "shlqbyi", "rotqmbyi") and args[1][0] == "i":
        n = args[1][1]
        if fn == "rotqbyi": return [(regs[0], bytes_words(want, n & 15, False))]
        if fn == "shlqbyi": return [(regs[0], bytes_words(want, n & 31, True))]
        return [(regs[0], bytes_words(want, -((-n) & 31), True))]
    if fn in ("rotqby", "shlqby", "rotqmby", "rotqbybi", "shlqbybi", "rotqmbybi", "rotqbi", "shlqbi", "rotqmbi"): return [(regs[0], 15), (regs[1], 1)]
    if fn == "shufb": return [(regs[0], 15), (regs[1], 15), (regs[2], want)]
    return [(r, 15) for r in regs]
def aregs(a): return [(a[1], 1)] if a[0] == "ri" else [(a[1], 1), (a[2], 1)] if a[0] == "rr" else []

class Word0(int):
    """A constant only word 0 of the register is known to have (a link, and what is made of one)."""
class Image:
    def __init__(self, path, body=None, base=0x4000, known=True, entries=()):
        """body: the image's bytes, loaded at LS address base. entries: where code outside the image comes in."""
        self.path = path; self.known = known; self.body = body; self.base = base; self.ent = set(entries)
        self.prefix, self.pieces, self.bad = parse_file(path); self.src = self.pieces; self.keep = {}
        self.words = set(); self.tab = {}; bad = set(); self.loose = set(); self.mut = set(); self.kq = {}; self.sp16 = known; seen = 0
        while True:                                 # until no more tables turn up, then with what is known about the calls
            self.pieces = self.src; nmut = len(self.mut), self.sp16
            self.consts(); self.build(); new = self.tables(body, base)
            new = {a: v for a, v in new.items() if a not in bad}
            lost = {a for a, v in self.tab.items() if new.get(a) != v}         # its base was a constant only while the table was unknown
            bad |= lost
            # pieces nothing leads to: where the jumps still unknown may go (not the padding between procedures)
            tt = {x for v in new.values() for x in v}
            loose = {a for a, st in self.pieces.items() if st and a not in self.calls and a not in self.jt and a not in self.rets and a not in self.words
                     and a not in tt and a not in self.ent and not (len(st) == 1 and st[0][0] == "jmp")}
            if lost or new != self.tab or loose != self.loose or (len(self.mut), self.sp16) != nmut or len(self.words) != seen:
                seen = len(self.words)
                self.tab = {a: v for a, v in new.items() if a not in lost}; self.loose = loose; continue
            done = bool(self.keep); self.solve()
            if done: break

    def consts(self):
        """Constant registers, along the jumps. `brsl r2, .+4; ai r2, r2, 8; bid r2` (interrupts off and on) and the
        base register of position-independent code (brsl r126, .+4; ila r2, .; sf) are resolved by it."""
        P = self.pieces; into = {}                              # piece -> {reg: value} on entry, None = never reached by a jump
        def join(t, c):
            old = into.get(t)
            new = dict(c) if old is None else {r: v for r, v in old.items() if c.get(r) == v}
            if old is None or new != old: into[t] = new; work.add(t)
        # from the real entries on: a piece that only repeats the code behind a call, or padding, says nothing
        roots = {s[1] for st in P.values() if st for s in self.flat(st) if s[0] == "call"} | self.ent | self.words | self.loose
        work = set()
        for a in roots:
            if a in P: into[a] = {}; work.add(a)
        def run(a, out=None):
            c = dict(into[a]); sp = self.sp16
            if sp and mod16(c.get(1)) is None: c[1] = ("p", 0)                  # a multiple of 16 as long as every write of r1 below makes one
            written = {s[1] for s in P[a] if s[0] in ("op", "ld", "rdch", "rchcnt")}
            for s in P[a]:
                if s[0] == "label":                                             # a loop inside the piece
                    for r in written: c.pop(r, None)
                r = self.resolve(s, c)
                if out is not None: out.append(r)
                if s[0] == "st":                                                # data the program writes is no constant
                    q = self.fixed(s[1], c)
                    if q is not None: self.mut.add(q & ~15)
                for x in self.flat([r]):
                    if x[0] == "jmp" and x[1] in P and out is None: join(x[1], c)
                    if x[0] == "ib" and a in self.tab and out is None:
                        for q in self.tab[a]: join(q, c)
                self.step(r, c)
                if sp and mod16(c.get(1)) != 0:
                    if r[0] in ("op", "ld", "rdch", "rchcnt") and r[1] == 1: self.sp16 = False
                    c[1] = ("p", 0)
        while work:
            a = work.pop()
            if P[a]: run(a)
        self.cin = into; self.nib = sum(s[0] == "ib" for st in P.values() if st for s in self.flat(st)); new = {}
        for a, st in P.items():
            if st and a in into: new[a] = []; run(a, new[a])
            else: new[a] = st
        self.pieces = new; self.kq = {q: v for q, v in self.kq.items() if q not in self.mut}
        self.nresolved = self.nib - sum(s[0] == "ib" for st in new.values() if st for s in self.flat(st))

    def fixed(self, a, c):
        """The address of a load or store when it is known, else None."""
        if a[0] == "c": return a[1] & 0x3FFFF
        x = word0(c.get(a[1])); y = a[2] if a[0] == "ri" else word0(c.get(a[2]))
        return None if x is None or y is None else (x + y) & 0x3FFFF

    def step(self, s, c):
        """Constants after a statement (all four words the same: ila, il, ilhu, iohl; a link has only word 0)."""
        k = s[0]
        if k == "op":
            d, fn, ar = s[1], s[2], s[3]; v = None; x = [c.get(q[1]) if q[0] == "r" else q[1] for q in ar]
            if fn in CWX:
                p = [mod16(q) for q in x]; c[d] = fn[1] if None in p else insert_mask(fn[1], sum(p)); return
            if any(isinstance(q, tuple) for q in x):                            # nothing known but the last four bits
                p = [mod16(q) for q in x]; v = None
                if None not in p: v = p[0] + p[1] if fn in ("a", "ai") else p[1] - p[0] if fn == "sf" else p[0] if fn == "ori" and x[1] == 0 else None
                if v is None: c.pop(d, None)
                else: c[d] = ("p", v & 15)
                return
            if fn in ("quad", "fsmbi"):
                b = x[0].to_bytes(16, "big") if fn == "quad" else bytes(255 if x[0] >> (15 - i) & 1 else 0 for i in range(16))
                c[d] = int.from_bytes(b[:4], "big") if b == b[:4] * 4 else b; return
            if fn == "ori" and x[1] == 0 and isinstance(x[0], bytes): c[d] = x[0]; return
            if None not in x and not any(isinstance(q, (str, bytes)) for q in x):
                if fn in ("ila", "il", "link"): v = x[0]
                elif fn == "ilhu": v = x[0] << 16
                elif fn == "ilh": v = (x[0] & 0xFFFF) * 0x10001
                elif fn == "iohl": v = x[0] | (x[1] & 0xFFFF)
                elif fn == "ori": v = x[0] | x[1]
                elif fn in ("ai", "a"): v = x[0] + x[1]
                elif fn == "sf": v = x[1] - x[0]
                elif fn == "sfi": v = x[1] - x[0]
                elif fn == "shli": v = x[0] << (x[1] & 63)
                elif fn == "andi": v = x[0] & x[1]
            if v is None: c.pop(d, None)
            else: c[d] = (Word0 if fn == "link" or any(isinstance(q, Word0) for q in x) else int)(v & 0xFFFFFFFF)
        elif k in ("ld", "rdch", "rchcnt"): c.pop(s[1], None)
        elif k == "call":
            m = self.keep.get(s[1])
            for r in [r for r in c if m is None or m >> r & 1]: del c[r]
        elif k == "icall":
            for r in [r for r in c if r < 80]: del c[r]
        elif k in ("hook", "stop", "unsup"): c.clear()

    def resolve(self, s, c):
        if s[0] == "ld" and self.body and self.known:
            q = self.fixed(s[2], c)
            if q is not None:
                q &= ~15; b = self.body[q - self.base:q - self.base + 16] if q >= self.base else b""
                if len(b) == 16 and q not in self.mut: self.kq[q] = bytes(b); return ("op", s[1], "quad", [("i", int.from_bytes(b, "big"))])
        if s[0] == "op" and s[2] == "shufb":
            m = c.get(s[3][2][1]) if s[3][2][0] == "r" else None
            if m is not None and not isinstance(m, (Word0, tuple)): return s[:4] + (m,)
        if s[0] == "cj": return s[:4] + ([self.resolve(x, c) for x in s[4]],)
        if s[0] == "ib":
            t = c.get(s[1])
            if isinstance(t, int) and (t & 0x3FFFC) in self.pieces: return ("jmp", t & 0x3FFFC, 1, s[1])
        return s

    def build(self):
        P = self.pieces
        self.calls = {t for st in P.values() if st for s in self.flat(st) if s[0] == "call" for t in [s[1]]}
        # procedures: call targets, and what is only reached from outside
        jt = {t for st in P.values() if st for s in self.flat(st) if s[0] == "jmp" for t in [s[1]]} | \
             {t for st in P.values() if st for s in self.flat(st) if s[0] == "ib" for t in s[2]}
        rets = {s[2] for st in P.values() if st for s in self.flat(st) if s[0] == "call"} | \
               {s[3] for st in P.values() if st for s in self.flat(st) if s[0] == "icall"}
        self.jt, self.rets = jt, rets
        self.outside = {a for a in P if a not in self.calls and a not in jt and a not in rets}
        # code addresses loaded as constants, other than for a branch resolved above: interrupts go on and off by
        # `ila r2, next; bie r2`, and there the same piece jumps to the address through the same register. Nor for the base
        # of position-independent code (`ila r2, next; brsl r126, next; next: sf r126, r2, r126`), only compared with a link.
        self.taken = set(); here = set()
        for st in P.values():
            f = list(self.flat(st or [])); own = {(s[1], s[3]) for s in f if s[0] == "jmp" and len(s) > 3}
            here |= {s[3][0][1] for s in f if s[0] == "op" and s[2] == "link"} & {s[1] for s in f if s[0] == "jmp"}
            self.taken |= {s[3][0][1] for s in f if s[0] == "op" and s[2] == "ila" and s[3][0][1] in P and (s[3][0][1], s[1]) not in own}
        self.taken -= here

    @staticmethod
    def flat(st):
        for s in st:
            yield s
            if s[0] == "cj": yield from Image.flat(s[4])

    # ---- jump tables: base + word[base + 4*i], or a word of the image used as an address
    def tables(self, body, base):
        def word(a):
            o = a - base
            return int.from_bytes(body[o:o + 4], "big") if 0 <= o <= len(body) - 4 else None
        P = self.pieces; lo, hi = min(P), max(P)
        # Pointers: words of the image, and addresses the code makes itself (ila) of pieces that something else leads to
        # as well: a call by name (02.11's scene calls 18B88 by name and through such a pointer, and only the second reads
        # what it returns), or the padding in front of a procedure, which runs into it.
        self.words = self.taken & (self.calls | self.jt) | {w for o in range(0, len(body) - 3, 4) for w in [int.from_bytes(body[o:o + 4], "big")] if w in P and lo < w}
        self.nrel = 0; found = {}
        for a, st in P.items():
            if not st: continue
            c = dict(self.cin.get(a, {})); rel = {}; lim = {}; out = []       # rel: reg -> table base (value = base + word)
            for s in st:
                if s[0] == "op" and s[2] == "a" and s[3][0][0] == s[3][1][0] == "r":
                    x, y = s[3][0][1], s[3][1][1]; d = s[1]; t = c.get(y, c.get(x)); t = t if isinstance(t, int) else None
                    self.step(s, c); rel.pop(d, None)
                    if t is not None and d not in c: rel[d] = t
                    out.append(s); continue
                if s[0] == "ib" and s[1] in rel:
                    b = rel[s[1]]; t = []; i = 0
                    while True:
                        w = word(b + 4 * i)
                        if w is None or ((b + w) & 0xFFFFFFFF) not in P: break
                        t.append((b + w) & 0xFFFFFFFF); i += 1
                    if len(t) >= 2:
                        found[a] = sorted(set(t)); self.nrel += 1
                        if a in self.tab: s = ("ib", s[1], found[a], s[3], "table")
                if s[0] in ("op", "ld", "rdch", "rchcnt"): rel.pop(s[1], None)
                self.step(s, c); out.append(s)
            P[a] = out
        return found

    # ---- liveness
    def blocks(self):
        """Pieces cut at labels and branches. Block = (statements, successors); a successor is a block index."""
        self.bb = []; self.at = {}; lab = {}; todo = []
        for a, st in self.pieces.items():
            cur = None
            def new():
                self.bb.append([[], []]); return len(self.bb) - 1
            cur = new(); self.at[a] = cur
            for s in st if st else [("opaque",)]:
                if s[0] == "label":
                    n = new()
                    if cur is not None: self.bb[cur][1].append(n)
                    cur = n; lab[(a, s[1])] = n; continue
                if cur is None: continue                                       # not reached
                if s[0] == "cj":
                    t = new(); self.bb[cur][0].append(("test", s[1], s[2], s[3])); self.bb[cur][1].append(t); todo.append((a, t, s[4]))
                    n = new(); self.bb[cur][1].append(n); cur = n; continue
                if s[0] == "hookj":
                    self.bb[cur][0].append(s); t = new(); self.bb[cur][1].append(t); todo.append((a, t, [("ret", 0) if s[2] is None else ("jmp", s[2], 0)]))
                    n = new(); self.bb[cur][1].append(n); cur = n; continue
                self.bb[cur][0].append(s)
                if s[0] in ("jmp", "goto", "ret", "ib", "stop", "exit", "opaque"):
                    todo.append((a, cur, [s])); cur = None
        for a, b, st in todo:
            if self.bb[b][0][-1:] != st: self.bb[b][0] += st
            s = st[-1]
            if s[0] == "jmp" and s[1] in self.at: self.bb[b][1].append(self.at[s[1]])
            elif s[0] == "goto": self.bb[b][1].append(lab[(a, s[1])])
            elif s[0] == "ib": self.bb[b][1] += [self.at[t] for t in self.targets(s) if t in self.at]
        self.pre = [[] for _ in self.bb]
        for i, (_, su) in enumerate(self.bb):
            for x in su: self.pre[x].append(i)
        self.piece_of = {}
        for a, i in self.at.items(): self.piece_of[i] = a

    def targets(self, s):
        if len(s) > 4: return s[2]
        return sorted(set(s[2]) | self.words | self.loose) if self.known else []

    def unknown(self, s): return s[0] == "ib" and len(s) < 5 and not self.known

    def solve(self):
        self.blocks(); bb = self.bb; n = len(bb)
        ext = {a for a in self.ent if a in self.pieces}
        self.ext = ext; self.entries = sorted(self.calls | ext)
        reach = {}
        for e in self.entries:
            seen = {self.at[e]}; w = [self.at[e]]
            while w:
                for x in bb[w.pop()][1]:
                    if x not in seen: seen.add(x); w.append(x)
            reach[e] = seen
        self.reach = reach
        seen = {self.at[x] for x in self.words | self.loose}; w = list(seen)
        while w:
            for x in bb[w.pop()][1]:
                if x not in seen: seen.add(x); w.append(x)
        wreach = seen
        rets = [i for i, (st, su) in enumerate(bb) if st and st[-1][0] == "ret"]
        # registers a procedure hands back as it got them: never written, or saved in its frame and loaded again
        opq = ("icall", "hook", "opaque")
        ALLR = (1 << 128) - 1; ABI = ALLR & ~((1 << 80) - 1) | 2
        callees = {e: {s[1] for i in reach[e] for s in bb[i][0] if s[0] == "call"} for e in self.entries}
        pres = {e: ALLR for e in self.entries}
        def spwalk(e):
            """Forward: (stack pointer against entry, registers still as on entry, frame slots with what they hold)."""
            inn = {self.at[e]: (0, ALLR, {})}; work = [self.at[e]]; res = ALLR
            while work:
                i = work.pop(); dl, it, sl = inn[i]; sl = dict(sl)
                for s in bb[i][0]:
                    o = s[0]
                    if o == "st" and s[1][0] == "ri" and s[1][1] == 1:
                        if dl is None: sl = {}
                        else:
                            q = dl + s[1][2]
                            if s[2] == 1: sl[q] = ("sp", dl)
                            elif it >> s[2] & 1: sl[q] = s[2]
                            else: sl.pop(q, None)
                    elif o == "ld":
                        d = s[1]; v = sl.get(dl + s[2][2]) if s[2][0] == "ri" and s[2][1] == 1 and dl is not None else None
                        if d == 1: dl = v[1] if isinstance(v, tuple) else None
                        elif v == d: it |= 1 << d
                        else: it &= ~(1 << d)
                    elif o == "op":
                        d = s[1]
                        if d == 1: dl = dl + s[3][1][1] if s[2] == "ai" and s[3][0] == ("r", 1) and dl is not None else None
                        else: it &= ~(1 << d)
                    elif o in ("rdch", "rchcnt"): it &= ~(1 << s[1])
                    elif o == "call": it &= pres[s[1]]
                    elif o == "icall": it &= ABI
                    elif o in ("hook", "opaque"): it = 0; dl = None; sl = {}
                    elif o == "ret": res &= it & ~2 | (2 if dl == 0 else 0)
                for x in bb[i][1]:
                    if x not in inn: inn[x] = (dl, it, sl); work.append(x)
                    else:
                        D, T, S = inn[x]; n2 = (D if D == dl else None, T & it, {q: v for q, v in S.items() if sl.get(q) == v})
                        if n2 != inn[x]: inn[x] = n2; work.append(x)
            return res
        ch = True
        while ch:
            ch = False
            for e in self.entries:
                r = spwalk(e) & pres[e]
                if r != pres[e]: pres[e] = r; ch = True
        self.pres = pres
        wide = lambda m: sum(15 << (4 * r) for r in range(128) if m >> r & 1)
        self.presw = {e: wide(pres[e]) for e in self.entries}
        own = [0] * n
        for i, (st, _) in enumerate(bb):
            for s in st:
                if s[0] in ("op", "ld", "rdch", "rchcnt"): own[i] |= W(s[1])
                if s[0] in opq: own[i] |= ALL
        self.mod = {e: 0 for e in self.entries}; self.must = {e: ALL for e in self.entries}
        ch = True
        while ch:
            ch = False
            for e in self.entries:
                m = self.mod[e]
                for i in reach[e]: m |= own[i]
                for c in callees[e]: m |= self.mod[c]
                m &= ~self.presw[e]
                if m != self.mod[e]: self.mod[e] = m; ch = True
        ch = True
        while ch:                                                               # must-define: forward, meet = and
            ch = False
            for e in self.entries:
                inn = {i: ALL for i in reach[e]}; inn[self.at[e]] = 0; work = set(reach[e]); r = ALL; outv = {}
                while work:
                    i = work.pop(); v = inn[i]
                    for s in bb[i][0]:
                        if s[0] in ("op", "ld", "rdch", "rchcnt"): v |= W(s[1])
                        elif s[0] == "call": v |= self.must[s[1]]
                    outv[i] = v
                    for x in bb[i][1]:
                        if x != self.at[e] and inn[x] & v != inn[x]: inn[x] &= v; work.add(x)
                for i in reach[e]:
                    if bb[i][0] and bb[i][0][-1][0] == "ret": r &= outv[i]
                r &= ~self.presw[e]
                if r != self.must[e]: self.must[e] = r; ch = True
        self.keep = {e: sum(1 << r for r in range(128) if self.mod[e] >> (4 * r) & 15) for e in self.entries}
        # What is read later (live), what a procedure itself reads of what it is given (use) and what callers read after
        # it returns (rl) depend on each other, so they grow together until nothing changes. `use` leaves out what only
        # passes through to a caller: each caller knows that for itself.
        self.live = [0] * n; self.gen = [0] * n
        # a call through a pointer is made to the ABI's rules: arguments from r3 on (no more than nine), r80 and up kept.
        # (What the image's pointers lead to is no guide: most are the handlers of its byte-code interpreters.)
        # r80 and up it may put on its stack, so they have to be right even when nobody wants them back: local store stays the same.
        self.icall_use = ALL if self.path.parent.name in CALLS_READ_ALL else (1 << (4 * 12)) - 1 | ALL >> 320 << 320
        deps = collections.defaultdict(list)
        for i, (st, _) in enumerate(bb):
            for s in st:
                if s[0] == "call": deps[self.at[s[1]]].append(i)
        ret_of = {e: [i for i in rets if i in reach[e]] for e in self.entries}; ret_of[None] = [i for i in rets if i in wreach]
        rl = {i: 0 for i in rets}
        for e in ext:
            for i in ret_of[e]: rl[i] = ALL
        live, gen = self.live, self.gen; work = collections.deque(range(n - 1, -1, -1)); inq = [True] * n
        def again(p):
            if not inq[p]: inq[p] = True; work.append(p)
        while work:
            i = work.popleft(); inq[i] = False; L = G = 0; after = {}
            for x in bb[i][1]: L |= live[x]; G |= gen[x]
            L, G = self.back(i, L, lambda q: rl[q], lambda t: gen[self.at[t]], after, G=G)
            if L != live[i] or G != gen[i]:
                g = G != gen[i]; live[i] = L; gen[i] = G
                for p in self.pre[i]: again(p)
                if g:
                    for p in deps.get(i, ()): again(p)
            for t, v in after.items():
                for r in ret_of.get(t, ()):
                    if rl[r] | v != rl[r]:
                        rl[r] |= v; again(r)
        self.use = {e: gen[self.at[e]] for e in self.entries}; self.rl = rl

    def back(self, i, L, retlive, call_use, after, visit=None, G=0):
        """Backwards over block i: L what is read later by anybody, G what is read later before the procedure returns."""
        st = self.bb[i][0]
        for j in range(len(st) - 1, -1, -1):
            s = st[j]; k = s[0]
            if visit: visit(s, L)
            if k == "op":
                d = s[1]; want = L >> (4 * d) & 15
                if not want: continue
                g = 0
                for r, m in needs(s[2], s[3], want, s[4] if len(s) > 4 else None): g |= W(r, m)
                L = L & ~W(d) | g; G = G & ~W(d) | g
            elif k == "ld":
                if not L >> (4 * s[1]) & 15: continue
                g = 0
                for r, m in aregs(s[2]): g |= W(r, m)
                L = L & ~W(s[1]) | g; G = G & ~W(s[1]) | g
            elif k == "st":
                # Also a save that no caller needs: W6 reads stack it never wrote, so what lies there has to be the same.
                L |= W(s[2]); G |= W(s[2])
                for r, m in aregs(s[1]): L |= W(r, m); G |= W(r, m)
            elif k == "test": L |= W(s[1], 1); G |= W(s[1], 1)
            elif k == "jmp" and len(s) > 3: L |= W(s[3], 1); G |= W(s[3], 1)                        # resolved here, but the old pieces read it
            elif k in ("rdch", "rchcnt"): L &= ~W(s[1]); G &= ~W(s[1])
            elif k == "wrch": L |= W(s[2], 1); G |= W(s[2], 1)
            elif k == "ret": G = W(s[1], 1); L = retlive(i) | G
            elif k == "call":
                if after is not None: after[s[1]] = after.get(s[1], 0) | L
                u = call_use(s[1]); m = self.must[s[1]]; L = L & ~m | u; G = G & ~m | u
            elif k == "icall":
                if after is not None: after[None] = after.get(None, 0) | L
                L = G = self.icall_use | W(s[1], 1)
            elif k == "ib":
                if self.unknown(s): L = G = ALL
                L |= W(s[1], 1); G |= W(s[1], 1)
            elif k in ("hook", "exit", "opaque"): L = G = ALL
            elif k in ("stop", "unsup"): L = G = 0                                  # the job ends here
            elif k == "halt": L |= W(s[1], 1); G |= W(s[1], 1)
        return L, G

    def stats(self):
        """Register writes: all, read by nothing, read only in word 0, only in one other word, whole."""
        c = collections.Counter()
        def visit(s, L):
            if s[0] in ("op", "ld", "rdch", "rchcnt"):
                w = L >> (4 * s[1]) & 15; c["all"] += 1
                c["dead" if not w else "word0" if w == 1 else "one word" if w in (2, 4, 8) else "whole"] += 1
        for i in range(len(self.bb)):
            L = 0
            for x in self.bb[i][1]: L |= self.live[x]
            self.back(i, L, lambda i: self.rl[i], lambda t: self.use[t], None, visit)
        return c

# =====================================================================================================================
# Code: one C function per procedure. Register r lives in two locals: s<r>, its word 0 as a 32-bit value (always right
# while r is live), and v<r>, all of it (right while anything but word 0 can still be read). ctx->gpr[] is brought up
# to date only where somebody else looks at it: calls, returns, jumps out, native code.
SCALAR = {
    "a": "{0} + {1}", "ai": "{0} + {1}", "sf": "{1} - {0}", "sfi": "{1} - {0}", "and": "{0} & {1}", "andi": "{0} & {1}",
    "or": "{0} | {1}", "ori": "{0} | {1}", "xor": "{0} ^ {1}", "xori": "{0} ^ {1}", "nor": "~({0} | {1})", "nand": "~({0} & {1})",
    "andc": "{0} & ~{1}", "orc": "{0} | ~{1}", "ceq": "0u - ({0} == {1})", "ceqi": "0u - ({0} == {1})",
    "cgt": "0u - ((int32_t){0} > (int32_t){1})", "cgti": "0u - ((int32_t){0} > (int32_t){1})",
    "clgt": "0u - ({0} > {1})", "clgti": "0u - ({0} > {1})", "selb": "({0} & ~{2}) | ({1} & {2})",
    "xshw": "(uint32_t)(int32_t)(int16_t){0}", "mpy": "(uint32_t)((int32_t)(int16_t){0} * (int16_t){1})",
    "mpyi": "(uint32_t)((int32_t)(int16_t){0} * (int32_t)(int16_t){1})", "mpyu": "({0} & 0xFFFFu) * ({1} & 0xFFFFu)",
    "mpya": "(uint32_t)((int32_t)(int16_t){0} * (int16_t){1}) + {2}", "mpyh": "(({0} >> 16) * ({1} & 0xFFFFu)) << 16",
    "shl": "(uint32_t)((uint64_t){0} << ({1} & 63))", "rotm": "(uint32_t)((uint64_t){0} >> ((0u - {1}) & 63))",
    "rotma": "(uint32_t)((int64_t)(int32_t){0} >> ((0u - {1}) & 63))",
}
def shift_imm(fn, x, n):
    if fn == "shli": n &= 63; return "0u" if n > 31 else f"{x} << {n}"
    if fn == "rotmi": n = -n & 63; return "0u" if n > 31 else f"{x} >> {n}"
    if fn == "rotmai": n = -n & 63; return f"(uint32_t)((int32_t){x} >> {min(n, 31)})"
    if fn == "roti": n &= 31; return f"({x} << {n}) | ({x} >> {32 - n})" if n else x
class Gen(Image):
    """prefix: rf_<image>_"""
    def generate(self, names=None):
        self.rf = "rf_" + self.prefix[len("gt5p_"):-len("spu_func_")]
        reach = set(); w = [self.at[a] for a in self.ext]
        while w:
            i = w.pop()
            if i in reach: continue
            reach.add(i); w += self.bb[i][1]
            for s in self.bb[i][0]:
                if s[0] == "call": w.append(self.at[s[1]])
                if s[0] == "icall": w += [self.at[x] for x in self.words]
        tabt = {t for v in self.tab.values() for t in v}
        self.procs = [e for e in sorted(self.calls | self.ext | (self.words - tabt) | self.loose) if self.at[e] in reach]
        self.pset = set(self.procs)
        self.pat = {self.at[e] for e in self.procs}
        out = []; self.nblocks = 0
        for e in self.procs: out.append(self.proc(e))
        head = [f"static void {self.rf}{e:08X}(spu_context* ctx);" for e in self.procs]
        return "\n".join(head) + "\n\n" + "\n".join(out)

    def region(self, e):
        """Blocks of the procedure; jumps to another procedure leave it."""
        start = self.at[e]; seen = [start]; q = [start]; S = {start}
        while q:
            i = q.pop(); st = self.bb[i][0]
            if st and st[-1][0] == "ib" and len(st[-1]) < 5: continue
            for x in self.bb[i][1]:
                if x in S or (x in self.pat and x != start): continue
                S.add(x); q.append(x)
        return S

    def proc(self, e):
        bb = self.bb; S = self.region(e); start = self.at[e]; self.nblocks += len(S)
        order = sorted(S, key=lambda i: (i != start, i))
        # what is live before and after every statement
        aft = {}
        for i in order:
            L = 0
            for x in bb[i][1]: L |= self.live[x]
            A = [0] * len(bb[i][0]); n = [len(A)]
            def visit(s, L): n[0] -= 1; A[n[0]] = L
            self.back(i, L, lambda i: self.rl[i], lambda t: self.use[t], None, visit)
            aft[i] = A
        # registers whose ctx copy may be old: forward, any path
        dirty_in = {i: 0 for i in S}; todo = set(S); defs = 0
        def need_call(s, L): return self.use[s[1]] | L & ~self.must[s[1]]
        def step_dirty(i, D):
            for j, s in enumerate(bb[i][0]):
                if s[0] in ("op", "ld", "rdch", "rchcnt"): D |= 1 << s[1]
                elif s[0] in ("call", "icall"):
                    if s[0] == "icall": D |= 1 << s[2]
                    D &= ~regs_of(self.need_at(s, aft[i][j]))
                    D &= ~(regs_of(self.mod[s[1]]) if s[0] == "call" else (1 << 128) - 1)
                elif s[0] in ("hookj", "hook"): D = 0
            return D
        first = True
        while todo or first:
            first = False
            while todo:
                i = todo.pop(); D = step_dirty(i, dirty_in[i])
                for x in bb[i][1]:
                    if x in S and dirty_in[x] | D != dirty_in[x]: dirty_in[x] |= D; todo.add(x)
        npred = collections.Counter(x for i in S for x in bb[i][1] if x in S)
        body = []; temps = []; self.nt = getattr(self, "nt", 0); states = {}
        used = set()
        prev = None
        for i in order:
            st = states.pop(i, None) if npred[i] == 1 and i != start else None
            body.append(f"L{i}:;")
            self.block(i, S, aft[i], dirty_in[i], body, temps, st, states, npred, used)
        # entry
        L0 = self.live[start]; ent = []
        text = "\n".join(body)
        for r in range(128):
            m = L0 >> (4 * r) & 15
            if m and re.search(rf"\b[sv]{r}\b", text): ent.append(load_reg(r, m)); used.add(r)
        used = sorted(set(int(x) for x in re.findall(r"\b[sv](\d+)\b", text)) | used)
        o = [f"static void {self.rf}{e:08X}(spu_context* ctx) {{", "    uint8_t* const ls = ctx->ls;"]
        if used: o.append("    uint32_t " + ", ".join(f"s{r}" for r in used) + ";"); o.append("    __m128i " + ", ".join(f"v{r}" for r in used) + ";")
        if temps: o.append("    uint32_t " + ", ".join(temps) + ";")
        lab = set(re.findall(r"goto (L\d+);", text))
        body = [l for l in "\n".join(body).split("\n") if not re.fullmatch(r"L\d+:;", l) or l[:-2] in lab]
        o += ["    " + x for x in ent] + [f"    goto L{start};" if False else ""] + body + ["}", ""]
        return "\n".join(x for x in o if x)

    def need_at(self, s, L):
        """Words the other side of a call may read from ctx."""
        if s[0] == "call": return self.use[s[1]] | L & ~self.must[s[1]]
        return self.icall_use | W(s[1], 1)

    def block(self, i, S, A, D, out, temps, st, states, npred, used):
        bb = self.bb; stm = bb[i][0]; succ = bb[i][1]
        # what is known about values: lin r -> (atoms, constant), quad r -> loaded quadword, ins r -> value put into one, mask r
        lin, quad, ins, mask, q_all = ({k: dict(v) for k, v in zip("lqim", st[:4])}.values()) if False else (dict(st[0]), dict(st[1]), dict(st[2]), dict(st[3]), list(st[4])) if st else ({}, {}, {}, {}, [])
        def uid(): self.nt += 1; return self.nt
        def L_of(r):
            if r not in lin: lin[r] = (((f"r{r}_{uid()}", 1),), 0)
            return lin[r]
        def add(x, y, sg=1):
            d = dict(x[0])
            for k, n in y[0]:
                d[k] = d.get(k, 0) + sg * n
                if not d[k]: del d[k]
            return (tuple(sorted(d.items())), (x[1] + sg * y[1]) & 0xFFFFFFFF)
        def la(a):
            if a[0] == "c": return ((), a[1])
            if a[0] == "ri": l = L_of(a[1]); return (l[0], (l[1] + a[2]) & 0xFFFFFFFF)
            return add(L_of(a[1]), L_of(a[2]))
        def ea(a):
            if a[0] == "c": return f"0x{a[1] & 0x3FFFF:X}u"
            if a[0] == "ri": return f"s{a[1]} + 0x{a[2] & 0xFFFFFFFF:X}u" if a[2] else f"s{a[1]}"
            return f"s{a[1]} + s{a[2]}"
        def killmem(l=None):
            for q in q_all:
                if q["ok"]:
                    if l is not None and q["l"][0] == l[0]:
                        d = (q["l"][1] - l[1]) & 0xFFFFFFFF
                        if 16 <= d <= 0xFFFFFFF0: continue
                    q["ok"] = False
        def forget(d): 
            for t in (lin, quad, ins, mask): t.pop(d, None)
        def flush(m, D):
            o = []
            for r in range(128):
                if D >> r & 1 and m >> (4 * r) & 15: o.append(store_reg(r, m >> (4 * r) & 15)); used.add(r)
            return " ".join(o)
        def poison(m):
            a = regs_of(m); w = regs_of(m & ~int("1" * 128, 16)); M = (1 << 64) - 1
            return f"RF_POISON(ctx, 0x{a & M:X}ull, 0x{a >> 64:X}ull, 0x{w & M:X}ull, 0x{w >> 64:X}ull);"
        def jump(t, back, D):
            """Statement for a transfer to piece t."""
            x = self.at[t]; f = f"{self.prefix}{t:08X}"
            if x in S:
                if not back: return f"goto L{x};"
                return f"if (__builtin_expect(RF_IRQ(ctx), 0)) {{ {flush(self.live[x], D)} {poison(self.live[x])} ctx->pc = 0x{t:X}u; g_spu_trampoline_fn = {f}; return; }} goto L{x};"
            g = f"{self.rf}{t:08X}" if t in self.pset else f
            r = f"{flush(self.live[x], D)} {poison(self.live[x])} ctx->pc = 0x{t:X}u; "
            if back: r += f"if (__builtin_expect(RF_IRQ(ctx), 0)) {{ g_spu_trampoline_fn = {f}; return; }} "
            return r + f"RF_TAIL({g});"
        def term(s, D, x=None):
            """Statement for a block's end when nothing else is in that block."""
            if s[0] == "jmp": return jump(s[1], s[2], D)
            if s[0] == "goto": return f"goto L{x};"
        for j, s in enumerate(stm):
            k = s[0]; La = A[j]
            Lb = A[j - 1] if j else self.live[i]
            def arg(r, need=15):
                if need == 1 and not Lb >> (4 * r) & 14: return f"RF_V(s{r})"
                return f"v{r}"
            if k == "op":
                d, fn, ar = s[1], s[2], s[3]; want = La >> (4 * d) & 15
                x = [q[1] if q[0] == "r" else None for q in ar]
                # values
                nl = nq = ni = nm = None
                if fn in ("ila", "il"): nl = ((), ar[0][1] & 0xFFFFFFFF)
                elif fn == "quad": nl = ((), const_word(fn, ar[0][1]))
                elif fn == "ilhu": nl = ((), ar[0][1] << 16 & 0xFFFFFFFF)
                elif fn == "iohl" and not L_of(x[0])[0]: nl = ((), L_of(x[0])[1] | ar[1][1] & 0xFFFF)
                elif fn == "ori" and ar[1][1] == 0: nl = L_of(x[0]); nq = quad.get(x[0]); ni = ins.get(x[0]); nm = mask.get(x[0])
                elif fn == "ai": l = L_of(x[0]); nl = (l[0], (l[1] + ar[1][1]) & 0xFFFFFFFF)
                elif fn == "a": nl = add(L_of(x[0]), L_of(x[1]))
                elif fn == "sf": nl = add(L_of(x[1]), L_of(x[0]), -1)
                elif fn in ("cbd", "chd", "cwd", "cdd"): l = L_of(x[0]); nm = (fn[1], (l[0], (l[1] + ar[1][1]) & 0xFFFFFFFF), f"s{x[0]} + 0x{ar[1][1] & 0xFFFFFFFF:X}u")
                elif fn in ("cbx", "chx", "cwx", "cdx"): nm = (fn[1], add(L_of(x[0]), L_of(x[1])), f"s{x[0]} + s{x[1]}")
                if nm and fn[0] == "c" and len(nm) == 3:                     # the position as it is now
                    n = f"p{uid()}"; temps.append(n); out.append(f"    {n} = {nm[2]};"); nm = (nm[0], nm[1], n)
                if fn == "shufb" and x[2] in mask:
                    m = mask[x[2]]; q = quad.get(x[1]); prev = ()
                    if x[1] in ins: q, prev = ins[x[1]]
                    if q and len(prev) < 4:
                        n = f"t{uid()}"; temps.append(n); av = x[0]
                        if m[0] == "d":
                            n2 = n + "b"; temps.append(n2); out.append(f"    {n} = s{av}; {n2} = RF_W1(v{av});")
                        else: out.append(f"    {n} = s{av};")
                        ni = (q, prev + ((m[0], m[1], m[2], n),))
                done = False
                if want == 1:
                    e = None
                    if fn in CONST: e = f"0x{const_word(fn, ar[0][1]):X}u"
                    elif fn == "iohl": e = f"s{x[0]} | 0x{ar[1][1] & 0xFFFF:X}u"
                    elif fn in ("rotqby", "rotqbyi") and x[0] in quad:
                        q = quad[x[0]]; c = None
                        if fn == "rotqby":
                            l = L_of(x[1])
                            if l[0] == q["l"][0] and (l[1] - q["l"][1]) % 16 == 0: c = "any"
                            elif not l[0] and l[1] % 4 == 0: c = l[1] % 16
                        elif ar[1][1] % 4 == 0: c = ar[1][1] % 16
                        if c is not None: e = self.word(q, c, out, temps)
                    elif fn in SCALAR:
                        e = SCALAR[fn].format(*[f"s{q[1]}" if q[0] == "r" else f"0x{q[1] & 0xFFFFFFFF:X}u" for q in ar])
                    elif fn in ("shli", "rotmi", "rotmai", "roti"): e = shift_imm(fn, f"s{x[0]}", ar[1][1])
                    if e is not None: out.append(f"    s{d} = {e};"); done = True
                elif want and fn == "quad": out.append(f"    v{d} = {quad_text(ar[0][1])}; s{d} = 0x{const_word(fn, ar[0][1]):X}u;"); done = True
                if want and not done:
                    nd = dict()
                    for r, m in needs(fn, ar, want, s[4] if len(s) > 4 else None): nd[r] = nd.get(r, 0) | m
                    al = ", ".join((f"RF_U({arg(q[1], nd.get(q[1], 0))})" if q[1] in nd else "RF_U(RF_ZERO)") if q[0] == "r" else (f"0x{q[1]:X}" if q[1] > 9 else str(q[1])) for q in ar)
                    if fn == "shufb" and len(s) > 4 and not isinstance(s[4], str):   # the mask itself: the compiler makes one or two instructions of it
                        k3 = s[4] if isinstance(s[4], bytes) else (s[4] & 0xFFFFFFFF).to_bytes(4, "big") * 4
                        al = ", ".join(f"RF_U({arg(r, nd[r]) if r in nd else 'RF_ZERO'})" for r in x[:2]) + f", RF_U({quad_text(int.from_bytes(k3, 'big'))})"
                    if fn == "shufb" and x[2] in mask and not (len(s) > 4 and isinstance(s[4], bytes)):   # one element put in at a position only known now
                        m = mask[x[2]]; e = f"rf_ins{m[0]}({arg(x[1], nd.get(x[1], 0))}, {f'v{x[0]}' if m[0] == 'd' else f's{x[0]}'}, {m[2]})"
                        out.append(f"    s{d} = RF_W0({e});" if want == 1 else f"    v{d} = {e}; s{d} = RF_W0(v{d});")
                    elif want == 1: out.append(f"    s{d} = RF_W0(RF_X(spu_{fn}({al})));")
                    else: out.append(f"    v{d} = RF_X(spu_{fn}({al})); s{d} = RF_W0(v{d});")
                forget(d)
                if nl is not None: lin[d] = nl
                if nq: quad[d] = nq
                if ni: ins[d] = ni
                if nm: mask[d] = nm
            elif k == "ld":
                d = s[1]; want = La >> (4 * d) & 15; l = la(s[2]); a = ea(s[2])
                n = uid(); q = dict(l=l, ok=True, id=n, at=len(out), a=f"a{n}", w={}, av=False)
                temps.append(q["a"]); out.append(f"    {q['a']} = {a};")
                forget(d); quad[d] = q; q_all.append(q)
                if want == 1: out.append(f"    s{d} = rf_ldw(ls, {q['a']} & ~15u);")
                elif want: out.append(f"    v{d} = rf_ldq(ls, {q['a']}); s{d} = RF_W0(v{d});")
            elif k == "st":
                l = la(s[1]); r = s[2]; I = ins.get(r); a = ea(s[1])
                if I and I[0]["ok"] and I[0]["l"] == l:
                    n = f"a{uid()}"; temps.append(n); out.append(f"    {n} = {a};")
                    for kd, ml, mt, tv in I[1]:
                        z = SIZE[kd]
                        ad = n if ml[0] == l[0] and (ml[1] - l[1]) % 16 == 0 else f"({n} & ~15u) | ({mt} & 15u)"
                        out.append(f"    rf_st{kd}(ls, {ad}, {tv}{', ' + tv + 'b' if kd == 'd' else ''});")
                else: out.append(f"    rf_stq(ls, {a}, v{r});")
                killmem(l); ins.pop(r, None)
                q = dict(l=l, ok=True, id=uid(), at=None, a=None, w={}); quad[r] = q; q_all.append(q)
            elif k in ("rdch", "rchcnt"):
                d = s[1]; want = La >> (4 * d) & 15; forget(d)
                call = f"spu_rdch(ctx, {s[2]})" if k == "rdch" else s[2].split(" = ", 1)[1].rstrip(";")
                out.append(f"    {{ const __m128i _c = RF_X({call}); s{d} = RF_W0(_c); " + (f"v{d} = _c; " if want & 14 else "") + "}"); D |= 1 << d; continue
            elif k == "wrch":
                out.append(f"    spu_wrch(ctx, {s[1]}, RF_U({arg(s[2], 1)}));")
                if "Cmd" in s[1] or "MFC" in s[1]: killmem()
            elif k == "ie": out.append(f"    ctx->int_enable = {s[1]};")
            elif k == "fence": out.append("    spu_arch_fence();")
            elif k == "unsup": out.append("    " + s[1])
            elif k == "stop": out.append(f"    {flush(((1 << 320) - 1) & Lb, D)} {s[1]}")
            elif k == "exit": out.append(f"    {flush(ALL, D)} {s[1]}")
            elif k == "halt": out.append("    " + re.sub(rf"ctx->gpr\[{s[1]}\]\._u32\[0\]", f"s{s[1]}", s[2]))
            elif k == "call":
                need = self.need_at(s, La); t = s[1]
                f = f"{self.rf}{t:08X}" if t in self.pset else f"{self.prefix}{t:08X}"
                m = self.mod[t] & La
                out.append(f"    {flush(need, D)} {poison(need)} RF_CALL({f}, 0x{s[2]:X}u); {load_all(m)}")
                for r in range(128):
                    if self.mod[t] >> (4 * r) & 15: forget(r)
                D &= ~regs_of(need) & ~regs_of(self.mod[t]); killmem(); continue
            elif k == "icall":
                need = self.need_at(s, La) & ~W(s[2]); lk = f"s{s[2]} = 0x{s[3]:X}u; v{s[2]} = RF_V(s{s[2]}); "
                out.append(f"    {{ const uint32_t _bt = s{s[1]}; {flush(need, D)} ctx->gpr[{s[2]}] = spu_link(0x{s[3]:X}u); {poison(need | W(s[2]))} RF_ICALL(_bt, 0x{s[3]:X}u); {load_all(La)} }}")
                D = 0; lin.clear(); quad.clear(); ins.clear(); mask.clear(); killmem(); continue
            elif k in ("hookj", "hook"):
                Lh = 0
                for x in succ: Lh |= self.live[x]
                tx = s[1]
                if k == "hookj":
                    t = succ[0]
                    go = load_all(self.live[t]) + f" goto L{t};"
                    if t not in S: S_t = True; raise Bad("hook target outside")
                    tx = re.sub(r"if \(_r > 0\) \{.*?\} (?=if \(_r < 0\))", lambda m: f"if (_r > 0) {{ {go} }} ", tx)
                out.append(f"    {flush(ALL & Lb, D)} {tx}"); D = 0; killmem()
                if k == "hook":                                               # native code in place of the program's: any register may be new
                    out.append("    " + load_all(La)); lin.clear(); quad.clear(); ins.clear(); mask.clear()
                continue
            elif k == "test":
                pass
            elif k == "ret":
                out.append(f"    {flush(self.rl[i], D)} {poison(self.rl[i])} RF_RET(s{s[1]});")
            elif k == "ib":
                need = 0
                for x in succ: need |= self.live[x]
                if len(s) > 4:                                                # a table of this procedure
                    o = [f"    {{ const uint32_t _ibt = s{s[1]} & 0x3FFFCu; if (!RF_IRQ(ctx)) switch (_ibt) {{"]
                    for t in s[2]: o.append(f"        case 0x{t:X}u: {jump(t, 0, D)}")
                    o.append("    } }"); out += o
                sx = re.sub(rf"ctx->gpr\[{s[1]}\]\._u32\[0\]", f"s{s[1]}", s[3])
                out.append(f"    {flush(need, D)} {poison(need)} {sx}")
            elif k in ("jmp", "goto"):
                out.append("    " + term(s, D, succ[0] if succ else None))
            elif k == "opaque": raise Bad("opaque block")
            if k in ("op", "ld"): D |= 1 << s[1]
        last = stm[-1] if stm else None
        if last and last[0] == "hookj":
            out.append(f"    goto L{succ[1]};"); return
        if last and last[0] == "test":
            # the condition was cut off in blocks(): find it
            r, wd, eq = last[1], last[2], last[3]
            c = f"s{r}" if wd == 32 else f"(uint16_t)s{r}"
            t, n = succ[0], succ[1]; ts = bb[t][0]
            if len(ts) == 1 and ts[0][0] in ("jmp", "goto") and not (ts[0][0] == "jmp" and (ts[0][2] or self.at[ts[0][1]] not in S)):
                out.append(f"    if ({c} {eq} 0) goto L{bb[t][1][0]};")
                x = bb[t][1][0]
            else: out.append(f"    if ({c} {eq} 0) goto L{t};")
            out.append(f"    goto L{n};")
            cp = (lin, quad, ins, mask, q_all)
            if npred[n] == 1: states[n] = cp
            return
        if not last or last[0] not in ("jmp", "goto", "ret", "ib", "stop", "exit", "opaque"):
            if succ: out.append(f"    goto L{succ[0]};")
        if last and last[0] in ("jmp", "goto") and len(succ) == 1 and npred[succ[0]] == 1: states[succ[0]] = (lin, quad, ins, mask, q_all)

    def word(self, q, c, out, temps):
        """Name of the 32-bit value at word c/4 of a loaded quadword (c "any": at the byte its address names), read where the quadword was."""
        if q.get("at") is None or not q["a"]: return None
        if c not in q["w"]:
            n = f"w{q['id']}_{c}"; temps.append(n); q["w"][c] = n
            q.setdefault("blk", out)
            out[q["at"]] += f" {n} = " + (f"rf_ldr(ls, {q['a']});" if c == "any" else f"rf_ldw(ls, ({q['a']} & ~15u) + {c}u);")
        return q["w"][c]

def regs_of(m): return sum(1 << r for r in range(128) if m >> (4 * r) & 15)
def quad_text(v): return "_mm_setr_epi32(" + ", ".join(f"(int)0x{v >> s & 0xFFFFFFFF:X}u" for s in (96, 64, 32, 0)) + ")"
def const_word(fn, v):
    if fn == "quad": return v >> 96
    if fn == "ilhu": return v << 16 & 0xFFFFFFFF
    if fn == "ilh": return (v & 0xFFFF) * 0x10001
    if fn == "fsmbi": return sum(255 << (8 * (3 - b)) for b in range(4) if v >> (15 - b) & 1)
    return v & 0xFFFFFFFF
def load_reg(r, m): return f"s{r} = ctx->gpr[{r}]._u32[0];" if m == 1 else f"v{r} = RF_X(ctx->gpr[{r}]); s{r} = RF_W0(v{r});"
def store_reg(r, m): return f"ctx->gpr[{r}]._u32[0] = s{r};" if m == 1 else f"ctx->gpr[{r}] = RF_U(v{r});"
def load_all(m): return " ".join(load_reg(r, m >> (4 * r) & 15) for r in range(128) if m >> (4 * r) & 15)

PREAMBLE = r"""
/* spu_regflow begin */
#include <smmintrin.h>
extern volatile int g_ps3_ab;
static int s_rf_on = 1;                                      /* GT5P_SPU_WHOLE: 1 on, 0 off, 3 follows a GT5P_AB test */
/* Tests: rubbish into the registers nobody may read any more (any: live registers, all: those with more than word 0). */
#ifndef RF_POISON
#define RF_POISON(ctx, any0, any1, all0, all1)
#endif
#define RF_ON() (s_rf_on == 1 || (s_rf_on == 3 && g_ps3_ab))
static __forceinline u128 RF_U(__m128i v) { u128 r; memcpy(&r, &v, 16); return r; }
static __forceinline __m128i RF_X(u128 v) { __m128i r; memcpy(&r, &v, 16); return r; }
#define RF_V(s) _mm_cvtsi32_si128((int)(s))
#define RF_W0(v) ((uint32_t)_mm_cvtsi128_si32(v))
#define RF_W1(v) ((uint32_t)_mm_extract_epi32(v, 1))
#define RF_ZERO _mm_setzero_si128()
#define RF_IRQ(ctx) (!g_spu_chain_back || g_spu_stack_reset_n || ((ctx)->int_enable && ((ctx)->event_status & (ctx)->event_mask)))
#define RF_TAIL(f) __attribute__((musttail)) return f(ctx)
#define RF_RET(w) do { ctx->pc = (w); if (ctx->host_depth == 0) g_spu_trampoline_fn = spu_indirect_branch; return; } while (0)
#define RF_CALL(f, ret) do { const int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; f(ctx); spu_drain_call(ctx, ret); ctx->host_depth--; spu_img_restore(ctx, _si); } while (0)
#define RF_ICALL(t, ret) do { const int32_t _si = (int32_t)ctx->image_id; const uint32_t _ibt = (t) & 0x3FFFCu; void (*_f)(spu_context*); ctx->pc = (t); ctx->host_depth++; \
    _f = spu_ib_direct_ok(ctx, ret, _ibt) ? s_ib_fn[_ibt >> 2] : NULL; if (_f) { ctx->pc = _ibt; _f(ctx); } else spu_indirect_branch(ctx); \
    spu_drain_call(ctx, ret); ctx->host_depth--; spu_img_restore(ctx, _si); } while (0)
#define RF_BS _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12)
static __forceinline __m128i rf_ldq(const uint8_t* ls, uint32_t a) { return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + (a & 0x3FFF0u))), RF_BS); }
static __forceinline void rf_stq(uint8_t* ls, uint32_t a, __m128i v) { _mm_storeu_si128((__m128i*)(ls + (a & 0x3FFF0u)), _mm_shuffle_epi8(v, RF_BS)); }
static __forceinline uint32_t rf_ldw(const uint8_t* ls, uint32_t a) { uint32_t w; memcpy(&w, ls + (a & 0x3FFFCu), 4); return __builtin_bswap32(w); }
/* the four bytes from byte a on, going round inside its quadword: word 0 of lqd + rotqby */
static __forceinline uint32_t rf_ldr(const uint8_t* ls, uint32_t a) {
    uint64_t q; uint32_t w;
    if (__builtin_expect((a & 15u) <= 12u, 1)) { memcpy(&w, ls + (a & 0x3FFFFu), 4); return __builtin_bswap32(w); }
    memcpy(&w, ls + (a & 0x3FFF0u) + 12, 4); q = (uint64_t)__builtin_bswap32(w) << 32; memcpy(&w, ls + (a & 0x3FFF0u), 4); q |= __builtin_bswap32(w);
    return (uint32_t)(q >> (32 - 8 * (a & 3u)));
}
/* one element of b replaced, at the place byte address p has in a quadword: cbd/chd/cwd/cdd and shufb in one */
static __forceinline __m128i rf_insw(__m128i b, uint32_t w, uint32_t p) { return _mm_blendv_epi8(b, _mm_set1_epi32((int)w), _mm_cmpeq_epi32(_mm_set1_epi32((int)(p >> 2 & 3u)), _mm_setr_epi32(0,1,2,3))); }
static __forceinline __m128i rf_insh(__m128i b, uint32_t w, uint32_t p) { return _mm_blendv_epi8(b, _mm_set1_epi16((short)w), _mm_cmpeq_epi16(_mm_set1_epi16((short)((p >> 1 & 7u) ^ 1u)), _mm_setr_epi16(0,1,2,3,4,5,6,7))); }
static __forceinline __m128i rf_insb(__m128i b, uint32_t w, uint32_t p) { return _mm_blendv_epi8(b, _mm_set1_epi8((char)w), _mm_cmpeq_epi8(_mm_set1_epi8((char)((p & 15u) ^ 3u)), _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15))); }
static __forceinline __m128i rf_insd(__m128i b, __m128i a, uint32_t p) { return _mm_blendv_epi8(b, _mm_unpacklo_epi64(a, a), _mm_cmpeq_epi32(_mm_set1_epi32((int)(p >> 3 & 1u)), _mm_setr_epi32(0,0,1,1))); }
static __forceinline void rf_stw(uint8_t* ls, uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(ls + (a & 0x3FFFCu), &v, 4); }
static __forceinline void rf_sth(uint8_t* ls, uint32_t a, uint32_t v) { const uint16_t h = __builtin_bswap16((uint16_t)v); memcpy(ls + (a & 0x3FFFEu), &h, 2); }
static __forceinline void rf_stb(uint8_t* ls, uint32_t a, uint32_t v) { ls[a & 0x3FFFFu] = (uint8_t)v; }
static __forceinline void rf_std(uint8_t* ls, uint32_t a, uint32_t v, uint32_t w) { const uint64_t d = __builtin_bswap64((uint64_t)v << 32 | w); memcpy(ls + (a & 0x3FFF8u), &d, 8); }
"""
KCHECK = r"""/* The read-only data built into the procedures above: is it still what the program brought along? */
static __declspec(noinline) int rf_consts_bad(uint32_t a) {
    s_rf_on = 0; fprintf(stderr, "[spu-whole] @@: data at 0x%X is not the program's own, back to the old code\n", a); return 0;
}
static int rf_consts_ok(const spu_context* ctx) {                /* and the stack pointer: every write of it adds a multiple of 16 */
    const uint8_t* const ls = ctx->ls;
    if (ctx->gpr[1]._u32[0] & @SP@) return rf_consts_bad(ctx->gpr[1]._u32[0]);
    for (unsigned i = 0; i < sizeof rf_k / sizeof *rf_k; i++) if (memcmp(ls + rf_k[i].a, rf_k[i].b, 16)) return rf_consts_bad(rf_k[i].a);
    return 1;
}
"""
def apply(final, gen, code):
    """The image's file with the new procedures in front of the old pieces, and every procedure's piece going there first."""
    m = re.search(rf"^void {gen.prefix}[0-9A-F]{{8}}\(spu_context\* ctx\) \{{", final, re.M); i = m.start()
    if "RF_ICALL(" in code and "s_ib_fn[0x10000]" not in final[:i]:             # the table of spu_ib_direct.py, for calls through pointers
        reg = "spu_register_function(e->addr, e->func);"; assert final.count(reg) == 1
        final = final[:i] + "static void (*s_ib_fn[0x10000])(spu_context*);\n" + final[i:].replace(reg, "{ " + reg + " s_ib_fn[(e->addr >> 2) & 0xFFFFu] = e->func; }")
        i = re.search(rf"^void {gen.prefix}[0-9A-F]{{8}}\(spu_context\* ctx\) \{{", final, re.M).start()
    head, rest = final[:i], final[i:]; ks = sorted(gen.kq.items())
    if ks or gen.sp16:                                                          # looked at once for every job, where the program starts
        code += "static const struct { uint32_t a; uint8_t b[16]; } rf_k[] = {\n" + "\n".join(f"    {{ 0x{a:X}u, {{ {', '.join(map(str, b))} }} }}," for a, b in ks or [next((q, gen.body[q - gen.base:q - gen.base + 16]) for q in range(gen.base, gen.base + 16, 16))]) + "\n};\n" + KCHECK.replace("@SP@", "15u" if gen.sp16 else "0u").replace("@@", gen.prefix[len("gt5p_"):-len("_spu_func_")])
    for e in gen.procs:
        h = f"void {gen.prefix}{e:08X}(spu_context* ctx) {{"; assert rest.count(h) == 1, h
        k = rest.index(h) + len(h) + 1; go = f"        if (RF_ON(){' && rf_consts_ok(ctx)' if (ks or gen.sp16) and e in gen.ent else ''}) RF_TAIL({gen.rf}{e:08X});\n"
        while "/* spu_native_patch */" in (l := rest[k:rest.index("\n", k) + 1]):   # that step puts its line back right under the head
            if "const int _r = " not in l: go = ""                               # not one that can decline: the old piece stays as it is
            k += len(l)
        rest = rest[:k] + go + rest[k:]
    r = re.search(r"void \w+_spu_recomp_register\(void\) \{", rest)
    rest = rest[:r.end()] + ' { const char* e = getenv("GT5P_SPU_WHOLE"); const char* o = getenv("GT5P_SPU_WHOLE_ONLY"); s_rf_on = e && *e && (!o || strstr(o, "@@")) ? atoi(e) : 1; }'.replace("@@", gen.prefix[len("gt5p_"):-len("_spu_func_")]) + rest[r.end():]
    return head + PREAMBLE + code + "/* spu_regflow end */\n" + rest

ROOT = Path(__file__).resolve().parent.parent
GEN = ROOT / "generated" / "spu_lifted"
# Programs whose recorded jobs come out the same and take less time (missing ones are skipped: the two versions have
# their own addresses). Exact but slower, so not here: b016E1B00, b01673D80, b01711A80 (01.04), b01547B80, b014D6D00, b0156EB80 (02.11).
TARGETS = (
    # 01.04; the first is the scene (W6)
    "b0173BF00", "b016D2700", "b01788E00", "b0167A280", "b016AD700", "b01968CC0", "b01777C80", "b01764200",
    "b01765480", "b01783080", "b0168E680", "b016B5B00", "b0165A700", "b0177D900", "b01769000", "b01708680",
    # 02.11; the first is the scene (W6)
    "b01599C80", "b01538880", "b014DD280", "b015DCC00", "b015DE780", "b01512080", "b015C3980", "b01564A80",
    "b0151A400", "b015E9D80", "b015E5080", "b017B6500", "b015C8780",
)
# What these call through pointers puts values into registers it never set (three words of four), so leftovers of the
# caller end up in local store: every register has to be right at such a call.
CALLS_READ_ALL = {"b01673D80", "b014D6D00"}  # the same program in 01.04 and 02.11
MARK = "/* spu_regflow "

def before_merge(folder):
    """The lifted text before spu_w6_merge.py and spu_selfloop.py rewrote it for speed."""
    return next(f for f in (folder / ("spu_recomp.c" + x) for x in (".w6merge.orig", ".selfloop.orig", "")) if f.exists())

def build(folder, body, final=None):
    src = before_merge(folder); final = final or (folder / "spu_recomp.c").read_text(encoding="utf-8")
    gen = Gen(src, body, 0x4000, True, [0x4000 + int.from_bytes(body[16:20], "big")])     # the entry is in the program's header
    if gen.bad: raise Bad(f"{folder.name}: not understood: {list(gen.bad)[:3]}")
    code = gen.generate()
    return apply(final, gen, code), gen

def patch(name, mode):
    f = GEN / name / "spu_recomp.c"; o = f.with_name("spu_recomp.c.regflow.orig")
    if mode == "--restore":
        if o.exists(): f.write_bytes(o.read_bytes()); o.unlink(); return 0, f"{name}: restored"
        return 0, f"{name}: nothing to restore"
    text = f.read_text(encoding="utf-8"); done = MARK in text
    base = o.read_text(encoding="utf-8") if done and o.exists() else text
    body = (ROOT / "analysis" / "spu" / f"body_{name[1:]}.bin").read_bytes()
    key = hashlib.sha256(Path(__file__).read_bytes() + before_merge(f.parent).read_bytes() + base.encode() + body).hexdigest()[:16]
    head = f"{MARK}{key} */\n"
    if text.startswith(head): return 0, f"{name}: up to date"
    if mode == "--check": return 1, f"{name}: NOT PATCHED"
    if done and not o.exists(): return 1, f"{name}: patched, but spu_recomp.c.regflow.orig is missing: lift again"
    new, gen = build(f.parent, body, base)
    o.write_text(base, encoding="utf-8", newline=""); f.write_text(head + new, encoding="utf-8", newline="")
    return 0, f"{name}: {len(gen.procs)} procedures, {gen.nblocks} blocks"

def main():
    a = sys.argv[1:]
    if a[:1] == ["--one"] and len(a) >= 3:
        opt = dict(zip(a[3::2], a[4::2])); folder = Path(opt.get("--gen", GEN)) / a[1]
        body = Path(opt.get("--body", ROOT / "analysis" / "spu" / f"body_{a[1][1:]}.bin")).read_bytes()
        new, gen = build(folder, body); Path(a[2]).write_text(new, encoding="utf-8", newline="\n")
        print(f"{a[1]}: {len(gen.procs)} procedures, {gen.nblocks} blocks, {gen.nib - gen.nresolved} jumps not known"); return 0
    mode = a[0] if a else ""
    if len(a) > 1 or mode not in ("", "--check", "--restore"): sys.exit(__doc__)
    names = [t for t in TARGETS if (GEN / t / "spu_recomp.c").exists()]
    for o in GEN.glob("*/spu_recomp.c.regflow.orig"):                          # patched by an older list
        if o.parent.name not in TARGETS:
            if mode == "--check": print(f"{o.parent.name}: patched but not listed"); return 1
            print("no longer listed,", patch(o.parent.name, "--restore")[1])
    from concurrent.futures import ProcessPoolExecutor
    if len(names) > 1 and not mode:
        with ProcessPoolExecutor(min(4, len(names))) as pool: res = list(pool.map(patch, names, [mode] * len(names)))
    else: res = [patch(n, mode) for n in names]
    for _, t in res: print("spu_regflow:", t)
    return max((r for r, _ in res), default=0)

if __name__ == "__main__":
    sys.exit(main())
