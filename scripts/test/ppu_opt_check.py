#!/usr/bin/env python3
"""Compare lifted PPU functions with what scripts/ppu_opt.py made of them.

    set PPU_OPT_DUMP=<dump>
    ppu_opt.py <generated> <fast>
    ppu_opt_check.py <generated> <fast> <dump> <work folder> [--count 9000] [--seeds 24] [--jobs 6]

Takes a sample of functions, all those with a rare line first, and compiles both texts of each with calls, firmware
and memory replaced by a test bench. Both run from the same random registers and memory. Compared: every call (order,
target, and the registers the target reads or a callee must preserve), the registers the caller may read at the exit,
and all of the memory. After a call both sides get the same new values in every register the callee may change.
Needs no game run; the work folder holds game-derived source, so keep it out of the repository.
"""
import argparse
import collections
import concurrent.futures as cf
import glob
import os
import pickle
import random
import re
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import ppu_opt as P  # noqa: E402

DEF = re.compile(r"^(?:PPU_HOT\(\w+\) )?void func_([0-9A-F]{8})\(ppu_context\*[^{;]*\) \{\n(.*?)^\}", re.M | re.S)
SHAPE = re.compile(r"0x[0-9A-Fa-f]+|(?<=func_)[0-9A-F]{8}|(?<=loc_)[0-9A-F]+|\b\d+\b|(?<=_[rfv])\d+|(?<=c[iud])\d")

