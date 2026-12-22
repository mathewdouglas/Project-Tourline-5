# SPU dispatch gate (not kept, 2026-12-22)

One global, `g_spu_gate`, was 0 when every interrupt, drain, stack-reset and
diagnostic test in the SPU dispatch paths would pass. The paths then tested it
in place of five to eight separate globals. `SPU_GATE=0` restored the old tests.

- **Correct:** `spu_gate.py` compared both forms over 4,096 states, in the
  defaults, with `SPU_GATE=0` and with `SPU_IRQTRACE=1`. All matched.
- **No gain:** two 01.04 Monza boots with `SPU_EXP_AB=1 SPURS_LANE_CYC=1`, which
  flips the gate every 5 seconds inside one run. Cycles per job with the gate
  on, over off:

| Workload | Run 1 | Run 2 |
| --- | --- | --- |
| W0 | 0.997 ± 0.015 | 1.015 ± 0.013 |
| W1 | 0.982 ± 0.014 | 0.971 ± 0.017 |
| W2 | 0.957 ± 0.020 | 1.031 ± 0.013 |
| W5 | 1.03 ± 0.06 | 1.70 ± 0.57 |
| W6 | 1.03 ± 0.03 | 1.04 ± 0.03 |

W4 was too uneven to read (1.25 ± 0.18 and 5.4 ± 3.8). The build had no PGO
profile, so a small gain could be hidden, but nothing here justifies the code.

`spu-gate.patch` applies on top of the runtime patch of `68e99d4`. The offline
test harnesses that link SPU code then need `volatile unsigned g_spu_gate = 1;`.
