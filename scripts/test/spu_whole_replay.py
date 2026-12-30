"""Whole recorded jobs (GT5P_W6_FIXTURE, for other programs than W6 also GT5P_W6_FIXTURE_EA; see w6_replay.py) through their program as it was and through the
procedures of scripts/spu_regflow.py: the same transfers in the same order with the same bytes, the same end state.

    python scripts/test/spu_whole_replay.py FIXTURES --w6 <spu_recomp.c with both> --wws <wwsjob spu_recomp.c with gt5p_chain_body_end>
        [--image b0173BF00]
        [--poison]  rubbish in every register that counts as dead, and jumps out to the old pieces at random
        [--time N]  cycles for a job, best of N, old and new
"""
import argparse, hashlib, os, re, shutil, subprocess, sys, tempfile, concurrent.futures as cf
from pathlib import Path
R = Path(__file__).resolve().parents[2]; sys.path.insert(0, str(R / "scripts/test")); import w6_replay as W
ap = argparse.ArgumentParser(); ap.add_argument("dir", type=Path); ap.add_argument("--w6", required=True); ap.add_argument("--wws", required=True)
ap.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR") or str(R / "scratch/runtime")); ap.add_argument("--inc", action="append", default=[])
ap.add_argument("--poison", action="store_true"); ap.add_argument("--time", type=int, default=0); ap.add_argument("--jobs", type=int, default=3); ap.add_argument("--keep", default="")
ap.add_argument("--image", default="b0173BF00", help="the program the jobs are of"); ap.add_argument("--w6inc", required=True, help="folder of its spu_recomp.h"); ap.add_argument("--wwsinc", required=True); ap.add_argument("--cflags", default=""); A = ap.parse_args()
h = W.HARNESS_C.replace("gt5p_b0173BF00_", f"gt5p_{A.image}_")
if A.image != "b0173BF00":                                    # the queue of another workload, and what the manager's interrupt does to the SPURS line
    h = h.replace("h->ea == 0x019E1700u && h->lsa == 0x00080u", "(h->lsa == 0x00080u || h->lsa == 0x00100u)")
    # the next job's description, of any size, and after it that job's inputs, which go to buffers of their own
    h = h.replace("static int is_wws_irq_prefetch(const MfcOpHeader* h) {", """static int s_next;
static int is_wws_irq_prefetch(const MfcOpHeader* h) {
    const uint32_t g_ = h->cmd & ~0x100u;
    if (g_ >= 0x40u && g_ <= 0x42u && (h->lsa == 0x00C00u || s_next)) { s_next = 1; return 1; }""")
    h = h.replace("    OpRec* r = &s_ops[s_op_idx++];", "    OpRec* r = &s_ops[s_op_idx++]; if (r->h.lsa == 0xC00u && !is_atom && !is_put) s_next = 1;   /* the manager fetched it itself, before the program */", 1)
# RF_PROF=<file>: samples of the running thread, 5000 a second, as addresses in the exe (scripts/test/spu_whole_prof.py reads them)
PROF = r"""
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <windows.h>
static HANDLE s_main; static FILE* s_prof;
static DWORD WINAPI prof_thread(void* p) {
    const char* base = (const char*)GetModuleHandleA(0); LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); (void)p;
    for (;;) {
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL; QueryPerformanceCounter(&a);
        do { _mm_pause(); QueryPerformanceCounter(&b); } while (b.QuadPart - a.QuadPart < f.QuadPart / 5000);
        SuspendThread(s_main); int ok = GetThreadContext(s_main, &c); ResumeThread(s_main);
        if (ok) fprintf(s_prof, "%llx\n", (unsigned long long)((const char*)c.Rip - base));
    }
}
static void prof_start(void) {
    const char* e = getenv("RF_PROF"); if (!e) return;
    s_prof = fopen(e, "a"); DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_main, 0, 0, DUPLICATE_SAME_ACCESS); CreateThread(0, 0, prof_thread, 0, 0, 0);
}
"""
def ed(o, n, c=1):
    global h
    assert h.count(o) == c, (h.count(o), o); h = h.replace(o, n)
