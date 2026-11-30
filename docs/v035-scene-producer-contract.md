# v0.3.5 Architecture Study: Native Scene/Geometry Producer Contract

Date: 2026-12-01  
Branch: `perf/v0.3.5-draw-prep`  
Measured binary: `build_pgo_use\gt5.exe` (`37A03222...`, 01.04 consolidated source-fit PGO, `0` stale hashes, `RSX_IX_FAST=1`, `RSX_VCB_WB=1`, `RSX_VTXGPU_REUSE=1`, paired DXC).

This document is a **design and measurement contract only** (no bypass, draw bridge, GPU compute, task graph, or lifter change implemented).

**Coordinator review (2026-12-01): this is a candidate study, not an implementation-ready contract.** Covering PUTs identify the immediate publishing producer, not the upstream cause of its lateness. W6 can feed W5/W4 while publishing none of the bytes at which the walker parks. The current recording also changes W6 PUT execution, and its overhead has not been bounded for a matched race phase. W4 is a candidate; selecting it or implementing Stage 1 requires tracing the awaited publication back through job release, dispatch, computation and publication. Descriptor fields, supported variants, actual read/write ranges, generations and non-renderer readers remain to be established. No broad W4 producer rewrite is approved by this document.

The per-run lane durations below are QPC wall intervals from the frame record, not measured thread CPU time. They may include preemption and cannot be treated as CPU capacity or summed frame-chain latency. The arming audit identifies explicit fast-path guards; it does not establish zero overhead from other diagnostics.

---

## 1. Arming-Guard Audit & Refreshed Desktop Dependency Picture

### 1.1 Diagnostic Perturbation Audit (`scratch/runtime/runtime/spu/spu_channels.c`)
- **`g_ps3_geotrace`** (`spu_channels.c:3411, 3514`): forces both `spu_mfc_blocking_xfer_fast` (`0x23340`) and `spu_mfc_sparse_get16_batch` (`0x1105C`) to bail (`return 0;`). Not used for timing.
- **`g_ps3_frec` (`GT5P_FRAMEREC`)**:
  - `spu_mfc_sparse_get16_batch` (`0x1105C`, `spu_channels.c:3662`): stays **100% native** (`0` bails), incrementing `g_frec_dma[0..1]` inline.
  - `spu_mfc_blocking_xfer_fast` (`0x23340`, `spu_channels.c:3436`): **GETs (~97.5% of calls) stay native**; only **PUTs (~2.5% of calls) intentionally bail** (`if (is_put && g_ps3_frec) return 0;`) so covering-PUT attribution (`w`/`x`) runs in `mfc_do_transfer`.
- **Live confirmation (`m97-frec-race`, `GT5P_FRAMEREC=132,4`, `GT5P_SCENE_STATS=1`, 15 s Monza):**
  - `dma: hits=41,943,040 bails=216,876` (bails occurred exclusively during the 4 s armed window; `0` bails outside it; `0` gather bails across `154,700` hits / `3,340,851` elements).
  - Unarmed 15 s control (`m97-tl-ctrl`): `48.0 FPS` (`walk 13.42 ms/f, cpu 13.07`) vs armed (`m97-frec-race`): `46.0 FPS` (`walk 13.40 ms/f, cpu 13.18`; during the 4 s window `framerec.py` measured `49.1 cycles/s`, `0` dropped events across `235,652` events / `72` threads).

### 1.2 Refreshed Monza Critical-Path Breakdown (`m97-frec-race.csv`, 195 cycles)
| Stage / Metric | All (mean / med / p90 ms) | Late >20 ms (98 cyc) | Others (97 cyc) | Notes |
|---|---:|---:|---:|---|
| Cycle (`u -> u`) | `20.35 / 20.08 / 25.50` | `23.50` | `17.17` | `49.1 cycles/s` |
| `walker: residual (busy)` | `12.98 / 13.23 / 15.13` | `13.95` | `11.99` | Decoding `2,146` indexed + `171` array draws, `868` calls, `398` IO>=16MB jumps, `542` labels |
| `walker: idle waits at IO >= 16 MB` | **`4.66 / 4.34 / 8.86`** | **`6.69`** | **`2.61`** | **`+4.08 ms` late-frame driver** (`3,229` SPU-ring waits) |
| `walker: idle waits in main ring` | `1.13 / 0.00 / 3.02` | `1.48` | `0.77` | `17.16` waits/cyc |
| `walker: wait for GPU fence` | `0.64 / 0.00 / 2.71` | `0.40` | `0.87` | Replay wait `0.08 ms` |
| `replay: start -> Present` | `13.85 / 13.33 / 17.13` | `14.91` | `12.78` | Overlapped with walker |
| `gFKsE` (main PPU) | `14.71` active + `5.64` blocked | `17.35` + `6.15` | `12.05` + `5.12` | |

