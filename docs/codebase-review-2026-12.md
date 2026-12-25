# Project Tourline 5 — Codebase Review (December 2026)

*Research-only architectural, performance, dead-code, bug, and tooling review of `Project-Tourline-5` (`BCUS98114-v104` and `BCUS98114-v211`) and its patched `ps3recomp` runtime (`5244db9` + `patches/ps3recomp-5244db9-local.patch`).*

- **Baseline context (`docs/progress-gt5.md`, 2026-12-24 to 2026-12-26):**
  - Crowded Monza (`01.04`, 1080p, i5-12400F 12 threads, RT off): **~12.6 ms/frame (~79 FPS)**.
  - Total CPU work per frame: **~212–221 Mcycles/frame** on `01.04`, **~300–354 Mcycles/frame** on `02.11`.
  - **Stage-delay sensitivity** (`RSX_STAGE_DELAY` +2 ms per stage, 155 pairs, 2026-12-26): walker `-0.2% ± 1.5`, draw-prep worker (`rsx-prep`) `+3.5% ± 1.3`, replay `+4.8% ± 1.9`, game frame thread (`gFKsE`) **`+7.7% ± 1.6`**. Work that shortens the game's own chain (`gFKsE` + SPU lanes) yields the largest wall-clock FPS gain, followed by replay and draw-prep.
  - **CPU share per frame (`01.04` Monza profile):** SPU lanes **~59%** (~121 Mcycles: SPU runtime 47–55, W6 scene 24–31, `wwsjob` manager 15–22, native W4 car geometry 12–21), replay **9–10%** (~21 Mcycles), `present-tables` **7%** (~16 Mcycles), audio **6%** (~13 Mcycles), `gFKsE` **6%** (~14 Mcycles), walker **5%** (~12 Mcycles), `9qstY` **4%** (~9 Mcycles).
  - **Memory footprint (2026-12-26):** ~2.0 GiB working set, **~3.7 GiB private commit** in a crowded race.
- **Evidence labels used throughout:**
  - **VERIFIED** — confirmed directly in source code (file, function, line). Note: runtime line numbers reflect `scratch/rtclean` at review time and another thread was editing `vm.h`/`vm_pages.h`/`rsx_mem_watch.h`; function names are always cited alongside line numbers.
  - **MEASURED** — taken from recorded measurements in `docs/progress-gt5.md` (with entry date).
  - **HYPOTHESIS** — reasoned estimate or unmeasured root cause, with explicit calculation and falsification test.
- **Excluded (already in progress or planned elsewhere):** lazy guest VM commit (`PS3_VM_LAZY`), low-memory watch, kept cars (`native_carkeep`), kept scenery (`native_skept`), clearing reservation marks on command pools, native track unpacking, native grass/trees. Items from `AGENTS.md` "Tried and not kept" are not re-proposed unless a new mechanism justifies revisiting them.

---

## 1. Summary — Top 10 Most Valuable Items