BENCH = r'''
#include <setjmp.h>
#include <stdlib.h>
#include <vector>
#define A_SIZE 65536u
#define A_PAD 512u
/* not static: the compiler must assume longjmp's target reads it, or it drops stores before a cut */
extern "C" { alignas(128) uint8_t arena[A_SIZE + 2 * A_PAD]; }

#define T_P(ea) (arena + A_PAD + ((uint32_t)(ea) & (A_SIZE - 1)))
struct ppu_mm { uint8_t* vb; };
struct Mask { unsigned __int128 ref, mod; };
struct Ev { int kind; uint32_t to; ppu_context c; unsigned __int128 m; };
static std::vector<Ev> evs;
static uint32_t steps, limit_steps, calls; static uint64_t seed0; static jmp_buf out;
static uint64_t mix(uint64_t x) { x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 27; x *= 0x94D049BB133111EBull; return x ^ (x >> 31); }
static void T_step() { if (++steps > limit_steps) longjmp(out, 1); }
static uint64_t gval(uint64_t h) {
    switch (h & 7) { case 0: return 0; case 1: case 2: return (h >> 8) & 15; case 3: return (uint64_t)(int64_t)(int32_t)(h >> 20);
        case 4: return (uint64_t)-(int64_t)((h >> 8) & 15); case 5: return h; default: return 0x10000000u + ((h >> 8) & 0xFFFF); } }
static float fval(uint64_t h) { static const float t[8] = { 0.f, 1.f, -1.f, .5f, 2.f, -3.25f, 100.f, 1e-3f }; return (h & 8) ? t[h & 7] : (float)((int32_t)(h >> 32)) / 65536.f; }
static uint32_t word(uint64_t h) { uint32_t w; if (h & 0x100) w = (uint32_t)gval(h >> 9); else { float f = fval(h >> 9); memcpy(&w, &f, 4); if ((w & 0x7F800000u) == 0x7F800000u) w = 0; } return __builtin_bswap32(w); }
static void setreg(ppu_context* c, int b, uint64_t h) {
    if (b < 32) c->gpr[b] = gval(h); else if (b < 64) c->fpr[b - 32] = fval(h);
    else if (b < 96) for (int i = 0; i < 4; i++) c->vr[b - 64].w[i] = word(mix(h + i));
    else if (b < 104) { const int s = 28 - 4 * (b - 96); c->cr = (c->cr & ~(0xFu << s)) | ((2u << (h % 3)) << s); }
    else if (b == 104) c->xer = (uint32_t)(h & 1) << 29; else c->ctr = (h & 15) + 1; }
/* A float that is only loaded and stored again: the compiler may drop the trip through double, and then a signalling
 * NaN keeps its quiet bit clear (as on the console). One differing bit 0x40, or two NaNs in a double, is counted as that, not as a difference. */
static long quiet;
static bool nan_bit(const void* a, const void* b, int n) { int d = 0; for (int i = 0; i < n; i++) { const int x = ((const uint8_t*)a)[i] ^ ((const uint8_t*)b)[i]; if (x && x != 0x40) return false; d += x != 0; }
    if (!d || (n < 16 && d > 1)) return false; quiet++; return true; }
static bool same_(const ppu_context* a, const ppu_context* b, int r) {
    if (r < 32) return a->gpr[r] == b->gpr[r]; if (r < 64) return !memcmp(&a->fpr[r - 32], &b->fpr[r - 32], 8);
    if (r < 96) return !memcmp(&a->vr[r - 64], &b->vr[r - 64], 16);
    if (r < 104) { const int s = 28 - 4 * (r - 96); return ((a->cr >> s) & 15) == ((b->cr >> s) & 15); }
    return r == 104 ? ((a->xer ^ b->xer) >> 29 & 1) == 0 : a->ctr == b->ctr; }
static bool same(const ppu_context* a, const ppu_context* b, int r) { return same_(a, b, r) || (r < 32 && nan_bit(&a->gpr[r], &b->gpr[r], 8)) || (r >= 32 && r < 64 && a->fpr[r - 32] != a->fpr[r - 32] && b->fpr[r - 32] != b->fpr[r - 32] && ++quiet) || (r >= 32 && r < 64 && nan_bit(&a->fpr[r - 32], &b->fpr[r - 32], 8)) || (r >= 64 && r < 96 && nan_bit(&a->vr[r - 64], &b->vr[r - 64], 16)); }
static void ev(int k, uint32_t to, ppu_context* c, unsigned __int128 m, unsigned __int128 mod) {
    if (evs.size() >= 150) longjmp(out, 1);
    evs.push_back({ k, to, *c, m }); calls++;
    for (int b = 0; b < 106; b++) if (mod >> b & 1) setreg(c, b, mix(seed0 + calls * 1009 + b)); }
#define M128(hi, lo) ((unsigned __int128)(hi) << 64 | (lo))
#define T_call(to, m, mod) ev(1, to, ctx, m, mod)
#define T_tail(to, m) ev(2, to, ctx, m, 0)
#define T_r(T, bs, a) ({ T v_; memcpy(&v_, T_P(a), sizeof v_); (T)bs(v_); })
#define T_w(T, bs, a, x) do { T v_ = bs((T)(x)); memcpy(T_P(a), &v_, sizeof v_); } while (0)
#define ID(x) (x)
#define vm_read8(a) T_r(uint8_t, ID, a)
#define vm_read16(a) T_r(uint16_t, __builtin_bswap16, a)
#define vm_read32(a) T_r(uint32_t, __builtin_bswap32, a)
#define vm_read32_np(a) vm_read32(a)
#define vm_read64(a) T_r(uint64_t, __builtin_bswap64, a)
#define vm_write8(a, v) T_w(uint8_t, ID, a, v)
#define vm_write16(a, v) T_w(uint16_t, __builtin_bswap16, a, v)
#define vm_write32(a, v) T_w(uint32_t, __builtin_bswap32, a, v)
#define vm_write64(a, v) T_w(uint64_t, __builtin_bswap64, a, v)
static int ppu_stwcx32(uint64_t ea, uint32_t, uint32_t v) { vm_write32(ea, v); return (steps & 3) != 0; }
static int ppu_stdcx64(uint64_t ea, uint64_t, uint64_t v) { vm_write64(ea, v); return (steps & 3) != 0; }
#define ppu_sc32(c, ea, v) ppu_stwcx32(ea, 0, v)
#define ppu_sc64(c, ea, v) ppu_stdcx64(ea, 0, v)
#define ppu_lwarx(c, m, a) ({ uint32_t x_ = vm_read32(a); (c)->reserve_addr = (uint32_t)(a); (c)->reserve_value = x_; x_; })
#define ppu_ldarx(c, m, a) ({ uint64_t x_ = vm_read64(a); (c)->reserve_addr = (uint32_t)(a); (c)->reserve_value = x_; x_; })
#define PPU_BACK ((void)0)
#define ppu_timebase_now() ((uint64_t)steps * 77)
'''