### 1.3 SPU Workload CPU, DMA Volume, and Exact Covering-PUT Attribution
| Workload | Passes/cyc | Lane run ms/cyc | GETs / KiB per cyc | PUTs / KiB per cyc | Mean DMA | Covering PUT stall episodes (`IO >= 16 MB`) |
|---|---:|---:|---:|---:|---:|---|
| **`w4` (`b0196FF40`, car geometry/cull/skin)** | `2.01` | **`36.50 ms`** | `12,557 / 4,541` | `2,229 / 3,337` | `546 B` | **`2,660 / 2,672` (`99.6%`, `4.63 ms/cyc`) at `pc 0x04170`** |
| **`w6` (`b0173BF00`, scene commands)** | `6.87` | **`18.29 ms`** | **`37,710 / 9,460`** | `2,438 / 1,173` | `271 B` | **`0` episodes (`0.00 ms/cyc`)** |
| `w0` | `2.19` | `8.94 ms` | `2,332 / 3,692` | `578 / 1,386` | `1,787 B` | `0` |
| `w1` | `6.15` | `5.11 ms` | `977 / 4,730` | `185 / 309` | `4,442 B` | `0` |
| `w5` | `55.89` | `4.37 ms` | `3,523 / 1,928` | `1,622 / 265` | `437 B` | `0` |
| `w3` / `w2` | `1.02 / 2.57` | `3.50 / 1.68 ms` | `266 / 583` | `181 / 184` | — | `0` |

---

## 2. Candidate Selection: W6 (`b0173BF00`) vs W4 (`b0196FF40`)

Starting from **W6 (`b0173BF00`)** as requested:
- **What W6 does:** `144,288`-byte SPU job body (`52,050` lifted C lines, entry `0x04030` loading job params from LS `0x27380` -> `+0x20`). Runs `6.87` passes/cycle (`18.29 ms` lane time), performing `37,710` tiny scattered GETs (`271 B` mean, `9,460 KiB`) via `0x23340` (`gt5p_scene_23340`) and `0x1105C` (`gt5p_scene_gather_1105c`), and `2,438` PUTs (`1,173 KiB`).
- **What the W6 evidence does and does not establish:**
  1. **No directly covering W6 PUT:** Stall-episode grouping attributes **`0 / 2,672`** immediate covering PUTs to W6 in this capture. This does not measure its upstream contribution through release dependencies. Its `4.33 ms` in the overlap table is co-execution, not proof of a dependency or its absence.
  2. **Poorly bounded / high-surface-area:** W6 is a large scene producer with many small GETs. Concrete descriptor/node semantics and an owned-output unit have not been established here. This is a scoping difficulty, not proof that no bounded W6 unit can help the frame chain.

**Candidate Unit (selection unconfirmed): W4 (`b0196FF40`) Car-Geometry Batch Producer (`0x04000` -> `0x04128`/`0x04170` publication)**
- **Why W4 merits further boundary investigation:**
  1. Its PUTs immediately cover **`99.6%`** (`2,660` of `2,672`) of the matched SPU-ring stall episodes, associated with `4.63 ms/cycle` of waits. The upstream source of that delay and the frame-time effect of accelerating W4 remain unproven. The late/other difference is an association, not a removable-time measurement.
  2. **Has the largest summed lane-run wall budget (`36.50 ms/cycle`, `2x` W6)** and largest PUT volume (`3,337 KiB/cycle`, `~2.8x` W6). This motivates investigation, not a CPU or critical-path percentage.
  3. **Already tightly bounded and heavily mapped:** `55,488`-byte body whose core math/packing stages (`0xA3C0` strip index decode, `0xAD30` vertex transform, `0xB240` coverage-table cull, `0xC440` CMP normal pack, `0xC740..0xDEA0` skinning, `0xF970` signed transform) are already individually verified bit-exact, and whose RSX output publication funnels through a single chunked PUT helper (`0x04120`/`0x04128` 16 KB chunks + `0x04164`/`0x04170` tail PUT, `MFC_PUT_CMD = 32`).

---

## 3. Proposed W4 Boundary: Measured Facts and Unclosed Contract