ed("int g_spu_ib_direct = 0;", "int g_spu_ib_direct = 1; volatile int g_ps3_ab = 1; volatile int g_gt5p_spu_merge = 1; volatile int g_gt5p_pm_chain = 0; int gt5p_pm_chain_slow(void) { return 0; } static int s_timing, s_chaos; static unsigned s_rnd = 1; static unsigned rnd(void) { return s_rnd = s_rnd * 1664525u + 1013904223u; }")
ed("int spu_ib_direct_init(void) { g_spu_ib_direct = 0; return 0; }", "int spu_ib_direct_init(void) { return 1; }")
ed("volatile int g_spu_tlc_fast = 0;", "volatile int g_spu_tlc_fast = 1;")
ed("void spu_wrch(spu_context* ctx, uint32_t channel, u128 value) {", "void spu_wrch(spu_context* ctx, uint32_t channel, u128 value) {\n    if (s_chaos) g_spu_chain_back = (rnd() >> 13) % 3 != 0;")
ed("    if (is_put) {\n", "    if (s_timing && is_put) { if (is_atom) ctx->atomic_stat = r->h.atomic_stat; return; }\n    if (is_put) {\n")
ed("        for (uint32_t k = 0; k < n; ++k) {\n            ctx->ls[(lsa + k) & 0x3FFFFu] = r->payload[k];\n        }", "        memcpy(ctx->ls + (lsa & 0x3FFFFu), r->payload, n);")
ed("    s_op_idx = 0; s_replay_done = 0;", "    ctx.resident_code[0].image_id = 1; ctx.resident_code[0].lsa = 0x4000; ctx.resident_code[0].size = 0x3C000;\n"
   "    unsigned long long best = ~0ull; int reps = argc > 2 ? atoi(argv[2]) : 0; s_chaos = argc > 3 ? atoi(argv[3]) : 0; s_rnd = 77u + (unsigned)s_chaos;\n    static spu_context c0; c0 = ctx; s_timing = reps > 0;\n  again:\n"
   "    if (s_timing) { ctx = c0; ctx.ls = ctx.ls_store; g_spu_trampoline_fn = NULL; }\n    unsigned long long t0 = __rdtsc();\n    s_op_idx = 0; s_replay_done = 0;")
ed("    /* Source-backed live handoff", "    if (s_timing) { t0 = __rdtsc() - t0; if (t0 < best) best = t0; if (--reps > 0) goto again; printf(\"%llu\\n\", best); return 0; }\n    /* Source-backed live handoff")
h = h.replace("#include <string.h>", "#include <string.h>\n#include <intrin.h>\n" + PROF, 1)
# What the job did, for the comparison of old and new code: every transfer with the bytes it sends, all of local store and the preserved registers at the end
ed("    while (s_op_idx < s_num_ops &&\n           (s_ops[s_op_idx]", """    if (!s_timing) { uint32_t w_[5] = {expect_cmd, lsa, ea, size, is_atom ? 0u : tag}; s_hash = mix(s_hash, w_, 20); if (is_put && size <= 16384u && lsa + size <= 262144u) s_hash = mix(s_hash, ctx->ls + lsa, size); s_did++; }
    while (s_op_idx < s_num_ops &&\n           (s_ops[s_op_idx]""")
