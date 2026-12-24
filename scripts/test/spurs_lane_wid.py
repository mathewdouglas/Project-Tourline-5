"""Which SPURS workload a thread runs (cellSpurs_cur_tid_wid): exact for every pair of lanes.

It was read from a table by thread id modulo 4096. Two lanes whose ids fell on one entry read each
other's workload, and with GT5P_CAR_GATE=1 a lane of workload 0 then left with jobs waiting: a
freeze at the race start (2 of 39 starts; 2026-12-25).

Compiles the runtime's own code, makes threads until two share an entry, and lets one run workload 4
inside the other's workload 0. SPURS_TID_WID=1 (the table) must still show the fault, or the test
would prove nothing.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import native_w6

runtime = pathlib.Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch/runtime')
s = (runtime / 'libs/spurs/cellSpurs.c').read_text(encoding='utf-8')
code = s[s.index('volatile signed char g_spurs_tid_wid[4096];'):s.index('uint32_t cellSpurs_wkl_hd_ea(uint32_t wid)')]
code += s[s.index('int cellSpurs_cur_tid_wid(void)\n{'):s.index('static void spurs_lane_run_body(struct spurs_pm_worker_arg* a)\n{')]
assert s.count('g_spurs_tid_wid[GetCurrentThreadId()') == 2   # the lane's own store, and the old way
SRC = r'''
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
struct spurs_pm_worker_arg { uint32_t wid; };
''' + code + r'''
enum { N = 900 };
static HANDLE go[2], in[2], both, th[N];
static DWORD id[N];
static int seen[2], after[2], pair[2] = { -1, -1 };
static __declspec(thread) int me;
static void spurs_lane_run_body(struct spurs_pm_worker_arg* a)
{
    (void)a;
    SetEvent(in[me]);
    WaitForSingleObject(both, INFINITE);
    seen[me] = cellSpurs_cur_tid_wid();
    Sleep(50);                            /* neither leaves before the other has looked */
}
static DWORD WINAPI lane(void* p)
{
    const int n = (int)(intptr_t)p;
    if (n != pair[0] && n != pair[1]) return 0;
    me = n == pair[1];
    WaitForSingleObject(go[me], INFINITE);
    struct spurs_pm_worker_arg a = { me ? 4u : 0u };
    spurs_lane_run(&a);
    after[me] = cellSpurs_cur_tid_wid();
    return 0;
}
int main(void)
{
    both = CreateEventA(NULL, TRUE, FALSE, NULL);
    for (int i = 0; i < 2; i++) { go[i] = CreateEventA(NULL, TRUE, FALSE, NULL); in[i] = CreateEventA(NULL, TRUE, FALSE, NULL); }
    int n = 0;
    for (; n < N && pair[0] < 0; n++) {
        th[n] = CreateThread(NULL, 65536, lane, (void*)(intptr_t)n, CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, &id[n]);
        if (!th[n]) break;
        for (int k = 0; k < n; k++) if ((id[k] & 4095u) == (id[n] & 4095u)) { pair[0] = k; pair[1] = n; break; }
    }
    if (pair[0] < 0) { printf("no pair in %d threads\n", n); return 3; }
    for (int i = 0; i < n; i++) ResumeThread(th[i]);
    for (int i = 0; i < 2; i++) { SetEvent(go[i]); WaitForSingleObject(in[i], INFINITE); }
    SetEvent(both);
    for (int i = 0; i < n; i++) WaitForSingleObject(th[i], INFINITE);
    printf("threads %lu %lu of %d: workload 0 reads %d, workload 4 reads %d, afterwards %d %d\n", id[pair[0]], id[pair[1]], n, seen[0], seen[1], after[0], after[1]);
    return seen[0] == 0 && seen[1] == 4 && after[0] == -1 && after[1] == -1 ? 0 : 1;
}
'''

with tempfile.TemporaryDirectory() as t:
    p = pathlib.Path(t)
    (p / 'a.c').write_text(SRC)
    (p / 'b.cmd').write_text('@echo off\ncall "%s" >nul\ncl /nologo /O2 a.c\n' % native_w6.find_vs_vcvars())
    r = subprocess.run(['cmd', '/c', str(p / 'b.cmd')], cwd=p, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stdout + r.stderr)
    bad = 0
    for value, want in (('0', 0), ('1', 1)):
        r = subprocess.run([str(p / 'a.exe')], capture_output=True, text=True, env=dict(os.environ, SPURS_TID_WID=value))
        ok = r.returncode == want
        bad += not ok
        print('PASS' if ok else 'FAIL', 'SPURS_TID_WID=' + value, 'the fault shows:' if want else 'exact:', r.stdout.strip())
    sys.exit(bad)