### 3.1 Entry, Job Descriptors & Supported Variants
- **SPURS job entry:** `b0196FF40` (`0x0196FF40`, `55,488` B, loaded at LS `0x4000`, image `51` on 01.04; 02.11 mapping is **out of scope** until 01.04 contract is proven and 02.11 `b017BD780` addresses are independently measured).
- **Execution unit:** One car-mesh sub-batch dispatched via SPURS job descriptor (PPU `gFKsE` builds per-car draw descriptors during `func_009F90E4` scene passes and kicks W4; `2.01` passes/cycle across SPU lanes).
- **Supported variants (Phase 1 bounded scope):** Standard car-body indexed triangle/strip mesh batches whose pipeline is: (1) input vertex/index/bone-matrix GETs -> (2) skinning (`0xC740..0xDEA0`) + vertex transform/cull (`0xAD30..0xB4E0` / `0xF970`) + index decompress (`0xA3C0`) + normal pack (`0xC440`) -> (3) chunked PUT of packed vertex/index + RSX command block (`0x04128`/`0x04170`). Any unknown job opcode, non-standard attribute layout, or diagnostic mode (`RSX_VTX_GPU=check`, `GT5P_GEOTRACE`, `GT5P_FRAMEREC`) **falls back** to lifted `b0196FF40`.

### 3.2 Input Ranges & Overwrite Lifetimes
- **Guest inputs:** Static/semi-static mesh vertex streams, compressed strip index buffers, bone/transform matrices, and per-batch header/descriptor structs in Main RAM (read via W4 GETs: `12,557` GETs / `4,541 KiB` per cycle).
- **Overwrite lifetime hazard:** Actual per-range ownership and reuse conditions remain unproven. Reading inputs before job completion alone does not preserve the original sequence of GET snapshots if a peer can modify a range during the job. A native producer needs either a proven immutable input interval or the same relevant read/publication ordering; it must not retain guest pointers past the established lifetime.

### 3.3 Output Ranges, Command/State Bytes & CPU Readers
- **Guest outputs (`0x04128`/`0x04170`):** `2,229` PUTs / `3,337 KiB` per cycle into RSX IO >= 16 MB ring memory:
  1. **Packed vertex & rebased index payload blocks** (big-endian RSX vertex formats + BE u16/u32 indices).
  2. **RSX FIFO command sub-blocks** (`NV4097` vertex-array/index-array setup + `DRAW_INDEX_ARRAY` + trailing `JUMP`/return word) that the main FIFO jumps into (`398` IO >= 16 MB jumps/cycle).
- **CPU readers:**
  - Primary consumer: FIFO walker (`present` thread -> `cellGcm_rsx_process_fifo`) which parks on the jump target until the covering `0x04170` PUT lands, then decodes the RSX commands, calls `d3d12_draw_indexed` -> `upload_tris_vp_indexed` -> `vraw_put` -> `vp_record_cb`.
  - Guest PPU/SPU readers of packed geometry/command bytes: **not established**. Completion, allocation, sentinel, label and report state must be preserved; guest payload writes cannot be skipped until relevant non-renderer readers and aliases are ruled out. Per-cycle label/report counts do not establish ownership by one batch.

### 3.4 Ring Generation Identity, Reuse & Publication / Label Semantics
- **Publication ordering:** On hardware and in `ps3recomp`, the walker only advances past a parked `IO >= 16 MB` FIFO slot once the covering PUT (`0x04170`) writes the valid RSX command/jump words (`spu_coh_notify_write_except` / `g_spu_put_hook` wakes the walker; median wake latency `0.008 ms`).
- **Ring generation & reuse:** Guest ring wrap cadence and a per-publication generation token remain to be established. Host `FR->parity`, a semaphore epoch and byte comparisons do not by themselves prove the guest ring's allocation generation or lifetime.
- **Mandatory invariant:** All guest-visible SPURS job completion counters, lock-line reservations, RSX labels (`542`/cyc), reports (`7`/cyc), and main-ring `GET` publications (`18.2`/cyc) MUST remain byte-identical and ordered identically.

### 3.5 Current Walker Consumption vs Owned/Versioned PC Buffer Lifetime
- **Today (double-encode/double-copy):**
  1. W4 SPU transforms/packs vertices + indices into **big-endian PS3 formats** in 256 KB LS.
  2. W4 PUTs `3,337 KiB/cyc` from LS -> guest Main RAM (`IO >= 16 MB`).
  3. Walker (`present`) wakes, parses RSX FIFO commands, reads guest RAM -> `s_ix_tmp` (BE->LE decode + rebase) + `vraw_put` (`s_vraw_mirror` -> WC `s_vraw_mapped`), and records a `D3D12DrawRecord`.
  4. `present-replay` submits to D3D12; GPU reads `s_vraw` / `s_vp_ib` until the frame's GPU fence retires.
- **Owned/versioned PC buffer lifetime (required before removing any snapshot copy):**
  - Allocate a **host-owned, monotonically versioned ring/arena** (`PcBatchBuf { uint64_t gen; uint64_t fence_val; ... }`) partitioned by frame/GPU fence (not by guest ring address!).
  - A possible future producer writes an owned PC buffer and publishes a generation-tagged token only for the exact command/data publication. Vertex layout must match the actual GPU-fetch program; changing bytes to LE is not automatically compatible. Preserve the original guest commands and their state effects until a complete bridge proves which can be replaced; a minimal sentinel is not yet a valid substitute.
  - **Lifetime guarantee:** `PcBatchBuf` slots are NEVER recycled until **both** (a) the walker has finished recording the frame AND (b) `s_d3d.fence->GetCompletedValue() >= slot.fence_val` (GPU completion). Snapshot copies (`s_vraw_mirror` / `vraw_put`) for a native batch may ONLY be skipped when the walker verifies `token.gen` matches the exact published batch; any mismatch, wrap, or non-native producer falls back to the ordinary guest-RAM `vraw_put` / `ix` path.

