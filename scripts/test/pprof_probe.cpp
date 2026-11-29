/* Offline check of src/gt5p_pprof.cpp's span accounting (scripts/test/pprof_probe.py
 * builds and runs it): nested spans with exits the optimizer turns into tail jumps, a
 * longjmp that skips exits, HLE spans that block, recursion, and the window's dump. */
#include <windows.h>
#include <setjmp.h>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include "../../src/gt5p_pprof.cpp"

extern "C" {
ps3_pprof_fn volatile g_ps3_pprof;
__declspec(thread) void* g_active_ctx;
int ppu_thread_stack_owner(uint32_t, char* name, size_t n) { snprintf(name, n, "testthread"); return 1; }
/* the dispatch timing calls these; a direct call stands in for the runtime's dispatch */
static void (*s_fn)(void*);
void ppu_register_function(uint64_t, void (*fn)(void*)) { s_fn = fn; }
void ps3_indirect_call(void* ctx) { if (s_fn) s_fn(ctx); }
}

static volatile int sink;
#define WRAP(name, addr, body) \
    __declspec(noinline) static void name##__pp() { body } \
    __declspec(noinline) static void name() { if (g_gt5p_pp_on) { const unsigned _pt = gt5p_pp_enter(addr); name##__pp(); gt5p_pp_exit(_pt); } else name##__pp(); }

static void spin(int n) { for (int i = 0; i < n; i++) sink += i; }
WRAP(leaf, 0x100, spin(2000);)
WRAP(mid, 0x200, spin(1000); leaf(); leaf();)
static jmp_buf jb;
WRAP(thrower, 0x300, spin(500); longjmp(jb, 1);)
WRAP(catcher, 0x400, if (!setjmp(jb)) { mid(); thrower(); } leaf();)
static void hle_block() { ps3_pprof_guard g(1, 0xABCD); Sleep(20); }
WRAP(caller_hle, 0x500, spin(100); hle_block();)
static int depth_left;
static void rec();
WRAP(rec, 0x600, if (depth_left-- > 0) rec(); else spin(100);)

int main()
{
    _putenv("GT5P_PPROF=0,0.6");
    _putenv("GT5P_PPROF_OUT=pprof_probe.csv");
    gt5p_pprof_start();
    Sleep(150);                      /* calibration and arming */
    for (int i = 0; i < 1000; i++) { mid(); catcher(); }
    caller_hle();
    for (int i = 0; i < 100; i++) { depth_left = 5; rec(); }
    Sleep(1200);
    FILE* f = fopen("pprof_probe.csv", "r");
    if (!f) { puts("FAIL no dump"); return 1; }
    char line[512]; int ok = 0, fails = 0;
    unsigned long long n_mid = 0, n_leaf = 0, n_thr = 0, n_cat = 0, n_hle = 0, n_rec = 0, stale = 0;
    unsigned long long hle_bl = 0, hle_incl = 0, rec_incl = 0, rec_excl = 0, cat_incl = 0, cat_excl = 0;
    double self = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'C') { sscanf(line + 2, "%lf", &self); }
        if (line[0] == 'T') { char* p = line; for (int k = 0; k < 7; k++) p = strchr(p, ',') + 1; stale += strtoull(p, 0, 10); }
        unsigned h, k, id; unsigned long long c, in, ex, bl, cpu, de, ki;
        if (line[0] == 'F' && sscanf(line + 2, "%u,%u,%X,%llu,%llu,%llu,%llu,%llu,%llu,%llu", &h, &k, &id, &c, &in, &ex, &bl, &cpu, &de, &ki) == 10) {
            if (k == 0 && id == 0x200) n_mid = c;
            if (k == 0 && id == 0x100) n_leaf = c;
            if (k == 0 && id == 0x300) n_thr = c;
            if (k == 0 && id == 0x400) { n_cat = c; cat_incl = in; cat_excl = ex; }
            if (k == 1 && id == 0xABCD) { n_hle = c; hle_bl = bl; hle_incl = in; }
            if (k == 0 && id == 0x600) { n_rec = c; rec_incl = in; rec_excl = ex; }
        }
    }
    fclose(f);
    auto chk = [&](bool c, const char* what) { printf("%s %s\n", c ? "ok  " : "FAIL", what); c ? ok++ : fails++; };
    chk(self > 0, "calibration measured a probe cost");
    chk(n_mid == 2000, "mid: 1000 direct + 1000 inside catcher");
    chk(n_leaf == 2000 * 2 + 1000, "leaf: two per mid, one per catcher after the longjmp");
    chk(n_cat == 1000, "catcher closes after the longjmp");
    chk(n_thr == 0 && stale == 1000, "thrower's skipped exits are discarded as stale, once each");
    chk(cat_excl < cat_incl, "catcher exclusive below inclusive");
    chk(n_hle == 1 && hle_bl > hle_incl / 2, "HLE span: one call, mostly blocked");
    chk(n_rec == 600 && rec_incl < rec_excl * 4, "recursion: 600 calls, inclusive counted once per outermost call");
    printf("%d ok, %d failed\n", ok, fails);
    return fails ? 1 : 0;
}
