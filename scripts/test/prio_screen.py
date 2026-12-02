"""Checks of the priority screen before any live run, on the objects the private build actually linked.

  prio_screen.py <private build dir, e.g. D:\\pt5-prio129> <candidate build dir, e.g. D:\\pt5-pgo128\\build_pgo_use>

A. Controller: <dir>\\gt5p_prio_screen.cpp.obj linked with stubs for the milestone, VM base and runtime calls; a
   simulated clock word. Cases: off; invalid options (bad mode, missing clock address, bad phase, bad clips);
   normal phase 0 and 1 (each clip switched once, opposite activity, restore after the last clip); noop (every
   clip inactive, same switch points); a stale pre-onset clock word while the milestone is not yet seen (never
   read; armed run proceeds normally); onset missed; clock going back; a non-unique thread (restore, stop).
B. Runtime hook: <dir>\\sys_ppu_thread.c.obj with the candidate's runtime library, real Windows threads and
   GetThreadPriority. Cases: mapping when off; guest set_priority while off; arm on the one named thread (normal)
   with the other thread untouched; guest set_priority while armed keeps normal and is counted; guest moving to
   another band while armed, then disarm restores the mapping of the new guest priority; duplicate name refused;
   no matching name refused; finished thread not matched.
"""
import json
import os
import subprocess
import sys
import tempfile
import shutil

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'