ed("static void check_or_serve_single(", "static uint64_t s_hash = 14695981039346656037ull; static unsigned s_did;\nstatic uint64_t mix(uint64_t h_, const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; for (size_t i = 0; i < n; i++) h_ = (h_ ^ b[i]) * 1099511628211ull; return h_; }\nstatic void check_or_serve_single(")
ed("    /* Source-backed live handoff", "    { const char* o_ = getenv(\"RF_LS_OUT\"); FILE* f_ = o_ ? fopen(o_, \"wb\") : 0; if (f_) { fwrite(s_end_ls, 1, 262144, f_); fwrite(s_end_gpr, 1, 2048, f_); fclose(f_); } }\n    printf(\"DID %u transfers %016llx, local store %016llx, registers %016llx, off the recording %u\\n\", s_did, (unsigned long long)s_hash, (unsigned long long)mix(1469598103934665603ull, s_end_ls, 262144), (unsigned long long)mix(mix(1469598103934665603ull, s_end_gpr + 16, 16), s_end_gpr + 1280, 768), s_mismatches);\n    /* Source-backed live handoff")
ed("s_timing = reps > 0;", "s_timing = reps > 0; if (s_timing) prof_start();")
poison = "#define RF_POISON(c, a0, a1, w0, w1) do { const uint64_t a_[2] = {a0, a1}, w_[2] = {w0, w1}; for (int r_ = 0; r_ < 128; r_++) { if (!(a_[r_ >> 6] >> (r_ & 63) & 1)) (c)->gpr[r_]._u32[0] = 0xDEAD0000u + r_; if (!(w_[r_ >> 6] >> (r_ & 63) & 1)) (c)->gpr[r_]._u32[1] = (c)->gpr[r_]._u32[2] = (c)->gpr[r_]._u32[3] = 0xBEEF0000u + r_; } } while (0)\n"
files = sorted(A.dir.glob("w6_job_*.bin")); assert files, "no fixtures"
with tempfile.TemporaryDirectory(prefix="spuwhole_", ignore_cleanup_errors=True) as td:
    t = Path(A.keep or td); t.mkdir(exist_ok=True); (t / "h.c").write_text(h, encoding="utf-8")
    src = Path(A.w6).read_text(encoding="utf-8"); w6 = t / "w6.c"; w6.write_text((poison if A.poison else "") + src, encoding="utf-8")
    rt = Path(A.runtime); inc = [rt / "include", rt / "runtime/spu", rt / "runtime/ppu", R / "src", *A.inc]
    fl = ["/nologo", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-MD", "-msse4.1", "-w", "-D_CRT_SECURE_NO_WARNINGS", "-DSPU_CODEGEN_HELPERS", "-DSPU_LS_NO_PROBES", *[f"-I{x}" for x in inc], *A.cflags.split()]
    # the native hooks: none of them, the lifted code runs
    stub = {m.group(2): m.group(1) for s in (src, Path(A.wws).read_text(encoding="utf-8")) for m in re.finditer(r"^(int|void) (gt5p_\w+)\(spu_context\* ctx(?:, int fused)?\);", s, re.M)}
    (t / "stub.c").write_text("".join(f"{'int' if ty == 'int' else 'void'} {n}(void) {{ {'return 0;' if ty == 'int' else ''} }}\n" for n, ty in stub.items() if not re.search(rf"\b{n}\(spu_context", h)))
    def cc(a):
        f, extra = a; o = t / (Path(f).stem + ".obj"); key = hashlib.sha1(Path(f).read_bytes() + repr((fl, extra)).encode()).hexdigest(); k = o.with_suffix(".key")
        if o.exists() and k.exists() and k.read_text() == key: return subprocess.CompletedProcess([], 0)
        r = comp(f, extra)
        if not r.returncode: k.write_text(key)
        return r
    def comp(f, extra): return subprocess.run([W.CLANG_CL, *fl, *extra, "/c", str(f), f"/Fo{t / (Path(f).stem + '.obj')}"], capture_output=True, text=True)
    wws = t / "wws.c"; shutil.copy(A.wws, wws)
    for r in cf.ThreadPoolExecutor(3).map(cc, [(w6, [f"-I{A.w6inc}"]), (t / "h.c", []), (wws, [f"-I{A.wwsinc}"]), (t / "stub.c", [])]):
        if r.returncode: sys.exit((r.stdout + r.stderr)[-5000:])
    bat = t / "l.cmd"; vc = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    bat.write_text(f'@call "{vc}" >nul 2>nul\n@"{W.CLANG_CL}" /nologo -MD "{t}\\h.obj" "{t}\\w6.obj" "{t}\\wws.obj" "{t}\\stub.obj" /Fe:"{t}\\r.exe" -fuse-ld=lld /link /MAP:"{t}\\r.map" /OPT:REF\n')
    r = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, text=True)
    if r.returncode: sys.exit((r.stdout + r.stderr)[-5000:])
    def run(f, on, *a, env={}):
        e = dict(os.environ, **env); e["GT5P_SPU_WHOLE"] = str(on)
        try: return subprocess.run([str(t / "r.exe"), str(f), *map(str, a)], capture_output=True, text=True, env=e, timeout=60)
        except subprocess.TimeoutExpired: return subprocess.CompletedProcess([], 99, "timed out", "")
    if A.time:
        so = sn = 0
        for f in files:
            o, n = (min(int(run(f, k, A.time).stdout or 0) for _ in range(2)) for k in (0, 1)); so += o; sn += n
            print(f"{f.name}: {o / 1e6:.2f} -> {n / 1e6:.2f} Mcycles ({100 * (o - n) / max(o, 1):.1f}% less)")
        print(f"all {len(files)}: {so / 1e6:.1f} -> {sn / 1e6:.1f} Mcycles, {100 * (so - sn) / so:.1f}% less"); sys.exit()
    pool = cf.ThreadPoolExecutor(A.jobs)
    def same_ls(f, c, r):
        """Only local store differs, and each quadword is what the old code or the recorded race left: garbage in an unused float lane depends on the compiler."""
        cut = lambda x: re.sub(r"local store \w+, ", "", x or "")
        if cut(did(r)) != cut(old[f]): return False
        o = []
        for on in (0, 1):
            p = t / f"ls_{f.stem}_{c}_{on}.bin"; run(f, on, 0, c * on, env={"RF_LS_OUT": str(p)}); o.append(p.read_bytes()); p.unlink()
        rec = f.read_bytes()[-262144 - 2048:-2048]; d = [x for x in range(0, 262144, 16) if o[1][x:x + 16] not in (o[0][x:x + 16], rec[x:x + 16])]
        if d: print(f.name, f"chaos {c}: local store differs at", *(f"0x{x:05X}" for x in d[:8]), f"({len(d)} quadwords)")
        return not d
    did = lambda r: next((l for l in r.stdout.splitlines() if l.startswith("DID ")), None)
    old = {f: did(r) for f, r in zip(files, pool.map(lambda f: run(f, 0, 0, 0), files))}
    good = [f for f in files if old[f] and old[f].endswith("recording 0")]            # the old code does all the recorded transfers, none other
    print(f"{len(good)} of {len(files)} recordings replay with the code as it was (an interrupt in the others)")
    work = [(f, c) for f in good for c in (range(8) if A.poison else (0,))]; bad = 0
    for (f, c), r in zip(work, pool.map(lambda w: run(w[0], 1, 0, w[1]), work)):
        if did(r) != old[f] and not same_ls(f, c, r):
            bad += 1
            if bad < 5: print(f.name, f"chaos {c}", "rc", r.returncode, "\n  old", old[f], "\n  new", did(r), "\n", r.stderr.strip()[:900])
    print(f"new code: {len(work) - bad} runs the same as the old code, {bad} not"); sys.exit(1 if bad else 0 if good else 5)
