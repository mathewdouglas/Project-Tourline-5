# Pipeline capture and decrementer wait (diagnostic, not production)

`runtime.patch` applies to the runtime as patched on 2026-12-20. It is not part
of `patches/ps3recomp-5244db9-local.patch`. Results are in
docs/progress-gt5.md, 2026-12-20.

- `RSX_FP_CATALOG=<dir>` also writes `pso-v1.txt`: one line per distinct
  pipeline (frame, vertex hash, fragment identity, in a race, shader key, state).
- `SPU_DEC_POLL=1` prints the share of time each SPU image spends reading the
  decrementer back to back, every 5 s.
- `SPU_DEC_WAIT_US=n` (default 0, off) sleeps `SPU_DEC_NAP_US` (500) at a time
  once such a run has lasted n microseconds.
