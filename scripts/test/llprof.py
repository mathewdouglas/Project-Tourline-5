r"""Checks of the lock-line probe before any live run, on the objects the private build actually linked.

  llprof.py <private build dir, e.g. D:\pt5-llprof130>

A. Runtime object (<dir>\spu_coherency.c.obj, the patched lock with the candidate's flags and profile), real
   Windows threads, everything else unresolved (never called):
   - never armed: exclusion of 8 threads x 100k increments, no slot taken; cost per uncontended pair;
   - QueryThreadCycleTime counts TSC ticks of a running thread (the unit the wait-CPU bounds assume);
   - armed: exclusion; per-thread totals (entered = folded = site counts = both histograms); two call sites per
     thread found exactly; contended counts, spin/yield/sleep counts plausible; cyc_lower <= cyc_upper;
     contention pairs sum to the contended count; workload id key; sparse backtraces start at the site;
   - a 50 ms hold: the waiter's pair names the holder's site, wait >= 40 ms of TSC, Sleep(1) used;
   - window edges: taken unarmed and released armed is not folded (and clears the owner site); taken armed and
     released after disarm is folded; a waiter blocked by a holder that took the lock unarmed is a transition;
     nothing is folded once disarmed;
   - cost per uncontended pair armed and disarmed-after-arming (g_llp_any set).
B. The Phase 42 priority-inversion regression (scripts/test/lockline_inversion.c) on the same object, unarmed and
   armed for the whole run, default sleep: every waiter gets the lock within 100 ms of the IDLE holder.
C. Controller (<dir>\gt5p_llprof.cpp.obj) with the same runtime object, a simulated clock word and worker threads
   taking the lock: off (unset), invalid options, mode off (snapshots, nothing armed, no slots), mode on (armed
   exactly inside the window, dump consistent), stale pre-onset word never read, onset missed, clock back,
   window skipped.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'

RT = r'''
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
#include "gt5p_llprof_core.h"
extern "C" {
volatile signed char g_spurs_tid_wid[4096];
void spu_lockline_lock(void);
void spu_lockline_unlock(void);
void spu_llprof_set(int on);
LlpThread* spu_llprof_table(long* n, long* unslotted, int* size);
}
static int fails = 0;
static void check(const char* n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fflush(stdout); if (!ok) fails++; }
static volatile long long g_count;
static __declspec(noinline) void site_a(void) { spu_lockline_lock(); long long v = g_count; _mm_pause(); g_count = v + 1; spu_lockline_unlock(); }
static __declspec(noinline) void site_b(void) { spu_lockline_lock(); long long v = g_count; g_count = v + 1; spu_lockline_unlock(); }
static uint64_t g_site_a, g_site_b;   /* return addresses inside site_a / site_b, learned from the table */
#define N 100000
static DWORD WINAPI worker(void* p)
{
    const int wid = (int)(intptr_t)p;
    if (wid) g_spurs_tid_wid[GetCurrentThreadId() & 4095u] = (signed char)(wid + 1);
    for (int i = 0; i < N; i++) { if (i & 1) site_b(); else site_a(); }
    g_spurs_tid_wid[GetCurrentThreadId() & 4095u] = 0;
    return 0;
}
static void run8(void)
{
    HANDLE h[8]; g_count = 0;
    for (int i = 0; i < 8; i++) h[i] = CreateThread(NULL, 0, worker, (void*)(intptr_t)(i == 3 ? 4 : 0), 0, NULL);
    WaitForMultipleObjects(8, h, TRUE, INFINITE);
    for (int i = 0; i < 8; i++) CloseHandle(h[i]);
}
static double pair_ns(int reps)
{
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    for (int i = 0; i < reps; i++) site_b();
    QueryPerformanceCounter(&b);
    return (double)(b.QuadPart - a.QuadPart) * 1e9 / (double)f.QuadPart / reps;
}
static void site_a(void);
static void site_b(void);
/* ret is inside fn: fn is the nearer of the two functions starting below ret, and within 128 bytes */
static int in_func(uint64_t ret, void* fn)
{
    const uint64_t a = (uint64_t)(void*)site_a, b = (uint64_t)(void*)site_b, f = (uint64_t)fn;
    const uint64_t other = f == a ? b : a;
    return ret > f && ret < f + 128 && !(other > f && other < ret);
}
static HANDLE g_held, g_go;
static volatile long g_phase;
static DWORD WINAPI long_holder(void* p)
{
    (void)p;
    spu_lockline_lock();
    SetEvent(g_held);
    Sleep(50);
    spu_lockline_unlock();
    return 0;
}
static __declspec(noinline) void waiter_site(void) { spu_lockline_lock(); spu_lockline_unlock(); }
static DWORD WINAPI waiter(void* p) { (void)p; WaitForSingleObject(g_go, INFINITE); waiter_site(); return 0; }
static LlpThread* find(DWORD tid)
{
    long n = 0; LlpThread* t = spu_llprof_table(&n, NULL, NULL);
    for (long i = 0; i < n; i++) if (t[i].tid == tid) return &t[i];
    return NULL;
}
static uint64_t sum_n(void)
{
    long n = 0; LlpThread* t = spu_llprof_table(&n, NULL, NULL); uint64_t s = 0;
    for (long i = 0; i < n; i++) s += t[i].n;
    return s;
}
int main(void)
{
    SetProcessAffinityMask(GetCurrentProcess(), (DWORD_PTR)0xFF);
    /* never armed */
    run8();
    long n = -1, uns = -1; int size = 0;
    spu_llprof_table(&n, &uns, &size);
    check("never armed: 8x100k increments exact", g_count == 8LL * N);
    check("never armed: no slot taken", n == 0 && uns == 0);
    const double ns_never = pair_ns(2000000);
    /* QueryThreadCycleTime unit */
    {
        ULONG64 c0, c1; QueryThreadCycleTime(GetCurrentThread(), &c0); const uint64_t t0 = __rdtsc();
        volatile unsigned x = 0; while (__rdtsc() - t0 < 300000000ull) x++;
        QueryThreadCycleTime(GetCurrentThread(), &c1); const uint64_t t1 = __rdtsc();
        const double r = (double)(c1 - c0) / (double)(t1 - t0);
        printf("QueryThreadCycleTime / TSC over a busy 300M-tick loop: %.3f\n", r);
        check("QueryThreadCycleTime counts TSC ticks of a running thread (0.9-1.05)", r > 0.9 && r < 1.05);
    }
    /* armed */
    spu_llprof_set(1);
    run8();
    check("armed: 8x100k increments exact", g_count == 8LL * N);
    spu_llprof_set(0);
    spu_llprof_table(&n, &uns, &size);
    check("armed: 8 slots, none unslotted", n == 8 && uns == 0);
    {
        LlpThread* t = spu_llprof_table(&n, NULL, NULL);
        int ok_tot = 1, ok_sites = 1, ok_hist = 1, ok_cyc = 1, ok_pairs = 1, ok_wid = 0, ok_bt = 1, nbt = 0;
        uint64_t cont = 0, spins = 0, yields = 0;
        for (long i = 0; i < n; i++) {
            uint64_t sn = 0, sc = 0, pn = 0;
            int nsite = 0;
            for (int j = 0; j < LLP_SITES; j++) {
                LlpSite* s = &t[i].s[j];
                if (!s->site) continue;
                nsite++; sn += s->n; sc += s->n_cont;
                uint64_t hh = 0, wh = 0;
                for (int k = 0; k < LLP_HB; k++) { hh += s->hh[k]; wh += s->wh[k]; }
                if (hh != s->n || wh != s->n) ok_hist = 0;
                if (s->cyc_lower > s->cyc_upper) ok_cyc = 0;
                if (s->n != N / 2) { ok_sites = 0; printf("  thread %ld site %llx: n=%llu\n", i, (unsigned long long)s->site, (unsigned long long)s->n); }
                if (in_func(s->site, (void*)site_a)) g_site_a = s->site;
                else if (in_func(s->site, (void*)site_b)) g_site_b = s->site;
                else { ok_sites = 0; printf("  unexpected site %llx (site_a %p, site_b %p) n=%llu\n", (unsigned long long)s->site, (void*)site_a, (void*)site_b, (unsigned long long)s->n); }
                if (s->wid1 == 5) ok_wid = 1;
                spins += s->spins; yields += s->yields;
            }
            for (int j = 0; j < LLP_PAIRS; j++) pn += t[i].p[j].n;
            pn += t[i].pair_overflow;
            if (t[i].entered != N || t[i].n != N || sn != N || t[i].site_overflow) ok_tot = 0;
            if (nsite != 2 || sc != t[i].n_cont) { ok_sites = 0; printf("  thread %ld: %d sites, contended %llu vs %llu\n", i, nsite, (unsigned long long)sc, (unsigned long long)t[i].n_cont); }
            if (pn != t[i].n_cont) ok_pairs = 0;
            cont += t[i].n_cont;
            const uint64_t nb = t[i].bt_n < LLP_BT ? t[i].bt_n : LLP_BT;
            for (uint64_t j = 0; j < nb; j++, nbt++)
                if (t[i].bt[j].frame[0] != t[i].bt[j].site) ok_bt = 0;
        }
        printf("armed run: contended %llu of %d, spins %llu, yields %llu, backtraces %d\n",
               (unsigned long long)cont, 8 * N, (unsigned long long)spins, (unsigned long long)yields, nbt);
        check("armed: entered = folded = site counts per thread", ok_tot);
        check("armed: exactly the two call sites, N/2 each, contended counts agree", ok_sites && g_site_a && g_site_b);
        check("armed: hold and wait histograms each sum to the count", ok_hist);
        check("armed: wait CPU lower bound <= upper bound", ok_cyc);
        check("armed: contention pairs sum to the contended count", ok_pairs);
        check("armed: some contention and spinning seen", cont > 0 && spins > 0);
        check("armed: workload id keyed (thread 3 ran wid 4)", ok_wid);
        check("armed: sparse backtraces present and start at the site", nbt > 0 && ok_bt);
    }
    /* long hold: blocker attribution, sleeps */
    {
        g_held = CreateEventA(NULL, TRUE, FALSE, NULL); g_go = CreateEventA(NULL, TRUE, FALSE, NULL);
        spu_llprof_set(1);
        HANDLE w = CreateThread(NULL, 0, waiter, NULL, 0, NULL);
        HANDLE h = CreateThread(NULL, 0, long_holder, NULL, 0, NULL);
        WaitForSingleObject(g_held, INFINITE); Sleep(2); SetEvent(g_go);
        WaitForSingleObject(h, INFINITE); WaitForSingleObject(w, INFINITE);
        spu_llprof_set(0);
        LlpThread* tw = find(GetThreadId(w)); LlpThread* th = find(GetThreadId(h));
        uint64_t hsite = 0; int ok = tw && th;
        if (ok) for (int j = 0; j < LLP_SITES; j++) if (th->s[j].site) hsite = th->s[j].site;
        LlpSite* ws = NULL;
        if (ok) for (int j = 0; j < LLP_SITES; j++) if (tw->s[j].site) ws = &tw->s[j];
        LlpPair* pp = NULL;
        if (ok) for (int j = 0; j < LLP_PAIRS; j++) if (tw->p[j].n) pp = &tw->p[j];
        check("50 ms hold: waiter's pair names the holder's site", ok && pp && pp->blk_site == hsite && hsite && pp->n == 1);
        LARGE_INTEGER f; QueryPerformanceFrequency(&f);
        const uint64_t t0 = __rdtsc(); Sleep(100); const uint64_t hz = (__rdtsc() - t0) * 10;
        check("50 ms hold: waiter's wait >= 40 ms", ws && ws->wait >= hz / 25);
        int hold_ok = 0;
        if (th) for (int j = 0; j < LLP_SITES; j++) if (th->s[j].site && th->s[j].hold >= hz * 45 / 1000) hold_ok = 1;
        check("50 ms hold: holder's hold >= 45 ms", hold_ok);
        check("50 ms hold: waiter spun, yielded and slept (Sleep(1) after 1 ms)", ws && ws->spins > 0 && ws->yields > 0 && ws->sleeps > 0);
        printf("50 ms hold: waiter wait %.1f ms, spins %llu, yields %llu, sleeps %llu, cpu %.2f..%.2f ms\n",
               ws ? ws->wait * 1000.0 / hz : -1.0, ws ? ws->spins : 0, ws ? ws->yields : 0, ws ? ws->sleeps : 0,
               ws ? ws->cyc_lower * 1000.0 / hz : -1.0, ws ? ws->cyc_upper * 1000.0 / hz : -1.0);
        CloseHandle(w); CloseHandle(h);
    }
    /* window edges */
    {
        const uint64_t before = sum_n();
        spu_lockline_lock();          /* unarmed */
        spu_llprof_set(1);
        spu_lockline_unlock();        /* released armed: not folded */
        check("edge: taken unarmed, released armed: not folded", sum_n() == before);
        spu_lockline_lock();          /* armed */
        spu_llprof_set(0);
        spu_lockline_unlock();        /* released after disarm: folded */
        check("edge: taken armed, released disarmed: folded", sum_n() == before + 1);
        /* holder took it unarmed; waiter armed -> transition (no holder site) */
        ResetEvent(g_go);
        spu_lockline_lock();
        spu_llprof_set(1);
        HANDLE w = CreateThread(NULL, 0, waiter, NULL, 0, NULL);
        SetEvent(g_go); Sleep(20);
        spu_lockline_unlock();
        WaitForSingleObject(w, INFINITE);
        spu_llprof_set(0);
        LlpThread* tw = find(GetThreadId(w));
        check("edge: waiter blocked by an unarmed holder counted as a transition", tw && tw->n_cont == 1 && tw->transitions == 1);
        CloseHandle(w);
        const uint64_t b2 = sum_n();
        for (int i = 0; i < 1000; i++) site_b();
        check("edge: nothing folded once disarmed", sum_n() == b2);
    }
    const double ns_after = pair_ns(2000000);
    spu_llprof_set(1);
    const double ns_armed = pair_ns(2000000);
    spu_llprof_set(0);
    printf("cost per uncontended lock+unlock: never armed %.1f ns, disarmed after arming %.1f ns, armed %.1f ns\n",
           ns_never, ns_after, ns_armed);
    printf(fails ? "runtime: %d FAIL\n" : "runtime: all PASS\n", fails);
    return fails ? 1 : 0;
}
'''

SHIM = r'''
#include <stdlib.h>
void spu_llprof_set(int on);
volatile signed char g_spurs_tid_wid[4096];
static int arm(void) { if (getenv("LLP_TEST_ARM")) spu_llprof_set(1); return 0; }
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static int (*p_arm)(void) = arm;
'''

CTRL = r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
extern "C" { uint8_t* vm_base = nullptr; volatile signed char g_spurs_tid_wid[4096]; }
extern "C" void spu_lockline_lock(void);
extern "C" void spu_lockline_unlock(void);
static volatile LONG g_ms = 0, g_stop = 0;
extern "C" int pad_milestone_reached(const char* name) { return g_ms && !strcmp(name, "RaceStart"); }
static void put(uint32_t v) { uint32_t b = _byteswap_ulong(v); memcpy(vm_base + 0x1000, &b, 4); }
static DWORD WINAPI worker(void*) { while (!g_stop) { spu_lockline_lock(); spu_lockline_unlock(); Sleep(0); } return 0; }
int main(int argc, char** argv)
{
    static uint8_t mem[0x2000]; vm_base = mem;
    const char* sc = argv[1];
    HANDLE h[3]; for (int i = 0; i < 3; i++) h[i] = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!strcmp(sc, "stale")) { put(104962); Sleep(200); put(0); }
    else if (!strcmp(sc, "onset")) put(104962);
    else put(0);
    InterlockedExchange(&g_ms, 1);
    Sleep(50);
    if (!strcmp(sc, "onset")) { Sleep(300); g_stop = 1; WaitForMultipleObjects(3, h, TRUE, INFINITE); return 0; }
    for (uint32_t c = 0; c <= 17000; c += 20) {
        if (!strcmp(sc, "back") && c == 13000) { put(12500); Sleep(100); break; }
        if (!strcmp(sc, "skip") && c == 11000) { put(16000); Sleep(100); break; }
        put(c); Sleep(2);
    }
    Sleep(500);
    g_stop = 1; WaitForMultipleObjects(3, h, TRUE, INFINITE);
    return 0;
}
'''


def vcenv():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


def main():
    pdir = sys.argv[1]
    obj = os.path.join(pdir, 'spu_coherency.c.obj')
    cobj = os.path.join(pdir, 'gt5p_llprof.cpp.obj')
    d = tempfile.mkdtemp(prefix='llprof-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('SPU_', 'GT5P_', 'LLP_')):
            del env[k]
    env['SPU_LOCKLINE_WARN_MS'] = '0'
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok

    def build(name, srcs, cpp=False):
        exe = os.path.join(d, name + '.exe')
        r = subprocess.run([CLANG, '/nologo', '/O1', '-MD', '/EHsc', f'-I{os.path.join(ROOT, "src")}', *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/FORCE:UNRESOLVED', '/INCREMENTAL:NO'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} harness did not build')
        return exe
    try:
        # ---- A
        src = os.path.join(d, 'rt.cpp'); open(src, 'w').write(RT)
        exe = build('rt', [src, obj])
        p = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=300)
        print(p.stdout.strip())
        if p.returncode:
            print(f'runtime harness exit {p.returncode:#x}', p.stderr[-2000:]); fails += 1
        # ---- B
        shim = os.path.join(d, 'shim.c'); open(shim, 'w').write(SHIM)
        inv = build('inv', [os.path.join(HERE, 'lockline_inversion.c'), shim, obj])
        for label, extra in (('unarmed', {}), ('armed', {'LLP_TEST_ARM': '1'})):
            e = dict(env); e.update(extra)
            out = subprocess.run([inv], env=e, capture_output=True, text=True, timeout=60).stdout.strip()
            m = re.search(r'waiters done (\d)/3; last lock after ([\d.]+) ms', out)
            print(f'inversion {label}: {out}')
            check(f'inversion ({label}, default sleep): all waiters within 100 ms', bool(m) and m.group(1) == '3' and float(m.group(2)) < 100)
        # ---- C
        csrc = os.path.join(d, 'ctrl.cpp'); open(csrc, 'w').write(CTRL)
        cexe = build('ctrl', [csrc, cobj, obj])

        def run(sc, envs):
            e = dict(env); e.update(envs)
            out = os.path.join(d, sc + '.dump')
            if os.path.exists(out):
                os.remove(out)
            if 'GT5P_LLPROF' in envs:
                e['GT5P_LLPROF_OUT'] = out
            p = subprocess.run([cexe, sc], env=e, capture_output=True, text=True, timeout=120)
            dump = open(out).read() if os.path.exists(out) else ''
            return p.stderr, dump
        base = {'GT5P_LLPROF_CLOCK': '1000'}
        err, dump = run('normal', {})
        check('unset: nothing', '[llprof]' not in err and not dump)
        for bad, why in (({'GT5P_LLPROF': 'yes', **base}, 'on or off'),
                         ({'GT5P_LLPROF': 'on'}, 'CLOCK is required'),
                         ({'GT5P_LLPROF': 'on', **base, 'GT5P_LLPROF_WINDOW': '12000,0'}, 'WINDOW')):
            err, dump = run('normal', bad)
            check(f'invalid ({why}): off', 'invalid, off' in err and why in err and not dump)

        def header(dump):
            h = dict(kv.split('=', 1) for kv in dump.split('\n', 1)[0].split()[1:])
            return h
        err, dump = run('normal', {'GT5P_LLPROF': 'off', **base})
        h = header(dump) if dump else {}
        check('mode off: window snapshots, no slots, thread CPU lines',
              h.get('mode') == 'off' and h.get('slots') == '0' and '\nC ' in dump and '\nT ' not in dump and
              12000 <= int(h.get('start_ms', -1)) < 12100 and 15000 <= int(h.get('end_ms', -1)) < 15100)
        err, dump = run('normal', {'GT5P_LLPROF': 'on', **base})
        h = header(dump) if dump else {}
        T = [l.split() for l in dump.splitlines() if l.startswith('T ')]
        S = [l.split() for l in dump.splitlines() if l.startswith('S ')]
        if os.environ.get('LLP_TEST_VERBOSE'):
            print(err); print(h, T)
        ok = h.get('mode') == 'on' and h.get('settled') == '1' and len(T) == 3 and all(t[3] == t[4] for t in T)
        ok = ok and sum(int(s[4]) for s in S) == sum(int(t[4]) for t in T) > 0
        check('mode on: window inside 12000..15100 ms, 3 worker slots, settled, site counts = totals',
              ok and 12000 <= int(h['start_ms']) < 12100 and 15000 <= int(h['end_ms']) < 15100)
        hz = float(h.get('tsc_hz', 0)) if h else 0
        check('mode on: TSC rate measured over the window (1-6 GHz)', 1e9 < hz < 6e9)
        err, dump = run('stale', {'GT5P_LLPROF': 'on', **base})
        check('stale pre-onset word never read; window proceeds', 'stopped' not in err and dump.startswith('H mode=on'))
        err, dump = run('onset', {'GT5P_LLPROF': 'on', **base})
        check('onset missed: stopped, nothing armed or dumped', 'onset missed' in err and not dump and '[llprof] start' not in err)
        err, dump = run('back', {'GT5P_LLPROF': 'on', **base})
        check('clock back: disarmed, stopped, no dump', 'went back' in err and not dump and '[llprof] start' in err)
        err, dump = run('skip', {'GT5P_LLPROF': 'on', **base})
        check('window skipped: stopped, nothing armed, no dump', 'window skipped' in err and not dump and '[llprof] start' not in err)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('llprof: all PASS')


if __name__ == '__main__':
    main()