MAIN = r'''
struct Case { uint32_t a; void (*f[2])(ppu_context*); unsigned __int128 m; };
static const Case cases[] = {
%s};
static const char* rv(const ppu_context* c, int r) { static char t[4][48]; static int n; char* b = t[n++ & 3];
    if (r < 32) snprintf(b, 48, "%%llX", (unsigned long long)c->gpr[r]); else if (r < 64) { uint64_t x; memcpy(&x, &c->fpr[r - 32], 8); snprintf(b, 48, "%%llX", (unsigned long long)x); }
    else if (r < 96) snprintf(b, 48, "%%08X %%08X %%08X %%08X", __builtin_bswap32(c->vr[r - 64].w[0]), __builtin_bswap32(c->vr[r - 64].w[1]), __builtin_bswap32(c->vr[r - 64].w[2]), __builtin_bswap32(c->vr[r - 64].w[3]));
    else snprintf(b, 48, "cr %%08X xer %%08X ctr %%llX", c->cr, c->xer, (unsigned long long)c->ctr); return b; }
static uint8_t mem0[sizeof arena], mem1[sizeof arena];
static const char* rn(int r) { static char b[8]; const char* k = r < 32 ? "r" : r < 64 ? "f" : r < 96 ? "v" : r < 104 ? "cr" : r == 104 ? "xer" : "ctr";
    if (r < 104) snprintf(b, 8, "%%s%%d", k, r < 96 ? r & 31 : r - 96); else snprintf(b, 8, "%%s", k); return b; }
int main(int argc, char** argv) {
    const int seeds = atoi(argv[1]); long runs = 0, cut = 0, bad = 0, events = 0, nans = 0;
    for (const Case& k : cases) for (int s = 0; s < seeds; s++) {
        seed0 = mix(k.a * 65537ull + s); static ppu_context c0, r[2]; memset(&c0, 0, sizeof c0);
        for (int b = 0; b < 106; b++) setreg(&c0, b, mix(seed0 + b));
        c0.gpr[1] = 0xD0008000u; c0.gpr[2] = 0x10004000u;
        for (size_t i = 0; i < sizeof mem0; i += 4) { const uint32_t w = word(mix(seed0 + 7777 + i)); memcpy(mem0 + i, &w, 4); }
        std::vector<Ev> e[2]; int ab[2]; uint32_t st[2];
        for (int v = 0; v < 2; v++) {
            r[v] = c0; memcpy(arena, mem0, sizeof arena); evs.clear(); steps = calls = 0; limit_steps = 2000;
            static volatile int hit; hit = 0;
            if (!setjmp(out)) k.f[v](&r[v]); else hit = 1;
            ab[v] = hit; st[v] = steps; if (!v) memcpy(mem1, arena, sizeof arena); e[v] = evs; }
        runs++; cut += ab[0]; events += (long)e[0].size();
        char why[200] = ""; const long q0 = quiet;
        if (ab[0] != ab[1] || st[0] != st[1] || e[0].size() != e[1].size()) snprintf(why, 200, "path: cut %%d/%%d steps %%u/%%u events %%zu/%%zu", ab[0], ab[1], st[0], st[1], e[0].size(), e[1].size());
        for (size_t i = 0; !*why && i < e[0].size(); i++) {
            const Ev &x = e[0][i], &y = e[1][i];
            if (x.kind != y.kind || x.to != y.to || x.c.lr != y.c.lr) { snprintf(why, 200, "event %%zu: target %%08X/%%08X", i, x.to, y.to); break; }
            for (int b = 0; b < 106; b++) if (x.m >> b & 1 && !same(&x.c, &y.c, b)) { snprintf(why, 200, "event %%zu (kind %%d to %%08X): %%s %%s / %%s", i, x.kind, x.to, rn(b), rv(&x.c, b), rv(&y.c, b)); break; } }
        if (!*why && !ab[0]) for (int b = 0; b < 106; b++) if (k.m >> b & 1 && !same(&r[0], &r[1], b)) { snprintf(why, 200, "exit: %%s %%s / %%s", rn(b), rv(&r[0], b), rv(&r[1], b)); break; }
        if (!*why) for (size_t i = 0; i < sizeof arena; i++) if (arena[i] != mem1[i] && !((arena[i] ^ mem1[i]) == 0x40 && ++quiet)) { const uint8_t *p = mem1 + (i & ~3ull), *q = arena + (i & ~3ull); snprintf(why, 200, "memory at %%zu: %%02X%%02X%%02X%%02X / %%02X%%02X%%02X%%02X", i, p[0], p[1], p[2], p[3], q[0], q[1], q[2], q[3]); break; }
        if (quiet != q0) { nans++; continue; }      /* what follows from such a bit differs too: nothing more to learn */
        if (*why) { if (bad++ < 40) printf("BAD func_%%08X seed %%d %%s\n", k.a, s, why); break; } }
    printf("SUM %%zu %%ld %%ld %%ld %%ld %%ld\n", sizeof cases / sizeof cases[0], runs, cut, events, nans, bad); return bad != 0; }
'''


