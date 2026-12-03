r"""Checks of the FIFO walk accounting (src/gt5p_walkacct_core.h, src/gt5p_walkacct.cpp, the command-layer copy).

  walkacct.py <private build dir, e.g. D:\pt5-walkacct144b> [--cand D:\pt5-pgo128\build_pgo_use]

A. Core, synthetic timestamps: 20,000 random walks mixing nested enter/leave (backend wrappers) and command-layer
   scopes (allowed only at depth 0, refused and counted inside a wrapped call); per walk the categories sum exactly
   to the walk interval and each category gets exactly its own time; refusals counted exactly; outside time never
   accumulated. Plus the method/packet/header class tables on fixed cases.
B. The build's ACTUAL gt5p_walkacct.cpp.obj linked against a fake backend table (rsx_get_backend stub):
   off / invalid / on, exclusive nesting within call overhead, conservation in the final dump, other-thread calls.
C. (when the build has the command-layer object cellGcmSys.c.obj) the build's ACTUAL patched cellGcmSys.c.obj and
   gt5p_walkacct.cpp.obj linked with the candidate's runtime library (scripts/test/walkacct_rt_harness.cpp), walking a
   synthetic FIFO through the production walker: fast-path runs, non-incrementing (scalar) packets, multi-header
   bursts, a call/return, a jump, NOPs, a semaphore, a report, subchannel 1, a backend draw and clear (the clear
   callback tries a command-layer switch at depth 1: must be refused), an unfilled-block park, a lock-only walk, a
   parser-only FIFO; also GCM_WALK_FAST=0 (general body only) and GCM_FIFO_BURST=0. Each: guest-visible effects
   (get, label, backend calls) identical with the accounting off and on; with it on, categories sum to walk_ticks
   exactly; per-class packet counts as built; classes never sent stay zero.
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
RT = os.path.join(ROOT, 'scratch', 'runtime')
CATS = ('residual', 'draw_ix', 'draw_arr', 'draw_imm', 'clear', 'state', 'tex', 'frame', 'lock', 'flip', 'tail',
        'm_xconst', 'm_xprog', 'm_draw', 'm_vtxarr', 'm_vtximm', 'm_tex', 'm_frag', 'm_surf', 'm_sync', 'm_report',
        'm_subch', 'm_state')

CORE = r'''
#include <stdio.h>
#include <stdlib.h>
#include "gt5p_walkacct_core.h"
int main() {
    WaAcct a = {}; uint64_t t = 1000; int fails = 0; unsigned seed = 12345; uint64_t refused_exp = 0;
    auto rnd = [&](unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; };
    for (int w = 0; w < 20000; w++) {
        uint64_t before[WA_N]; for (int k = 0; k < WA_N; k++) before[k] = a.ticks[k];
        uint64_t wt0 = a.walk_ticks;
        t += rnd(50);
        if (wa_scope(&a, WA_M_STATE, t)) fails++;   /* outside a walk: refused */
        refused_exp++;
        const uint64_t b = t; wa_walk_begin(&a, t);
        uint64_t own[WA_N] = {0};
        int stack[16]; int sp = 0; int cur = WA_RESIDUAL; uint64_t last = t;
        int steps = 1 + rnd(60);
        for (int s = 0; s < steps; s++) {
            t += rnd(100);
            const unsigned op = rnd(3);
            if (op == 0 && sp < 15) { int c = 2 + rnd(7); own[cur] += t - last; last = t; stack[sp++] = wa_enter(&a, c, t); cur = c; }
            else if (op == 1 && sp > 0) { own[cur] += t - last; last = t; int p = stack[--sp]; wa_leave(&a, p, t); cur = p; }
            else {
                int c = WA_LOCK + rnd(WA_N - WA_LOCK); if (rnd(4) == 0) c = WA_RESIDUAL;
                const int ok = wa_scope(&a, c, t);
                if (sp == 0) { if (!ok) fails++; own[cur] += t - last; last = t; cur = c; }
                else { if (ok) fails++; refused_exp++; }
            }
        }
        while (sp > 0) { t += rnd(100); own[cur] += t - last; last = t; int p = stack[--sp]; wa_leave(&a, p, t); cur = p; }
        t += rnd(100); own[cur] += t - last; last = t;
        wa_walk_end(&a, t);
        uint64_t sum = 0; for (int k = 1; k < WA_N; k++) { uint64_t d = a.ticks[k] - before[k]; sum += d; if (d != own[k]) fails++; }
        if (sum != t - b || a.walk_ticks - wt0 != t - b || a.depth != 0 || a.ticks[WA_OUTSIDE] != 0) fails++;
    }
    if (a.refused != refused_exp || a.walks != 20000) fails++;
    printf("%s core: 20000 walks mixing nested wrappers and command-layer scopes: exact partition, conservation, %llu refusals\n",
           fails ? "FAIL" : "PASS", (unsigned long long)a.refused);
    struct { uint32_t s, m; int c; } mc[] = {
        {0, 0x1EFC, WA_M_XCONST}, {0, 0x1F00, WA_M_XCONST}, {0, 0x1F7C, WA_M_XCONST}, {0, 0x1F80, WA_M_STATE},
        {0, 0x1FF0, WA_M_STATE}, {0, 0x0B80, WA_M_XPROG}, {0, 0x1E9C, WA_M_XPROG}, {0, 0x1808, WA_M_DRAW},
        {0, 0x1824, WA_M_DRAW}, {0, 0x1828, WA_M_STATE}, {0, 0x1680, WA_M_VTXARR}, {0, 0x1740, WA_M_VTXARR},
        {0, 0x1500, WA_M_VTXIMM}, {0, 0x1880, WA_M_VTXIMM}, {0, 0x1940, WA_M_VTXIMM}, {0, 0x1C00, WA_M_VTXIMM},
        {0, 0x1E40, WA_M_VTXIMM}, {0, 0x1A00, WA_M_TEX}, {0, 0x0900, WA_M_TEX}, {0, 0x08E4, WA_M_FRAG},
        {0, 0x1D60, WA_M_FRAG}, {0, 0x0208, WA_M_SURF}, {0, 0x0050, WA_M_SYNC}, {0, 0x006C, WA_M_SYNC},
        {0, 0x1D6C, WA_M_SYNC}, {0, 0x1800, WA_M_REPORT}, {0, 0x0324, WA_M_STATE}, {1, 0x0324, WA_M_SUBCH},
        {7, 0x0B00, WA_M_SUBCH}};
    int cf = 0;
    for (auto& x : mc) if (wa_method_class(x.s, x.m) != x.c) { cf++; printf("  class %u/%04X -> %d (want %d)\n", x.s, x.m, wa_method_class(x.s, x.m), x.c); }
    if (wa_packet_class(0, 0, 0x17FC, 2) != WA_M_REPORT || wa_packet_class(0, 0, 0x17FC, 1) != WA_M_STATE ||
        wa_packet_class(2, 0, 0x1800, 3) != WA_M_REPORT || wa_packet_class(2, 0, 0x17FC, 3) != WA_M_STATE ||
        wa_packet_class(0, 0, 0x1EFC, 0) != WA_RESIDUAL || wa_packet_class(0, 1, 0x1800, 1) != WA_M_SUBCH) cf++;
    if (wa_header_class(0x00000100u) != WA_RESIDUAL || wa_header_class(0x20001000u) != WA_RESIDUAL ||
        wa_header_class(0x00100002u) != WA_RESIDUAL || wa_header_class(0x00020000u) != WA_RESIDUAL ||
        wa_header_class(0xFEAD0001u) != WA_RESIDUAL || wa_header_class(0xFFFFFFFFu) != WA_RESIDUAL ||
        wa_header_class(0x60041EFCu) != WA_RESIDUAL || wa_header_class((5u << 18) | 0x1EFCu) != WA_M_XCONST ||
        wa_header_class(0x40000000u | (4u << 18) | 0x1F00u) != WA_M_XCONST || wa_header_class((1u << 18) | (1u << 13) | 0x324u) != WA_M_SUBCH) cf++;
    printf("%s class tables: %d fixed method cases, packet and header cases\n", cf ? "FAIL" : "PASS", (int)(sizeof mc / sizeof mc[0]));
    return (fails || cf) ? 1 : 0;
}
'''

HARN = r'''
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include "rsx_commands.h"
extern "C" void gt5p_wa_walk_begin(void);
extern "C" void gt5p_wa_walk_end(void);
static rsx_backend B;
extern "C" rsx_backend* rsx_get_backend(void) { return &B; }
static void spin(uint64_t n) { const uint64_t t = __rdtsc(); while (__rdtsc() - t < n) {} }
static volatile long orig_calls;
static void f_clear(void*, u32, u32, float, u8) { orig_calls++; spin(20000); }
static void f_tex(void*, u32, const rsx_texture_state*) { orig_calls++; spin(5000); }
static void f_draw_ix(void* u, u32, u32, u32) { orig_calls++; spin(30000); B.clear(u, 0, 0, 0, 0); B.bind_texture(u, 0, nullptr); spin(10000); }
static void f_draw_arr(void*, u32, u32, u32) { orig_calls++; spin(15000); }
static void f_state(void*, const rsx_state*) { orig_calls++; spin(3000); }
static DWORD WINAPI other(void*) { for (int i = 0; i < 100; i++) B.draw_arrays(nullptr, 0, 0, 0); return 0; }
int main(int argc, char** argv) {
    B.clear = f_clear; B.bind_texture = f_tex; B.draw_indexed = f_draw_ix; B.draw_arrays = f_draw_arr; B.set_blend = f_state;
    void* before = (void*)B.draw_indexed;
    for (int w = 0; w < 400; w++) {
        gt5p_wa_walk_begin();
        spin(40000);                         /* residual */
        B.draw_indexed(nullptr, 0, 0, 0);    /* 40000 own + clear 20000 + tex 5000 */
        B.draw_arrays(nullptr, 0, 0, 0);     /* 15000 */
        B.set_blend(nullptr, nullptr);       /* 3000 */
        spin(10000);                         /* residual */
        gt5p_wa_walk_end();
        B.draw_arrays(nullptr, 0, 0, 0);     /* walker, outside a walk: other */
    }
    HANDLE h = CreateThread(nullptr, 0, other, nullptr, 0, nullptr); WaitForSingleObject(h, INFINITE);
    printf("HARN wrapped %d null_kept %d orig_calls %ld\n", (void*)B.draw_indexed != before, B.draw_immediate == nullptr, orig_calls);
    fflush(stdout);
    Sleep(400);                              /* one more dump after the work */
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


def last_dump(se):
    lines = [l for l in se.splitlines() if l.startswith('[walkacct] unix_ms')]
    if not lines:
        return None
    last = lines[-1]
    kv = {k: int(v) for k, v in re.findall(r' (walks|walk_ticks|other|refused|cmd_other) (\d+)', last)}
    cats = {m.group(1): (int(m.group(2)), int(m.group(3))) for m in re.finditer(r' (' + '|'.join(CATS) + r') (\d+) (\d+)', last)}
    return kv, cats


def main():
    pdir = sys.argv[1]
    cand = sys.argv[sys.argv.index('--cand') + 1] if '--cand' in sys.argv else r'D:\pt5-pgo128\build_pgo_use'
    d = tempfile.mkdtemp(prefix='walkacct-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('GT5P_', 'RSX_', 'GCM_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\libs\\video']

    def build(name, srcs, link=()):
        exe = os.path.join(d, name + '.exe')
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '-std:c++20', '/D_CRT_SECURE_NO_WARNINGS', *inc, *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO', *link], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} did not build')
        return exe

    def run(exe, args, envs):
        e = dict(env); e.update(envs)
        q = subprocess.run([exe, *args], env=e, capture_output=True, text=True, timeout=120)
        return q.returncode, q.stdout, q.stderr
    try:
        # ---- A
        src = os.path.join(d, 'core.cpp'); open(src, 'w').write(CORE)
        p = subprocess.run([build('core', [src])], env=env, capture_output=True, text=True, timeout=120)
        print(p.stdout.strip()); fails += p.returncode != 0
        # ---- B
        hsrc = os.path.join(d, 'harn.cpp'); open(hsrc, 'w').write(HARN)
        hexe = build('harn', [hsrc, os.path.join(pdir, 'gt5p_walkacct.cpp.obj')])
        rc, so, se = run(hexe, [], {})
        check('B off (unset): table untouched, no output', rc == 0 and 'wrapped 0' in so and '[walkacct]' not in se)
        rc, so, se = run(hexe, [], {'GT5P_WALKACCT': '2'})
        check('B invalid switch refused, off', 'invalid, off' in se and 'wrapped 0' in so)
        rc, so, se = run(hexe, [], {'GT5P_WALKACCT': '1', 'GT5P_WALKACCT_MS': '200'})
        kv, cats = last_dump(se)
        total = sum(t for t, _ in cats.values())
        check('B on: table wrapped once, NULL entries kept, every original reached', 'wrapped 1 null_kept 1' in so
              and se.count('wrapped backend table') == 1 and 'orig_calls 2500' in so)
        check(f"B categories sum to walk_ticks exactly ({total} vs {kv.get('walk_ticks')})", total == kv.get('walk_ticks'))
        n = 400
        exp = {'draw_ix': 40000, 'clear': 20000, 'tex': 5000, 'draw_arr': 15000, 'state': 3000, 'residual': 50000}
        ok = all(cats[k][0] / n >= v and cats[k][0] / n < v * 1.6 + 3000 for k, v in exp.items())
        print('  per walk ticks: ' + ', '.join(f'{k} {cats[k][0] / n:.0f} (spin {v})' for k, v in exp.items()))
        check('B exclusive nesting: each category its own span (draw_ix excludes its nested clear/tex), within call overhead', ok)
        check(f"B calls counted per category (walks {kv.get('walks')}, draw_ix {cats['draw_ix'][1]}, clear {cats['clear'][1]})",
              kv.get('walks') == 400 and cats['draw_ix'][1] == 400 and cats['clear'][1] == 400 and cats['draw_arr'][1] == 400)
        check(f"B walker calls outside a walk and other-thread calls only counted (other {kv.get('other')})", kv.get('other') == 500)
        # ---- C
        robj = os.path.join(pdir, 'cellGcmSys.c.obj')
        if not os.path.exists(robj):
            print('C skipped: no command-layer object in this build')
        else:
            stubs_env = dict(env)
            cexe = build('rtharn', [os.path.join(HERE, 'walkacct_rt_harness.cpp'), robj, os.path.join(pdir, 'gt5p_walkacct.cpp.obj'),
                                    os.path.join(cand, 'ps3recomp', 'ps3recomp_runtime.lib')],
                         ['/FORCE:UNRESOLVED', 'ws2_32.lib', 'ole32.lib', 'bcrypt.lib', 'shell32.lib', 'user32.lib', 'advapi32.lib',
                          'winmm.lib', 'gdi32.lib', 'd3d12.lib', 'dxgi.lib'])
            del stubs_env
            on = {'GT5P_WALKACCT': '1', 'GT5P_WALKACCT_MS': '100', 'PS3_VERBOSE': '0'}
            off = {'PS3_VERBOSE': '0'}
            full_classes = {'m_xconst': 150, 'm_draw': 150, 'm_state': 100, 'm_sync': 100, 'm_report': 50, 'm_subch': 50,
                            'm_tex': 50, 'm_vtxarr': 50}
            never = ('m_xprog', 'm_vtximm', 'm_frag', 'm_surf', 'flip', 'draw_ix', 'draw_imm', 'frame')

            def eff(so):
                m = [l for l in so.splitlines() if l.startswith('EFF')]
                return m[0] if m else None
            for sc, extra, exact in (('full', {}, True), ('full', {'GCM_FIFO_BURST': '0'}, True),
                                     ('full', {'GCM_WALK_FAST': '0'}, False), ('park', {}, True),
                                     ('parser', {}, True), ('lock', {}, True)):
                tag = sc + ''.join(f' {k}={v}' for k, v in extra.items())
                rc0, so0, se0 = run(cexe, [sc], {**off, **extra})
                rc1, so1, se1 = run(cexe, [sc], {**on, **extra})
                e0, e1 = eff(so0), eff(so1)
                check(f'C {tag}: effects identical off/on ({e1})', rc0 == 0 and rc1 == 0 and e0 is not None and e0 == e1
                      and '[walkacct]' not in se0)
                d1 = last_dump(se1)
                if not d1:
                    check(f'C {tag}: dump present', False); continue
                kv, cats = d1
                total = sum(t for t, _ in cats.values())
                check(f"C {tag}: categories sum to walk_ticks exactly ({total} vs {kv['walk_ticks']})", total == kv['walk_ticks'])
                w = kv['walks']
                check(f"C {tag}: lock and tail once per walk ({cats['lock'][1]}, {cats['tail'][1]} of {w}); other-thread switch counted "
                      f"({kv['cmd_other']})", cats['lock'][1] == w and cats['tail'][1] == w and kv['cmd_other'] == 1)
                if sc in ('full', 'park'):
                    nclear = int(re.search(r'clear=(\d+)', e1).group(1))
                    check(f"C {tag}: depth-1 switch from the clear callback refused ({kv['refused']} of {nclear} clears)",
                          kv['refused'] == nclear == 50)
                    if exact:
                        got = {k: cats[k][1] for k in full_classes}
                        check(f'C {tag}: packets per class as built {got}', got == full_classes)
                    else:
                        check(f'C {tag}: every built class seen (general body: once per data word)',
                              all(cats[k][1] >= v for k, v in full_classes.items()))
                    check(f'C {tag}: classes never sent stay zero', all(cats[k] == (0, 0) for k in never))
                    check(f"C {tag}: backend draw nested under its packet (draw_arr calls {cats['draw_arr'][1]}, ticks/call "
                          f"{cats['draw_arr'][0] / max(1, cats['draw_arr'][1]):.0f} >= spin 30000)",
                          cats['draw_arr'][1] == 50 and cats['draw_arr'][0] / 50 >= 30000)
                    if sc == 'park':
                        check('C park: walk stops at the unfilled block (get != put)', re.search(r'get=(\w+) put=(\w+)', e1).group(1)
                              != re.search(r'get=(\w+) put=(\w+)', e1).group(2))
                else:
                    check(f'C {tag}: no packet class charged (parser/lock only)',
                          all(cats[k] == (0, 0) for k in CATS if k.startswith('m_')) and kv['refused'] == 0)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('walkacct: all PASS')


if __name__ == '__main__':
    main()