---

## 4. Proposed Incremental Native Boundary, Fallback, Validation & Ceiling

### 4.1 Incremental Boundary (Two-Stage Rollout)
- **Stage 1 (Exact Native Producer, Guest-Compatible Output — Zero Renderer Changes):**
  - Replace one bounded W4 car-mesh batch loop (job entry -> skinning/transform/cull/pack -> `0x04128`/`0x04170` PUT) with a single native C++ batch producer (`GT5P_NATIVE_W4_BATCH=0` default OFF during bring-up) that emits **byte-identical** guest RSX command/geometry blocks to `IO >= 16 MB`.
  - **Prerequisite, not approved implementation:** A bounded unit with concrete descriptor fields, full side effects and safe entry/exit/fallback is needed first. Existing native kernels and an exact guest-output oracle are useful, but do not establish that half of lane CPU or a large fraction of walker waiting can be removed. Stage 1's removable cost and upstream dependence remain unmeasured.
- **Stage 2 (Owned PC Buffer Handoff — Only After Stage 1 Is Proven Exact):**
  - Have the Stage 1 native W4 producer also populate an owned, fence-retired `PcBatchBuf` (LE indices + vertex payload), allowing the walker to bind the owned PC buffer directly and skip BE->LE index decode, `vraw_put` mirror+WC copy, and `vraw_cmp` for W4 car batches (while preserving `RSX_VTXGPU_REUSE=1` and guest RAM fallback for W6/all other draws).

### 4.2 Reliable Fallback & Complete Verification Strategy
- **Fallback:** Runtime toggle (`GT5P_NATIVE_W4_BATCH=0`) + per-batch guard: any unrecognized descriptor flags, vertex format, skinning mode, or diagnostic mode (`RSX_VTX_GPU=check`, `GT5P_FRAMEREC`, `GT5P_GEOTRACE`) returns `0` at entry and runs lifted `b0196FF40` untouched.
- **Verification (complete outputs/state, not only arithmetic):**
  1. **Offline captured-batch differential oracle:** Capture 50–100 live Monza W4 job invocations (full input guest ranges + LS + GPRs at entry) and verify bit-exact parity of **all** emitted `0x04128`/`0x04170` PUT byte ranges, guest completion words, and exit GPR/LS state against lifted `b0196FF40`.
  2. **Live `RSX_CMD_CHECK=1` + GPU backbuffer diff (`CELLMARK_DUMP`):** `0` `CMD_CHECK` reports, `0` `PSO FAIL`, clean car/scene visual parity on Monza and High Speed Ring.
  3. **Stage 2 ownership stress check:** Verify zero use-after-free / fence violations under ring wrap and `RSX_VTX_GPU=check` parity before removing any snapshot copy.

### 4.3 Explicit Work Removed vs Preserved & Measurement-Backed Ceiling
- **Removed (Stage 1):** Lifted SPU dispatch/trampoline/IRQ-stub overhead, 256 KB LS staging/unpacking, and per-kernel native-hook transitions inside W4 (`b0196FF40`).
- **Removed (Stage 2, gated on owned PC buffers):** BE vertex/index encoding in W4 + BE->LE index decode + `vraw_put` mirror/WC copy + `vraw_cmp` in walker for W4 car batches (`<= 3.3 MB/cycle` of PUTs).
- **Must remain guest-visible:** SPURS job completion/ready counts, lock-line reservations, RSX FIFO jump/label/report words (`542` labels, `7` reports, `18.2` `GET` pubs/cyc), and exact fallback parity.
- **Measurement-backed ceiling (Monza, 01.04):**
  - **Observed local wait budget:** `4.63 ms/cycle` associated with covering W4 PUTs in the armed capture. This is not an achievable frame-time saving or a prediction of the effect of native W4 compute. Upstream work, overlap and shifted bottlenecks must be accounted for; the `+4.08 ms` late/other difference is not a demonstrated removable tail.
  - **SPU CPU capacity:** not established by this wall-duration sum. Thread CPU attribution and the cost actually removed by a selected unit are required before predicting lower-core relief.
  - **Walker decode ceiling (Stage 2):** fraction of the walker's **`12.98 ms/cycle`** busy time attributable to W4 car batches (to be measured before Stage 2 starts).