def m128(m):
    return "M128(0x%Xull, 0x%Xull)" % (m >> 64, m & (1 << 64) - 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("generated"), ap.add_argument("fast"), ap.add_argument("dump"), ap.add_argument("work")
    ap.add_argument("--count", type=int, default=9000)
    ap.add_argument("--seeds", type=int, default=24)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--pick", type=int, default=1, help="seed of the random part of the sample")
    ap.add_argument("--only", default="", help="these functions (addresses, comma separated)")
    ap.add_argument("--cc", default="C:/Program Files/LLVM/bin/clang++.exe")
    o = ap.parse_args()
    os.makedirs(o.work, exist_ok=True)
    Z = pickle.load(open(o.dump, "rb"))
    P.rules(False)
    ref, mod, retl = Z["ref"], Z["mod"], Z["retl"]
    texts, pre = [{}, {}], None
    for v, d in enumerate((o.generated, o.fast)):
        for p in sorted(glob.glob(os.path.join(d, "ppu_recomp_[0-9]*.cpp"))):
            s = open(p, encoding="latin-1", newline="").read().replace("\r\n", "\n")
            if v == 0 and pre is None and "setjmp_patch" not in s and "gt5p_" not in s[:20000]:
                pre = s[:DEF.search(s).start()]
            for m in DEF.finditer(s):
                texts[v][int(m[1], 16)] = m[2]
    able = [a for a in texts[0] if a in texts[1] and a in retl and a not in Z["opaque"] and len(texts[0][a]) < 60000]
    shape, of = collections.Counter(), {}
    for a in able:
        of[a] = {SHAPE.sub("#", x.strip()) for x in texts[0][a].split("\n")}
        shape.update(of[a])
    rare = {s for s, n in shape.items() if n <= 40}
    pick, seen = [], collections.Counter()
    for a in able:                                  # every rare line, and up to 12 functions of each other one
        if of[a] & rare or any(seen[s] < 12 for s in of[a]):
            pick.append(a)
            seen.update(of[a])
    rest = sorted(set(able) - set(pick))
    random.Random(o.pick).shuffle(rest)
    first = len(pick)
    pick = [int(x, 16) for x in o.only.split(",")] if o.only else (pick + rest)[:max(o.count, 0)]
    print("%d functions, %d comparable, %d line shapes; %d in the sample (%d for their lines)" % (len(texts[0]), len(able), len(shape), len(pick), min(first, len(pick))))
    o.runtime = os.path.join(os.environ.get("PS3RECOMP_DIR", "scratch/runtime"), "runtime", "ppu")
    full, nv = P.ALL, P.NV
    # The rewritten text has its floating point from the runtime's ppu_fp.h, the lifted text its own helpers of the
    # same names: both stand in one file here, so the header's get another name.
    fp = open(os.path.join(o.runtime, "ppu_fp.h"), encoding="utf-8").read()
    fpn = sorted(set(re.findall(r"^static [^\n(]*\b(ppu_f\w+)\(", fp, re.M)) | {m + s for m in re.findall(r"^PPU_FP_OP\((\w+),", fp, re.M) for s in ("", "s")})
    fpre = re.compile(r"\b(%s)\b" % "|".join(fpn))
    fphead = "".join("#define %s new_%s\n" % (n, n) for n in fpn) + '#include "ppu_fp.h"\n' + "".join("#undef %s\n" % n for n in fpn)

    def bench(s, v, a):
        call = lambda t: "T_call(0x%Xu, %s, %s);" % (t, m128(P.both(ref.get(t, full)) & ~0 | nv), m128(mod.get(t, full)))
        tail = lambda t: "{ T_tail(0x%Xu, %s); return; }" % (t, m128(P.both(ref.get(t, full)) | nv | retl[a]))
        ind = m128(P.INDREF | nv)
        ic, it = "T_call(0, %s, %s);" % (ind, m128(full & ~2)), "{ T_tail(0, %s); return; }" % ind
        s = re.sub(r"\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_([0-9A-F]{8}); return; \}", lambda m: tail(int(m[1], 16)), s)
        s = re.sub(r"\[\[clang::musttail\]\] return func_([0-9A-F]{8})\(ctx\);", lambda m: tail(int(m[1], 16)), s)
        s = re.sub(r"\bfunc_([0-9A-F]{8})\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?", lambda m: call(int(m[1], 16)), s)
        s = re.sub(r"ps3_indirect_tail\(ctx\); return;|PPU_ITAIL\(ctx\);", it, s)
        s = re.sub(r"(?:ps3_indirect_call|ppu_icall)\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?", ic, s)
        s = re.sub(r"ps3_hle_call\((\w+), ctx\);", "T_call(\\1, %s, %s);" % (m128(P.HLEREF | nv), m128(P.HLEMOD & ~nv)), s)
        s = s.replace("lv2_syscall(ctx);", "T_call(1, %s, %s);" % (m128(P.HLEREF | nv), m128(P.HLEMOD & ~nv)))
        s = re.sub(r"(?:vm_base|_mm\.vb) \+ \(uint32_t\)(ea\b|\(ea & ~0xFULL\))", r"T_P(\1)", s)
        s = re.sub(r"\bgoto (loc_[0-9A-F]+);", r"{ T_step(); goto \1; }", s).replace("PPU_MM_SNAP", "").replace("(ctx, &_mm, ", "(ctx, 0, ")
        left = re.search(r"_mm\b|vm_base|DRAIN|musttail|\bfunc_", s)
        if left:
            raise SystemExit("func_%08X: not covered by the bench: %s" % (a, s[left.start() - 80:left.end() + 80]))
        return "static void f%d_%08X(ppu_context* ctx) {\n%s}\n" % (v, a, s)

    order = list(pick)
    random.Random(2).shuffle(order)
    units = [order[i::o.jobs * 2] for i in range(o.jobs * 2)]

    def unit(i):
        src, exe = os.path.join(o.work, "u%d.cpp" % i), os.path.join(o.work, "u%d.exe" % i)
        cut = pre.index("/* VM base pointer") if "/* VM base pointer" in pre else 0
        head = re.sub(r"(?s)/\* VM base pointer.*?\} while\(0\)\n", "", pre) if cut else pre
        head = re.sub(r"(?m)^(?:extern )?(?:\"C\" )?.*ppu_timebase_now\(void\);\n", "", head).replace("#ifdef __cplusplus\n#else\n#endif\n", "")
        with open(src, "w", encoding="latin-1", newline="\n") as f:
            f.write(head + fphead + BENCH)
            for a in units[i]:
                f.write(bench(texts[0][a], 0, a) + fpre.sub(r"new_\1", bench(texts[1][a], 1, a)))
            f.write(MAIN % "".join("{ 0x%Xu, { f0_%08X, f1_%08X }, %s },\n" % (a, a, a, m128(retl[a] | nv)) for a in units[i]))
        r = subprocess.run([o.cc, "-O1", "-msse4.1", "-fms-extensions", "-w", "-I" + o.generated, "-I" + o.runtime, src, "-o", exe], capture_output=True, text=True)
        if r.returncode:
            return "COMPILE u%d\n%s" % (i, r.stderr[:3000])
        r = subprocess.run([exe, str(o.seeds)], capture_output=True, text=True, timeout=600)
        return r.stdout if r.returncode in (0, 1) else "CRASH u%d %d\n%s" % (i, r.returncode, r.stdout)

    tot, fail = [0] * 6, False
    with cf.ThreadPoolExecutor(o.jobs) as ex:
        for r in ex.map(unit, range(len(units))):
            for l in r.split("\n"):
                if l.startswith("SUM"):
                    tot = [x + int(y) for x, y in zip(tot, l.split()[1:])]
                elif l:
                    print(l)
                    fail = True
    print("%d functions, %d runs (%d cut at the step limit), %d calls and jumps compared, %d runs left at a NaN's quiet bit: %d functions differ" % tuple(tot))
    sys.exit(1 if fail or tot[5] else 0)


if __name__ == "__main__":
    main()
