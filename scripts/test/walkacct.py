r"""Checks of the FIFO walk accounting (src/gt5p_walkacct_core.h, src/gt5p_walkacct.cpp).

  walkacct.py <private build dir, e.g. D:\pt5-walkacct143b>

A. Core, synthetic timestamps: 20,000 random walks with random nested enter/leave sequences; per walk the
   categories sum exactly to the walk interval, each category's time is its own time minus its children's, time
   outside walks is never accumulated, depth returns to 0.
B. The build's ACTUAL gt5p_walkacct.cpp.obj linked against a fake backend table (rsx_get_backend stub) whose entries
   busy-wait known TSC spans and nest (draw_indexed calls clear and bind_texture):
   - off (unset): the table is never modified, no output;
   - invalid switch refused;
   - on: the table is wrapped once, NULL entries stay NULL; per-category ticks match the known spans within the
     test's own call overhead; residual = walk minus wrapped calls; categories sum to walk_ticks exactly in the
     final dump; calls from another thread and calls on the walker outside a walk reach the original and are only
     counted in 'other'.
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

CORE = r'''
#include <stdio.h>
#include <stdlib.h>
#include "gt5p_walkacct_core.h"
int main() {
    WaAcct a = {}; uint64_t t = 1000; int fails = 0; unsigned seed = 12345;
    auto rnd = [&](unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; };
    for (int w = 0; w < 20000; w++) {
        uint64_t before[WA_N]; for (int k = 0; k < WA_N; k++) before[k] = a.ticks[k];
        uint64_t wt0 = a.walk_ticks;
        t += rnd(50);                       /* outside time, never accounted */
        const uint64_t b = t; wa_walk_begin(&a, t);
        uint64_t own[WA_N] = {0};
        /* explicit stack of (prev category) */
        int stack[16]; int sp = 0; int cur = WA_RESIDUAL; uint64_t last = t;
        int steps = 1 + rnd(40);
        for (int s = 0; s < steps; s++) {
            t += rnd(100);
            if (sp < 15 && (sp == 0 || rnd(2))) { int c = 2 + rnd(WA_N - 2); own[cur] += t - last; last = t; stack[sp++] = wa_enter(&a, c, t); cur = c; }
            else if (sp > 0) { own[cur] += t - last; last = t; int p = stack[--sp]; wa_leave(&a, p, t); cur = p; }
        }
        while (sp > 0) { t += rnd(100); own[cur] += t - last; last = t; int p = stack[--sp]; wa_leave(&a, p, t); cur = p; }
        t += rnd(100); own[cur] += t - last; last = t;
        wa_walk_end(&a, t);
        uint64_t sum = 0; for (int k = 1; k < WA_N; k++) { uint64_t d = a.ticks[k] - before[k]; sum += d; if (d != own[k]) fails++; }
        if (sum != t - b || a.walk_ticks - wt0 != t - b || a.depth != 0 || a.ticks[WA_OUTSIDE] != 0) fails++;
    }
    printf("%s core: 20000 nested walks, exact exclusive partition and conservation\n", fails ? "FAIL" : "PASS");
    return fails != 0;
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


def main():
    pdir = sys.argv[1]
    d = tempfile.mkdtemp(prefix='walkacct-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('GT5P_', 'RSX_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\libs\\video']

    def build(name, srcs):
        exe = os.path.join(d, name + '.exe')
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '-std:c++20', '/D_CRT_SECURE_NO_WARNINGS', *inc, *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} did not build')
        return exe
    try:
        src = os.path.join(d, 'core.cpp'); open(src, 'w').write(CORE)
        p = subprocess.run([build('core', [src])], env=env, capture_output=True, text=True, timeout=120)
        print(p.stdout.strip()); fails += p.returncode != 0
        hsrc = os.path.join(d, 'harn.cpp'); open(hsrc, 'w').write(HARN)
        hexe = build('harn', [hsrc, os.path.join(pdir, 'gt5p_walkacct.cpp.obj')])

        def run(envs):
            e = dict(env); e.update(envs)
            q = subprocess.run([hexe], env=e, capture_output=True, text=True, timeout=120)
            return q.returncode, q.stdout, q.stderr
        rc, so, se = run({})
        check('off (unset): table untouched, no output', rc == 0 and 'wrapped 0' in so and '[walkacct]' not in se)
        rc, so, se = run({'GT5P_WALKACCT': '2'})
        check('invalid switch refused, off', 'invalid, off' in se and 'wrapped 0' in so)
        rc, so, se = run({'GT5P_WALKACCT': '1', 'GT5P_WALKACCT_MS': '200'})
        last = [l for l in se.splitlines() if l.startswith('[walkacct] unix_ms')][-1]
        kv = dict(re.findall(r' ([a-z_]+) (\d+)', last))
        cats = dict((m.group(1), (int(m.group(2)), int(m.group(3)))) for m in re.finditer(r' (residual|draw_ix|draw_arr|draw_imm|clear|state|tex|frame) (\d+) (\d+)', last))
        total = sum(t for t, _ in cats.values())
        check('on: table wrapped once, NULL entries kept, every original reached', 'wrapped 1 null_kept 1' in so and se.count('wrapped backend table') == 1
              and 'orig_calls 2500' in so)
        check(f"categories sum to walk_ticks exactly ({total} vs {kv.get('walk_ticks')})", str(total) == kv.get('walk_ticks'))
        n = 400
        exp = {'draw_ix': 40000, 'clear': 20000, 'tex': 5000, 'draw_arr': 15000, 'state': 3000, 'residual': 50000}
        ok = all(cats[k][0] / n >= v and cats[k][0] / n < v * 1.6 + 3000 for k, v in exp.items())
        print('  per walk ticks: ' + ', '.join(f'{k} {cats[k][0] / n:.0f} (spin {v})' for k, v in exp.items()))
        check('exclusive nesting: each category its own span (draw_ix excludes its nested clear/tex), within call overhead', ok)
        check(f"calls counted per category (walks {kv.get('walks')}, draw_ix {cats['draw_ix'][1]}, clear {cats['clear'][1]})",
              kv.get('walks') == '400' and cats['draw_ix'][1] == 400 and cats['clear'][1] == 400 and cats['draw_arr'][1] == 400)
        check(f"walker calls outside a walk and other-thread calls only counted (other {kv.get('other')})", kv.get('other') == '500')
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('walkacct: all PASS')


if __name__ == '__main__':
    main()