| Rank | ID | Item | Expected Gain | Effort | Risk | Confidence |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `PERF-01` | Native WWS Job Manager interrupt wrapper (Tier A) & native job manager (Tier B) | **4.3–6.5 Mcyc/f** (Tier A); **15–25 Mcyc/f** (Tier B, ~7–11% total CPU, direct lane/critical-path cut) | Medium (A) / High (B) | Low (A) / Medium (B) | High (A) / Med-High (B) |
| 2 | `PERF-02` | SPU coherency redesign (lock-free non-LR ack, O(1) `coh_slot`, 64B-padded slots + stripe holder bitmask, remove `g_spu_putllc_count` false sharing) | **5–12 Mcyc/f** (2–5% total CPU, cuts #1 SPU runtime cost) | Medium | Low-Medium | High |
| 3 | `PERF-03` | Enable whole-TU `GT5P_SPU_AVX2=ON` + vectorize scalar SPU compare/select helpers + drop redundant `MFENCE` on x86-64 TSO | **6–14 Mcyc/f** (3–6% total CPU across W6, `wwsjob`, audio, W0/W1) | Low-Medium | Low (bit-exact) | High |
| 4 | `PERF-05` | PPU FP NaN fast-path + hardware FMA (`ppu_lifter.py`, `CMakeLists.txt`) & PPU runtime/HLE cleanup (`sys_lwmutex`, uncached `getenv`, false sharing, 500 Hz `lwcond` poll) | **3–7 Mcyc/f** directly on `gFKsE` (+7.7%/2ms sensitivity) & `9qstY`, smaller `.text` (133 MB), larger gain on 4–6 core CPUs | Low-Medium | Low | High |
| 5 | `BUG-01` | Fix out-of-bounds `CopyTextureRegion` (`2×2` into `1×1` mip 9) in `rtcube_get`/`rtcube_refresh` at `RSX_REFLECTION_SCALE=2` | Fixes verified D3D12 UB; strong lead on rare/car-list `DXGI_ERROR_DEVICE_HUNG` | Very Low (5 lines) | Very Low | High (bug) / Med (TDR cause) |
| 6 | `PERF-08` | Persistent content-addressed SRV descriptor tables + per-unit texture memo (`RSX_TEX_UNIT_MEMO`) + cached FP constant-slot offsets in `vp_record_cb` | **8–14 Mcyc/f** (~1.5–3 ms/f off `present-tables`, `rsx-prep`, and replay; replay sensitivity +4.8%/2ms) | Medium | Medium | Med-High |
| 7 | `PERF-09` | Reclaim D3D12 per-frame buffer/mirror bloat (`vp_vb`, triple-stored `s_vraw`/`s_vper`, `vp_fpcb` 256-const stride, `s_srv_mirror` sizing) | **350–500 MiB CPU private commit** + **200+ MiB VRAM** saved (directly answers 3.7 GiB commit mystery) + lower PCIe copy traffic | Low-Medium | Low | High |
| 8 | `PERF-04` | Collapse `mfc_do_transfer()` per-DMA diagnostic/multi-game guards into one `s_dma_slow_features` bitmask & remove `s_desc_ea` false sharing | **2–5 Mcyc/f** (1–2% total CPU across all SPU lanes) | Low | Low | High |
| 9 | `PERF-06` + `PERF-07` | Port `GT5P_EARLY_GEOMETRY` to `02.11` & remove ~38 dead per-job SPU diagnostic hooks from `01.04` (`wwsjob`, `b0196FF40`) | **1–2.5 Mcyc/f** (`01.04`) + car-geometry overlap on `02.11` critical path | Low | Low | High |
| 10 | `ARCH-01` + `DEAD-01` | Exclude 11.9k lines of unused RSX backends (`rsx_live_draw.c` etc.) from GT5 builds, split 34.7k-line `rsx_d3d12_backend.c`, and prune ~10k+ lines of dead/rejected code | Faster builds/releases, smaller `.text`/PGO footprint, cleaner maintenance | Medium | Low | High |

---

## 2. How the Picture Is Made Now (Verified Thread & Data-Flow Map)

Verified across `src/main.cpp`, `src/gt5p_present.cpp`, `src/gt5p_car_gate.cpp`, `src/gt5p_early_geometry.cpp`, `runtime/spu/spurs_policy.c`, `libs/spurs/cellSpurs.c`, `libs/spurs/spurs_pm.c`, `libs/video/cellGcmSys.c`, `libs/video/rsx_async_prep.h`, and `libs/video/rsx_d3d12_backend.c`.

```text
[9qstY - Guest Simulation Thread (PPU)]
   | physics, AI, car transforms -> shared scene state in guest RAM
   v
[gFKsE - Guest Frame Thread (PPU)]  <--- highest critical-path sensitivity (+7.7% per 2ms)
   | builds scene traversal + pushes SPURS job descriptors + GCM FIFO commands
   | (01.04: GT5P_EARLY_GEOMETRY overlaps W5+W4 start with prior frame wait)
   +---> [SPURS Lanes: 6 host threads (SPURS_LANE_RACE_FREE=0,1,6; W6_SPLIT=3 lanes)]
   |       Each lane runs spurs_pm.c policy module -> wwsjob (WWS Job Manager)
   |       - W0, W1: general/audio/utility jobs (free-scheduled in races)
   |       - W5: car-geometry feeder (feeds W4)
   |       - W4 (b0196FF40): car geometry (native AVX2 VM + native cull + pack/unpack)
   |       - W6 (b0173BF00): scene processing (lifted SPU + native scene DMA hooks)
   |       All lanes synchronize via spu_coherency.c (64-stripe locklines + reservation bitmap)
   |       and emit RSX command buffers / vertex+index streams into guest RAM.
   v
[GCM Command Ring (guest RAM)]
   |
   v
[Present / Walker Thread (gt5p_present.cpp -> cellGcmSys.c)]  (dedicated highest CPU when >=10 CPUs)
   | Reads GCM FIFO in bursts (GCM_FIFO_BURST=1), parses 3D packets (RSX_PACKET_STATE=1)
   | and 2D M2MF/copies (gcm_2d_fast.h), updates rsx_state.
   | Wait: GT5P_CAR_GATE defers car-draw wait until safe.
   | Pushes draw/state/index packets into 16 MiB SPSC ring (rsx_async_prep.h).
   v
[rsx-prep - Draw-Prep Worker Thread (rsx_async_prep.h)]  (+3.5% per 2ms sensitivity)
   | Consumes 16 MiB ring -> builds FrameSet draws[]:
   |   - vp_record_cb(): snapshots VP constants (8,448 B) + FP constants (4,608 B,
   |     re-walking FP ucode on every draw!) into write-combined upload buffers
   |   - vgpu / vper / ix_fast: stages raw guest vertices & indices into s_vraw / s_vp_ib
   |   - rtm_note() (when RT on): records mesh geometry refs for DXR
   | On flip: swaps FrameSet parity (FR = &s_fr[0/1]) and signals Replay Thread.
   v
[Replay Thread (rsx_d3d12_backend.c: render_frame_body_inner)]  (+4.8% per 2ms sensitivity)
   | 1. wait_for_gpu() (immediate if RSX_FRAMES_IN_FLIGHT overlaps previous frame)
   | 2. frame_copy_submit() -> copies upload buffers to VRAM mirrors (s_vb_gpu..s_vfcb_gpu)
   | 3. Wakes [present-tables Worker Thread (RSX_PREDRAW_THREAD=1)] (7% total CPU = 16 Mcyc/f)
   |      Resolves textures per draw (vp_upload_tex_slot, off_rt, rtcube_get, part_tex),
   |      writes SRV descriptors into DRAW_SRV_AT(d) (and s_srv_mirror) via srv_write_ex.
   | 4. Records D3D12 command list (s_d3d.cmd_list) over draws 0..FR->draw_count:
   |      - waits on pre_wait(d) for present-tables
   |      - looks up/compiles PSO (vp_get_fp_pso_core; falls back to FP/VP interpreter)
   |      - optional mid-frame split submit (RSX_REPLAY_SPLIT)
   |      - transitions RTs, refreshes rtcubes/self-reads, binds SRV table + b6 dyn constants
   |      - executes post passes: motion vectors -> DXR ray tracing (if RSX_RT) ->
   |        DLSS / FSR 3.1 / SMAA -> F1 overlay -> IDXGISwapChain3::Present()
   v
[Audio Mixer Thread (cellAudio.c)] (TIME_CRITICAL + MMCSS Pro Audio, 5.33 ms period)
   | Mixes guest 8ch BE float32 rings -> WASAPI; pushes CELL_AUDIO_EVENT_MIX to guest audio thread.
```

---

## 3. Detailed Findings

### 3.1 Performance (`PERF`)

---

#### `PERF-01`: Native WWS Job Manager Interrupt Wrapper (Tier A) & Native Job Manager (Tier B)

- **Where:**
  - `runtime/spu/spu_channels.c` (`spu_irq_enter` ~L650–760, `spu_irq_is_wws_handler`, `spu_smc_restore_run`), `libs/spurs/spurs_pm.c` (`spurs_pm_dispatch`), `generated/spu_lifted/wwsjob/spu_recomp.c` (addresses `0x0400`–`0x0610` interrupt save/restore, `0x2200`–`0x3900` job claim/dispatch/dep-release).
- **What is there now (VERIFIED):**
  - Every SPU job switch or interrupt in GT5's WWS Job Manager (`wwsjob`) runs lifted SPU code inside `spu_irq_enter()` (`spu_channels.c`) and `wwsjob/spu_recomp.c`.
  - On each interrupt (~860 interrupts/frame in crowded Monza), the current wrapper executes:
    1. `spu_irq_is_wws_handler()` comparing 13 instruction words in LS to detect the WWS handler.
    2. Two 19-instruction self-modifying-code (SMC) loops (`0x440`..`0x488` and restore), even with `SPU_SMC_RUNS=1` still doing run-check + `memcmp` over two 304-byte register-save spans and 152 big-endian byte-swaps.
    3. Three `LOCK XCHG` / atomic memory fences on interrupt flag transitions.
    4. `setjmp`/`longjmp` (improved by `SPU_IRQ_LJ=1` on 2026-12-26 from 2,731 to 49 cycles, but the lifted save/restore + SMC validation + `wwsjob` dispatch body still runs every job!).
  - **MEASURED (`docs/progress-gt5.md`, 2026-12-24 & 2026-12-26):** `wwsjob` alone consumes **15–22 Mcycles/frame** (7–10% of total process CPU, ~15% of all SPU lane time), and `SPU_IRQ_LJ=1` alone already gave **-2.1% total CPU cycles/frame** (+1.1–1.7% FPS) across both `01.04` and `02.11`.
- **Proposed change:**
  - **Tier A (low risk, quick win):** Replace the lifted WWS interrupt entry/exit trampoline (`0x0000`–`0x0610` when `ctx->image_id == wwsjob` and handler hash matches once on load) with a native C fast path that directly copies the volatile SPU registers in host endianness into the WWS LS save area (or host side-struct when untouched by guest), skips the 13-word scan, skips SMC `memcmp` (validate once per `wwsjob` image load via LS write-mark), and jumps straight to the WWS handler body. Gate with `GT5P_NATIVE_WWS_IRQ=1` (`=0` restores lifted path).
  - **Tier B (major redesign, highest single CPU payoff):** Implement a native bit-exact C replacement of the WWS Job Manager's core claim / dependency-decrement / dispatch / retire loop (`0x2200`–`0x3900` in `wwsjob`, verified against `wwsjob` disassembly on both `01.04` and `02.11`). Instead of emulating 128-bit SPU register shuffles, `GETLLAR`/`PUTLLC` loops in lifted C, and indirect branches for every job queue hop, execute the queue pop, DMA job-descriptor fetch, and dependency-counter `PUTLLC` directly in native C using `spu_coherency` primitives. Gate with `GT5P_NATIVE_WWS_JM=1`.
- **Expected gain (HYPOTHESIS):**
  - **Tier A:** ~860 irqs/frame × ~5,000–7,500 cycles saved per irq = **4.3–6.5 Mcycles/frame** (~2–3% total CPU).
  - **Tier B:** Replaces 75–90% of `wwsjob`'s measured 15–22 Mcycles/frame plus eliminates ~30–40% of `spu_channels`/`spu_coherency` channel-dispatch glue around `wwsjob` = **15–25 Mcycles/frame** (~7–11% total CPU, directly shortening the W5->W4 and W6 lane critical path).
- **Effort:** Tier A: Medium (2–4 days). Tier B: High (1–2 weeks + bit-exact capture verification).
- **Risks:**
  - **Accuracy:** Must preserve exact LS memory layout at WWS save slots and job-queue headers (other SPU workloads and PPU inspect `hd_ea` and job-done words).
  - **01.04 vs 02.11:** Verify `wwsjob` SHA/addresses separately for `01.04` and `02.11` in `config/targets.json`; never share hardcoded LS offsets without verifying both dumps.
- **How to test & disprove:**
  - Offline bit-exact test (`scripts/test/native_wws_*.py`) comparing full 256 KB LS + 128 GPRs + MFC state on captured WWS job transitions.
  - Live `GT5P_AB=8f` A/B with `GT5P_NATIVE_WWS_IRQ=3` / `GT5P_NATIVE_WWS_JM=3` on crowded Monza (`01.04` and `02.11`), checking CPU cycles/frame, FPS, p99, and race clock. Disproved if Tier A saves < 2 Mcycles/frame or Tier B saves < 10 Mcycles/frame.
- **Dependencies:** Complements `PERF-02` (coherency) and `PERF-07` (removing dead `wwsjob` hooks).

---

#### `PERF-02`: SPU Coherency Redesign (Lock-Free Non-LR Ack, O(1) `coh_slot`, Padded Slots + Stripe Holder Bitmask)

- **Where:**
  - `runtime/spu/spu_coherency.h`, `runtime/spu/spu_coherency.c` (`spu_coh_event_ack` L396–442, `spu_coh_getllar`, `spu_coh_putllc`, `spu_coh_putlluc`, `s_coh_used`, `g_spu_putllc_count`, `g_spu_put_hook`), `runtime/spu/spu_context.h`.
- **What is there now (VERIFIED):**
  - **MEASURED (`docs/progress-gt5.md`, 2026-12-22 & 2026-12-24):** SPU runtime is the **#1 CPU consumer in the entire game** (**47–55 Mcycles/frame** = ~22–25% of total process CPU). In the W6 Monza profile (2026-12-22), `spu_lockline_*` alone was **21.8%** of W6 time and `spu_mfc_blocking_xfer_fast` was **22.4%**.
  - Verified hot-path inefficiencies in `spu_coherency.c`:
    1. **Global false sharing on `g_spu_putllc_count`:** Every `PUTLLC` unconditionally increments a shared global `g_spu_putllc_count++` sitting in the same 64-byte cache line as `g_spu_put_hook` (read on every DMA `PUT`!). Across 6 SPU lanes, this bounces one hot cache line between cores thousands of times per frame.
    2. **3× O(32) linear scans per `PUTLLC`:** `spu_coh_getllar` and `spu_coh_putllc` linearly scan `s_coh_slots[32]` to find the calling `ctx`'s slot and then scan again to invalidate competing holders on the same 128-byte line. Adding a persistent `int16_t coh_slot` field to `spu_context` makes self-lookup **O(1)**.
    3. **Unpadded `s_coh_slots[32]` / `s_coh_used[32]`:** Adjacent SPU lanes' reservation records share 64-byte cache lines, causing constant RFO (read-for-ownership) ping-pong on every `GETLLAR`/`PUTLLC`/`event_ack`.
    4. **Lock acquisition on non-LR `spu_coh_event_ack`:** `spu_coh_event_ack(ctx, ack)` enters the coherency path even when `!(ack & SPU_EVENT_LR)` or when `ctx` holds no active reservation, instead of an early lock-free fast return.
    5. **Full 32-slot invalidation scan on every store:** Maintaining a per-stripe `uint32_t stripe_holders[64]` bitmask lets `spu_coh_invalidate_line()` test `if (!stripe_holders[stripe]) return;` in 1 load, and when non-zero iterate only set bits via `__builtin_ctz` (typically 0–1 other lanes instead of all 32).
    6. **Unconditional per-atomic diagnostic counters/checks:** Gate all diagnostic counters behind a single cached `spu_dma_diag()` check.
- **Proposed change:**
  - Add `int16_t coh_slot` to `spu_context` (assigned once at lane init).
  - Pad each `SpuCohSlot` to `alignas(64)` (2 KB total for 32 slots).
  - Add per-stripe `uint32_t holders` bitmask inside each 64-byte-aligned stripe lock struct so lock + holder mask share one cache line.
  - Move `g_spu_putllc_count` out of `g_spu_put_hook`'s cache line and update it only when `spu_dma_diag()` is enabled (or use per-lane counters summed on report).
  - Fast-path return in `spu_coh_event_ack` when `!(ack & SPU_EVENT_LR)` (no lock needed).
  - Environment switch: `SPU_COH_FAST=1` (`=0` restores previous scan/lock path).
- **Expected gain (HYPOTHESIS):**
  - `spu_lockline_*` + coherency scans account for ~18–25 Mcycles/frame across all 6 lanes (based on 21.8% of W6 + high `PUTLLC` rate in `wwsjob`, W4, W5). Eliminating cache-line ping-pong + 3× O(32) scans should cut 30–50% of coherency overhead = **5–12 Mcycles/frame** (~2.5–5.5% total CPU).
- **Effort:** Medium (2–3 days).
- **Risks:**
  - **Accuracy / concurrency:** `stripe_holders` bitmask MUST be updated strictly while holding `stripe_lock[stripe]` (same lock invariant already verified in `spu_coherency.c:411-430`). Incorrect mask maintenance could miss a `SPU_EVENT_LR` invalidation and cause stale `PUTLLC` success (data race in WWS job queues).
  - **01.04 & 02.11:** Identical runtime code; applies equally to both versions.
- **How to test & disprove:**
  - Existing `scripts/test/spu_coh_fast.py`, `spu_coh_stripe.py`, and `w6_wws_multilane.py` plus a new multi-threaded stress test verifying 0 missed `SPU_EVENT_LR` invalidations.
  - Live `GT5P_AB=8f` (`SPU_COH_FAST=3`) on crowded Monza. Disproved if CPU cycles/frame drops < 3 Mcycles/frame.
- **Dependencies:** Independent; stacks cleanly with `PERF-01` and `PERF-04`.

---

#### `PERF-03`: Enable Whole-TU `GT5P_SPU_AVX2=ON` + Vectorize Scalar SPU Helpers + Remove Redundant `MFENCE` on x86-64 TSO

- **Where:**
  - `CMakeLists.txt:425-433` (`option(GT5P_SPU_AVX2 ... OFF)`), `runtime/spu/spu_helpers.h` (`spu_fcmeq`, `spu_fcmgt`, `spu_ceq`, `spu_cgt`, `spu_clgt`, `spu_selb`, `spu_rotm*`, `spu_shl*`), `runtime/spu/spu_dma.h:335` (`spu_put_head_last` `_mm_mfence()`).
- **What is there now (VERIFIED):**
  1. **`GT5P_SPU_AVX2` is already implemented in `CMakeLists.txt:425` (commit `53519888`) but defaulted `OFF` and never benchmarked!** Currently all lifted SPU TUs (`b0173BF00` W6, `wwsjob`, audio SPU jobs, W0/W1/W5) compile with `-msse4.1` only. With `GT5P_SPU_AVX2=ON` (`-mavx2 -mno-fma`), bit-exact double-intermediate FMA (`spu_fma`/`spu_fms`/`spu_fnms` using `double` intermediates) vectorizes across 4 lanes in YMM registers (`vcvtps2pd` + `vmulpd` + `vaddpd` + `vcvtpd2ps`) instead of 2× SSE2 pairs, variable vector shifts (`spu_shl`/`spu_rotm`) use `vpsllvd`/`vpsrlvd` instead of scalar 4-lane loops, and all 128-bit vector ops get non-destructive 3-operand VEX encoding (eliminating hundreds of `movdqa` copies per function). Note: `AGENTS.md` "Tried and not kept" rejected `GT5P_SPU_FMA` (hardware single-precision FMA, 1-ULP diff), **NOT** `GT5P_SPU_AVX2` (`-mavx2 -mno-fma`, 100% bit-exact!).
  2. **Scalar 4-lane loops in `spu_helpers.h`:** Even under `-msse4.1`, several hot helpers (`spu_fcmeq`, `spu_fcmgt`, `spu_ceq`, `spu_cgt`, `spu_clgt`, `spu_selb`, and integer rotates/shifts) still contain scalar `for (int i = 0; i < 4; i++)` loops or sub-optimal codegen that clang does not always auto-vectorize cleanly when `u128` aliases via union `_u32`/`_f32`. Writing explicit SSE4.1/AVX2 intrinsics (`_mm_cmpeq_ps`, `_mm_cmpgt_ps`, `_mm_cmpeq_epi32`, `_mm_cmpgt_epi32`, `_mm_blendv_epi8`/`_mm_andnot_si128`, `_mm_sllv_epi32`) removes scalarization.
  3. **Redundant `_mm_mfence()` in `spu_put_head_last()` (`spu_dma.h:335`):** On x86-64 TSO, regular stores are already release-ordered with respect to prior regular stores (stores never pass stores). `spu_put_head_last` copies tail bytes then copies the head word last so a polling reader sees the payload before the header; using `_mm_mfence()` (~30–60 cycles full pipeline drain!) instead of a compiler barrier (`__atomic_thread_fence(__ATOMIC_RELEASE)` -> zero instructions on x86-64!) stalls the SPU lane unnecessarily on every fenced/ordered DMA write. (Keep `_mm_sfence()` ONLY if non-temporal stores are used, which they are not.)
- **Expected gain (HYPOTHESIS):**
  - Lifted SPU compute (W6 24–31 Mcycles + `wwsjob` 15–22 Mcycles + audio/W0/W1/W5 ~15–20 Mcycles = ~55–73 Mcycles/frame): `-mavx2 -mno-fma` + vectorized compare/select helpers conservatively saves 10–18% of lifted SPU ALU/register-copy cycles = **5–12 Mcycles/frame**; replacing `_mm_mfence()` in `spu_put_head_last` across ~20–40k DMA puts/frame saves ~30–50 cycles × 30k = **1–2 Mcycles/frame**. Combined: **6–14 Mcycles/frame**.
- **Effort:** Low-Medium (1 day to benchmark `GT5P_SPU_AVX2=ON` + 2 days for `spu_helpers.h` intrinsics and `spu_put_head_last` barrier).
- **Risks:**
  - **CPU compatibility:** Every Windows x86-64 CPU that runs GT5 comfortably (Haswell 2013+ / Excavator 2015+) has AVX2; native W4 VM (`gt5p_native_w4_vm.c`) and native cull (`gt5p_native_cull.c`) already use AVX2 runtime-dispatched. For non-AVX2 CPUs, either dispatch AVX2 SPU images at startup (like `spu_fma_images` in `CMakeLists.txt:732` already does!) or document AVX2 requirement with fallback build option (`-DGT5P_SPU_AVX2=OFF`).
  - **Accuracy:** `-mavx2 -mno-fma` keeps double-intermediate FMA 100% bit-exact; verify with `scripts/test/spu_helpers_sse.py`, `spu_float_sse.py`, and `spu_codegen_parity.py`.
  - **01.04 & 02.11:** Applies to both targets automatically.
- **How to test & disprove:**
  - Run `scripts/test/spu_helpers_sse.py`, `spu_float_sse.py`, `spu_codegen_parity.py`, `spu_put_head_last.py`.
  - 3 alternating Monza pairs comparing `-DGT5P_SPU_AVX2=ON` vs `OFF` (with fresh matching PGO profiles, since code changes invalidate PGO hashes). Disproved if total SPU lane cycles drop < 4 Mcycles/frame.
- **Dependencies:** Requires fresh PGO profile when toggling `GT5P_SPU_AVX2=ON`.

---

#### `PERF-04`: Consolidate `mfc_do_transfer()` Guards & Remove `s_desc_ea` Global False Sharing

- **Where:**
  - `runtime/spu/spu_dma.h` (`mfc_do_transfer` L350–700, `s_desc_ea`, `spu_dma_diag`, `g_spu_put_hook`).
- **What is there now (VERIFIED):**
  - `mfc_do_transfer()` is called tens of thousands of times per frame across all 6 SPU lanes (and `spu_mfc_blocking_xfer_fast` was **22.4%** of W6 CPU time in the 2026-12-22 Monza profile).
  - On every transfer, `mfc_do_transfer()` checks ~12–15 separate static/global flags for diagnostics, non-GT5 game workarounds, watchpoints, DMA logging, and writes a shared process-wide `s_desc_ea` diagnostic variable — causing cross-core cache-line bouncing across all 6 SPU lanes even when all diagnostics are off.
  - Note: `SPU_MFC_FASTCOPY` was tried and rejected in `AGENTS.md` (no gain on the `memcpy` itself); this finding targets the **control/branch/false-sharing overhead around the transfer**, not replacing `memcpy`.
- **Proposed change:**
  - Collapse all optional/diagnostic/watchpoint/hook checks into a single `static uint32_t s_dma_slow_features` bitmask (0 in normal gameplay), so the common path executes **one** `if (__builtin_expect(s_dma_slow_features != 0, 0))` branch instead of ~15 scattered checks.
  - Move `s_desc_ea` to `_Thread_local` (or only write it under the slow-features flag).
  - Switch: `SPU_DMA_FAST_GATE=1` (`=0` restores individual checks).
- **Expected gain (HYPOTHESIS):**
  - Removing cross-core RFO on `s_desc_ea` + ~12 branches across ~50–100k DMAs/frame × 30–50 cycles = **2–5 Mcycles/frame** (~1–2% total CPU).
- **Effort:** Low (1 day).
- **Risks:** Very Low — zero semantic change when `s_dma_slow_features == 0`; any diagnostic env var or watchpoint hook registration (`spu_coh_watch_line`, `g_spu_put_hook`) sets its bit in `s_dma_slow_features`. Applies to both `01.04` and `02.11`.
- **How to test & disprove:**
  - Run `scripts/test/native_scene_dma.py` and `spu_put_head_last.py`.
  - Live `GT5P_AB=8f` (`SPU_DMA_FAST_GATE=3`) on crowded Monza. Disproved if lane cycles drop < 1.5 Mcycles/frame.
- **Dependencies:** Independent; pairs cleanly with `PERF-02`.

---

#### `PERF-05`: PPU FP Codegen Fast-Path + Hardware FMA & PPU Runtime / HLE / Syscall Hot-Path Cleanup

- **Where:**
  - **PPU codegen:** `rtclean/tools/ppu_lifter.py:190-255` (`ppu_fp_bin`, `ppu_fadd/fsub/fmul/fdiv`, `ppu_fmadd_core`), `CMakeLists.txt:344-346` (`GENERATED_SOURCES` compiled with `-msse4.1` only, no `-mfma`).
  - **PPU runtime / HLE / syscalls:**
    - `runtime/ppu/ppu_sysprx.cpp:259, 427-565` (`sys_lwmutex_lock`/`unlock`), `L748-770` (`sys_lwcond_wait_body` 2 ms polling storm), `L146, 950` (uncached `getenv`).
    - `runtime/ppu/ppu_hle.cpp:279, 410` (double `vm_write64(sp + 0x28, toc)`, unconditional writes to shared `g_last_hle_nid`/`g_last_hle_name` and unpadded `g_hle_inflight[t]`).
    - `runtime/syscalls/sys_cond.c:139, 151` (uncached `getenv("PS3_COND_PEEK")` and `getenv("PS3_COND_SPURIOUS_MS")` on every `sys_cond_wait`).
    - `runtime/syscalls/sys_event.c:457, 558` (uncached `getenv("YDKJ_Q23STACK")` and `getenv("PS3_EVT_RECV_TRACE")` on every `sys_event_queue_receive`).
    - `runtime/syscalls/sys_ppu_thread.c:295, 344` (unpadded `s_prof_ra[t]` false sharing on every syscall/HLE).
    - `runtime/ppu/ppu_loader.cpp:3606` (unpadded `g_sc_inflight[t]` false sharing on every syscall).
- **What is there now (VERIFIED):**
  - **MEASURED (`docs/progress-gt5.md`, 2026-12-26):** `gFKsE` (game frame thread) has the **single highest critical-path sensitivity** in the entire pipeline (**+7.7% frame time per 2 ms**, more than replay's +4.8% or prep's +3.5%). `GT5P_PPU_FAST` (2026-12-22/23) already cut `gFKsE` from 8.90 -> 5.18 ms and `9qstY` from 8.71 -> 5.38 ms and delivered **+8.5% FPS on 4-core CPUs** (`02.11`) / **+5.9%** (`01.04`), proving PPU codegen wins directly translate to real frame-rate gains.
  - **1. Bloated PPU FP NaN checks across 41,734 sites (`ppu_lifter.py:229-248`):**
    Counted across all 11 generated `01.04` PPU chunks (`generated/ppu_recomp_000..010.cpp`): `ppu_fmul` **17,066**, `ppu_fadd` **10,294**, `ppu_fsub` **9,042**, `ppu_fdiv` **4,852**, `ppu_fmadd_core` **480** (**41,734 total sites**). Every single site inlines:
    ```c
    if (a != a) return ppu_fp_quiet(a);
    if (b != b) return ppu_fp_quiet(b);
    if (r != r) return ppu_fp_default_qnan();
    ```
    **3–4 `ucomisd` + branches on every scalar FP op!** Yet by IEEE-754 arithmetic, for `+`, `-`, `*`, `/`, and `fma(a, c, b)`, **if the result `r` is NOT NaN (`r == r`), NONE of the inputs can be NaN!** Testing `if (__builtin_expect(r == r, 1)) return r;` FIRST and outlining the NaN-propagation slow path (`__attribute__((noinline, cold))`) collapses 3–4 inline branches into **1 predicted-taken branch** AND shrinks `.text` (currently **133 MB**!) by several megabytes while remaining **100% bit-exact** (identical NaN payload & sign priority).
  - **2. External UCRT `call fma()` on every PowerPC `fmadd`/`fmsub`/`fnmadd`/`fnmsub` (`CMakeLists.txt:346`):**
    `GENERATED_SOURCES` is compiled with `-msse4.1` only (no `-mfma`). Every call to `fma(a, c, b)` in `ppu_fmadd_core` emits a full external function call to UCRT `fma()` + spills all live caller-saved XMM registers! Compiling PPU chunks with `-mfma` (or `-mavx2 -mfma` behind `-DGT5P_PPU_AVX2=ON`, or `__attribute__((target("fma")))` on a CPUID-dispatched helper) replaces every `call fma` with a single 4-cycle `vfmadd213sd`.
  - **3. `sys_lwmutex_lock` / `unlock` does 8 linear-probed hash lookups per uncontended lock+unlock pair (`ppu_sysprx.cpp:427-565`):**
    `sys_lwmutex_lock` hashes into the ~8 MB `g_lwm[65536]` table **4 times** (`lwm_sem` -> `lwm_owner` -> `lwm_try` -> `lwm_stamp`), and `sys_lwmutex_unlock` hashes **4 more times** (`lwm_recur` -> `lwm_stamp` -> `lwm_sem` -> `lwm_post`). Looking up `LwmSlot* sl` ONCE per call eliminates 6 hash probes per lock/unlock pair.
  - **4. Uncached CRT `getenv()` on hot syscalls:**
    `sys_cond.c:139,151`, `sys_event.c:457,558`, and `ppu_sysprx.cpp:146,950` do NOT include `ps3emu/getenv_cache.h` and call raw CRT `getenv()` (which acquires a Windows CRT lock and linearly scans the ~60-entry environment block!) on **every** `sys_cond_wait` and `sys_event_queue_receive`.
  - **5. Cross-core false sharing on every PPU HLE call & syscall:**
    `ppu_hle.cpp:279,410` unconditionally writes `g_last_hle_nid` and `g_last_hle_name` (shared globals across all PPU threads!), writes `vm_write64(sp + 0x28, toc)` twice, and updates unpadded `g_hle_inflight[t]` (8 threads per 64B line). Similarly, `s_prof_ra[t]` (`sys_ppu_thread.c:295`) and `g_sc_inflight[t]` (`ppu_loader.cpp:3606`) pack 8–16 threads per cache line.
  - **6. 500 Hz polling storm in `sys_lwcond_wait_body` (`ppu_sysprx.cpp:748-770`):**
    Under `PS3_LWCOND_REAL=1`, every waiting guest thread wakes every **2 ms** (`SleepConditionVariableCS(..., 2)`) just to call `ps3_gcm_pump_if_present()`, contending on the single global `g_lwc_cs` lock even when the thread is NOT the present thread (only the present thread ever pumps!).
- **Proposed change:**
  1. Rewrite `ppu_fp_bin` and `ppu_fmadd_core` in `tools/ppu_lifter.py` to check `if (__builtin_expect(r == r, 1)) return r;` first and call a `noinline, cold` `ppu_fp_nan_bin` / `ppu_fp_nan_fma` slow path. Gate via `GT5P_PPU_FP_FAST=1` (lifter/CMake option).
  2. Add `-DGT5P_PPU_FMA=ON` (adds `-mfma` to `GENERATED_SOURCES`, or `-mavx2 -mfma` alongside `GT5P_SPU_AVX2`).
  3. Refactor `sys_lwmutex_lock`/`unlock` to resolve `LwmSlot*` once per call (and skip `CreateSemaphoreA` when `PS3_LWM_FUTEX=1`, see `BUG-04`).
  4. Include `ps3emu/getenv_cache.h` (or `static int` cache) in `sys_cond.c`, `sys_event.c`, `ppu_sysprx.cpp`, `cellFs.c`.
  5. Make `g_last_hle_nid`/`g_last_hle_name` `_Thread_local` (or gated on crash/trace), pad `g_hle_inflight`/`g_sc_inflight`/`s_prof_ra` to 64B (or move into `ppu_context` TLS), and drop the redundant second `vm_write64(sp+0x28, toc)` when unchanged.
  6. In `sys_lwcond_wait_body`, only use the 2 ms timeout on the thread that actually pumps GCM; all other threads wait with the real guest timeout (or `INFINITE`).
- **Expected gain (HYPOTHESIS):**
  - PPU FP fast-path + hardware FMA + `.text` i-cache reduction: **15–25% less `gFKsE` + `9qstY` CPU** (~3.5–6 Mcycles/frame across `gFKsE` 14 Mcyc + `9qstY` 9 Mcyc, plus audio/other PPU threads). Because `gFKsE` has **+7.7% frame-time sensitivity per 2 ms**, cutting 1–2 ms from `gFKsE` yields a disproportionate FPS gain, and an even bigger win (+4–8% FPS) on 4–6 core CPUs.
  - Runtime/HLE/syscall cleanup: **0.5–1.5 Mcycles/frame** + lower p99 jitter (eliminates 500 Hz `g_lwc_cs` wakeups and CRT env lock stalls).
- **Effort:** Low-Medium (1–2 days for runtime cleanups; 1 day for `ppu_lifter.py` + re-lift + PGO refresh).
- **Risks:**
  - **Accuracy:** `if (r == r) return r;` is mathematically bit-exact under IEEE-754 (no exception flags are modeled in `ppu_fp_bin`). Hardware `vfmadd213sd` is IEEE-754 single-rounded, identical to UCRT `fma()`.
  - **01.04 & 02.11:** Applies equally to both targets; requires re-lift + fresh PGO profile for the codegen half.
- **How to test & disprove:**
  - Offline bit-exact test of `ppu_fp_bin`/`ppu_fmadd_core` over normal, subnormal, inf, ±0, SNaN, QNaN combinations; `scripts/test/ppu_opt_check.py`.
  - Live Monza A/B (`GT5P_AB=8f` for runtime switches; 3 alternating pairs with fresh PGO for codegen) measuring `gFKsE`/`9qstY` Mcycles/frame, FPS, and 4-core affinity `55`. Disproved if `gFKsE` + `9qstY` cycles drop < 10%.
- **Dependencies:** Codegen half requires re-lift and fresh PGO profile (batch with `PERF-03` and `PERF-07`).

---

#### `PERF-06`: Port `GT5P_EARLY_GEOMETRY` to `BCUS98114-v211`

- **Where:**
  - `config/targets.json` (`BCUS98114-v104` has `"early_geometry"` with 6 addresses; `BCUS98114-v211` omits it), `src/gt5p_early_geometry.cpp`, `CMakeLists.txt`.
- **What is there now (VERIFIED):**
  - `GT5P_EARLY_GEOMETRY` (on by default with ≥10 logical CPUs) starts car geometry (W5 + W4) as soon as it is safe, overlapping it with the previous frame's wait.
  - In `config/targets.json`, `"early_geometry"` is configured **only** for `BCUS98114-v104`, leaving `BCUS98114-v211` (which is already ~40% heavier per frame at ~300–354 Mcycles vs 212–221 Mcycles) without this overlap.
- **Proposed change:**
  - Locate the 6 equivalent PPU addresses in `BCUS98114-v211`'s `EMAIN.ELF` using `cdis.py`/`xref.py`, verify the code around each site matches `01.04`, add `"early_geometry"` to `BCUS98114-v211` in `config/targets.json`, and re-lift `02.11`. Existing switch `GT5P_EARLY_GEOMETRY=0` already provides rollback.
- **Expected gain (HYPOTHESIS):**
  - Same critical-path overlap `01.04` gained (shortening walker wait `ws` for car geometry and hiding W5+W4 latency behind the prior frame's sync, typically 2–5% FPS on crowded Monza `02.11` with ≥10 CPUs).
- **Effort:** Low (half day of static analysis + verification).
- **Risks:** Low if all 6 sites are verified instruction-by-instruction against `01.04` (per `AGENTS.md`: never copy addresses between targets). `GT5P_EARLY_GEOMETRY=0` restores previous behavior.
- **How to test & disprove:**
  - 3 alternating Monza `02.11` runs with `GT5P_EARLY_GEOMETRY=1` vs `0`, checking FPS, `ws` wait time, and zero visual/race-clock glitches. Disproved if `ws` and FPS show no gain.
- **Dependencies:** Independent; requires `02.11` re-lift + PGO refresh.

---

#### `PERF-07`: Strip ~38 Dead Per-Job SPU Diagnostic Hooks Compiled into `01.04` (`wwsjob` and `b0196FF40`)

- **Where:**
  - `config/targets.json` (`BCUS98114-v104.spu_native_hooks`), `scripts/spu_native_patch.py`.
- **What is there now (VERIFIED):**
  - `BCUS98114-v104`'s `spu_native_hooks` still compiles **~38 unused/diagnostic hook calls** directly into the lifted C of the two hottest SPU images:
    - In `wwsjob` / `b0173BF00`: **8 `gt5p_chain_*` hooks** (called on every single job claim, body start, body end, job retire, dep decrement, dep exit, ready store!), **3 `gt5p_car_gate_*` check-only hooks**, and **`gt5p_label_wait`** (`0x4600`, dropped in "Tried and not kept").
    - In `b0196FF40` (W4): **8 `gt5p_w4_pub_*` hooks** (`gt5p_w4_pub_shadow.cpp`, diagnostic/dropped), and **18 `gt5p_skin_*` hooks** (`GT5P_NATIVE_SKIN` is dropped in "Tried and not kept", and `GT5P_NATIVE_W4_VM` already replaces `0x5340`!).
  - Every hook call in lifted SPU C is an external function call that forces clang to spill live vector registers to `spu_context` and execute a function call + branch on an always-false flag on **every single SPU job / batch**.
- **Proposed change:**
  - Remove the dead `gt5p_label_wait` and `gt5p_skin_*` hooks completely; gate diagnostic-only `gt5p_chain_*` and `gt5p_w4_pub_*` hooks behind a build-time CMake/patch flag (off in release/normal builds, opt-in when recording a trace).
- **Expected gain (HYPOTHESIS):**
  - ~10–15 external calls eliminated per job/batch × ~2,000–4,000 jobs+batches/frame × 30–50 cycles (call + register spill/reload) = **1–2.5 Mcycles/frame** on `01.04` (plus smaller lifted SPU code and cleaner PGO).
- **Effort:** Low (half day + re-lift).
- **Risks:** Very Low — hooks do nothing when their diagnostic env vars are unset. (`02.11` already lacks most of these hooks.)
- **How to test & disprove:**
  - `scripts/spu_native_patch.py --check` + `scripts/test/native_w4_vm.py` + `native_cull.py`.
  - Compare `01.04` Monza `wwsjob` + W4 lane cycles before/after. Disproved if `wwsjob`+W4 cycles drop < 0.8 Mcycles/frame.
- **Dependencies:** Pairs cleanly with `DEAD-03` and `PERF-01`/`PERF-03` in a single re-lift.

---

#### `PERF-08`: Content-Addressed Persistent SRV Descriptor Tables + Per-Unit Texture Memo + Cached FP Constant Offsets

- **Where:**
  - `libs/video/rsx_d3d12_backend.c`: `srv_write_ex` (L19795–19850), `srv_write_pair` (L19777–19794), `srv_share_*` (L27225–27450), `vp_upload_tex_slot` (L16669–17100), `vp_record_cb` (L17713–18075), `replay_split_submit` (L2192–2209).
  - `libs/video/rsx_fp_decompiler.c`: `rsx_fp_collect_constants_to` / `rsx_fp_code_hash_cached` (L1525–1575).
  - `patches/experiments/texture-state/README.md` (`RSX_TEX_UNIT_MEMO`, already offline-tested!).
- **What is there now (VERIFIED):**
  - **MEASURED (`docs/progress-gt5.md`, 2026-12-24 & 2026-12-26):** `present-tables` burns **16 Mcycles/frame (7% total CPU)**, replay burns **21 Mcycles/frame (9–10% total CPU, +4.8% sensitivity per 2 ms)**, and `rsx-prep` burns **6.96 ms/frame (+3.5% sensitivity per 2 ms)**.
  - **1. Draw-ordinal-indexed SRV heap causes massive cross-frame thrash (`srv_write_ex`, L19795):**
    Every draw that misses consecutive-draw `RSX_SRV_SHARE` (~67% of Monza draws) writes up to 16 SRVs into `DRAW_SRV_AT(d)` indexed by **draw ordinal `d`**. Whenever even one car or mesh enters/leaves frustum, every subsequent draw ordinal `d` shifts by ±1, causing `s_srvc[heap_slot]` to **miss across frames**. Every miss executes:
    - `res->lpVtbl->GetDesc(res, &desc)` (COM call)
    - `srv_mirror_write()` -> `CreateShaderResourceView()` into `s_srv_mirror`
    - `CopyDescriptorsSimple(1, visible, cpu, ...)` (one D3D12 runtime call per single unit!)
    - `AddRef(res)` + `Release(old_res)`
  - **2. Per-unit texture resolution repeats unchanged environment/shadow/LUT units (`patches/experiments/texture-state/README.md`):**
    Consecutive draws typically change only unit 0 (albedo/normal) while lighting/shadow/LUT units stay identical. Offline simulation (`tex_share_sim.py`) already verified that per-unit memoization (`RSX_TEX_UNIT_MEMO`) cuts remaining unit resolutions from **67.6% down to 9.7%** (86% reduction, 0 mismatches across 1.28M simulated units) — yet the patch was never live-tested!
  - **3. `vp_record_cb` re-parses the entire fragment shader microcode on EVERY draw (`rsx_d3d12_backend.c:18037-18067`):**
    On every single draw (2,300–4,300 draws/frame on `rsx-prep`), `vp_record_cb()` calls `rsx_fp_collect_constants_to(vm_base + foff, ...)`, walking every 16-byte instruction word of the FP microcode from guest memory just to find which 16-byte slots are inline constants, AND runs a 16-unit loop calling `rsx_texture_component_remap` even for units the FP never samples!
  - **4. `render_frame_body_inner` unconditionally runs the `s_frame_sum` diagnostic loop + `snprintf` every frame (`L30770-30795`),** and `replay_split_submit()` (`L2192-2209`) copies the entire `vp_fpcb` buffer to `s_fpcb_gpu` twice per frame (once at split, once in `frame_copy_submit`).
- **Proposed change:**
  1. **Persistent content-addressed SRV descriptor-table cache (`RSX_SRV_CONTENT_CACHE=1`):** Reserve e.g. 4,096–8,192 static 16-descriptor tables in `s_d3d.srv_heap` (LRU-managed, invalidated on resource release/recreate) keyed by `(fp_used_mask, res[0..15], fmt[0..15], mapping[0..15], cube_mask)`. In steady-state racing, **draw-ordinal shifts no longer invalidate any SRVs** — `present-tables` resolves a static material in ~1 hash lookup (~20 ns) with **zero `CreateShaderResourceView`, zero `CopyDescriptorsSimple`, zero `GetDesc`, zero `AddRef/Release`!**
  2. **Land and live-test `RSX_TEX_UNIT_MEMO`** (from `patches/experiments/texture-state/`) for unit resolution feeding the table cache, AND cache per-`VPTexSlot` `DXGI_FORMAT` / `MipLevels` / `Dimension` on the slot so `GetDesc()` is never called in `srv_write_ex`.
  3. **Cache FP constant-slot offset tables per `foff`:** Extend a small `fp_addr -> {fp_used_mask, n_consts, uint16_t const_off[64], code_sig}` cache (invalidated when `foff` instruction signature changes). In `vp_record_cb()`, copy only the `n_consts` known 16-byte slots directly (`for (i=0; i<n; i++) copy(foff + const_off[i])`) AND loop `rsx_texture_component_remap` only over `fp_used_mask` bits.
  4. **Gate `s_frame_sum` behind device-lost/diagnostic mode** and in `replay_split_submit()` copy only `0..split_at` of `vp_fpcb` (then `split_at..draw_count` in `frame_copy_submit`).
- **Expected gain (HYPOTHESIS):**
  - `RSX_TEX_UNIT_MEMO` alone was estimated at 1.5–2.0 ms/f (~4–6 Mcycles/f) in `patches/experiments/texture-state/README.md`.
  - Adding persistent content-addressed SRV tables eliminates the remaining D3D12 descriptor creation/copy churn on ordinal shifts -> another **3–5 Mcycles/f** off `present-tables` (cutting `present-tables` from 16 Mcyc to ~5–8 Mcyc).
  - Caching FP constant-slot offsets + masked remap loop in `vp_record_cb()` cuts ~1–3 Mcycles/f off `rsx-prep` (+3.5%/2ms critical-path sensitivity).
  - **Combined:** **8–14 Mcycles/frame** (~4–6% total CPU) + improved replay/prep overlap.
- **Effort:** Medium (3–5 days; `RSX_TEX_UNIT_MEMO` is already written and offline-tested).
- **Risks:**
  - **Stale SRV lifetime:** Content-addressed SRV cache MUST evict/invalidate any table referencing a `VPTexSlot` or `OffRT` resource when `tex_res_release` or `off_rt_defer_release` retires it (use a monotonic `res_gen` token per `VPTexSlot` / `OffRT` rather than raw `ID3D12Resource*` pointers to prevent ABA reuse!). Only cache static uploaded textures (exclude dynamic RTs/self-copies/depth-copies, just like `material_static_views` at L27275 already enforces).
  - **01.04 & 02.11:** Shared runtime renderer; benefits both equally.
- **How to test & disprove:**
  - Check mode (`RSX_SRV_CONTENT_CACHE=2`, `RSX_TEX_UNIT_MEMO=2`, `RSX_CMD_CHECK=1`) asserting 0 mismatches against the uncached path.
  - Live `GT5P_AB=8f` on crowded Monza measuring `present-tables`, `rsx-prep`, and replay Mcycles + FPS. Disproved if combined `present-tables` + `rsx-prep` cycles drop < 4 Mcycles/frame.
- **Dependencies:** Replaces/simplifies the fragmented `s_ssh`/`s_ssh_ring`/`s_material_views_cache` stack (`ARCH-03`).

---

#### `PERF-09`: Reclaim ~350–500 MiB CPU Private Commit & ~200+ MiB VRAM in D3D12 Buffers

- **Where:**
  - `libs/video/rsx_d3d12_backend.c:162-186, 427, 808, 1714, 1741, 1836, 3984-4090`, `libs/video/rsx_fp_interp_backend.inc:370-395`.
- **What is there now (VERIFIED — exact breakdown of the "3.7 GB private commit" open question from `progress-gt5.md` 2026-12-26):**
  The 6 per-frame D3D12 buffers + CPU mirrors allocate **639 MiB of CPU private commit + 479 MiB of VRAM (~1.12 GiB combined)** at startup:

  | Buffer | Formula (default `s_draw_cap = 6144`) | Upload Heap (CPU Commit) | CPU Mirror (`malloc`) | GPU Default Mirror (VRAM) | Actual Race Peak / Waste |
  | --- | --- | ---: | ---: | ---: | --- |
  | `vp_vb` | `64 MiB × 2` (`RSX_VPVB_MB=64`) | 128 MiB | — | 128 MiB | **1.2 MiB race / 4.9 MiB showroom** (96% wasted!) |
  | `vp_ib` | `4M × 4 B × 2` (`VP_IB_INDICES`) | 32 MiB | — | 32 MiB | ~2–6 MiB/frame |
  | `vp_cb` | `8448 B × 6144 × 2` (`VP_CB_STRIDE`) | 99 MiB | — | 99 MiB | Sized for 512 vec4s × 6144 draws |
  | `vp_fpcb` | `4608 B × 6144 × 2` (`FP_CB_CONSTS=256`) | 54 MiB | — | 54 MiB | 95% of race draws use ≤16 constants (≤768 B, not 4,608 B!) |
  | `s_vraw` (ring) | `48 MiB × 2` (`s_vraw_bytes`) | 96 MiB | 96 MiB (`s_vraw_mirror`) | 96 MiB | Triple-stored! |
  | `s_vraw` (`VPER`) | `64 MiB` (`s_vper_bytes`) | 64 MiB | 64 MiB (`s_vper_mirror`) | 64 MiB | **Triple-stored** even though static! |
  | `s_vfcb` | `512 B × 6144 × 2` | 6 MiB | — | 6 MiB | Reasonable |
  | **Subtotal (6 buffers)** | | **479 MiB** | **160 MiB** | **479 MiB** | **639 MiB commit + 479 MiB VRAM** |

  Additional fixed allocations verified in code:
  - `s_srv_mirror` + `s_d3d.srv_heap` + `s_srvc`: sized for `2 × MAX_DRAWS (12,288) × 16 = 393,216` descriptors even though `s_draw_cap` defaults to `6,144` (2× oversized!).
  - `s_fr[2]` (`FrameSet[2]`): 2 × 12,288 × `sizeof(D3D12DrawRecord)` (~25–30 MiB) + static `s_scene[12288]` even when `RSX_SCENE_LIST=0`.
  - `rsx_async_prep` ring: 16 MiB (`rsx_async_prep.h`).
  - `g_lwm[65536]` (`ppu_sysprx.cpp`): ~8 MiB BSS.
  - `.text` (`gt5.exe`): 133 MiB (inflated by `rsx_live_draw.c` + 41.7k `ppu_fp_bin` copies).
  - Guest VM commit: ~1.1 GiB (being addressed by `vm_lazy` in another thread).
- **Proposed change:**
  1. **Shrink default `RSX_VPVB_MB` from `64` to `16`** (still >3× the 4.9 MiB showroom peak, grows/falls back cleanly; saves **96 MiB commit + 96 MiB VRAM** immediately).
  2. **Stop triple-storing `VPER_BYTES` (64 MiB persistent vertex cache):** Keep `VPER` ONLY in `s_vraw_gpu` (VRAM) and stage new persistent uploads through a small 4–8 MiB staging ring (or the existing frame ring) instead of reserving a permanent 64 MiB upload-heap slice AND a permanent 64 MiB `s_vper_mirror` CPU buffer! Use guest write-watch / CRC64 to validate cache hits instead of `memcmp` against `s_vper_mirror`. Saves **128 MiB commit** immediately!
  3. **Linear variable-size packing for `vp_fpcb` (and optionally `vp_cb`):** Instead of fixed `4,608 B × s_draw_cap` slots (`FP_CB_CONSTS=256` padded to accommodate rare 140-constant Prologue showroom shaders), pack each draw's actual `256 B`-aligned constant size (`512 B` for ≤16 constants, up to `4,608 B` for rare big shaders) into a 16 MiB×2 ring. Cuts `vp_fpcb` from 54+54 MiB to **16+16 MiB** AND cuts PCIe/VRAM copy bandwidth of `vp_fpcb` by **~6×** (from ~14 MiB/f to ~2 MiB/f)!
  4. **Size `SRV_HEAP_SIZE` and `s_srv_mirror` from `s_draw_cap` (or persistent content table `PERF-08`) instead of hardcoded `MAX_DRAWS=12288`**, and allocate `s_srv_mirror` lazily ONLY when the FP interpreter actually runs (not at startup when disc shaders are warm!).
  5. **Enable `D3D12_HEAP_TYPE_GPU_UPLOAD` (`ReBAR` / `o16.gpu_upload_heap`, already wired at L3972!) by default when supported** (opt-out `RSX_GPU_UPLOAD=0`), eliminating the entire 479 MiB duplicate upload+VRAM mirror on Resizable-BAR GPUs (most RTX 30/40/50 & RX 6000/7000 PCs)!
- **Expected gain (HYPOTHESIS):**
  - Items 1–4 alone save **~300–350 MiB of CPU private commit** and **~150–200 MiB of VRAM**, plus ~10–15 MiB/frame less upload-to-VRAM copy bandwidth.
  - Item 5 (ReBAR `GPU_UPLOAD` default on supported hardware) saves **an additional ~350–450 MiB** and eliminates `frame_copy_submit()` GPU copy passes entirely! (Note: must benchmark ReBAR carefully for CPU write-combining stall regressions before enabling by default.)
- **Effort:** Low-Medium (Items 1, 4: 1 day; Items 2, 3, 5: 2–4 days).
- **Risks:**
  - `vp_vb` overflow if an unseen scene exceeds 16 MiB non-indexed vertices -> keep `RSX_VPVB_MB` override and log loudly if approached.
  - `GPU_UPLOAD` (ReBAR) can regress if CPU code ever *reads* from mapped upload memory (must verify zero CPU reads from `vp_cb_mapped`/`vp_fpcb_mapped`/`vp_vb_mapped`/`s_vraw_mapped` — `vcb_wb_on()` already avoids read-back!).
  - Applies identically to `01.04` and `02.11`.
- **How to test & disprove:**
  - Verify `ProcessPrivateUsage` / commit charge and VRAM usage in crowded Monza (`01.04` & `02.11`) and showroom, plus `GT5P_AB=8f` for `GPU_UPLOAD` and packed `vp_fpcb`. Disproved if commit drops < 250 MiB or ReBAR hurts replay/prep cycles.
- **Dependencies:** Stacks directly with the other thread's `PS3_VM_LAZY` work (together dropping total private commit from ~3.7 GiB toward **~2.0–2.3 GiB**!).

---

#### `PERF-10`: Live-Measure Already-Implemented `GT5P_REFLECT_FACES` & Investigate W4 Endian Ping-Pong

- **Where:**
  - `src/gt5p_reflect.cpp`, `docs/progress-gt5.md` (2026-12-23: *"reflection cube over several frames never took effect: fixed (`GT5P_REFLECT_FACES`, still 6 by default) ... Speed and picture: not measured yet"*).
  - `src/gt5p_native_w4_vm.c:221-295` (`w4_unpack_*_avx2`), `src/gt5p_native_cull.c:115-225` (`nc_vtx_transform`), `src/gt5p_native_w4_pack.c`.
- **What is there now (VERIFIED):**
  1. **`GT5P_REFLECT_FACES` is already implemented and fixed (2026-12-23), yet still defaults to `6` because it was never measured after the flip-step bug fix!** GT5 redraws all 6 `256×256` reflection cube faces every single frame, each with its own scene walk (`gFKsE`), SPU jobs (W6/W4), and RSX draws. Drawing 2 or 3 faces per frame (already proven safe for RT via `GT5P_RT_SAVE=1`!) cuts 50–67% of reflection-cube PPU+SPU+RSX work across the entire pipeline (`gFKsE` + W6 + W4 + walker + replay).
  2. **W4 native VM endian ping-pong (`gt5p_native_w4_vm.c:221-295`):** `w4_unpack_*_avx2` processes 1 vertex/iteration in 128-bit XMM and byte-swaps unpacked float4s into big-endian in LS, only for `nc_vtx_transform` (`gt5p_native_cull.c:127`) and `op_21`/`op_2a` to load and byte-swap them back to little-endian, and `gt5p_native_w4_pack.c` to swap back to big-endian. NOTE: `native_carkeep` (kept cars, planned elsewhere) may bypass W4 altogether for steady-state cars, so only optimize W4 VM endianness/256-bit width if `native_carkeep` does not eliminate ≥75% of W4's 12–21 Mcycles/frame!
- **Proposed change:**
  - Run a 3-pair alternating Monza benchmark of `GT5P_REFLECT_FACES=2` and `3` vs `6` (RT off, `01.04` & `02.11`) and visually inspect car-body reflection lag in corners/tunnels; expose as a Quality/Performance setting or default if visually indistinguishable.
  - Defer W4 VM 256-bit/endian refactor until after `native_carkeep` results are measured.
- **Expected gain (HYPOTHESIS):**
  - `GT5P_REFLECT_FACES=2` or `3`: **5–12% reduction in `gFKsE` + W6 + walker + replay work** (based on reflection cube being 6 of ~9–10 scene passes per frame, albeit low-LOD).
- **Effort:** Very Low for `GT5P_REFLECT_FACES` (already coded; measurement + visual check only).
- **Risks:** Slight 1–2 frame temporal lag in car-paint reflections at high speed (acceptable with RT on; needs visual sign-off with RT off).
- **How to test & disprove:** 3 alternating Monza pairs + visual corner/tunnel shots on `01.04` and `02.11`. Disproved if FPS gain < 2% or reflection lag is distracting.
- **Dependencies:** W4 VM optimization depends on `native_carkeep` outcome.

---

### 3.2 Architecture Simplifications (`ARCH`)

---

#### `ARCH-01`: Split the 34,733-Line `rsx_d3d12_backend.c` Monolith into Focused Modules

- **Where:** `rtclean/libs/video/rsx_d3d12_backend.c` (**34,733 lines**, 1,408 functions/declarations in a single C translation unit).
- **What is there now (VERIFIED):**
  - One `.c` file combines D3D12 device/swapchain/VRR/live-resize, DXC/FXC compilation & disk shader cache & background PSO workers, vertex/index/GPU-fetch/persistent-cache upload, texture upload/pool/write-watch/replacement, offscreen RT & `rtcube` & `part_tex` & self-read management, `present-tables` worker, main draw replay loop, motion vectors, DLSS/FSR/FG hooks, SMAA, DXR ray tracing (via `#include`), DRED diagnostics, and ~50 legacy per-game debug probes.
  - Consequences:
    1. Every edit to any renderer feature recompiles 34.7k lines (slowest single compile unit in `ps3recomp_runtime`, ~15–30 s per build and multiplied across PGO gen + use + 104 + 211).
    2. Massive static-global namespace causes accidental cross-feature coupling (e.g., `BUG-02`: `s_fp_dyn_samp` silently depending on `s_interp_samp_heap` inside `rsx_fp_interp_backend.inc`!).
    3. Hard for both humans and AI agents to reason about state invariants (`D3D_SD_RESET`, `s_grave_lk`, `pre_excl`, `s_fif_bank`).
- **Proposed change:**
  - Split `rsx_d3d12_backend.c` along natural boundaries sharing an explicit `rsx_d3d12_internal.h` state struct (`D3D12Context`):
    1. `rsx_d3d12_device.c` — device, swapchain, VRR, live resolution, fences, DRED, deferred graveyard (`s_grave_lk` encapsulated!).
    2. `rsx_d3d12_shaders.c` — DXC/FXC, `spack`/`dxb`/disk cache, PSO lookup/build/workers, dynamic sampler/sRGB/unit rewrite.
    3. `rsx_d3d12_textures.c` — `vp_upload_tex_slot`, texture pool, write-watch, `srv_write`, persistent SRV cache, `rtcube`, `part_tex`.
    4. `rsx_d3d12_buffers.c` — `vp_vb`, `vp_ib`, `vp_cb`, `vp_fpcb`, `s_vraw`/`VPER`, `frame_copy_submit`.
    5. `rsx_d3d12_offrt.c` — `off_rt`, `zb`, self-read capture, screen/depth copy, readbacks.
    6. `rsx_d3d12_replay.c` — `present-tables` (`predraw_pass`) + `render_frame_body_inner`.
    7. `rsx_d3d12_post.c` — motion vectors, DLSS/FSR/FG glue, SMAA, DXR bridge, overlay.
- **Expected gain:** Faster incremental builds (5–8× faster edit-compile cycle on renderer work), explicit ownership of locks/state, and far lower bug rate. Zero runtime overhead (LTO / ThinLTO or `static inline` hot helpers keep identical codegen).
- **Effort:** Medium-High (3–5 days, pure mechanical refactor; do NOT mix with behavioral changes).
- **Risks:** Low if done strictly mechanically one subsystem at a time and verified with `scripts/test/release_gate.py` + offline replay bench.
- **Dependencies:** Best done right after `DEAD-04` (stripping dead switches/probes first shrinks the file by ~3,000–5,000 lines before splitting!).

---

#### `ARCH-02`: Decouple Tourline-5 Runtime Changes from the Monolithic 6.08 MB `ps3recomp-5244db9-local.patch`

- **Where:** `patches/ps3recomp-5244db9-local.patch` (**6,078,205 bytes**, ~140k+ diff lines), `patches/incremental/` (32 already-applied patches), `config/ps3recomp.json`, `scripts/setup_runtime.py`.
- **What is there now (VERIFIED):**
  - Every change to the runtime requires regenerating a single **6.08 MB unified diff** against upstream commit `5244db9`, staging new files with `git add -N`, dealing with CRLF vs LF (`core.autocrlf=false`, raw-byte Git Bash redirection), and re-verifying `setup_runtime.py --check`.
  - Meanwhile, `ps3recomp` is already effectively forked in practice (6 MB of local diff on top of `5244db9`, including entire subsystems: DXR, DLSS/FSR, SMAA, `rsx_async_prep`, `spu_coherency` stripes, `spu_wrch_inline`, `spurs_policy`, etc.).
- **Proposed change:**
  - Maintain a **git fork repository** (e.g., `mathewdouglas/ps3recomp-tourline5` or a submodule/pinned commit in `config/ps3recomp.json` pointing to a branch on the fork) instead of a 6 MB flat patch file. `setup_runtime.py` simply clones/fetches the pinned commit directly (zero `git apply` of a 6 MB patch, real git blame/history per runtime commit, trivial PR review, no CRLF patch corruption).
- **Expected gain:** Saves minutes on every runtime commit/release, enables normal `git log`/`git bisect` on runtime regressions (like `DXGI_ERROR_DEVICE_HUNG`!), and eliminates 6 MB of churn in every git commit of this repo.
- **Effort:** Low (1 day to push fork + update `config/ps3recomp.json` and `scripts/setup_runtime.py`).
- **Risks:** Very Low — completely reversible; keep `5244db9` as an ancestor commit in the fork for clean upstream cherry-picks.

---

#### `ARCH-03`: Unify Fragmented Material / Texture / SRV Caching Layers

- **Where:** `rtclean/libs/video/rsx_d3d12_backend.c:19777-19850, 27225-27545`, `rsx_fp_interp_backend.inc:370-395`.
- **What is there now (VERIFIED):**
  - Six overlapping mechanisms exist for texture/SRV caching:
    1. `s_srvc` (`RSX_SRV_CACHE`, draw-ordinal keyed, ON)
    2. `s_srv_mirror` (`RSX_SHADER_INTERP_SRV_MIRROR` + `RSX_SRV_MIRROR_COPY`, ON — 393k CPU descriptors!)
    3. `s_ssh` (`RSX_SRV_SHARE=1`, 1-entry previous-draw share, ON)
    4. `s_ssh_ring[16]` (`RSX_SMP_COMPACT=1` / `RSX_SRV_SUBSET=1`, OFF)
    5. `s_material_views_cache[512]` (`RSX_MATERIAL=3`, OFF)
    6. `patches/experiments/texture-state/tex_unit_memo.h` (`RSX_TEX_UNIT_MEMO`, unapplied)
  - Plus `s_scene[12288]` (`RSX_SCENE_LIST=3`, OFF) and `s_fpcb_dedup[2]` (`RSX_FP_CB_DEDUP=1`, OFF).
- **Proposed change:**
  - Replace all six with the clean 2-layer architecture from `PERF-08`: (a) per-unit memo (`RSX_TEX_UNIT_MEMO`) for texture/RT resolution, feeding (b) a persistent content-addressed SRV descriptor-table cache (with `s_srv_mirror` created lazily only if the FP interpreter runs). Remove `s_ssh_ring`, `s_material_views_cache`, `s_scene`, `RSX_FP_CB_DEDUP` (all OFF and tested with no gain in `progress-gt5.md` 2026-12-23).
- **Expected gain:** Removes ~800–1,200 lines of complex branching state in `predraw_pass` and `render_frame_body_inner`, lowers memory, and enables `PERF-08`.
- **Effort:** Medium (part of `PERF-08`).
- **Risks:** Low with check-mode verification.

---

#### `ARCH-04`: Enforce Cached Env-Var Reads & Eliminate Dynamic-Name `getenv_cache.h` Pitfall

- **Where:** `rtclean/include/ps3emu/getenv_cache.h`, `runtime/syscalls/sys_cond.c:139,151`, `runtime/syscalls/sys_event.c:457,558`, `runtime/ppu/ppu_sysprx.cpp:146,950`, `libs/filesystem/cellFs.c:169`, `libs/audio/cellAudio.c`.
- **What is there now (VERIFIED):**
  - `getenv_cache.h` uses macro-based per-call-site `static` caching — which silently breaks whenever a helper function passes a runtime `const char* name` (that exact bug broke **every `RSX_RT_*` switch in v0.8.0**, `progress-gt5.md` 2026-12-22!).
  - Meanwhile, several hot runtime files (`sys_cond.c`, `sys_event.c`, `ppu_sysprx.cpp`, `cellFs.c`) do not include `getenv_cache.h` at all and invoke slow CRT `getenv()` on every call.
- **Proposed change:**
  - In `getenv_cache.h`, add a compile-time `_Static_assert(__builtin_constant_p(name), ...)` (or `"" name ""` string-literal concat trick!) so passing a non-literal variable to cached `getenv()` is a **compile error**, never a silent bug.
  - Centralize hot runtime switch reads into one init-once config struct per module (`sys_cond_init`, `sys_event_init`, `sysprx_init`, `cellfs_init`) so hot paths read plain `static` ints/bools.
- **Expected gain:** Prevents a repeat of the v0.8.0 `RSX_RT_*` bug class and removes CRT env-lock overhead on hot syscalls and VFS path translations.
- **Effort:** Low (half day).
- **Risks:** Very Low.

---

#### `ARCH-05`: Consolidate Guest-Address Ownership & Split Giant Port UI/Input Files

- **Where:** `config/targets.json`, `src/gt5p_lod.cpp` (969 lines), `src/gt5p_mouse.cpp` (1,953 lines), `src/gt5p_settings_ui.cpp` (3,508 lines), `src/gt5p_settings.cpp` (1,493 lines).
- **What is there now (VERIFIED):**
  - Guest addresses are split between two paradigms: `config/targets.json` (static verified addresses) and runtime RTTI/PPC-pattern scanners in `gt5p_lod.cpp` (~200 lines of scanning the 32 MB guest image at startup) — while `gt5p_mouse.cpp` mixes both (`mouse_view` in `targets.json` + runtime probing). Note: `gt5p_lod.cpp`'s linear scans (`find_cstr`, `find_word`, `find_code`) scan up to 32 MB (`kImageLo..kImageHi`) multiple times sequentially on startup!
  - `gt5p_settings_ui.cpp` (3,508 lines) mixes GDI/D3D overlay rendering, menu schema/layout, input handling, and live engine callbacks in one file; `gt5p_mouse.cpp` (1,953 lines) mixes guest widget-tree introspection with Win32 cursor/wheel/focus state machines.
- **Proposed change:**
  - Cache or move `gt5p_lod.cpp` discovered addresses into `targets.json` (or run a single-pass scanner) to shave startup work and keep one source of truth.
  - Split `gt5p_settings_ui.cpp` into menu data/schema, overlay renderer, and action dispatchers when next touched.
- **Expected gain:** Cleaner code, faster startup (~50–150 ms saved from eliminating repeated 32 MB image scans), easier maintenance across `01.04` and `02.11`.
- **Effort:** Low-Medium.
- **Risks:** Low.

---

### 3.3 Old & Dead Code (`DEAD`)

*(See Section 4 for the complete itemized Removal List table with exact line counts, reference checks, and pre-removal checks.)*

- **`DEAD-01` — Unused RSX Backends Compiled into Every GT5 Build (~11,906 lines):**
  - **VERIFIED (`rtclean/CMakeLists.txt:29, 51`):** `file(GLOB_RECURSE HLE_SOURCES libs/*.c)` excludes only `rsx_vulkan_backend.c`. It **compiles and links** `rsx_live_draw.c` (**9,632 lines**, canersaka's live NV4097 engine — inert unless `RSX_LIVE_DRAW` is set), `rsx_draw_engine.c` (**1,636 lines**, macOS Metal dispatch engine — inert unless `PS3RECOMP_RSX_ENGINE=dispatch`), `rsx_null_backend.c` (**638 lines**), and `rsx_live_draw_config.c` (29 lines) into `ps3recomp_runtime.lib` and `gt5.exe`/`gt5_211.exe`!
  - Furthermore, `cellGcmSys.c:3059-3070` checks `rsx_live_draw_enabled()` and `rsx_draw_engine_enabled()` on the non-burst method path.
  - **Proposal:** Exclude `rsx_live_draw.c`, `rsx_draw_engine.c`, and `rsx_null_backend.c` from GT5 builds via a runtime CMake option (`PS3RECOMP_RSX_EXTRA_BACKENDS=OFF` when GT5 builds) and `#ifdef` out their hooks in `cellGcmSys.c`.
- **`DEAD-02` — Uncompiled Rejected Experiments & One-Shot M128 Profiler Suites in `src/` (~6,400 lines):**
  - **VERIFIED (cross-referenced against `CMakeLists.txt` and `AGENTS.md` "Tried and not kept"):**
    - `gt5p_native_w6.cpp` (2,471 L) + `gt5p_native_w6.h` (133 L) + `gt5p_native_w6_adapter.cpp` (126 L) — live native W6 rejected ("not proven safe").
    - `gt5p_cwake.cpp` (169 L) + `gt5p_cwake_core.h` (102 L) — completion wake rejected ("race clock lost, or no gain shown").
    - `gt5p_native_skin.c` (417 L) — rejected ("no gain in the game"; **KEEP** `gt5p_native_skin_kernel.h` which IS used by `gt5p_native_w4_geom.c`!).
    - One-shot M128 diagnostic suites (uncompiled in `CMakeLists.txt`, ~2,800 L total): `gt5p_jobwait*`, `gt5p_llprof*`, `gt5p_spinobs*`, `gt5p_walkacct*`, `gt5p_subhist*`, `gt5p_prio_screen*`, `gt5p_fkobs*`.
- **`DEAD-03` — Compiled-into-Production Dead / Rejected / Prologue-Only Code in `src/` (~5,050 lines):**
  - **VERIFIED in `CMakeLists.txt`:**
    - `gt5p_w4_pub_shadow.cpp` (392 L) + `gt5p_w4_pub_shadow_core.h` (629 L) + `gt5p_w4_drawrec*` (~799 L) + `gt5p_w4_ixcons*` (~400 L) + `gt5p_w4_reuse_probe.h` (212 L) = **~2,432 lines** compiled into prod (`GT5P_W4_IX` rejected).
    - `gt5p_allocwatch.cpp` (**986 lines**) — Prologue-only (`gt5p_allocwatch: false` on all GT5 targets, still compiled into `gt5.exe`!).
    - `gt5p_w6_fixture.cpp` + `.h` (**445 lines**) — fixture dumper for rejected native W6, still compiled into prod!
    - `gt5p_bbcount.cpp` (**270 lines**) — Prologue LZ-decoder infinite-loop debugger (`func_00956D20`, 0 refs in `src/` or `targets.json` — only referenced in `CMakeLists.txt`!).
    - `gt5p_ppu_native.cpp` (**174 lines**) — `GT5P_PPU_MEMMOVE` + `GT5P_NATIVE_FILL`, both in "Tried and not kept"!
    - `gt5p_label_wait.cpp` (**91 lines**) — `SPU_LABEL_WAIT`, in "Tried and not kept"!
    - `gt5p_done_watch.cpp` (**92 lines**) — one-shot debug hook for a solved `GT5P_CAR_GATE` race-start hang.
    - `gt5p_chainrec.cpp` + `gt5p_chainrec_core.h` (**920 lines**) — opt-in diagnostic recorder that forces 8 SPU hooks into `01.04` `wwsjob` (`PERF-07`). Should be gated behind a CMake diagnostic option, not compiled into shipping builds.
- **`DEAD-04` — Rejected Switches & Non-GT5 Debug Probes in Runtime Hot Paths (~2,500–4,000 lines):**
  - **VERIFIED via `Select-String` across `rtclean/libs/video/` and `runtime/`:**
    - Rejected D3D12/GCM switches still sitting in hot code (`AGENTS.md` "Tried and not kept" + `progress-gt5.md` 2026-12-23): `RSX_VP_REUSE`, `RSX_VRAW_BATCH`, `RSX_VCB_RANGE`, `RSX_VTXCACHE_WRITE_WATCH`, `GCM_2D_DRAIN_EFFECTS`, `RSX_ZETA_IMPORT`, `RSX_SHADER_TIER`, `RSX_MV_KEEP_BLEND`, `RSX_MATERIAL`, `RSX_PREP_DELTA` (evaluate whether to enable `=3` or drop!), `RSX_SCENE_LIST`, `RSX_FP_CB_DEDUP`, `RSX_SMP_COMPACT`, `RSX_DRAW_SAMPLERS`.
    - Non-GT5 per-game debug probes on hot loops: Rubber Ducky (`s_duck_raw`, `TEX_OFF_BIAS`, `TEX_REMAP`, `TEX_SRCDBG`), YDKJ (`YDKJ_Q23STACK` in `sys_event.c:457`), LBP/GH3/flOw/wave diagnostics (`DRAWARGS`, `RT_REBIND`, `FPK_DBG`, `FPK_FP`, `TEXRACE_FP`, `GCM_VAL_WATCH`, `GCM_SUBCH_GATE`, `RSX_LIVE_FEED_DBG`).
- **`DEAD-05` — 32 Already-Merged Incremental Patches (`patches/incremental/`, ~930 KB) & Superseded Experiments:**
  - **VERIFIED:** `AGENTS.md` notes `patches/incremental/` holds 32 single patches *already merged* into `patches/ps3recomp-5244db9-local.patch` (never applied by any script). Once `ARCH-02` (or git history) preserves them, they can be deleted. Similarly, `patches/experiments/prio-screen`, `spu-gate`, `spu-ls-direct`, `race-pipelines-dec-wait`, `lockline-prof` are superseded/rejected experiments (keep `texture-state` until `PERF-08` lands).
- **`DEAD-06` — Prologue Targets Default & Stale Scripts (`scripts/diag/` 132 files, `scripts/test/` 308 files):**
  - **VERIFIED (`CMakeLists.txt:44`):** `set(GT5P_TARGET "NPUA80075" ...)` still defaults to GT5 Prologue instead of `BCUS98114-v104`!
  - `scripts/diag/` has **132 files** and `scripts/test/` has **308 files**, including dozens of tests/harnesses for rejected features (`native_w6*.py`, `native_skin.py`, `rsx_vp_reuse.py`, `rsx_vraw_batch.py`, `vertex_write_watch.*`, `ppu_memmove.py`, `spu_regpromo.*`, `w6_reentry.py`, `prio_screen.py`, `walkacct*`, `subhist*`, `spinobs.py`, `prologue_ports.py`, `bbcount.py`, `instrument_alloc.py`). Archiving or deleting tests for removed code prevents bit-rot and confusion.

---

### 3.4 Likely Bugs & Risks (`BUG`)

---

#### `BUG-01`: Out-of-Bounds `CopyTextureRegion` (`2×2` into `1×1` Mip 9) in `rtcube_get`/`rtcube_refresh` at `RSX_REFLECTION_SCALE=2` — Strong Lead on `DXGI_ERROR_DEVICE_HUNG`

- **Where:** `rtclean/libs/video/rsx_d3d12_backend.c`: `rtcube_get()` (L20323–20403) and `rtcube_refresh()` (L20422–20478).
- **What is there now (VERIFIED):**
  1. In `rtcube_get()` (L20329–20330):
     ```c
     const u32 rows0 = r0->ls ? r0->gh : r0->h;
     while (mips > 1 && rtcube_rows(h, mips) > rows0) mips--;
     ```
     Unlike `rsx_part_tex.h:40-41`, `rtcube_get()` **NEVER clamps `mips` to `floor(log2(w)) + 1`** (the maximum valid mip count for a `w×w` guest texture)!
  2. For a `256×256` reflection cube packed in a `256×512` face target (`rows0 = 512`), if the guest passes `mips = 10` (PS3 `TEXTURE_FORMAT` has a 4-bit mip count up to 13):
     - `rtcube_rows(256, 10) = 256 + 128 + 64 + 32 + 16 + 8 + 4 + 2 + 1 + 1 = 512 <= 512` -> **`mips` stays `10`!**
  3. At `RSX_REFLECTION_SCALE=1` (`k = 1`, `td.Width = 256`, `td.Height = 256`, `td.MipLevels = 10`):
     - `CreateCommittedResource()` **fails cleanly with `E_INVALIDARG`** (a `256×256` texture has at most 9 mip levels!), so `rtcube_get()` returns `-1` and `rtcube_refresh()` never executes.
  4. At **`RSX_REFLECTION_SCALE=2` (`k = 2`, default on ≥5 GB VRAM GPUs!):**
     - `td.Width = 512`, `td.Height = 512`, `td.MipLevels = 10` — **`CreateCommittedResource()` SUCCEEDS!** (Mip 9 of a `512×512` texture is `1×1`.)
     - Then `rtcube_refresh()` (L20464) runs `for (u32 l = 0; l < c->mips; l++)`:
       ```c
       const u32 d = ((c->w >> l) ? (c->w >> l) : 1u) * c->k;
       if (y + d > r->h) break;
       D3D12_BOX box = { 0, y, 0, d, y + d, 1 };
       CopyTextureRegion(cl, &dst /* subresource l + f*mips */, 0, 0, 0, &src, &box);
       ```
     - At **`l = 9`**, `c->w >> 9 == 0`, so `d = 1u * 2 = 2`! And `y = 2 * 511 = 1022`, `y + d = 1024 <= r->h` (`1024`)!
     - **`CopyTextureRegion` copies a `2×2` source box into a `1×1` destination mip subresource!**
     - In D3D12, an out-of-bounds `CopyTextureRegion` is undefined behavior / GPU page fault (`DXGI_ERROR_DEVICE_HUNG`).
- **Connection to open `DXGI_ERROR_DEVICE_HUNG` (HYPOTHESIS):**
  - **MEASURED (`docs/progress-gt5.md`, 2026-12-25 & 2026-12-26):** On `02.11` car list, `RSX_REFLECTION_SCALE=1` survived 3/3 runs while `RSX_REFLECTION_SCALE=2` hung; and on `01.04` (2026-12-26), `DXGI_ERROR_DEVICE_HUNG` occurred at a race start with RT off and `fif` overlap = 0 (where `RSX_REFLECTION_SCALE=2` IS active!).
  - **Caveat / falsification check:** Whether GT5 actually passes `mips = 10` on any cube bind (or only `<= 9`) must be checked in a log / debug-layer run; regardless, the missing mip clamp and `d = 2` overflow are **100% verified bugs in code** and should be fixed immediately.
- **Proposed change:**
  1. In `rtcube_get()`, compute `u32 max_mips = 1; for (u32 s = w; s > 1; s >>= 1) max_mips++;` and clamp `if (mips > max_mips) mips = max_mips;` before the `rtcube_rows` loop.
  2. In `rtcube_refresh()`, clamp `d` to the actual destination mip extent `const u32 dst_d = (c->w * c->k) >> l ? (c->w * c->k) >> l : 1u; const u32 d = raw_d < dst_d ? raw_d : dst_d;` (or `dst_d` directly since `mips <= log2(w) + 1` guarantees `(c->w >> l) * c->k == (c->w * c->k) >> l`).
  3. Add an env guard `RSX_RTCUBE_MIP_CLAMP=1` (`=0` restores old behavior) and log once if a guest `mips > max_mips` is clamped.
- **Effort:** Very Low (10 minutes).
- **Risks:** Very Low (pure bounds fix; valid `mips <= log2(w) + 1` are untouched).
- **How to test & disprove:** Run with D3D12 debug layer (`RSX_D3D_DEBUG=1`) on `02.11` car list and `01.04` race start at `RSX_REFLECTION_SCALE=2`, and check if the clamp log fires.

---

#### `BUG-02`: Hidden Coupling Between `RSX_SHADER_INTERP` and `RSX_FP_DYN_SAMPLERS` + Unlocked `off_rt_release_deferred`

- **Where:**
  - `rtclean/libs/video/rsx_d3d12_backend.c:3916-3954` (`s_fp_dyn_samp` init), `L18565-18612` (`off_rt_defer_release` / `off_rt_release_deferred`).
  - `rtclean/libs/video/rsx_fp_interp_backend.inc:397` (`fp_interp_make_root_sig`).
- **What is there now (VERIFIED):**
  1. **`RSX_SHADER_INTERP=0` silently disables `RSX_FP_DYN_SAMPLERS=2`!**
     - `s_fp_dyn_samp` relies on `s_interp_samp_heap`, which is created ONLY inside `fp_interp_make_root_sig()`. Line 397 of `rsx_fp_interp_backend.inc` returns immediately if `!fp_interp_cfg()` (`RSX_SHADER_INTERP=0`), leaving `heap == NULL`, which silently forces `s_fp_dyn_samp = 0` at `rsx_d3d12_backend.c:3928`!
     - **Why this matters for the `02.11` car-list `DXGI_ERROR_DEVICE_HUNG` investigation:** In `progress-gt5.md` (2026-12-25), BOTH `RSX_SHADER_INTERP=0` and `RSX_FP_DYN_SAMPLERS=0` survived the hang. Those were **not two independent findings** — both disabled `s_fp_dyn_samp` (`rsx_dsamp[rsx_dsmp(u)]` dynamic sampler indexing in `space2`)! If a future test turns off `RSX_SHADER_INTERP` expecting only the interpreter to change, it silently changes every compiled pixel shader's root signature and sampler indexing too.
  2. **Unlocked `off_rt_release_deferred()` (`L18604-18612`):**
     - `off_rt_defer_release()` acquires `s_grave_lk` specifically because both `present-tables` and the draw loop retire resources. `off_rt_release_deferred()` iterates and clears `s_off_rt_graveb[bk]` **without acquiring `s_grave_lk`** (currently safe only by ordering with `pre_join()`, fragile under future edits or live resolution switches).
- **Proposed change:**
  1. Create the 16×7-bank sampler heap independently of `fp_interp_cfg()` (in `rsx_d3d12_init`) so `RSX_SHADER_INTERP=0` and `RSX_FP_DYN_SAMPLERS` are truly orthogonal.
  2. Acquire `s_grave_lk` in `off_rt_release_deferred()` (swap out the array under lock, release COM pointers outside the lock).
  3. **Further `DEVICE_HUNG` diagnostic step (HYPOTHESIS):** Since `RSX_FP_DYN_SAMPLERS=0` avoided the `02.11` `05DF3B01` car-list hang, run a single `RSX_D3D_DEBUG=1 RSX_DRED=1` capture of `02.11` car list with `RSX_FP_DYN_SAMPLERS=2` and `RSX_REFLECTION_SCALE=2` (both before and after `BUG-01`'s fix) and inspect whether DXC `ps_6_0` `rsx_dsamp[rsx_dsmp(u)]` on driver 610.88 triggers a validation error or GPU hang inside divergent control flow of `05DF3B01`.
- **Effort:** Low (1–2 hours).
- **Risks:** Very Low.

---

#### `BUG-03`: Non-Atomic In-Place Save Writes in `cellSaveData.c` (Career Save Corruption Risk)

- **Where:** `rtclean/libs/system/cellSaveData.c:595, 1062, 1140-1142, 1187`.
- **What is there now (VERIFIED; also noted as open in `progress-gt5.md` 2026-12-23):**
  - `cellSaveData.c` opens player career save files and `PARAM.SFO` directly with `fopen(file_path, "wb")` and writes in place. If the game crashes (e.g., from a GPU hang or OOM) or the PC loses power mid-save, the save file is truncated to 0 bytes or half-written. While the launcher (`save_backups.h`) backs up saves on launch, any session's progress can still be lost on a mid-save crash.
- **Proposed change:**
  - Write to `<file_path>.pt5tmp`, call `fflush(fp)` + `_commit(_fileno(fp))` (or `FlushFileBuffers`), `fclose(fp)`, then atomically replace via `MoveFileExA(tmp, file_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. Gate with `PS3_SAVEDATA_ATOMIC=1` (`=0` restores in-place writes).
- **Effort:** Low (2 hours + extend `scripts/test/savedata_split.py`).
- **Risks:** Very Low; handles both `01.04` and `02.11`.

---

#### `BUG-04`: Unbounded Win32 Kernel Semaphore Handle Leak in `sys_lwmutex`

- **Where:** `rtclean/runtime/ppu/ppu_sysprx.cpp:259` (`lwm_sem`), `L427-490` (`sys_lwmutex_lock`).
- **What is there now (VERIFIED):**
  - Under the default `PS3_LWM_FUTEX=1`, `sys_lwmutex_lock` uses `WaitOnAddress` / `WakeByAddressSingle` and never uses Win32 Semaphores — **yet `sys_lwmutex_lock` STILL calls `lwm_sem()` on line 430**, which calls `CreateSemaphoreA(NULL, 0, 1, NULL)` for every slot in `g_lwm[65536]` and never closes them until process exit (up to 65,536 leaked kernel objects!).
- **Proposed change:**
  - Only allocate the Win32 `HANDLE` inside `lwm_sem()` when `PS3_LWM_FUTEX=0`, and close it cleanly in `sys_lwmutex_destroy`. (Pairs naturally with the single-lookup `LwmSlot*` refactor in `PERF-05`.)
- **Effort:** Very Low (30 minutes).
- **Risks:** Very Low.

---

#### `BUG-05`: Redundant Full-Frame `vp_fpcb` GPU Copy & Concurrent CPU Write Window in `replay_split_submit()`

- **Where:** `rtclean/libs/video/rsx_d3d12_backend.c:2192-2209` (`replay_split_submit`).
- **What is there now (VERIFIED):**
  - When `RSX_REPLAY_SPLIT` triggers at draw `split_at`, `replay_split_submit()` copies the **entire** `vp_fpcb` range `0..FR->draw_count` from upload heap to `s_fpcb_gpu` on `s_copy_list3` **while `present-tables` is still asynchronously writing `fpcb_writable_ts(dr)` for draws `split_at..FR->draw_count`**!
  - Currently benign only because Part 1 only executes draws `0..split_at - 1` and `frame_copy_submit()` copies `vp_fpcb` a second time before Part 2 runs — meaning it wastes ~14 MiB of GPU copy bandwidth per frame AND creates an official D3D12 data-race hazard if the split-copy order ever changes.
- **Proposed change:**
  - Copy only `0..split_at` in `replay_split_submit()`, and only `split_at..FR->draw_count` in the second copy.
- **Effort:** Very Low (30 minutes).
- **Risks:** Very Low.

---

#### `BUG-06`: Uncached CRT `getenv()` Calls Across Concurrent Threads

- **Where:** `runtime/syscalls/sys_cond.c:139,151`, `runtime/syscalls/sys_event.c:457,558`, `runtime/ppu/ppu_sysprx.cpp:146,950`, `libs/filesystem/cellFs.c:169`.
- **What is there now (VERIFIED):**
  - Calling raw CRT `getenv()` from multiple guest/runtime threads (`gFKsE`, `9qstY`, audio, loader threads) contends on the UCRT environment lock and returns pointers into a mutable buffer (unsafe if anything calls `_putenv` at runtime).
- **Proposed change:** Cache once at module init (same fix as `PERF-05` / `ARCH-04`).
- **Effort:** Very Low.

---

### 3.5 Tooling, Build, Release & Launcher (`MISC`)

---

#### `MISC-01`: Speed Up Clean Release Builds (`release.py` / `clean_build.py`)

- **Where:** `scripts/release/release.py:195-330`, `scripts/release/clean_build.py:160-240`.
- **What is there now (VERIFIED):**
  1. **Missing pre-lift `ppu_hle_nids.cpp` check:** As recorded on 2026-12-26 (v0.8.5 release), a stale `src/gen/ppu_hle_nids.cpp` was only caught *after* 6 minutes of lifting. Checking `gen_hle_nids.py --check` before `prepare` fails in 1 second.
  2. **Duplicate third-party downloads:** `prepare-104` and `prepare-211` both independently download DXC, FidelityFX, SMAA, FFmpeg, and SDL2 from the internet into `rc-104/src/third_party` and `rc-211/src/third_party` on every release. Caching pinned downloads by SHA-256 in `<out>/downloads-cache/` avoids redundant network traffic and flakiness.
  3. **Duplicate `ps3recomp_runtime` compilation:** `build-211` and `build-104` (and `gen-104`/`gen-211`) run sequentially and recompile the entire `ps3recomp_runtime` (including 34.7k-line `rsx_d3d12_backend.c` and 9.6k-line `rsx_live_draw.c`!) four separate times per release without sharing a clean release `ccache` directory (even though `get_ccache.py` already exists!). Note: `ps3recomp_runtime` has identical sources between `01.04` and `02.11` (only PGO profiles differ for final builds).
- **Proposed change:**
  - Add a 1-second `gen_hle_nids.py` drift check in `s_commit` (or start of `prepare`).
  - Share a hash-verified download cache across `rc-104` and `rc-211`.
  - Exclude unused RSX backends (`DEAD-01`), cutting ~12k lines from every runtime compile × 4 builds per release.
- **Expected gain:** Saves ~5–10 minutes per release and eliminates 6-minute wasted lifts on NID drift.
- **Effort:** Low (half day).
- **Risks:** Very Low (preserves clean-build reproducibility completely since cached downloads are SHA-256 verified).

---

#### `MISC-02`: Fix Two Already-Failing Offline Tests & Add a Fast Smoke Suite

- **Where:** `scripts/test/issue_103_headless_pkg.py`, `scripts/test/recomplauncher_manifest.py`, `scripts/test/` (308 files).
- **What is there now (VERIFIED via `progress-gt5.md` 2026-12-23 + folder audit):**
  - `issue_103_headless_pkg.py` fails because it compiles with C++17 while `launcher/crash_report.h` requires C++20.
  - `recomplauncher_manifest.py` fails on `"ray_tracing: lines added"`.
  - With 308 files in `scripts/test/`, there is no single fast offline test runner script that runs the core unit tests (`native_cull`, `native_w4_vm`, `native_audio`, `ppu_opt_check`, `rt_shaders`, `rsx_async_prep`, `syncwait`, `spu_coh_*`, `modern_controls`, `launcher_*`) in one command.
- **Proposed change:** Fix both tests and add `scripts/test/run_offline_smoke.py` covering core non-game tests.
- **Effort:** Low (2–3 hours).

---

#### `MISC-03`: Speed Up Cold First-Run Disc Shader Precompilation (`gt5p_disc_shaders.cpp`)

- **Where:** `src/gt5p_disc_shaders.cpp:490-650`.
- **What is there now (VERIFIED):**
  - Cold RT shader build takes **~17 minutes** (`progress-gt5.md` 2026-12-23: 27,875 programs).
  - In `read_disc()` (`gt5p_disc_shaders.cpp:540-630`), every compressed `GT.VOL` entry (several GB of models/tracks) is inflated using single-header **`stbi__do_zlib` (`stb_image`)**, which is ~3–5× slower than `libdeflate` / `zlib-ng` / `miniz` with SIMD.
  - Also, `UpdateIndex::init` (`L504-514`) runs 65,536 stream-cipher setups sequentially on 1 thread whenever an update folder is present.
  - Most of the 17 minutes is DXC compiling 27,875 HLSL pixel shaders (at `-O3` by default in `shader_compile_dxc_text` L6776 when `fp_flags == 0`!). Testing whether `-O1` or `-O2` for rarely-drawn/menu shaders (or checking GPU frame time at `-O2` vs `-O3` across all shaders) could cut cold shader compilation time by **30–50%** with negligible GPU impact (worth measuring!).
- **Proposed change:**
  1. Measure GPU frame time & cold compile time of DXC `-O2` vs `-O3` (`RSX_FP_OPT=2` already exists!). If GPU time is identical within noise, defaulting `RSX_FP_OPT=2` could save several minutes on every player's first start.
  2. Replace `stbi__do_zlib` with `libdeflate` (MIT) if disc-scan phase is >15 s of the cold pass.
- **Expected gain (HYPOTHESIS):** 3–8 minutes saved on cold first-run shader build (player UX win).
- **Effort:** Low (1 hour to test `RSX_FP_OPT=2` in an A/B + GPU-time check).

---

#### `MISC-04`: Launcher Persistent File-Hash Memo (`launcher/launcher.cpp`)

- **Where:** `launcher/launcher.cpp:122-160` (`hash()` / `hash_file()`).
- **What is there now (VERIFIED):**
  - `launcher.cpp` already memoizes SHA-256 within one launcher run (`PT5_HASH_MEMO`), saving repeated reads of ~1.4 GB during one launch.
  - However, on **every** cold launch of `tourline5.exe`, it still hashes `gt5.exe` (~150 MB) + `gt5_211.exe` (~150 MB) + `EMAIN.ELF`s from disk via `BCryptHashData` in 64 KB chunks (`block(65536)` — using a 1 MB buffer also improves sequential read throughput on HDDs).
- **Proposed change:** Increase `block` to 1 MiB, and optionally persist `(path, size, mtime) -> sha256` in `<data>/launcher-hash-cache.txt` (still re-hashing on any size/mtime change or when the user runs `Verify game files.cmd`, gated by `PT5_HASH_PERSIST=1`).
- **Expected gain:** Saves ~0.5–2 s on every launch (especially on HDDs / low-end SSDs).
- **Effort:** Low.

---

## 4. Removal List

All items below were verified via `CMakeLists.txt`, `config/targets.json`, `AGENTS.md`, and cross-file grep across `src/`, `scripts/`, `config/`, and `rtclean/`.

| Category | File / Function / Switch | Approx. Lines | Evidence Unused / Superseded | Pre-Removal Check |
| --- | --- | ---: | --- | --- |
| Unused RSX backend | `rtclean/libs/video/rsx_live_draw.c` + `rsx_live_draw_config.c` (`RSX_LIVE_DRAW`) | ~9,661 | Compiled via `GLOB_RECURSE` (`rtclean/CMakeLists.txt:29`); inert unless `RSX_LIVE_DRAW` is set; GT5 uses `rsx_d3d12_backend.c` exclusively | Gate via CMake option `PS3RECOMP_RSX_EXTRA_BACKENDS=OFF` so upstream `ps3recomp` titles aren't broken; `#ifdef` 3 hooks in `cellGcmSys.c` |
| Unused RSX backend | `rtclean/libs/video/rsx_draw_engine.c` + `rsx_null_backend.c` | ~2,274 | Compiled via `GLOB_RECURSE`; macOS Metal / null backends never used in Windows GT5 | Same CMake option as above |
| Uncompiled rejected W6 | `src/gt5p_native_w6.cpp`, `gt5p_native_w6.h`, `gt5p_native_w6_adapter.cpp` | ~2,730 | Not in `CMakeLists.txt`; rejected in `AGENTS.md` ("live native W6: not proven safe") | Confirm no active branch needs it; also remove `scripts/test/native_w6*.py` (8 files) |
| Compiled rejected W4 | `src/gt5p_w4_pub_shadow.cpp`, `gt5p_w4_pub_shadow_core.h`, `gt5p_w4_drawrec*`, `gt5p_w4_ixcons*`, `gt5p_w4_reuse_probe.h` | ~2,432 | `GT5P_W4_IX` rejected in `AGENTS.md`; 8 SPU hooks on `01.04` do nothing when env unset | Remove from `CMakeLists.txt`, `main.cpp`, `gt5p_native_w4_vm.c`, `config/targets.json` `spu_native_hooks`, and re-lift `01.04` |
| Compiled Prologue-only | `src/gt5p_allocwatch.cpp` + `scripts/instrument_alloc.py` | ~1,111 | `gt5p_allocwatch: false` on all GT5 targets in `targets.json`; Prologue bring-up tool | Verify `main.cpp` guard `#ifdef GT5P_ALLOCWATCH` and remove from `CMakeLists.txt` |
| Compiled rejected W6 fixture | `src/gt5p_w6_fixture.cpp`, `gt5p_w6_fixture.h` | ~445 | Fixture capture for rejected `gt5p_native_w6`; only referenced by `gt5p_chainrec.cpp` | Remove alongside `gt5p_native_w6` and guard/remove `chainrec` ref |
| Uncompiled rejected skin | `src/gt5p_native_skin.c` (+ 18 `gt5p_skin_*` hooks in `targets.json`) | ~417 | Not in `CMakeLists.txt`; `GT5P_NATIVE_SKIN` rejected in `AGENTS.md` | **KEEP `gt5p_native_skin_kernel.h`** (used by `gt5p_native_w4_geom.c`!); remove 18 hooks from `targets.json` |
| Uncompiled rejected cwake | `src/gt5p_cwake.cpp`, `gt5p_cwake_core.h` | ~271 | Not in `CMakeLists.txt`; `GT5P_CWAKE` rejected in `AGENTS.md` | Remove `#ifdef` hook in `gt5p_spin.cpp` and `cwake` scripts |
| Compiled Prologue debugger | `src/gt5p_bbcount.cpp` + `scripts/bbcount.py` | ~318 | 0 refs in `src/` or `targets.json` (only in `CMakeLists.txt`); Prologue LZ-loop debug | Remove from `CMakeLists.txt` |
| Compiled rejected PPU | `src/gt5p_ppu_native.cpp` (`GT5P_PPU_MEMMOVE`, `GT5P_NATIVE_FILL`) | ~174 | Both switches listed in `AGENTS.md` "Tried and not kept" | Remove from `CMakeLists.txt`, `ppu_native_patch.py`, `targets.json` |
| Compiled rejected SPU | `src/gt5p_label_wait.cpp` (`SPU_LABEL_WAIT`) | ~91 | Listed in `AGENTS.md` "Tried and not kept"; hook `0x4600` in `01.04` `targets.json` | Remove from `CMakeLists.txt` and `targets.json` |
| Compiled one-shot diag | `src/gt5p_done_watch.cpp` (`GT5P_DONE_WATCH`) | ~92 | Debug hook for solved `GT5P_CAR_GATE` race-start hang | Remove from `CMakeLists.txt` and `targets.json` `ppu_native_hooks` |
| Diagnostic-only recorder | `src/gt5p_chainrec.cpp`, `gt5p_chainrec_core.h` (+ 8 `wwsjob` hooks) | ~920 | Opt-in causal trace; adds 8 hot SPU hooks to `01.04` `wwsjob` | Gate behind `-DGT5P_CHAIN_REC=OFF` (or remove if `gt5p_framerec` suffices) |
| Uncompiled M128 diag suites | `src/gt5p_jobwait*`, `gt5p_llprof*`, `gt5p_spinobs*`, `gt5p_walkacct*`, `gt5p_subhist*`, `gt5p_prio_screen*`, `gt5p_fkobs*` | ~2,800 | Not in `CMakeLists.txt`; historical M128 diagnosis harnesses (`docs/diagnosis-m128.md`) | Confirm no active scripts invoke them before removing alongside their `scripts/test/` harnesses |
| Rejected D3D12/GCM switches | `RSX_VP_REUSE`, `RSX_VRAW_BATCH`, `RSX_VCB_RANGE`, `RSX_VTXCACHE_WRITE_WATCH`, `GCM_2D_DRAIN_EFFECTS`, `RSX_ZETA_IMPORT`, `RSX_SHADER_TIER`, `RSX_MV_KEEP_BLEND`, `RSX_MATERIAL`, `RSX_SCENE_LIST`, `RSX_FP_CB_DEDUP`, `RSX_SMP_COMPACT`, `RSX_DRAW_SAMPLERS` | ~1,800–2,500 | All OFF by default and rejected in `AGENTS.md` "Tried and not kept" or `progress-gt5.md` 2026-12-23 | Check `scripts/test/` for unit tests targeting these switches (`rsx_vp_reuse.py`, `rsx_vraw_batch.py`, `vertex_write_watch.py`, etc.) and remove together |
| Multi-game debug probes | Rubber Ducky (`s_duck_raw`, `TEX_OFF_BIAS`, `TEX_REMAP`, `TEX_SRCDBG`), `YDKJ_Q23STACK`, `DRAWARGS`, `RT_REBIND`, `FPK_DBG`, `TEXRACE_FP`, `GCM_VAL_WATCH`, `GCM_SUBCH_GATE` | ~1,000–1,500 | Diagnostic bring-up code from other `ps3recomp` games sitting in GT5 hot loops | If keeping shared runtime with upstream, wrap in `#ifdef PS3RECOMP_BRINGUP_DIAG` (OFF for GT5) |
| Merged incremental patches | `patches/incremental/*.patch` (32 files, ~930 KB) | ~25,000 | `AGENTS.md`: *"holds single changes that are already in the main patch"* | Confirm git history holds them; remove folder |
| Superseded experiment patches | `patches/experiments/{prio-screen,spu-gate,spu-ls-direct,race-pipelines-dec-wait,lockline-prof}` | ~2,500 | Rejected in `AGENTS.md` / `progress-gt5.md` | Keep `patches/experiments/texture-state/` until `PERF-08` lands |
| Default target in CMake | `CMakeLists.txt:44` (`NPUA80075` Prologue default) | 1 | `AGENTS.md`: Prologue targets are reference-only; `BCUS98114-v104` is the default | Change default to `BCUS98114-v104`; check CI/scripts that rely on explicit `-DGT5P_TARGET` |

---

## 5. Looked At and Rejected (Disproved During Review)

These ideas were investigated in the code and **dropped** so future threads do not waste time on them:

1. **Suspected lost `SPU_EVENT_LR` in `spu_coh_event_ack(ctx, 0x2)` (`spu_coherency.c:411-430`):** Initially looked like clearing `s_coh_used[i].m` could drop a concurrent invalidation. **Disproved:** verified `lock_stripes(m)` is held around the clear and check, so concurrent invalidators serialize properly.
2. **Suspected missing `s_interp_samp_heap` restore after DXR / DLSS / SMAA (`rsx_rt_dxr.h`, `rsx_rt_stage1.h`, `rsx_d3d12_backend.c`):** Suspected one of these compute/post passes forgot to rebind the 2-heap `{srv_heap, s_interp_samp_heap}` pair, causing `DXGI_ERROR_DEVICE_HUNG` with `RSX_FP_DYN_SAMPLERS=2`. **Disproved:** verified `rsx_rt_dxr.h:3922`, `rsx_rt_stage1.h:907`, `dlss_eval_frame:21704`, and `smaa_pass:22114` all call `rsx_set_desc_heaps(cl)` on exit; line `29362` (`SetDescriptorHeaps(1, ...)`) is only on the legacy non-VP path prior to the VP loop; and `want_sig != last_sig` at `L30165` properly invokes `D3D_SD_RESET()`.
3. **Suspected `ps3_msf("sys:%u", ...)` formatting strings unconditionally on every syscall/HLE (`ppu_loader.cpp:3592`, `ppu_hle.cpp:772`):** `milestone.h:57` warns that `ps3_msf` formats before checking known keys. **Disproved:** verified `runtime/milestone.c:172` checks `if (!ms_enabled()) return;` BEFORE `vsnprintf`. Cost when disabled is only one function call + relaxed atomic load (minor, though still worth inlining the `g_enabled` check in the header).
4. **Suspected `s_pre.al` / `s_copy_list3` / `vgpu_finish` multi-stream offset rebase bug:** Audited the vertex-range rebase math (`vb = vmin`, `q->off + vb*S - P->src_lo`). **Disproved:** arithmetic is exact.
5. **Suspected `cellAudio.c` host mixing thread caused the "6% (13 Mcycles/frame) audio" CPU bucket:** Read `rtclean/libs/audio/cellAudio.c` in full. **Disproved:** the host WASAPI mixing thread runs only once per 5.33 ms (187.5 Hz, ~256×8 floats/block) — negligible CPU. The 13 Mcycles/frame audio cost is in the **guest PPU/SPU audio threads & codecs**, not `cellAudio.c` (so it benefits from `PERF-03` SPU AVX2 and `PERF-05` PPU FP fast-path).
6. **Suspected `RSX_PREP_DELTA=3` / `RSX_MATERIAL=3` / `RSX_SCENE_LIST=3` were simply forgotten off by default:** Checked `docs/progress-gt5.md` (2026-12-23). **Disproved:** they were explicitly A/B tested on Monza (3 pairs: `-0.9`, `+0.2`, `+2.6` FPS, replay `-0.15 ms`) and left off because whole-table caching hits only ~33% of Monza draws. That is why `PERF-08` proposes **per-unit memo + persistent content-addressed SRV tables** instead of flipping those switches on.

---

## 6. Coverage Log

| Area / Folder | Status | Files Read in Full | Files Sampled / Audited | Not Read |
| --- | --- | --- | --- | --- |
| Root & Config | Full | `AGENTS.md`, `ROADMAP.md`, `CMakeLists.txt`, `config/targets.json` | — | `CHANGELOG.md`, `config/pt5-player.json`, `config/extra_seeds_*.json` |
| `docs/` | Sampled | `spu-codegen.md`, `dma-fastpaths.md`, `scene-pipeline.md` | `progress-gt5.md` (L1–850, L1150–1350 + targeted greps), full dir listing (73 docs) | Historical release notes, older Prologue docs, feature plans |
| `src/` | Broad + Full Audit | `main.cpp`, `gt5p_present.cpp`, `gt5p_native_scene.c`, `gt5p_ppu_native.cpp`, `gt5p_spin.cpp`, `gt5p_syncwait.cpp`, `gt5p_car_gate.cpp`, `gt5p_early_geometry.cpp`, `gt5p_audio_native.cpp`, `gt5p_spu_native.c`, `gt5p_native_w4_pack.c`, `gt5p_rt_save.cpp`, `gt5p_done_watch.cpp` | `gt5p_native_w4_vm.c` (L1–500), `gt5p_native_cull.c` (L1–400), `gt5p_disc_shaders.cpp` (L1–900), `gt5p_lod.cpp` (L1–220), `gt5p_bbcount.cpp` (L1–100), `gt5p_chainrec.cpp` (L1–100); automated `CMakeLists.txt` + xref audit of **all** `src/` files | `gt5p_settings.cpp`, `gt5p_settings_ui.cpp`, `gt5p_mouse.cpp`, `gt5p_glyphs.cpp`, `gt5p_achievements.cpp`, `gt5p_fpshud.cpp`, `pt5_upscale_*.cpp`, `gt5p_garage_repair.cpp`, `gt5p_debug_export.cpp`, `gt5p_native_eiger.c`, `gt5p_native_mixer.c`, `gt5p_native_eq.c` |
| `launcher/` | Sampled | — | `launcher.cpp` (L1–250) + full dir & line-count inventory | `mods.h`, `save_backups.h`, `crash_report.h`, `disc_check.h`, `storage*.h`, `update_check.h` |
| `scripts/` | Broad | `ppu_opt.py`, `spu_pm_chain.py`, `release/clean_build.py`, `release/release.py` | `spu_w6_merge.py` (L1–300); full inventory of `scripts/`, `scripts/diag/` (132), `scripts/test/` (308), `scripts/release/`, `scripts/pgo/` | Individual diag/test scripts beyond targeted checks |
| `patches/` | Audited | `experiments/texture-state/README.md` | Full file & size inventory of `patches/incremental/` (32), `patches/experiments/` (6 dirs), `ps3recomp-5244db9-local.patch` | Raw patch diffs (inspected live in `rtclean` instead) |
| `rtclean/runtime/spu/` | Full | `spu_coherency.{h,c}`, `spu_drain.c`, `spu_wrch_inline.h`, `spu_context.h`, `spu_dma.h`, `spu_channels.c`, `spu_codegen_helpers.h`, `spu_helpers.h` | `spurs_policy.c` (L1–600) | — |
| `rtclean/libs/spurs/` | Full / Broad | `spurs_pm.c` | `cellSpurs.c` (L1–600, 900–1500, 2100–2700 + function index) | — |
| `rtclean/runtime/ppu/` & `syscalls/` & `memory/` | Full / Broad | `ppu_fast.h`, `ppu_fast_abi.h`, `ppu_vm_inline.h`, `ppu_ops.h`, `ppu_hle.cpp`, `sys_cond.c`, `syncwait.h`, `vm_pages.h`, `milestone.c`, `include/ps3emu/{milestone,getenv_cache}.h` | `ppu_sysprx.cpp` (L1–1150), `ppu_loader.cpp` (L820–1060, 2750–2920, 3530–3700), `sys_event.c` (L1–800), `sys_ppu_thread.c` (L1–800), `sys_mutex.c` (L1–350), `sys_timer.c` (L1–350), `vm.h` (L1–200) | Rare syscalls (`sys_spu.c`, `sys_memory.c`, `sys_net.c`) |
| `rtclean/libs/video/` | Deep Sample | `rsx_async_prep.h`, `rsx_ix_fast.h`, `gcm_2d_fast.h`, `rsx_target_scale.h`, `rsx_part_tex.h`, `rsx_mem_watch.h`, `rsx_write_watch.h`, `rsx_vp_interp_backend.inc` | `rsx_d3d12_backend.c` (full 1,408-symbol index + ~6,000 lines across init/buffers/shaders/DXC/textures/SRV/fpcb/rtcube/self-read/predraw/replay/DLSS/SMAA), `rsx_fp_interp_backend.inc` (L1–470, 800–1050, 1550–2040), `rsx_fp_interp.h` (L1–400), `rsx_fp_decompiler.c` (L1400–1608), `rsx_commands.c` (L1–350), `cellGcmSys.c` (L2800–3120), `rsx_rt_dxr.h` (L1–350, 3895–3935), `rsx_rt_mesh.h` (L1–250, 500–912), `rsx_rt_stage1.h` (L880–920), `rsx_rt_alpha.h` (L415–470) | `rsx_vp_decompiler.c`, `rsx_live_draw.c` (verified unused), `rsx_vulkan_backend.c` (Linux-only), `rsx_draw_engine.c` (macOS-only), `rsx_texture_layout.c` |
| `rtclean/libs/{audio,fs,input,system}/` | Broad | `cellAudio.c` (L1–1000) | `cellFs.c` (L1–500), `cellPad.c` (L1–150), `cellSaveData.c` (targeted write-path audit), `rtclean/CMakeLists.txt` (L1–350) | `libs/codec/`, `libs/network/`, `libs/font/`, `libs/misc/` |
| `rtclean/tools/` & `generated/` | Sampled | — | `ppu_lifter.py` (FP helpers), `generated/ppu_recomp_000..010.cpp` (preamble + full FP site count across all 11 chunks), `generated/spu_lifted/{wwsjob,b0173BF00}/spu_recomp.c` | Full lifted game code (intentionally sampled only) |
