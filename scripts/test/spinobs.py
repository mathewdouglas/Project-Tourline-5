r"""Checks of the spin-wait observer (src/gt5p_spinobs*.{h,cpp}, scripts/diag/spinobs_{patch,build,read}.py).

  spinobs.py <private build dir, e.g. D:\pt5-spinobs139>

A. Core table (gt5p_spinobs_core.h): 8 threads x 64 identities x 20,000 increments exact; per-thread cache hits;
   overflow counted, never written past the table; tier counting for i = 0..99 with yield on and off; busy buckets.
B. Patcher on the real lifted chunk: exactly the five marked insertions, nothing else changed; refuses a second patch,
   a spin-patched C3508C, an exit that bypasses the exit label, and a missing back edge.
C. The build's ACTUAL objects (gt5p_spin.cpp.obj with GT5P_SPINOBS_BUILD, gt5p_spinobs.cpp.obj) linked against stubs
   of the runtime symbols, synthetic guest memory:
   - off (unset): no output, the helper's tiers unchanged; invalid switch refused;
   - on: pause rows by site (func_00C350C0 with caller/header/workload, another site without), tiers exact;
     entry paths 0/1/2 from the same reads as 0x00C35054..0x00C35080; busy entry/iterations/end;
     thread name from g_ppu_threads; the dumper's lines parse with spinobs_read.py and give the exact deltas;
   - no guest write (checksum of guest memory before/after); hook cost per call measured (pause, entry).
D. The patched chunk object really calls the hooks in func_00C3503C / func_00C3508C and C3508C still has no
   gt5p_spin_pause call; the map links gt5p_spinobs_*; gt5p_spin.cpp without the macro disassembles identically
   to HEAD's source (the production object is unchanged).
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'scripts', 'diag'))
import spinobs_read  # noqa: E402

CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
OBJDUMP = r'C:\Program Files\LLVM\bin\llvm-objdump.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
RT = os.path.join(ROOT, 'scratch', 'runtime')

CORE = r'''
#include <stdio.h>
#include <initializer_list>
#include "gt5p_spinobs_core.h"
static int fails = 0;
static void check(const char* n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); if (!ok) fails++; }
static SoTable T;
static DWORD WINAPI worker(void* p)
{
    SoCache cache = {}; const uint32_t me = (uint32_t)(uintptr_t)p;
    for (int it = 0; it < 20000; it++)
        for (uint32_t s = 0; s < 64; s++) {
            SoKey k = {}; k.tid = me; k.kind = SO_PAUSE; k.site = 0x1000 + s; k.caller = s * 4; k.hd = 0x40000;
            SoRow* r = so_row(&T, &cache, k, [](SoRow* r) { r->wid = 2; });
            if (r) r->c[0]++;
        }
    return 0;
}
int main()
{
    HANDLE h[8];
    for (int t = 0; t < 8; t++) h[t] = CreateThread(nullptr, 0, worker, (void*)(uintptr_t)(t + 1), 0, nullptr);
    WaitForMultipleObjects(8, h, TRUE, INFINITE);
    bool exact = T.n == 512 && !T.overflow;
    for (LONG i = 0; i < T.n; i++) exact &= T.row[i].c[0] == 20000 && T.row[i].wid == 2 && T.row[i].used == 1;
    check("8 threads x 64 identities x 20000: 512 rows, every count exact, wid filled once", exact);
    SoCache c = {}; int full = 0;
    for (uint32_t s = 0; s < 600; s++) { SoKey k = {}; k.tid = 99; k.kind = SO_ENTRY; k.caller = s; if (!so_row(&T, &c, k, [](SoRow*) {})) full++; }
    check("overflow: table stops at SO_ROWS, the rest counted", T.n == SO_ROWS && full == 600 - (SO_ROWS - 512) && T.overflow == full);
    SoRow r = {};
    for (uint32_t i = 0; i < 100; i++) so_count_pause(&r, i, true);
    check("tiers, yield on: 100 calls, 1 episode, 32 pause, 32 yield, 36 timer, reach yield 1, reach timer 1",
          r.c[0] == 100 && r.c[1] == 1 && r.c[2] == 32 && r.c[3] == 32 && r.c[4] == 36 && r.c[5] == 1 && r.c[6] == 1);
    SoRow r2 = {};
    for (uint32_t i = 0; i < 100; i++) so_count_pause(&r2, i, false);
    check("tiers, yield off: every call is the pause tier", r2.c[2] == 100 && !r2.c[3] && !r2.c[4] && !r2.c[5] && !r2.c[6]);
    SoRow b = {};
    for (uint32_t it : {0u, 5u, 31u, 32u, 63u, 64u, 1000u}) so_count_busy_end(&b, it, 10);
    check("busy buckets 0/1-31/32-63/>=64, iterations, ticks, max",
          b.c[1] == 7 && b.c[2] == 1195 && b.c[3] == 1 && b.c[4] == 2 && b.c[5] == 2 && b.c[6] == 2 && b.c[7] == 70 && b.c[8] == 1000);
    return fails;
}
'''

HARN = r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <initializer_list>
#include "ppu_context.h"
#include "sys_ppu_thread.h"
extern "C" {
uint8_t* vm_base = nullptr;
__declspec(thread) ppu_context* g_active_ctx = nullptr;
volatile int g_tl_on = 0;
void ps3_tl_rec(char, uint32_t, uint32_t) {}
uint64_t ps3_tl_us(void) { return 0; }
void gt5p_spin_pause(uint32_t* n);
void gt5p_spinobs_entry(ppu_context* ctx);
void gt5p_spinobs_busy_begin(ppu_context* ctx);
void gt5p_spinobs_busy_end(uint32_t iterations);
uint32_t cellSpurs_wkl_hd_ea(uint32_t wid) { return wid == 2 ? 0x40000u : wid == 5 ? 0x40080u : 0u; }
}
ppu_thread_info g_ppu_threads[PPU_THREAD_MAX];
static uint8_t* M;
static void w32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) M[a + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void w64(uint32_t a, uint64_t v) { w32(a, (uint32_t)(v >> 32)); w32(a + 4, (uint32_t)v); }
static uint64_t sum(void) { uint64_t s = 1469598103934665603ull; for (uint32_t i = 0; i < 0x100000; i++) s = (s ^ M[i]) * 1099511628211ull; return s; }
static int g_n;
/* stand-ins for the lifted loops: each calls the real helper g_n times from its own back edge */
__declspec(noinline) void func_00C350C0(ppu_context* ctx) { uint32_t w = 0; for (int i = 0; i < g_n; i++) gt5p_spin_pause(&w); }
static volatile int g_other;   /* keeps the second stand-in distinct (no identical-code folding) */
__declspec(noinline) void func_00D1B930(ppu_context* ctx) { uint32_t w = 0; for (int i = 0; i < g_n; i++) { g_other++; gt5p_spin_pause(&w); } }
static double now_ms(void) { LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); return q.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char** argv)
{
    M = (uint8_t*)VirtualAlloc(nullptr, 0x100000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); vm_base = M;
    g_ppu_threads[3].state = 1; g_ppu_threads[3].host_tid = GetCurrentThreadId(); strcpy(g_ppu_threads[3].name, "9qstY");
    /* wait objects: A status ok, queue Q1 flag clear (path 1); B queue Q2 flag set (path 2); C status negative (path 0) */
    enum { A = 0x20000, B = 0x20100, C = 0x20200, Q1 = 0x30000, Q2 = 0x30200, STK = 0x50000 };
    w64(A + 0x18, 5); w32(A + 0x2C, Q1); w64(Q1 + 0xE0, 0); w32(Q1 + 0x80, 0x40000);
    w64(B + 0x18, 5); w32(B + 0x2C, Q2); w64(Q2 + 0xE0, 1ull << 34); w32(Q2 + 0x80, 0x40080);
    w64(C + 0x18, 0x8000000000000000ull); w32(C + 0x2C, Q1);
    w64(STK + 0xA0, 0x003E7458);
    ppu_context* ctx = (ppu_context*)_aligned_malloc(sizeof(ppu_context), 64); memset(ctx, 0, sizeof *ctx);
    g_active_ctx = ctx; ctx->gpr[1] = STK; ctx->gpr[30] = Q1;
    const uint64_t s0 = sum();
    const int phase = argc > 1 ? atoi(argv[1]) : 0;
    if (phase == 0) {  /* the functional script, between dumper snapshots */
        Sleep(700);
        g_n = 100; func_00C350C0(ctx); func_00C350C0(ctx);           /* 2 episodes x 100 calls */
        g_n = 40; func_00D1B930(ctx);                                /* 1 episode x 40 calls, another site */
        for (int k = 0; k < 7; k++) { ctx->gpr[3] = A; ctx->lr = 0x003E7458; gt5p_spinobs_entry(ctx); }
        for (int k = 0; k < 3; k++) { ctx->gpr[3] = B; ctx->lr = 0x00123450; gt5p_spinobs_entry(ctx); }
        ctx->gpr[3] = C; ctx->lr = 0x003E7458; gt5p_spinobs_entry(ctx);
        ctx->gpr[30] = Q2;
        for (uint32_t it : {0u, 10u, 70u}) { gt5p_spinobs_busy_begin(ctx); gt5p_spinobs_busy_end(it); }
        Sleep(1400);   /* one dumper period at GT5P_SPINOBS_MS=500 after the work, so the end snapshot holds it */
        printf("HARN guest-unchanged %d\n", sum() == s0);
    } else {           /* cost per call, same thread, hot cache */
        const int N = 2000000; g_n = 1; double t0 = now_ms();
        for (int i = 0; i < N; i++) func_00C350C0(ctx);   /* one helper call at i = 0 (pause tier) from the loop site */
        double t1 = now_ms();
        for (int i = 0; i < N; i++) { ctx->gpr[3] = A; ctx->lr = 0x003E7458; gt5p_spinobs_entry(ctx); }
        double t2 = now_ms();
        printf("HARN cost pause %.1f ns/call entry %.1f ns/call\n", (t1 - t0) * 1e6 / N, (t2 - t1) * 1e6 / N);
    }
    fflush(stdout);
    ExitProcess(0);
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
    d = tempfile.mkdtemp(prefix='spinobs-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('SPU_', 'GT5P_', 'RSX_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\runtime\\ppu', f'-I{RT}\\runtime\\memory', f'-I{RT}\\runtime\\syscalls']

    def build(name, srcs, extra=()):
        exe = os.path.join(d, name + '.exe')
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '-std:c++20', '/D_CRT_SECURE_NO_WARNINGS', *inc, *extra, *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO', '/OPT:NOICF'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} harness did not build')
        return exe
    try:
        # ---- A
        src = os.path.join(d, 'core.cpp'); open(src, 'w').write(CORE)
        p = subprocess.run([build('core', [src])], env=env, capture_output=True, text=True, timeout=300)
        print(p.stdout.strip()); fails += p.stdout.count('FAIL ') + (p.returncode != 0 and 'FAIL ' not in p.stdout)
        # ---- B
        chunk = os.path.join(ROOT, 'generated', 'ppu_recomp_005.cpp')
        pat = os.path.join(ROOT, 'scripts', 'diag', 'spinobs_patch.py')
        out = os.path.join(d, 'p.cpp')
        r = subprocess.run([sys.executable, pat, chunk, out], capture_output=True, text=True)
        a = open(chunk, 'rb').read().split(b'\n'); b = open(out, 'rb').read().split(b'\n') if not r.returncode else []
        marked = [x for x in b if b'/* spinobs_patch */' in x]
        undo = b'{ _so_it++; goto loc_00C350C0; } /* spinobs_patch */'
        restored = [x.replace(undo, b'goto loc_00C350C0;') for x in b if b'spinobs_patch' not in x or undo in x]
        check('patcher on the real chunk: 5 marked lines (4 added, 1 back edge), everything else byte-identical',
              r.returncode == 0 and len(marked) == 5 and len(b) - len(a) == 4 and restored == a)
        r2 = subprocess.run([sys.executable, pat, out, os.path.join(d, 'p2.cpp')], capture_output=True, text=True)
        check('patcher refuses an already patched chunk', r2.returncode != 0 and 'already patched' in r2.stdout + r2.stderr)
        text = open(chunk, 'rb').read().decode('utf-8', 'surrogateescape')
        i = text.index('void func_00C3508C(ppu_context* ctx) {'); j = text.index('\n}\n', i)
        f = text[i:j]
        for name, bad in (('spin-patched C3508C', f.replace('if (((ctx->cr >> 0) & 2)) goto loc_00C350C0;',
                                                           'if (((ctx->cr >> 0) & 2)) { gt5p_spin_pause(&_spin_wait); goto loc_00C350C0; } /* spin_patch */')),
                          ('exit bypassing the exit label', f.replace('loc_00C350B0:\n', 'loc_00C350B0:\n        return;\n')),
                          ('no back edge', f.replace('if (((ctx->cr >> 0) & 2)) goto loc_00C350C0;', 'if (((ctx->cr >> 0) & 2)) goto loc_00C35148;'))):
            bp = os.path.join(d, 'bad.cpp'); open(bp, 'wb').write((text[:i] + bad + text[j:]).encode('utf-8', 'surrogateescape'))
            r3 = subprocess.run([sys.executable, pat, bp, os.path.join(d, 'bad_out.cpp')], capture_output=True, text=True)
            check(f'patcher refuses: {name}', r3.returncode != 0)
        # ---- C
        hsrc = os.path.join(d, 'harn.cpp'); open(hsrc, 'w').write(HARN)
        hexe = build('harn', [hsrc, os.path.join(pdir, 'gt5p_spin.cpp.obj'), os.path.join(pdir, 'gt5p_spinobs.cpp.obj')])

        def run(arg, envs):
            e = dict(env); e.update(envs)
            q = subprocess.run([hexe, arg], env=e, capture_output=True, text=True, timeout=120)
            return q.returncode, q.stdout, q.stderr
        rc, so, se = run('0', {})
        check('off (unset): no [spinobs] output, script completes', rc == 0 and '[spinobs]' not in se and 'guest-unchanged 1' in so)
        rc, so, se = run('0', {'GT5P_SPINOBS': '2'})
        check('invalid switch refused, off', 'invalid, off' in se and 'snap' not in se)
        rc, so, se = run('0', {'GT5P_SPINOBS': '1', 'GT5P_SPINOBS_MS': '500'})
        log = os.path.join(d, 'on.err'); open(log, 'w').write(se)
        check('on: started, no guest write', rc == 0 and '[spinobs] on:' in se and 'guest-unchanged 1' in so)
        snaps = spinobs_read.snapshots(log)
        last = snaps[-1][1] if snaps else {}
        rows = list(last.values())

        def find(**kw):
            return [r for r in rows if all(r[k] == v for k, v in kw.items())]
        lp = find(kind='pause', caller='003E7458', hd='00040000', wid=2, name='9qstY')
        op = find(kind='pause', caller='00000000', hd='00000000', wid=-1)
        check('pause at func_00C350C0: caller/header/workload/name; 200 calls, 2 episodes, 64 pause, 64 yield, 72 timer, reach 2/2',
              len(lp) == 1 and lp[0]['c'][:7] == [200, 2, 64, 64, 72, 2, 2])
        check('pause at another site: no caller/header read; 40 calls, 1 episode, 32 pause, 8 yield, 0 timer',
              len(op) == 1 and op[0]['c'][:7] == [40, 1, 32, 8, 0, 1, 0] and op[0]['site'] != lp[0]['site'] if lp else False)
        e1 = find(kind='entry', path=1, caller='003E7458', hd='00040000', wid=2)
        e2 = find(kind='entry', path=2, caller='00123450', hd='00040080', wid=5)
        e0 = find(kind='entry', path=0, caller='003E7458')
        check('entry paths from the entry reads: 7 patched (flag clear), 3 unpatched C3508C (bit 34 set), 1 exit (status < 0)',
              len(e1) == 1 and e1[0]['c'][0] == 7 and len(e2) == 1 and e2[0]['c'][0] == 3 and len(e0) == 1 and e0[0]['c'][0] == 1)
        bz = find(kind='busy', caller='003E7458', hd='00040080', wid=5)
        check('busy C3508C: 3 entries, 3 ended, 80 iterations, buckets 1/1/0/1, max 70',
              len(bz) == 1 and bz[0]['c'][:7] == [3, 3, 80, 1, 1, 0, 1] and bz[0]['c'][8] == 70)
        # reader over the whole run: first snapshot (before the work? not guaranteed) -> use the parse of the last only
        mp = os.path.join(d, 'fake.map')
        site = lp[0]['site'] if lp else 0
        open(mp, 'w').write(f' 0001:00000000       ?func_00C350C0@@YAXPEAUppu_context@@@Z {site + 0x140000000:016x}     harn.obj\n')
        rr = subprocess.run([sys.executable, os.path.join(ROOT, 'scripts', 'diag', 'spinobs_read.py'), log, mp], capture_output=True, text=True)
        check('spinobs_read.py over the whole run gives the exact deltas and names the site from the map',
              rr.returncode == 0 and bool(re.search(r'pause func_00C350C0 .*pause 64 yield 64 timer-steps 72 \| reach yield 2 reach timer 2', rr.stdout))
              and bool(re.search(r'entry path 2 .*\(3\)', rr.stdout)) and 'entries 3 ended 3 iterations 80' in rr.stdout)
        print('  ' + '\n  '.join(rr.stdout.strip().splitlines()[:8]))
        rc, so, se = run('1', {'GT5P_SPINOBS': '1', 'GT5P_SPINOBS_MS': '60000'})
        m = re.search(r'cost pause ([\d.]+) ns/call entry ([\d.]+)', so)
        rc0, so0, _ = run('1', {})
        m0 = re.search(r'cost pause ([\d.]+) ns/call entry ([\d.]+)', so0)
        if m and m0:
            print(f'  hook cost (pause tier call incl. _mm_pause): off {m0.group(1)} ns, on {m.group(1)} ns; entry hook off {m0.group(2)} ns, on {m.group(2)} ns')
        check('hook cost measured', bool(m and m0))
        # ---- D
        cobj = os.path.join(pdir, 'ppu_recomp_005.cpp.obj')
        dis = subprocess.run([OBJDUMP, '-d', '-r', '--no-show-raw-insn', '--disassemble-symbols=?func_00C3503C@@YAXPEAUppu_context@@@Z,?func_00C3508C@@YAXPEAUppu_context@@@Z',
                              cobj], capture_output=True, text=True).stdout
        parts = re.split(r'\n(?=[0-9a-f]+ <)', dis)
        f3c = next((p for p in parts if 'func_00C3503C' in p.split('\n')[0]), '')
        f8c = next((p for p in parts if 'func_00C3508C' in p.split('\n')[0]), '')
        check('linked chunk: func_00C3503C calls gt5p_spinobs_entry', 'gt5p_spinobs_entry' in f3c)
        check('linked chunk: func_00C3508C calls busy_begin and busy_end and still no gt5p_spin_pause',
              'gt5p_spinobs_busy_begin' in f8c and 'gt5p_spinobs_busy_end' in f8c and 'gt5p_spin_pause' not in f8c)
        mp = open(os.path.join(pdir, 'gt5.map'), errors='replace').read()
        check('exe map links gt5p_spinobs_pause/entry/busy and the private chunk object',
              all(s in mp for s in ('gt5p_spinobs_pause', 'gt5p_spinobs_entry', 'gt5p_spinobs_busy_begin', 'gt5p_spinobs_busy_end')))
        sdis = subprocess.run([OBJDUMP, '-d', '-r', '--no-show-raw-insn', os.path.join(pdir, 'gt5p_spin.cpp.obj')], capture_output=True, text=True).stdout
        check('linked helper: gt5p_spin_pause calls gt5p_spinobs_pause', 'gt5p_spinobs_pause' in sdis)
        head = os.path.join(d, 'spin_head.cpp')
        open(head, 'wb').write(subprocess.run(['git', '-C', ROOT, 'show', 'HEAD:src/gt5p_spin.cpp'], capture_output=True).stdout)
        secs = []
        for name, s in (('head', head), ('now', os.path.join(ROOT, 'src', 'gt5p_spin.cpp'))):
            obj = os.path.join(d, name + '.obj')
            subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', *inc, '/c', s, f'/Fo{obj}'], env=env, check=True, capture_output=True)
            dd = subprocess.run([OBJDUMP, '-d', obj], check=True, capture_output=True, text=True).stdout
            secs.append([l for l in dd.splitlines()[2:] if l.strip()])
        n_ins = sum(1 for l in secs[0] if re.match(r'^\s+[0-9a-f]+: ', l))
        check(f'production path: gt5p_spin.cpp without a macro disassembles identically to HEAD ({n_ins} instructions)',
              secs[0] == secs[1] and n_ins > 50)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('spinobs: all PASS')


if __name__ == '__main__':
    main()
