# Priority screen (diagnostic, not production)

`runtime.patch` applies to the private runtime copy (`scratch/runtime`, `a7ac927d`). It is not part of
`patches/ps3recomp-5244db9-local.patch`, and `setup_runtime.py` never applies it.

It adds a default-off override inside `host_apply_prio_ex`: while armed, the one live guest thread with an
exact name runs at a fixed Windows level instead of the mapped one. The guest's own `sys_ppu_thread_set_priority`
calls keep that level while armed and get the mapping back when disarmed.

The API is `ppu_prio_override_config` and `ppu_prio_override_set`. The only caller is `src/gt5p_prio_screen.cpp`,
which is not in `CMakeLists.txt`.

**Build:** `scripts/diag/prio_screen_build.py --cand <candidate build> --out <new dir>`. It relinks the candidate's
own objects with the patched `sys_ppu_thread.c` and the controller, then reverses the patch and checks the source
hash.

**Tests:** `scripts/test/prio_screen.py <out> <candidate>` runs both test harnesses against the objects actually
linked.

**Reading:** `scripts/diag/prio_screen_read.py`. The design and its predeclared reading are in
`docs/diagnosis-m128.md` (m129).