CTRL = r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
extern "C" { uint8_t* vm_base = nullptr; }
static volatile LONG g_ms = 0;
static int g_matches = 1;
static FILE* g_log;
extern "C" int pad_milestone_reached(const char* name) { return g_ms && !strcmp(name, "RaceStart"); }
extern "C" void ppu_prio_override_config(const char* name, int lvl) { fprintf(g_log, "{\"cfg\":\"%s\",\"lvl\":%d}\n", name, lvl); }
extern "C" int ppu_prio_override_set(int on, unsigned long* tid, int* gp, int* req, int* eff, long* calls)
{
    uint32_t v; memcpy(&v, vm_base + 0x1000, 4);
    fprintf(g_log, "{\"set\":%d,\"clock\":%u}\n", on, _byteswap_ulong(v)); fflush(g_log);
    *tid = 42; *gp = 2240; *req = on ? 0 : -2; *eff = *req; *calls = 0;
    return g_matches;
}
static void put(uint32_t v) { uint32_t b = _byteswap_ulong(v); memcpy(vm_base + 0x1000, &b, 4); }
int main(int argc, char** argv)
{
    g_log = fopen(argv[1], "w");
    static uint8_t mem[0x2000]; vm_base = mem;
    const char* sc = argv[2];
    if (!strcmp(sc, "nonunique")) g_matches = 2;
    if (!strcmp(sc, "stale")) { put(104962); Sleep(200); put(0); }
    else if (!strcmp(sc, "onset")) put(104962);
    else put(0);
    InterlockedExchange(&g_ms, 1);
    Sleep(50);
    if (!strcmp(sc, "onset")) { Sleep(300); fclose(g_log); return 0; }
    for (uint32_t c = 0; c <= 33000; c += 50) {
        if (!strcmp(sc, "back") && c == 8000) { put(3000); Sleep(100); break; }
        put(c); Sleep(3);
    }
    Sleep(100);
    fclose(g_log);
    return 0;
}
'''

GLUE = r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "ppu_context.h"
#include "sys_ppu_thread.h"
extern void ppu_prio_override_config(const char* name, int lvl);
extern int ppu_prio_override_set(int on, unsigned long* tid, int* gp, int* req, int* eff, long* calls);
extern int64_t sys_ppu_thread_set_priority(ppu_context* ctx);
static DWORD WINAPI idle(void* p) { (void)p; Sleep(INFINITE); return 0; }
static ppu_context ctx;
static void guest_set(int slot, int prio) { ctx.gpr[3] = slot + 1; ctx.gpr[4] = (uint64_t)(int64_t)prio; sys_ppu_thread_set_priority(&ctx); }
static int fails = 0;
static void check(const char* n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); if (!ok) fails++; }
int main(void)
{
    HANDLE h[3];
    const char* nm[3] = {"9qstY", "gFKsE", "other"};
    for (int i = 0; i < 3; i++) {
        h[i] = CreateThread(NULL, 0, idle, NULL, 0, NULL);
        ppu_thread_info* t = &g_ppu_threads[i];
        t->state = PPU_THREAD_STATE_RUNNING; strcpy(t->name, nm[i]); t->priority = 2240;
        t->host_thread = h[i]; t->host_tid = GetThreadId(h[i]);
    }
    guest_set(0, 2240); guest_set(1, 2240);
    check("off: guest 2240 maps to LOWEST", GetThreadPriority(h[0]) == THREAD_PRIORITY_LOWEST && GetThreadPriority(h[1]) == THREAD_PRIORITY_LOWEST);
    unsigned long tid = 0; int gp = 0, req = 0, eff = 0; long calls = 0;
    ppu_prio_override_config("9qstY", THREAD_PRIORITY_NORMAL);
    int m = ppu_prio_override_set(1, &tid, &gp, &req, &eff, &calls);
    check("arm: one match, normal requested and effective, tid reported", m == 1 && req == 0 && eff == 0 && tid == GetThreadId(h[0]) && gp == 2240);
    check("arm: other thread untouched", GetThreadPriority(h[1]) == THREAD_PRIORITY_LOWEST);
    long c0 = calls;
    guest_set(0, 2240); guest_set(0, 2240);
    check("armed: guest set_priority keeps normal", GetThreadPriority(h[0]) == THREAD_PRIORITY_NORMAL);
    ppu_prio_override_set(1, NULL, NULL, NULL, NULL, &calls);
    check("armed: guest calls counted", calls == c0 + 2);
    guest_set(0, 3000);
    check("armed: guest moves to IDLE band, stays normal", GetThreadPriority(h[0]) == THREAD_PRIORITY_NORMAL);
    m = ppu_prio_override_set(0, &tid, &gp, &req, &eff, &calls);
    check("disarm: mapping of the new guest priority (3000 -> IDLE) restored",
          m == 1 && gp == 3000 && req == THREAD_PRIORITY_IDLE && eff == THREAD_PRIORITY_IDLE);
    guest_set(0, 2240);
    check("disarmed: guest call maps again (LOWEST)", GetThreadPriority(h[0]) == THREAD_PRIORITY_LOWEST);
    strcpy(g_ppu_threads[2].name, "9qstY");
    m = ppu_prio_override_set(1, &tid, &gp, &req, &eff, &calls);
    check("duplicate name: refused, not armed", m == 2 && GetThreadPriority(h[0]) == THREAD_PRIORITY_LOWEST);
    guest_set(0, 2240);
    check("duplicate name: guest call still mapped", GetThreadPriority(h[0]) == THREAD_PRIORITY_LOWEST);
    strcpy(g_ppu_threads[2].name, "other");
    ppu_prio_override_config("nobody", THREAD_PRIORITY_NORMAL);
    m = ppu_prio_override_set(1, &tid, &gp, &req, &eff, &calls);
    check("no matching name: refused", m == 0 && GetThreadPriority(h[0]) == THREAD_PRIORITY_LOWEST);
    ppu_prio_override_config("9qstY", THREAD_PRIORITY_NORMAL);
    g_ppu_threads[0].state = PPU_THREAD_STATE_FINISHED;
    m = ppu_prio_override_set(1, &tid, &gp, &req, &eff, &calls);
    check("finished thread: not matched", m == 0);
    printf(fails ? "glue: %d FAIL\n" : "glue: all PASS\n", fails);
    return fails ? 1 : 0;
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
    pdir, cand = sys.argv[1], sys.argv[2]
    d = tempfile.mkdtemp(prefix='prioscreen-')
    env = vcenv()
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    try:
        # ---- A: controller
        src = os.path.join(d, 'ctrl.cpp'); open(src, 'w').write(CTRL)
        exe = os.path.join(d, 'ctrl.exe')
        r = subprocess.run([CLANG, '/nologo', '/EHsc', '/O1', '-MD', src, os.path.join(pdir, 'gt5p_prio_screen.cpp.obj'),
                            f'/Fe{exe}', f'/Fo{d}\\'], env=env, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout, r.stderr); sys.exit('controller harness did not build')

        def run(sc, envs):
            e = dict(env)
            for k in ('GT5P_PRIO_SCREEN', 'GT5P_PRIO_SCREEN_CLOCK', 'GT5P_PRIO_SCREEN_ARM', 'GT5P_PRIO_SCREEN_CLIPS'):
                e.pop(k, None)
            e.update(envs)
            log = os.path.join(d, sc + '.jsonl')
            p = subprocess.run([exe, log, sc], env=e, capture_output=True, text=True, timeout=120)
            ev = [json.loads(l) for l in open(log)] if os.path.exists(log) else []
            return p.stderr, ev
        base = {'GT5P_PRIO_SCREEN_CLOCK': '1000'}
        err, ev = run('off', {})
        check('off: no thread, no calls, no output', not ev and '[prio-screen]' not in err)
        for bad, why in (({'GT5P_PRIO_SCREEN': '9qstY:fast:0', **base}, 'mode'),
                         ({'GT5P_PRIO_SCREEN': '9qstY:normal:0'}, 'CLOCK is required'),
                         ({'GT5P_PRIO_SCREEN': '9qstY:normal:2', **base}, 'phase'),
                         ({'GT5P_PRIO_SCREEN': '9qstY:normal:0', **base, 'GT5P_PRIO_SCREEN_CLIPS': '2000,0,10'}, 'clips')):
            err, ev = run('off', bad)
            check(f'invalid ({why}): off, no calls', not ev and 'invalid, off' in err and why in err)
        sets = lambda ev: [e for e in ev if 'set' in e]
        for ph in (0, 1):
            err, ev = run('normal', {'GT5P_PRIO_SCREEN': f'9qstY:normal:{ph}', **base})
            s = sets(ev)
            act = [e['set'] for e in s]
            want = [1 if (k + ph) % 2 == 0 else 0 for k in range(10)] + [0]
            check(f'normal phase {ph}: 10 clip switches then restore, opposite activity', act == want and 'end-restore' in err)
            check(f'normal phase {ph}: switches at clip starts', all(2000 + 3000 * k <= s[k]['clock'] < 2000 + 3000 * k + 200 for k in range(10)))
            check(f'normal phase {ph}: configured NORMAL (0) for 9qstY', any(e.get('cfg') == '9qstY' and e.get('lvl') == 0 for e in ev))
        err, ev = run('normal', {'GT5P_PRIO_SCREEN': '9qstY:noop:0', **base})
        check('noop: same 10 switch points, all inactive, restore', [e['set'] for e in sets(ev)] == [0] * 11)
        err, ev = run('stale', {'GT5P_PRIO_SCREEN': '9qstY:normal:0', **base})
        check('stale pre-onset word not read before the milestone; run proceeds', len(sets(ev)) == 11 and 'stopped' not in err)
        err, ev = run('onset', {'GT5P_PRIO_SCREEN': '9qstY:normal:0', **base})
        check('onset missed: restore only, stopped', [e['set'] for e in sets(ev)] == [0] and 'onset missed' in err)
        err, ev = run('back', {'GT5P_PRIO_SCREEN': '9qstY:normal:0', **base})
        s = sets(ev)
        check('clock back: restore, stopped', s and s[-1]['set'] == 0 and 'went back' in err and [x['set'] for x in s] == [1, 0, 0])
        err, ev = run('nonunique', {'GT5P_PRIO_SCREEN': '9qstY:normal:0', **base})
        check('non-unique thread: restore, stopped', [e['set'] for e in sets(ev)] == [1, 0] and 'not unique' in err)

        # ---- B: runtime hook
        gsrc = os.path.join(d, 'glue.c'); open(gsrc, 'w').write(GLUE)
        gexe = os.path.join(d, 'glue.exe')
        rt = os.path.join(ROOT, 'scratch', 'runtime')
        inc = [f'-I{os.path.join(rt, p)}' for p in ('include', r'runtime\ppu', r'runtime\memory', r'runtime\syscalls')]
        r = subprocess.run([CLANG, '/nologo', '/O1', '-MD', *inc, gsrc, os.path.join(pdir, 'sys_ppu_thread.c.obj'),
                            os.path.join(cand, 'ps3recomp', 'ps3recomp_runtime.lib'), f'/Fe{gexe}', f'/Fo{d}\\',
                            '/link', '/FORCE:UNRESOLVED', 'ws2_32.lib', 'ole32.lib', 'bcrypt.lib', 'shell32.lib',
                            'user32.lib', 'advapi32.lib', 'winmm.lib'], env=env, capture_output=True, text=True)
        if not os.path.exists(gexe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit('runtime harness did not build')
        e = dict(env); e.update({'PS3_PPU_PRIO_SCHED': '2', 'PS3_PPU_PRIO_LOW': 'lowest', 'PS3_PPU_PRIO_LOW_MAX': '2240',
                                 'PS3_VERBOSE': '0'})
        p = subprocess.run([gexe], env=e, capture_output=True, text=True, timeout=60)
        print(p.stdout.strip())
        if p.returncode:
            fails += 1
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('prio_screen: all PASS')


if __name__ == '__main__':
    main()
