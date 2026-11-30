# Archived Optional Experiment: `SPU_LS_DIRECT` (W6 Direct-LS Addressing)

> **Status: PARKED / OPTIONAL (NOT auto-applied).**
> `scripts/setup_runtime.py` does **not** read `patches/experiments/`. The normal production runtime (`patches/ps3recomp-5244db9-local.patch`) and normal `gt5p` build contain **zero** `SPU_LS_DIRECT` code, globals, or dispatch/drain guard checks.

## Summary & Why Parked

`SPU_LS_DIRECT=1` addresses `&ctx->ls_store[lsa]` directly inside `spu_ls_read128`/`spu_ls_write128` (eliminating `ctx->ls` pointer-alias reloads in LLVM) with a release-enforced dispatch/drain/IRQ guard (`spu_enforce_direct_ls`) and a compile-time `#error` against custom `spu_register_function` wrappers.

- **Static assembly & offline parity (PASS):** On portable 01.04 W6 (`b0173BF00`), `ls_ptr` loads dropped `48 -> 0` in `17C38+23AB0` (`23AB0` `ctx_ld 214->54` with `+46/+27` body stack spills, frame `168->296 B`); `scripts/test/spu_ls_direct.py` passed bit-exact parity across `6` LS corners, `256` W6 states, `20` real W4 `0x8EE8` states, probe checks, FMA macro `#error`, and `5/5` Release alternate-LS abort paths.
- **Quiet-host non-PGO Monza live retest (`m104`, 3 balanced AB/BA/AB pairs, 2026-12-01):** **FLAT / NO MATERIAL GAIN** — 3-pair means (`OFF -> ON`): **FPS `47.40 -> 47.40` (`+0.00`, pair deltas `[-1.00, +0.50, +0.50]`)**, `ProcCPU/f 144.74 -> 144.53 ms (-0.14%)`, `TopLane/f 17.16 -> 17.25 ms (+0.09 ms)`, `SumLane/f 75.14 -> 75.48 ms (+0.33 ms)`, Late `44.80% -> 43.87%`.
- Archived and removed from normal production sources so default-OFF builds pay zero global `g_spu_any_direct_ls` load/branch overhead on dispatch/drain paths. See `docs/progress-gt5.md` (`m103` and `m104` entries) for full numbers and caveats.

## Contents

- `runtime.patch` (`8,230` B): runtime changes (`runtime/spu/spu_context.h`, `runtime/spu/spu_channels.c`, `runtime/spu/spu_drain.c`) originally at `scratch/runtime` `42884383..0c2b3e68`.
- `repo.patch` (`41,159` B): repo integration (`CMakeLists.txt` `GT5P_SPU_LS_DIRECT_W6` default-OFF option, `src/main.cpp` startup log, and `scripts/test/spu_ls_direct.py` Stage A + Stage B offline suite) originally at `perf/v0.3.5-draw-prep` `4586213..07cca3a`.

## Exact Reproduction Base & Prerequisites

- **Runtime base:** `ps3recomp` upstream `5244db9` + `patches/ps3recomp-5244db9-local.patch` at runtime state `42884383` (prior to `SPU_LS_DIRECT` removal).
- **Repo base:** `perf/v0.3.5-draw-prep` after the `SPU_LS_DIRECT` closeout commit.
- **Private generated prerequisites (not included in this archive):**
  - `generated/spu_lifted/b0173BF00/spu_recomp.c` (01.04 portable W6 lifted source, required for `GT5P_SPU_LS_DIRECT_W6=ON` and `scripts/test/spu_ls_direct.py`).
  - `generated/spu_lifted/b0196FF40/spu_recomp.c` and `scratch/pv/blendstates/v0/state-*.bin` (required by the `real_8EE8` Stage B subtest in `scripts/test/spu_ls_direct.py`).

## Manual Apply & Test Instructions

```powershell
# 1. Apply runtime patch to your isolated runtime checkout:
git -C scratch\runtime apply --check ..\..\patches\experiments\spu-ls-direct\runtime.patch
git -C scratch\runtime apply ..\..\patches\experiments\spu-ls-direct\runtime.patch

# 2. Apply repo integration & offline test harness:
git apply --check patches\experiments\spu-ls-direct\repo.patch
git apply patches\experiments\spu-ls-direct\repo.patch

# 3. Run Stage A assembly gate + Stage B parity & 5/5 Release guard suite:
.venv\Scripts\python scripts\test\spu_ls_direct.py

# 4. Optional paired non-PGO 01.04 build (OFF vs ON, differing only in GT5P_SPU_LS_DIRECT_W6):
#    cmake -S . -B <dir> -G Ninja -DPS3RECOMP_DIR="<abs>/scratch/runtime" \
#          -DCMAKE_BUILD_TYPE=Release -DGT5P_TARGET=BCUS98114-v104 \
#          -DGT5P_PGO_AUTO=OFF -DGT5P_SPU_LS_DIRECT_W6=ON
```
