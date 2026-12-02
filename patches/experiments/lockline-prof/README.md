# Lock-line probe (diagnostic, m130)

Default off, private builds only. Not part of the production patch or the CMake build.

- `runtime.patch` applies to the isolated runtime's `runtime/spu/spu_coherency.c` (`scratch/runtime`, 42884383 line).
  It adds `spu_llprof_set(int)` and `spu_llprof_table(...)`. Until the probe is first armed, the lock and unlock each
  read one extra global. Armed, `spu_lockline_lock` runs an instrumented copy of the production loop: the same
  exchange, test-and-test-and-set spin, `SwitchToThread`, `Sleep(1)` after `SPU_LOCKLINE_SLEEP_US`, the
  `[lockline]` long-wait warning and the owner fields. It also keeps per-thread counters
  (`src/gt5p_llprof_core.h`) and folds them only after release.
- `src/gt5p_llprof.cpp` arms it for one replay-clock window (`GT5P_LLPROF=on|off`, `GT5P_LLPROF_CLOCK`,
  `GT5P_LLPROF_WINDOW`, `GT5P_LLPROF_OUT`). Mode `off` takes the same CPU snapshots without arming.
- `scripts/diag/llprof_build.py` relinks a candidate build's objects with the two new objects. The patch is reversed
  and the source hash checked afterwards.
- `scripts/test/llprof.py` checks the linked objects, including the Phase 42 inversion regression armed and unarmed.
- `scripts/diag/llprof_read.py` reads a dump.

Results: docs/diagnosis-m128.md section 7.
