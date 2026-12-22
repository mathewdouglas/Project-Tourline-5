"""The combined SPU dispatch gate (g_spu_gate) against the separate tests it stands in for.

    .venv/Scripts/python scripts/test/spu_gate.py

Links the runtime's real spu_drain.c. For every combination of the conditions,
g_spu_gate must be 0 only when all of the old tests pass, and spu_tlc and
spu_ib_direct_ok must answer as they do with the gate pinned (old path).
Then the same with SPU_GATE=0 and with one diagnostic switch: always non-zero.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime')
SRC = r'''
#include "spu_context.h"
#include <stdio.h>
#include <string.h>
unsigned g_spu_stack_reset_n; volatile int g_yz_lockstep_on = -1; volatile int g_spu_task_any; int g_spu_ib_direct = 1;
static int s_slow;
void spu_check_stack_reset(spu_context* c, void (*f)(spu_context*)) { (void)c; (void)f; s_slow++; }
void yz_lockstep_tick(spu_context* c) { (void)c; }
void spu_halt(spu_context* c) { (void)c; }
void spu_restart_dispatch(spu_context* c) { (void)c; }
void spu_indirect_branch(spu_context* c) { (void)c; }
int spu_ib_direct_init(void) { return 1; }
void (*spu_lookup(uint32_t a, int i))(spu_context*) { (void)a; (void)i; return 0; }
static spu_context c, d;
int main(int argc, char** argv)
{
    const int pinned = argc > 1; (void)argv;
    c.pc = 0x100;
    if (!g_spu_gate) { puts("FAIL: gate open before the first dispatch"); return 1; }
    spu_task_launch_check(&c, 0);              /* reads the switches */
    if (!g_spu_gate) { puts("FAIL: gate open while lockstep is unknown"); return 1; }
    int open = 0, n = 0;
    for (int m = 0; m < 256; m++) {
        g_spu_fast = !(m & 1); g_yz_lockstep_on = (m >> 1) & 1; g_spu_tlc_fast = !(m & 4);
        g_spu_stack_reset_n = (m >> 3) & 1; g_spu_task_any = (m >> 5) & 1; g_spu_exp = !(m & 64);
        g_pm_flow_ctx = (m & 16) ? (m & 128 ? (void*)&c : (void*)&d) : 0;
        spu_gate_update();
        const int clear = !(m & 127);
        if ((g_spu_gate == 0) != (clear && !pinned)) { printf("FAIL mask %02X gate %u\n", m, g_spu_gate); return 1; }
        open += g_spu_gate == 0;
        for (int k = 0; k < 16; k++, n++) {
            unsigned r[2][4];
            const unsigned gate = g_spu_gate;
            for (int old = 0; old < 2; old++) {
                g_spu_gate = old ? 1 : gate;
                memset(&c, 0, sizeof c);
                c.pc = k & 1 ? 0 : 0x4000; c.irq_saved = (k >> 1) & 1; c.int_enable = (k >> 2) & 1;
                c.event_status = c.event_mask = (k >> 3) & 1; c.policy_mode = 1;
                c.resident_code[0].image_id = 3; c.resident_code[0].lsa = 0x4000; c.resident_code[0].size = 0x1000;
                s_slow = 0;
                r[old][0] = spu_ib_direct_ok(&c, 0x4100, 0x4200); spu_tlc(&c, 0);
                r[old][1] = c.steps; r[old][2] = s_slow; r[old][3] = g_spu_recent[(g_spu_recent_n - 1) & 255];
            }
            g_spu_gate = gate;
            if (memcmp(r[0], r[1], sizeof r[0])) { printf("FAIL mask %02X state %X: answers differ\n", m, k); return 1; }
        }
    }
    printf("PASS: %d states match, gate open in %d of 256 combinations\n", n, open);
    return open != (pinned ? 0 : 2);
}
'''


def main():
    with tempfile.TemporaryDirectory() as tmp:
        c, exe = Path(tmp) / 'gate.c', Path(tmp) / 'gate.exe'
        c.write_text(SRC)
        inc = [f'-I{RT / d}' for d in ('.', 'include', 'runtime/spu', 'runtime/memory', 'runtime/ppu')]
        r = subprocess.run([r'C:\Program Files\LLVM\bin\clang.exe', '-O2', '-w', '-mavx2', '-mfma', *inc, str(c),
                            str(RT / 'runtime/spu/spu_drain.c'), '-o', str(exe)], capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-3000:])
            return 1
        bad = 0
        for env, arg in (({}, []), ({'SPU_GATE': '0'}, ['pinned']), ({'SPU_IRQTRACE': '1'}, ['pinned'])):
            keep = {k: v for k, v in os.environ.items() if not k.startswith('SPU_')}
            p = subprocess.run([str(exe), *arg], env={**keep, **env}, capture_output=True, text=True)
            print(env or 'defaults', p.stdout.strip() or f'rc={p.returncode}')
            bad += p.returncode != 0
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
