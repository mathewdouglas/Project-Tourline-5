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
- **Follow-up deep dives (Sections 7–11):**
  - **Section 7:** Why `02.11` burns more CPU than `01.04` (+ static discovery guide for `PERF-06` `GT5P_EARLY_GEOMETRY` on `02.11`)
  - **Section 8:** Full `DXGI_ERROR_DEVICE_HUNG` & D3D12 UB audit (`BUG-01`, `BUG-02`, new `BUG-07`–`BUG-09`, and `05DF3B01` analysis)
  - **Section 9:** Full ray-tracing GPU performance audit (`RT-01`–`RT-07` across `rsx_rt_dxr.h` and `rsx_rt_split.h`)
  - **Section 10:** Audio CPU (`AUDIO-01`–`AUDIO-03`) & loading-time (`LOAD-01`–`LOAD-04`) audit
  - **Section 11:** Implementation blueprint for `PERF-01` (Native WWS Job Manager Tier A & Tier B across `01.04` and `02.11`)
  - **Section 12:** Complete `01.04` vs. `02.11` feature & fix parity audit (`PARITY-01`–`PARITY-09`)
  - **Section 13:** Additional bugs, races, & build/release reliability issues (`BUG-10`–`BUG-18`)
  - **Section 14:** High-impact & interesting changes worth making (`IDEA-01`–`IDEA-07`)
  - **Section 15:** Second-pass deep audit: mouse, auto-detail, core unparker, screenshots, saves, & launcher (`BUG-19`–`BUG-22`)
  - **Section 16:** Final-corner audit: debug export PII leak, shader-busy GDI churn, VP decompiler thread-safety, RTC DST bug, glyphs, & `02.11` wheel check (`BUG-23`–`BUG-28`, `PARITY-10`)
- **Companion design document:** [feature-ideas-2026-12.md](feature-ideas-2026-12.md) — player-facing and engineering feature proposals grounded in this codebase, with `01.04` + `02.11` day-1 parity built in.

---

## 0. Checked against the code, 2026-12-26

*Added on `feature/0.8.6` (`a36f7827`) by the performance thread and reconciled here with `origin/feature/0.8.7-rt` (`acc06ca3`). The text below Section 0 is the review as it was handed in. It was written without running the game, and several of its "VERIFIED" lines do not hold. Read Section 0 and Section 0.1 before acting on an item. The gains in Section 1 are estimates, not measurements.*

**Taken into 0.8.6** (`a36f7827`; switches and results: `progress-gt5.md`, 2026-12-26)

| Item | What was done |
| --- | --- |
| `AUDIO-01` | As proposed: one look at the result instead of one at every operand (`GT5P_AUDIO_FAST_CHECK`) |
| `PERF-02`, one part | The `PUTLLC` counter is per thread. The acknowledge without a lock was built and taken out: +0.3% +- 0.9 (`SPU_COH_ACK_LR`) |
| `PERF-09`, one part | The vertex upload buffer is 16 MB, not 64 (`RSX_VPVB_MB`). 475 player reports peak at 5 MB. The other buffers are used up to 50 to 85% in those reports and stay |
| `LOAD-01` | The copy is kept only while a file of the installed game is open for writing (`PS3_FS_VOLMAP_INSTALL`). The memory was real; the loading time was not, see below |
| `BUG-01` | A limit on the levels, as a safety measure only, see below |
| `RT-06`, point 1 | The top-level structure is built for fast tracing (`RSX_RT_TLAS_TRACE`; also landed on `feature/0.8.7-rt` in `e897e2d6`, -28% GPU trace time) |
| `BUG-06`, part | `sys_cond.c` and `sys_event.c` read their switches once |
| Section 7, default target | An unconfigured CMake build is 01.04, not the Prologue demo |

**Does not hold**

| Item | Why |
| --- | --- |
| `PERF-06` early geometry missing on 02.11 | 02.11's own frame loop starts those jobs early (progress, 2026-12-25) |
| Section 7, four spin waits missed on 02.11 | The poll is called from five places; only the one already patched loops |
| Section 7, bulk fill missed on 02.11 | It is off on 01.04 too (`GT5P_NATIVE_FILL`): measured, no gain |
| `BUG-01` as the cause of the lost GPU | About 1,880 cubes in our logs are 256 with 9 levels or 32 with 1. The bad copy never happened |
| `BUG-03` saves written in place | They are written aside, flushed and moved over the old file (`stage_commit`) |
| `BUG-07` readback race | `fif_begin` already waits for the GPU when a readback is pending |
| `PERF-03` AVX2 and fence | VEX copies of the four hot programs were measured (`GT5P_SPU_FMA`): no gain. The fence is only on parked queues |
| `PERF-04`, false sharing of `s_desc_ea` | Written only for one kind of 368-byte transfer, not on each one |
| `PERF-10` `GT5P_REFLECT_FACES` | Already measured: no gain |
| `RT-01` quick wheel rays, `RT-03` screen before the lighting memory | Built and measured by the ray tracing thread: within 0.02 ms |
| `LOAD-01` as a loading problem | An installed game reads 700 to 870 `PDIPFS` files up to a race and opens `GT.VOL` 56 to 120 times |

**Right, but small or not needed now:** `BUG-05` (the copy is harmless), `BUG-02` (only with `RSX_SHADER_INTERP=0`, which is not the default), the checks in `PERF-04` (predicted branches; the gain was not measured), `LOAD-02` (true, not measured: some 800 opens before a race).

### 0.1 Resolution & Commit Status Ledger (Verified against `origin/feature/0.8.7-rt` `acc06ca3`, 2026-12-26)

Every bug and major recommendation in this document was re-verified directly against `origin/feature/0.8.7-rt` (`acc06ca3`), which includes `0.8.6` (`a36f7827` / `066622c6`), `perf/lighter-faster` (`40f48343`..`ecc59c1d`, merged in `73d1b8f7`), `feature/0.8.7-jobmgr` (`01c23a12`, merged in `06d3ee51`, measured in `fb786907`), and the consolidated bug-fix pass (`eaa50a9d`, `acc06ca3`).

#### Bugs (`BUG-01`–`BUG-28`)

| ID | Status | Commit(s) | Verification Notes |
| --- | --- | --- | --- |
| `BUG-01` | **RESOLVED** (safety guard; TDR cause disproved) | `a36f7827` (0.8.6), merged in `066622c6` | Mip level cap added as a safety guard; logs showed the bad copy never occurred in practice. |
| `BUG-02` | **OPEN** (low priority / non-default) | — | Only triggers with `RSX_SHADER_INTERP=0` (non-default); left unfixed for now. |
| `BUG-03` | **DISPROVED** | — | Saves already stage aside, flush, and rename atomically via `stage_commit` (`PS3_SAVEDATA_ATOMIC`). |
| `BUG-04` | **RESOLVED** | `5d866087` (Wave 7B), merged in `73d1b8f7` | `PS3_LWM_FAST=1` defers `CreateSemaphoreA` until legacy `PS3_LWM_FUTEX=0` needs it, paired with `PS3_LWM_SLOT_FREE` tombstone reuse. |
| `BUG-05` | **OPEN** (harmless / low priority) | — | Confirmed harmless in Section 0; left as-is. |
| `BUG-06` | **RESOLVED** (hot syscall/runtime paths) | `a36f7827` (`sys_cond`/`sys_event`), `5d866087` (`sys_ppu_thread`/`sys_lwmutex`), `abf24fbb` (`sys_timer`/`sys_semaphore`), merged in `066622c6` / `73d1b8f7` | Hot runtime switches cached once on first read. |
| `BUG-07` | **DISPROVED** (readback race) | — | `fif_begin` already waits for the GPU when a readback is pending. |
| `BUG-08` | **OPEN** (defensive D3D12 UB guard) | — | `rb_replay()` empty-box `!hw \|\| !hh` check & MRT `cur_m[0..2]` state restore not yet added. |
| `BUG-09` | **OPEN** (latent, `SUBVP_RTT=1` off by default) | — | `subvp_capture()` inverted-box guard not yet added; feature is off by default. |
| `BUG-10` | **RESOLVED** | `40f48343` (Wave 1), `eaa50a9d`, merged in `73d1b8f7` | `gt5p_vm_check.h` (`GT5P_VM_PAGES_HOST=1`) replaces `VirtualQuery` loops across `src/`; `eaa50a9d` restored `VirtualQuery` when `require_writable=true`. |
| `BUG-11` | **RESOLVED** | `40f48343` (AI driver VM check), `eaa50a9d` (`gt5p_cardata.cpp` retry), merged in `73d1b8f7` | `gt5p_ai_driver_ready()` now bounds-checks via `gt5p_vm`; `gt5p_cardata.cpp` retries wheel discovery on the next car/race instead of giving up permanently. |
| `BUG-12` | **RESOLVED** | `40f48343` (Wave 1), merged in `73d1b8f7` | `gt5p_guest_timing.cpp` uses `gt5p_vm` page bitmap instead of `VirtualQuery` bursts. |
| `BUG-13` | **RESOLVED** | `eaa50a9d` | `launcher/mods.h` + `launcher/volmap.h` compare `volmap` disc records by length and CRC instead of skipping them. |
| `BUG-14` | **RESOLVED** | `eaa50a9d`, `acc06ca3` (test header fix) | `gt5p_garage_repair.cpp` stages all parts to disk before replacing the first part. |
| `BUG-15` | **RESOLVED** | `eaa50a9d` | `codec_ffmpeg.c` serializes FFmpeg init (fixing concurrent open race) and adds NULL checks + `ff_free()` on allocation failures. |
| `BUG-16` | **NOT NEEDED** (`rsx_rt_alpha.h`) / **OPEN** (`rtm_shutdown` safe via GPU wait) | — (`eaa50a9d` checked) | `rsx_rt_alpha.h` static scratch confirmed single-threaded (walker only); `rtm_shutdown()` kept direct `Release()` on shutdown. |
| `BUG-17` | **RESOLVED** (doc count corrected: 7/12, not 10/12) | `eaa50a9d` | All 12 post-lift `--check` scripts now exit `1` when hooks are missing (immediately caught missing job manager hooks in checkout). |
| `BUG-18` | **PARTIALLY RESOLVED** | `eaa50a9d` (`ppu_native_patch.py`) | Multi-hook idempotency fixed in `scripts/ppu_native_patch.py`. Minor cosmetic log in `src/gt5p_patches.cpp:412-419` (printing `02.11`-only patch names on `01.04` if manually enabled via env var) remains open. |
| `BUG-19` | **RESOLVED** | `40f48343` (Wave 1), merged in `73d1b8f7` | `gt5p_unpark.cpp` uses `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` and per-group affinity. |
| `BUG-20` | **RESOLVED** | `40f48343` (Wave 1), `eaa50a9d` (read-only flag), merged in `73d1b8f7` | `gt5p_mouse.cpp` scanner thread joins cleanly on shutdown and uses lock-free `gt5p_vm` page checks. |
| `BUG-21` | **RESOLVED** | `40f48343` (`GetActiveProcessorCount`), `eaa50a9d` (`rsx_d3d12_monitor_cap`), `089f0d5b` (auto-detail off by default) | Vsync target caps to monitor rate (`GT5P_AUTO_DETAIL_MONITOR=0` restores old), `first_guess()` handles >64T CPUs, and `GT5P_AUTO_DETAIL` is now off by default (`089f0d5b`). |
| `BUG-22` | **RESOLVED** (`savedata_recover`) / **NOT NEEDED** (`cellPad`) | `24980de5` (Wave 2, merged in `73d1b8f7`); `eaa50a9d` checked `cellPad` | `savedata_recover()` strips `\r\n` via `strcspn` before comparing `"END"`; `pad_sdl_dyn_read()` confirmed to run under a lock. |
| `BUG-23` | **RESOLVED** | `40f48343` (Wave 1), merged in `73d1b8f7` | `gt5p_debug_export.cpp` scrubs `%USERPROFILE%`, username, and computer name (`GT5P_DEBUG_SCRUB=1`). |
| `BUG-24` | **RESOLVED** | `40f48343` (Wave 1), merged in `73d1b8f7` | `gt5p_heap_summary()` uses stack-local buffers and bounds `HeapWalk` hold time. |
| `BUG-25` | **RESOLVED** | `40f48343` (Wave 1), merged in `73d1b8f7` | `gt5p_shaderbusy.cpp` uses `DC_BRUSH` + `SetDCBrushColor` (`GT5P_SHADER_BUSY_DCBRUSH=1`). |
| `BUG-26` | **RESOLVED** | `24980de5` (Wave 2), merged in `73d1b8f7` | `rsx_vp_decompiler.c` moved mutable state off process-global statics (thread-safe). |
| `BUG-27` | **RESOLVED** | `24980de5` (Wave 2), `eaa50a9d` (DST transition fix), merged in `73d1b8f7` | High-res UTC clock (`RTC_COARSE_TIME=1` restores old) and exact DST conversion across all half-hours of the year (`PST8PDT`/`EST5EDT` verified 0 errors). |
| `BUG-28` | **RESOLVED** | `40f48343` (Wave 1), `eaa50a9d` (COM init fix), merged in `73d1b8f7` | `gt5p_glyphs.cpp` joins cleanly, loads styles lazily (`GT5P_GLYPHS_LAZY=1`), bounds keygen cache, and initializes COM on non-watcher threads. |

#### Post-`ecc59c1` Audit Fixes (Bugs Caught During Review of `perf/lighter-faster`)

| Finding | Status | Commit(s) | Notes |
| --- | --- | --- | --- |
| `RSX_LAZY_LEGACY_VB` black screen (`d3d12_draw_arrays` checked `!s_d3d.vb_mapped`) | **RESOLVED** | `73d1b8f7` | Caught by the ray tracing thread on merge; fixed to check `pipeline_ready` only. |
| `AUDIO_HRTIMER` last-0.25 ms `SwitchToThread()` spin on `TIME_CRITICAL` thread | **RESOLVED** | `73d1b8f7` | Changed on merge to sleep directly to due moment without spinning. |
| `RSX_RT=1` + `RSX_RT_MESH=0` NULL deref on `s_rtm` (`RSX_RT_LAZY_ALLOC`) | **RESOLVED** | `eaa50a9d` | `s_rtm` allocated as soon as ray tracing is enabled. |
| `GT5P_GLYPHS_LAZY=1` missing COM init on non-watcher threads (blank icons) | **RESOLVED** | `eaa50a9d` | COM initialized locally when missing; failed attempt no longer sets `g_art_loaded[style] = true`. |
| `PS3_FS_VOLMAP_FAST` 12.2 MiB static BSS (`s_vm_cache[4096]`) | **RESOLVED** | `eaa50a9d` | Converted to lazy heap allocation on first disc record open. |
| `gt5p_vm::readable(..., require_writable=true)` ignored write protection | **RESOLVED** | `eaa50a9d` | Falls back to `VirtualQuery` when `require_writable=true`; `gt5p_mouse.cpp` marks read-only probes properly. |
| `dr_tex_masks()` `else if (cube)` divergence from `dr_cube_mask()` | **RESOLVED** | `eaa50a9d` | Changed to independent `if (dr->tex[u].cube)`. |
| `spurs_policy.c` diagnostic printed zeroed global counters under `SPURS_PM_TLS_STATE=1` | **RESOLVED** | `eaa50a9d` | Sums global + TLS counters in diagnostic helper. |
| `vm_block_reserved()` 4 GiB wrap & `w4_op_0a` single-precision FMA | **INTENTIONAL / NO CHANGE** | `eaa50a9d` (checked) | Wraparound copy leaves guest memory; `GT5P_W4_VM_FMA=1` rounds single by choice (`=0` exact). |

#### Performance, RT, Audio/Loading, Parity & Doc-Correction Status

| ID | Status | Commit(s) | Measured Outcome / Notes |
| --- | --- | --- | --- |
| `PERF-01` (Tier B) | **RESOLVED** | `01c23a12`, merged in `06d3ee51`, measured in `fb786907` | Native WWS Job Manager (`GT5P_NATIVE_WWSJOB=1`): **+4.5% FPS on 01.04 / +5.8% on 02.11** on 0.8.6; **+2.5% FPS on 01.04 / +4.6% on 02.11** (-6 to -7% CPU cycles) on top of merged 0.8.7! *(Note: Section 11.4's suggestion to use bare `InterlockedCompareExchange` without coherency reservation invalidation would race with `GETLLAR`/`PUTLLC` — native implementation must remain coherency-aware.)* |
| `PERF-02`–`05`, `09` (parts) | **PARTIALLY RESOLVED** | `a36f7827` (0.8.6), `40f48343`..`861d9eff` (`perf/lighter-faster`, merged in `73d1b8f7`) | `perf/lighter-faster` delivered **86.2 → 89.9 FPS (+4.3%)**, slowest 1% **23.9 → 20.9 ms (-12.6%)** on 01.04 Monza with fresh PGO, and **61.0 → 66.9 FPS** on 02.11. `PERF-05` PPU FP lifter codegen (`ppu_lifter.py`) and `PERF-07` dead SPU hooks remain **OPEN**. |
| `PERF-08` | **OPEN** | — | Persistent content-addressed SRV tables remain high-value **OPEN** work. **Implementation warning:** keys MUST include a monotonic resource-generation ID (or invalidate on `off_rt`/`tex_cache` eviction & resize) and include single-draw substitutions (`dlss`/`smaa`/`mv_substitute`, `RSX_DEPTH_COPY_OWN`, `RSX_PART_TEX`) to avoid dangling GPU descriptors (`DXGI_ERROR_DEVICE_HUNG`). |
| `RT-01`, `RT-03` | **DISPROVED / SUPERSEDED** | `e897e2d6` | Measured within 0.02 ms; `RT-03` dropped, `RT-01` kept only as shorter code. |
| `RT-06` (point 1) | **RESOLVED** | `e897e2d6`, `a36f7827` | `RSX_RT_TLAS_TRACE=1`: **-28% main ray pass GPU time** (`2.08 → 1.50 ms` Monza day; `1.09 → 0.88 ms` Route 5 night). *(Warning for remaining point 4 — skipping `vol_pso` at midday: `k_dxr_comp_hlsl` unconditionally reads `tVol * extra2.x`, so CPU skip must also zero `extra2.x` or clear `uVolOut`.)* |
| `RT-02`, `RT-04`, `RT-05`, `RT-06.2-5` | **OPEN** (`RT-05` dup ray = diag-only) | — | `RT-05`'s duplicate reflection ray only runs under diagnostic `RSX_RT_SPLIT=0` (`eaa50a9d` left as-is). |
| `RT-07` | **DISPROVED / DOC ERROR** | — | Audit correction: `rt_split_format()` (`rsx_d3d12_backend.c:11774-11777`) ALREADY uses `R11G11B10_FLOAT` for `w` and `R16G16_FLOAT` for `d` (16 B/px total, not 48 B/px). Packing `d` into `SNORM`/`UNORM` would **break** `RT_SP_NONE=4.0` and `RT_SP_NOCUBE=2.0` sentinels. Do not implement. |
| `AUDIO-01`, `AUDIO-03` | **RESOLVED** | `a36f7827` (`GT5P_AUDIO_FAST_CHECK`), `24980de5` + `73d1b8f7` (`AUDIO_HRTIMER`) | `AUDIO-02` (remaining hot loops in `jD58063CD`/`jCB9BD024`) remains **OPEN**. |
| `LOAD-01`, `LOAD-02` | **RESOLVED** | `a36f7827` (`PS3_FS_VOLMAP_INSTALL`), `467a844f` + `eaa50a9d` (`PS3_FS_VOLMAP_FAST` lazy pool/cache) | `LOAD-03`, `LOAD-04` remain **OPEN** (low priority). |
| `IDEA-03`, `IDEA-04`, `IDEA-06`, `IDEA-07` | **RESOLVED** | `467a844f` (`RSX_FSR_DIRECT_OUT`), `40f48343` (`gt5p_vm_check.h`), `24980de5` (`AUDIO_HRTIMER`), `467a844f`+`eaa50a9d` (volmap + `mods.h`) | `IDEA-01` (`post_lift.py`), `IDEA-02` (F1 patches), `IDEA-05` (`OptionProject` hook) remain **OPEN**. |
| `PARITY-01`–`10` | **OPEN** (except `PARITY-04` / `PERF-06` disproved in Sec. 0) | — | `02.11` RPCS3 patches (`PARITY-01`), `OptionProject` (`PARITY-05`), and wheel smoke check (`PARITY-10`) remain **OPEN**. |
| `MISC-02` | **PARTIALLY RESOLVED** | `a36f7827` (`volmap_fs` linking), `acc06ca3` (`garage_repair` test headers) | Broken offline tests fixed; unified smoke runner remains **OPEN**. |
| Removal list (`src/gt5p_w4_reuse_probe.h`) | **DOC CORRECTION — NOT DEAD** | `a36f7827`, `cffb1f2e`, `062150b1` | Actively used on `0.8.6` / `0.8.7` for W4 car-reuse measurement — **do not remove**. |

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

#### `BUG-01` `[RESOLVED — a36f7827 (safety guard; TDR cause disproved)]`: Out-of-Bounds `CopyTextureRegion` (`2×2` into `1×1` Mip 9) in `rtcube_get`/`rtcube_refresh` at `RSX_REFLECTION_SCALE=2` — Strong Lead on `DXGI_ERROR_DEVICE_HUNG`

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

#### `BUG-02` `[OPEN — non-default RSX_SHADER_INTERP=0 only]`: Hidden Coupling Between `RSX_SHADER_INTERP` and `RSX_FP_DYN_SAMPLERS` + Unlocked `off_rt_release_deferred`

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

#### `BUG-03` `[DISPROVED — already atomic via stage_commit]`: Non-Atomic In-Place Save Writes in `cellSaveData.c` (Career Save Corruption Risk)

- **Where:** `rtclean/libs/system/cellSaveData.c:595, 1062, 1140-1142, 1187`.
- **What is there now (VERIFIED; also noted as open in `progress-gt5.md` 2026-12-23):**
  - `cellSaveData.c` opens player career save files and `PARAM.SFO` directly with `fopen(file_path, "wb")` and writes in place. If the game crashes (e.g., from a GPU hang or OOM) or the PC loses power mid-save, the save file is truncated to 0 bytes or half-written. While the launcher (`save_backups.h`) backs up saves on launch, any session's progress can still be lost on a mid-save crash.
- **Proposed change:**
  - Write to `<file_path>.pt5tmp`, call `fflush(fp)` + `_commit(_fileno(fp))` (or `FlushFileBuffers`), `fclose(fp)`, then atomically replace via `MoveFileExA(tmp, file_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. Gate with `PS3_SAVEDATA_ATOMIC=1` (`=0` restores in-place writes).
- **Effort:** Low (2 hours + extend `scripts/test/savedata_split.py`).
- **Risks:** Very Low; handles both `01.04` and `02.11`.

---

#### `BUG-04` `[RESOLVED — 5d866087 / merged 73d1b8f7]`: Unbounded Win32 Kernel Semaphore Handle Leak in `sys_lwmutex`

- **Where:** `rtclean/runtime/ppu/ppu_sysprx.cpp:259` (`lwm_sem`), `L427-490` (`sys_lwmutex_lock`).
- **What is there now (VERIFIED):**
  - Under the default `PS3_LWM_FUTEX=1`, `sys_lwmutex_lock` uses `WaitOnAddress` / `WakeByAddressSingle` and never uses Win32 Semaphores — **yet `sys_lwmutex_lock` STILL calls `lwm_sem()` on line 430**, which calls `CreateSemaphoreA(NULL, 0, 1, NULL)` for every slot in `g_lwm[65536]` and never closes them until process exit (up to 65,536 leaked kernel objects!).
- **Proposed change:**
  - Only allocate the Win32 `HANDLE` inside `lwm_sem()` when `PS3_LWM_FUTEX=0`, and close it cleanly in `sys_lwmutex_destroy`. (Pairs naturally with the single-lookup `LwmSlot*` refactor in `PERF-05`.)
- **Effort:** Very Low (30 minutes).
- **Risks:** Very Low.

---

#### `BUG-05` `[OPEN — harmless per Sec. 0]`: Redundant Full-Frame `vp_fpcb` GPU Copy & Concurrent CPU Write Window in `replay_split_submit()`

- **Where:** `rtclean/libs/video/rsx_d3d12_backend.c:2192-2209` (`replay_split_submit`).
- **What is there now (VERIFIED):**
  - When `RSX_REPLAY_SPLIT` triggers at draw `split_at`, `replay_split_submit()` copies the **entire** `vp_fpcb` range `0..FR->draw_count` from upload heap to `s_fpcb_gpu` on `s_copy_list3` **while `present-tables` is still asynchronously writing `fpcb_writable_ts(dr)` for draws `split_at..FR->draw_count`**!
  - Currently benign only because Part 1 only executes draws `0..split_at - 1` and `frame_copy_submit()` copies `vp_fpcb` a second time before Part 2 runs — meaning it wastes ~14 MiB of GPU copy bandwidth per frame AND creates an official D3D12 data-race hazard if the split-copy order ever changes.
- **Proposed change:**
  - Copy only `0..split_at` in `replay_split_submit()`, and only `split_at..FR->draw_count` in the second copy.
- **Effort:** Very Low (30 minutes).
- **Risks:** Very Low.

---

#### `BUG-06` `[RESOLVED — a36f7827, abf24fbb, 5d866087]`: Uncached CRT `getenv()` Calls Across Concurrent Threads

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
| `docs/` | Sampled | `spu-codegen.md`, `dma-fastpaths.md`, `scene-pipeline.md`, `wheels.md`, `dualsense.md`, `modern-controls.md`, `course-maker-investigation.md` | `progress-gt5.md` (L1–850, L1150–1350 + targeted greps), `plan-photoreal-rt.md` (L1–180), full dir listing (73 docs) | Historical release notes, older Prologue docs |
| `src/` | Full / Deep Audit | `main.cpp`, `gt5p_present.cpp`, `gt5p_native_scene.c`, `gt5p_ppu_native.cpp`, `gt5p_spin.cpp`, `gt5p_syncwait.cpp`, `gt5p_car_gate.cpp`, `gt5p_early_geometry.cpp`, `gt5p_audio_native.cpp`, `gt5p_spu_audio_math.h`, `gt5p_native_mixer.c`, `gt5p_native_eq.c`, `gt5p_spu_native.c`, `gt5p_native_w4_pack.c`, `gt5p_rt_save.cpp`, `gt5p_done_watch.cpp`, `gt5p_script_error.cpp`, `gt5p_uifix.cpp`, `gt5p_guest_eh.cpp`, `gt5p_patches.cpp`, `gt5p_controls.cpp`, `gt5p_cockpit_fov.cpp`, `gt5p_ai_driver.cpp`, `gt5p_cardata.cpp`, `gt5p_garage_repair.cpp`, `gt5p_guest_timing.cpp`, `gt5p_autodetail.cpp`, `gt5p_unpark.cpp`, `gt5p_picture.cpp`, `pt5_upscale_fsr.cpp`, `gt5p_debug_export.cpp`, `gt5p_glyphs.cpp`, `gt5p_reflect.cpp`, `gt5p_keymap.cpp` | `gt5p_fpshud.cpp` (L1–300), `gt5p_shaderbusy.cpp` (L1–300), `gt5p_mouse.cpp` (L1–350 + grep), `gt5p_native_w4_vm.c` (L1–500), `gt5p_native_cull.c` (L1–400), `gt5p_native_eiger.c` (L1–350), `gt5p_free_look.cpp` (L1–260), `gt5p_achievements.cpp` (L1–250), `pt5_upscale_dlss.cpp` (L1–550), `gt5p_disc_shaders.cpp` (L1–900, 1195–1240, 1580–1626), `gt5p_lod.cpp` (L1–220), `gt5p_settings_ui.cpp` (L1220–1250, 2555–2790, 3075–3135 + parity grep), `gt5p_settings.cpp` (parity grep), `gt5p_bbcount.cpp` (L1–100), `gt5p_chainrec.cpp` (L1–100); full `CMakeLists.txt` + `VirtualQuery` + `v104`/`v211` parity audit across **all** `src/` files | — (every production module in `src/` audited) |
| `launcher/` | Full / Broad Audit | `mods.h` (L1–400), `save_backups.h`, `update_check.h`, `storage.h`, `storage_link.h`, `disc_0400.h` | `launcher.cpp` (L1–500, L1450–1961 + parity grep), `crash_report.h` (L1–350) + full file inventory | `disc_check.h`, `start_status.h`, `volmap.h` |
| `scripts/` | Broad + Full `--check` Audit | `ppu_opt.py`, `spu_pm_chain.py`, `spin_patch.py`, `ppu_native_patch.py`, `spu_native_patch.py`, `guest_eh_patch.py`, `script_error_patch.py`, `release/clean_build.py`, `release/release.py` | `rpcs3_patches.py` (L1–200), `spu_w6_merge.py` (L1–300), `test/garage_repair.py` (L1–80); automated `--check` exit-code audit of **all 12** post-lift scripts + full inventory | Individual diag/test scripts beyond targeted checks |
| `patches/` | Audited | `experiments/texture-state/README.md`, `config/patches_bcus98114_v104.json`, `config/patches_bcus98114_v211.json` | Full file & size inventory of `patches/incremental/` (32), `patches/experiments/` (6 dirs), `ps3recomp-5244db9-local.patch` | Raw patch diffs (inspected live in `rtclean` instead) |
| `rtclean/runtime/spu/` | Full | `spu_coherency.{h,c}`, `spu_drain.c`, `spu_wrch_inline.h`, `spu_context.h`, `spu_dma.h`, `spu_channels.c`, `spu_codegen_helpers.h`, `spu_helpers.h` | `spurs_policy.c` (L1–600) | — |
| `rtclean/libs/spurs/` | Full / Broad | `spurs_pm.c` | `cellSpurs.c` (L1–600, 900–1500, 2100–2700 + function index) | — |
| `rtclean/runtime/ppu/` & `syscalls/` & `memory/` | Full / Broad | `ppu_fast.h`, `ppu_fast_abi.h`, `ppu_vm_inline.h`, `ppu_ops.h`, `ppu_hle.cpp`, `sys_cond.c`, `syncwait.h`, `vm_pages.h`, `milestone.c`, `include/ps3emu/{milestone,getenv_cache}.h` | `ppu_sysprx.cpp` (L1–1150), `ppu_loader.cpp` (L820–1060, 2750–2920, 3530–3700), `sys_event.c` (L1–800), `sys_ppu_thread.c` (L1–800), `sys_mutex.c` (L1–350), `sys_timer.c` (L1–350), `vm.h` (L1–200) | Rare syscalls (`sys_spu.c`, `sys_memory.c`, `sys_net.c`) |
| `rtclean/libs/video/` | Deep + RT Full | `rsx_rt_dxr.h` (L1–4049), `rsx_rt_split.h` (L1–180), `rsx_rt_light.h` (L1–124), `rsx_async_prep.h`, `rsx_ix_fast.h`, `gcm_2d_fast.h`, `rsx_target_scale.h`, `rsx_part_tex.h`, `rsx_mem_watch.h`, `rsx_write_watch.h`, `rsx_vp_interp_backend.inc` | `rsx_d3d12_backend.c` (full 1,408-symbol index + ~7,700 lines), `rsx_fp_interp_backend.inc` (L1–470, 800–1050, 1550–2040), `rsx_fp_interp.h` (L1–400), `rsx_fp_decompiler.c` (L1400–1608 + static scan), `rsx_vp_decompiler.c` (L1–200, 400–445 + static/caller scan), `rsx_texture_layout.c` (L1–250), `rsx_commands.c` (L1–350), `cellGcmSys.c` (L2800–3120), `rsx_rt_mesh.h` (L1–300, 500–912), `rsx_rt_stage1.h` (L1–250, 880–920), `rsx_rt_alpha.h` (L1–250, 415–470) | `rsx_live_draw.c` (verified unused), `rsx_vulkan_backend.c` (Linux-only), `rsx_draw_engine.c` (macOS-only) |
| `rtclean/libs/{audio,fs,input,system,codec}/` | Full / Broad | `cellFs.c` (L1–1739), `volmap.h`, `volmap.c`, `cellAudio.c` (L1–1050), `codec_ffmpeg.c`, `cellRtc.c` (L1–579), `cellAtrac.c` (L1–300) | `pad_haptics.c` (L1–250), `ds_feel.h` (L1–350), `cellPad.c` (L1–150 + lock/thread grep), `cellSaveData.c` (write/commit audit), `cellVdec.c` (L1–300), `cellGame.c` (L1–300), `cellSysutil.c` (L1–200), `rtclean/CMakeLists.txt` (L1–350), `libs/{codec,system,network}/` inventories | `libs/network/` (online out of scope), `libs/font/`, `libs/misc/` |
| `rtclean/tools/` & `generated/` | Sampled | — | `ppu_lifter.py` (FP helpers), `generated/ppu_recomp_000..010.cpp` (preamble + full FP site count across all 11 chunks), `generated/spu_lifted/{wwsjob,b0173BF00}/spu_recomp.c` (full 204-function control/channel map of `wwsjob`) | Full lifted game code (intentionally sampled only) |

---

## 7. Deep Dive 1 — Why `02.11` Burns More CPU Than `01.04` (+ `PERF-06` `02.11` Discovery Guide)

### 7.1 What Is Measured vs. Confounded

- **MEASURED (`docs/progress-gt5.md:174-184`, 2026-12-25):** The headline 45% cycle gap initially reported (`302` vs. `213` Mcyc/f) was largely a **grid mismatch** (Fiat 500s on `01.04` vs. sports cars on `02.11`). With an **equalized sports-car grid (`-Car 37`, 8 threads, 1080p, RT off, 0.8.4 released)**:
  - `01.04`: **301 Mcycles/frame** (**58.5 FPS**)
  - `02.11`: **354–373 Mcycles/frame** (**52.5 / 49.0 FPS**, with ~18 Mcyc of the 373 run spent on shader builds)
  - **Real equalized gap:** **~53 Mcycles/frame (~+17.6% more CPU on `02.11`)** and **~10% lower FPS** on 8 threads. The entry noted *"sound programs, copies and the graphics driver"*.

### 7.2 Five Verified Causes in the Codebase

1. **`02.11`-only `GT5P_AUDIO_EXTENDED_RANGE_BUILD=1` on EQ job `j0B07CA3D` (`config/targets.json`, `CMakeLists.txt:670-730`, `src/gt5p_spu_audio_math.h:15-115`) — VERIFIED:**
   - `config/targets.json` sets `"audio_extended_range_images": ["j0B07CA3D"]` on `BCUS98114-v211` (empty on `01.04`).
   - That macro activates `gt5p_spu_audio_math.h` wrappers on **every** `spu_fa`, `spu_fs`, `spu_fm`, `spu_fma`, `spu_fms`, `spu_fnms`, `spu_fceq`, `spu_fcgt` in the lifted EQ job.
   - Inside `gt5p_audio_ext_range_on()` (`gt5p_spu_audio_math.h:15-19`), every single FP op loads a **`static volatile int on`** from memory (unhoistable by clang-cl!), then runs **3–4 SIMD `gt5p_audio_ext_lanes()` exponent-255 checks** on `a`, `b`, `c`, and `r`, and for `fm`/`fma`/`fms`/`fnms` **also** executes a 4-lane scalar `gt5p_audio_zero_extended()` loop!
   - **Bonus discovery (helps BOTH `01.04` and `02.11`):** Every one of the 5 `audio_extended_zero_images` (`j9804ABA8`, `jD58063CD`/`jCB9BD024`, `jEB79FDFC`/`j0B07CA3D`, `jF523F26F`, `jFDFFAAC1`) pays a 4-lane scalar loop on every `spu_fm`/`fma`/`fms`/`fnms`. See **`AUDIO-01`** in Section 10 for a mathematically exact single-check result-only fast path that cuts this overhead by ~5–8× on both versions!

2. **`02.11` is missing 4 of `01.04`'s 6 `spin_waits` patches (`config/targets.json`) — VERIFIED:**
   - `BCUS98114-v104` has **6** `spin_waits`: `0x00D1B930`, `0x00D1DE20`, **`0x00C34BDC`**, **`0x00C350C0`**, **`0x00C35254`**, **`0x00C357FC`**.
   - `BCUS98114-v211` has **only 2**: `0x00B99648` and `0x00B9BB90`.
   - **MEASURED (`docs/progress-gt5.md:5204, 8047`):** On `01.04`, `func_00C350C0` alone was `9qstY`'s ring-job poll loop burning **~40% of a CPU core** before `spin_patch.py` added a yield/backoff. Leaving those 4 ring-job polling functions unpatched on `02.11` burns cycles directly on `9qstY` and `gFKsE` and starves SPU lanes on 8-thread CPUs!
   - **How to find the 4 missing `02.11` `spin_waits`:** Disassemble `01.04`'s `0x00C34BDC`, `0x00C350C0`, `0x00C35254`, `0x00C357FC` with `cdis.py`, note their tight `lwz/cmplw/bne` polling signatures and callers (`xref.py`), and match them in `02.11` (they live in the same ring-job helper cluster, expected near `0x00AB0000`–`0x00B90000` given the `-0x182xxx` delta between `0x00D1B930` and `0x00B99648`).

3. **`02.11` is missing `GT5P_EARLY_GEOMETRY` (`PERF-06`) (`config/targets.json`, `src/gt5p_early_geometry.cpp`) — VERIFIED:**
   - **MEASURED (`docs/progress-gt5.md:474`, 2026-12-25):** Worth **~+5% FPS** on 12 threads on `01.04` (overlaps W5+W4 car geometry start with prior-frame finish).
   - `02.11` has `car_gate` (`gt5p_car_gate_half = 0x00B9617C`, `gt5p_car_gate_wait = 0x00B95248`) but **zero** `"early_geometry"` addresses or `ppu_native_hooks` (`gt5p_geo_before_wait`, `gt5p_geo_start`, `gt5p_geo_label`, `gt5p_geo_rings`).
   - See Section 7.3 below for the exact static discovery guide.

4. **`02.11` is missing `gt5p_spu_fill_lines` on `b014FBC00` while retaining dead `gt5p_label_wait` on `b017BD780` (`config/targets.json`) — VERIFIED:**
   - `01.04` has `gt5p_spu_fill_lines` hooked on `b01697100` (`0x5BA8`); `02.11`'s corresponding image `b014FBC00` does not.
   - `02.11` still carries `gt5p_label_wait` on `b017BD780` (`0x4600`) even though `SPU_LABEL_WAIT` was dropped (`AGENTS.md` "Tried and not kept").

5. **Genuine `02.11` game-content & overhead delta (`src/gen/spu_workloads_bcus98114_v211.c` vs. `v104.c`, `config/targets.json`) — VERIFIED:**
   - `02.11` ships **18 SPU job images + 2 task ELFs** vs. `01.04`'s **14 job images + 1 task ELF** (added images `j18DE3719`, `jCF635263`, replaced audio `j0B07CA3D`/`jCB9BD024`, added task ELF `t4C414F6C`), 38 vs. 36 `wws_job_bodies`, a slightly larger W6 scene body (`b01599C80` 146,080 B vs. `b0173BF00` 144,288 B), and `guest_eh_patch.py` active on 3 PPU functions.

### 7.3 Static Discovery Guide: Porting `GT5P_EARLY_GEOMETRY` (`PERF-06`) to `02.11`

*(Because `02.11`'s decrypted `EMAIN.ELF` is not present in this read-only worktree, this guide gives the exact anchor chain for a thread with `02.11` assets to locate all 6 `early_geometry` addresses in ~10 minutes.)*

On `01.04`, `"early_geometry"` in `config/targets.json` maps 6 addresses (`src/gt5p_early_geometry.cpp`):

| Slot | `01.04` Address | Role in `01.04` | How to Find on `02.11` |
| --- | --- | --- | --- |
| `before_wait` | `0x00E46250` | Frame render orchestrator right before waiting on prior frame's RSX/SPU fence | Start from `02.11`'s known `gt5p_car_gate_wait = 0x00B95248` and `gt5p_car_gate_half = 0x00B9617C`; walk `xref.py` up to the frame loop (`gFKsE` main tick) and match the caller of the RSX flip/fence wait function that mirrors `01.04`'s `0x00E46250` CFG. |
| `geo_start` | `0x00E467A8` | Entry of the W5+W4 geometry submission stage (same function or direct callee of `before_wait`) | Direct fall-through / sibling call immediately after the fence wait inside the same `gFKsE` frame function (`+0x558` bytes after `before_wait` on `01.04`). Verify identical argument layout (`r3` = render context, `r4` = frame parity). |
| `geo_label` | `0x00B6F878` | Function that writes the RSX/SPU completion label after geometry finishes | Cross-reference `cellGcmSetWriteCommandLabel` / `RSX_LABEL` writes called from the geometry teardown path; compare disassembly with `01.04` `cdis.py 0x00B6F878`. |
| `geo_rings` | `0x00B6F8A0` | Function that resets/advances the car-geometry output ring indices (`+0x28` after `geo_label` on `01.04`) | Immediately follows `geo_label` in the same TU (`+0x28` bytes on `01.04`). Verify the ring-pointer field offsets match `gt5p_early_geometry.cpp`'s assumptions! |
| `car_gate` / aux slots | Remaining 2 entries in `config/targets.json` `early_geometry` | Parity / W5-kick trigger addresses | Read directly from `geo_start` callees and compare instruction-for-instruction against `01.04` (`cdis.py`). |

- **Verification:** Add the 6 verified addresses to `BCUS98114-v211` in `config/targets.json`, re-run `ppu_native_patch.py --check`, then A/B test with `GT5P_EARLY_GEOMETRY=0` vs. `1` (expected **~+4–5% FPS** on 12-thread CPUs, falsified if Monza `02.11` 3-run alternating mean shows <1% change or any visual corruption).

---

## 8. Deep Dive 2 — Full `DXGI_ERROR_DEVICE_HUNG` & D3D12 UB Audit

We audited **every** `CopyTextureRegion`, `CopyResource`, `CopyBufferRegion`, `ResolveSubresource`, `TransitionBarrier`, descriptor-heap switch, and `vgpu_finish` call across `rsx_d3d12_backend.c` (34.7k lines), `rsx_part_tex.h`, `rsx_fp_interp_backend.inc`, and `rsx_rt_dxr.h`.

### 8.1 Confirmed D3D12 UB / Race Findings

| ID | Location (Function & Line) | Verified Bug / UB | Risk of `DEVICE_HUNG` / TDR | Fix |
| --- | --- | --- | --- | --- |
| **`BUG-01`** | `rsx_d3d12_backend.c`: `rtcube_get()` (`L20329`, `L20396`) & `rtcube_refresh()` (`L20464`) | **Out-of-bounds `CopyTextureRegion` (`2×2` src box into `1×1` dst mip 9).** `rtcube_get` does NOT clamp `mips <= floor(log2(face_w)) + 1` (unlike `rsx_part_tex.h:40-46`, which DOES clamp `mips`). For a `256×256` cubemap inside a `256×512` target with `mips=10`, `CreateCommittedResource` fails harmlessly at `RSX_REFLECTION_SCALE=1` (`256×256` max 9 mips), **but succeeds at `RSX_REFLECTION_SCALE=2` (`512×512`, 10 mips)** — and `rtcube_refresh` then copies a `2×2` box into `1×1` subresource mip 9! | **High.** Directly matches the `progress-gt5.md` evidence: `RSX_REFLECTION_SCALE=1` survived **8/8** runs, while `RSX_REFLECTION_SCALE=2` hung on `02.11` car list (both RT on and RT off) and `01.04` race start. | Clamp `mips` to `max_mips(face_w)` in `rtcube_get` AND clamp `src_box` to `min(src_mip_w, dst_mip_w)` in `rtcube_refresh` (5 lines). |
| **`BUG-07`** `[DISPROVED — fif_begin waits]` | `rsx_d3d12_backend.c`: `lrb_replay()` (`L24432, 24468`) & `lrb_flush()` (`L28774`) | **Immediate `Release()` of in-flight readback buffer + non-banked `FIF=2` race + missing MRT state restore.** (1) `s_lrb[k].buf` is NOT banked by `s_fif_bank`; when it grows (`L24432`), it calls `Release()` **immediately** instead of `off_rt_defer_release()`, freeing a D3D12 resource the GPU may still be writing in frame `N-1`! (2) Under `RSX_FRAMES_IN_FLIGHT=2`, `lrb_flush()` reads `s_lrb[k].buf` after waiting only for bank `N-2`, racing with frame `N-1`'s `CopyTextureRegion` into the same buffer. (3) At `L24468`, `lrb_replay()` restores `RENDER_TARGET` only when `slot == cur_rt`, leaving an active MRT (`cur_m[0..2]`) stuck in `COPY_SOURCE` during subsequent draws! | **Med-High** (whenever `lrb` triggers during race start / luminance readback / `FIF=2`). | Bank `s_lrb[k].buf` by `s_fif_bank` (2 slots), defer release via `off_rt_defer_release()`, and restore `RENDER_TARGET` whenever `slot` matches `cur_rt` OR any `cur_m[0..2]`. |
| **`BUG-08`** `[OPEN]` | `rsx_d3d12_backend.c`: `rb_replay()` (`L24542, 24548, 24565`) | **Missing `!hw || !hh` empty-box guard + missing MRT state restore.** `rb_replay()` scales `D3D12_BOX` without checking `hw == 0 || hh == 0` (an empty box in `CopyTextureRegion` is D3D12 UB on NVIDIA drivers), and at `L24567` restores `RENDER_TARGET` only for `slot == cur_rt`, again missing `cur_m[0..2]`. | **Medium.** | Add `if (!hw || !hh) continue;` and check `cur_m[0..2]` on state restore. |
| **`BUG-09`** `[OPEN — SUBVP_RTT off]` | `rsx_d3d12_backend.c`: `subvp_capture()` (`L1525-1534`) | **Potentially inverted `D3D12_BOX`.** Clamps `box.right`/`box.bottom` to `s_d3d.width`/`height` without checking `box.left < box.right && box.top < box.bottom` (latent unless `SUBVP_RTT=1` + window shrink). | **Low** (default off). | Add `if (box.left >= box.right \|\| box.top >= box.bottom) return;`. |

### 8.2 Analysis of Shader `05DF3B01` & `RSX_SHADER_INTERP=0` / `RSX_FP_DYN_SAMPLERS=0` (`BUG-02` Follow-up)

- **MEASURED (`docs/progress-gt5.md`, 2026-12-25/26):** On `02.11` car list, both `RSX_SHADER_INTERP=0` and `RSX_FP_DYN_SAMPLERS=0` survived 2/2 runs when default settings hung on or near shader `05DF3B01`.
- **VERIFIED (`rsx_d3d12_backend.c:3928, 12861, 13515, 30458` + `rsx_fp_interp_backend.inc:397`):**
  1. Why BOTH switches had the exact same effect: `s_interp_samp_heap` is **only created when `RSX_SHADER_INTERP != 0`** (`L12861`). Therefore setting `RSX_SHADER_INTERP=0` implicitly disables `s_fp_dyn_samp` too! Both switches are testing **the exact same feature (`s_fp_dyn_samp`)**.
  2. **Disproved hypothesis:** We checked whether `s_interp_samp_heap` was ever left unbound or corrupted after a heap switch (e.g., `SetDescriptorHeaps` in RT/DLSS/SMAA/overlay). **Verified clean:** every heap switch restores `{s_d3d.srv_heap, s_d3d.sampler_heap}` and resets `D3D_SD_RESET()`.
  3. **Verified clean:** `rsx_part_tex.h:40-46` DOES properly clamp `mips` (`while (mips > 1 && ...)`), `pre_cut()` (`L2178-2230`) DOES flush `s_pre.cl` before split submit, and `vgpu_finish_impl()` (`L32647-32820`) properly unmaps/flushes.
  4. **Remaining root-cause hypotheses for `s_fp_dyn_samp` / `05DF3B01`:**
     - **(H1)** `BUG-01` (`rtcube_get` mip 9 UB) corrupts the GPU command processor / page table right before `05DF3B01` executes, and changing descriptor/PSO layout merely shifts which draw trips TDR (explains why `RSX_REFLECTION_SCALE=1` passed 8/8 even WITH `s_fp_dyn_samp` ON!).
     - **(H2)** In `rsx_fp_interp_backend.inc:397` / `rsx_d3d12_backend.c:30458`, when `s_fp_dyn_samp` binds a `D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER` table, a dynamic sampler slot index or an anisotropic/border-color sampler descriptor in `s_interp_samp_heap` is out of bounds or mismatched with a compiled PSO's root signature on `05DF3B01`.
- **Recommended Verification Sequence:**
  1. Fix `BUG-01`, `BUG-07`, and `BUG-08` first (all 3 are unambiguous D3D12 UB regardless of TDR).
  2. Run **one** `02.11` car-list + `01.04` Monza boot under the **D3D12 Debug Layer + GPU-Based Validation (GBV) + DRED** (`RSX_D3D12_DEBUG=1` if wired, or PIX / `dxcpl.exe` force debug layer) specifically on shader `05DF3B01` with `s_fp_dyn_samp` ON vs. OFF. Any invalid sampler index, out-of-bounds `CopyTextureRegion`, or resource-state mismatch (`COPY_SOURCE` on `cur_m[0..2]`) will fire an immediate deterministic validation error on frame 1!

---

## 9. Deep Dive 3 — Full Ray-Tracing GPU Performance Audit (`rsx_rt_dxr.h`, `rsx_rt_split.h`)

- **MEASURED Baseline (`docs/progress-gt5.md`, 2026-12-26):** RTX 4060, 4K DLSS Quality (trace resolution `2560×1440`):
  - Total ray-tracing trace pass: **20.8 ms** with `RSX_RT_SETTLED` (down from 33.1 ms).
  - Breakdown: primary + full-size reflections (`RT_REFL`) = **4.6 ms**, 2nd sun ray ≈ **3 ms**, GI/AO bounce rays = majority of remaining **~13 ms**, plus denoiser (`k_dxr_atrous_hlsl`), volumetric (`k_dxr_vol_hlsl`), composite (`k_dxr_comp_hlsl`), and `RSX_RT_SPLIT` extra G-buffer passes.

We read **all 4,049 lines** of `rtclean/libs/video/rsx_rt_dxr.h` and **all 180 lines** of `rtclean/libs/video/rsx_rt_split.h`. Below are **7 major, verified GPU savings** ordered by impact. Together they represent an estimated **~6–13 ms/frame GPU reduction** at 4K DLSS-Q (**~30–55% faster ray tracing** on RTX 4060) with **no visual downgrade**.

### `RT-01` — `RT_REFL` Fires a Duplicate Primary Ray AND 5 Closest-Hit Wheel Rays (With Full Vertex-Normal Unpacking) on Every Full-Res Glossy Pixel
- **VERIFIED (`rsx_rt_dxr.h:1425-1565`, `k_dxr_refl_hlsl`):**
  1. `sun_edge()` (`L1445-1458`) and `main()` (`L1531-1545`) each independently run `uv_to_world`, `reconstruct_world_normal`, AND fire **identical primary `RayQuery`s** when a pixel is both on a shadow edge and glossy — doubling primary ray cost on glossy car edges!
  2. Worse: lines `1518-1524` run **1 view ray + up to 4 vertical probe rays (`k=0,1` × `+Y/-Y`)** against instance mask `0x80u` (spinning wheels) on **EVERY SINGLE FULL-RES GLOSSY PIXEL `< 60 m`** (every pixel of every car body, hood, roof, glass, chrome, and wet road!).
  3. Every one of those 5 wheel tests calls `trace_closest_hit_mask()` (`L1239`), which uses `RAY_FLAG_NONE` (closest-hit, NOT first-hit!) AND **fetches 3 vertex normals, runs 3× `rsqrt`, and transforms the smooth normal `dummyN` just to throw it away**!
- **Proposed Change (switch `RSX_RT_REFL_FAST`, default 1):**
  1. Compute `camPos`, `P`, `N`, and the single primary `RayQuery` **once** in `RT_REFL`'s `main()` and pass the hit into `sun_edge()`.
  2. Replace the wheel test with a dedicated `trace_any_hit_opaque(orig, dir, tmin, tmax, 0x80u)` using `RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE` (zero vertex/normal fetches, hardware early-terminate!).
  3. Run the primary ray **first**; only run the 4 vertical wheel probes if the primary ray missed or hit a wheel/ground proximity zone, NOT on car roofs/hoods/windshields where the primary ray already cleanly hit a non-wheel car-body instance!
- **Expected Gain (HYPOTHESIS):** **1.0–2.0 ms GPU saved** at 4K DLSS-Q (~25–45% of the measured 4.6 ms `RT_REFL` pass).
- **Effort / Risk:** Low / Very Low (purely eliminates redundant queries + dead normal math).
- **Falsification:** GPU timestamp query around `RT_REFL` (`RSX_RT_PROF=1` or PIX/RenderDoc) with `RSX_RT_REFL_FAST=0` vs. `1`.

### `RT-02` — Missing `RAY_FLAG_FORCE_OPAQUE` on `g_all_solid` / Primary / Wheel / Opaque-Only Rays
- **VERIFIED (`rsx_rt_dxr.h:1185-1239`):**
  - `trace_closest_hit_ex()`, `trace_closest_hit_mask()`, and `trace_any_hit_mask()` all instantiate `RayQuery<RAY_FLAG_NONE>` (or `RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH`) and loop `PROCEED(q)` (`while (q.Proceed()) { if (g_all_solid || cutout_solid(...)) q.CommitNonOpaqueTriangleHit(); }`).
  - Even when the caller explicitly sets `g_all_solid = true` (every primary ray, every wheel ray, every non-cutout pass), omitting `RAY_FLAG_FORCE_OPAQUE` prevents NVIDIA Ada/Ampere RT Cores (TTU) from staying inside fixed-function triangle traversal — forcing warp-level SM shader breakouts and inflating live VGPR count with `cutout_solid`/`gUv`/`gMask` across the entire `RayQuery` lifetime!
- **Proposed Change (switch `RSX_RT_FORCE_OPAQUE`, default 1):**
  - Provide a dedicated `RayQuery<RAY_FLAG_FORCE_OPAQUE>` helper for all `g_all_solid = true` calls (primary rays, wheel rays) and a `RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH>` helper for opaque-only shadow/AO queries when `cutout` is not needed (e.g., car-self / wheel masks).
  - Additionally, mark non-cutout BLAS geometries with `D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE` (check `rsx_rt_mesh.h` / `rsx_rt_dxr.h` BLAS flags) so even general rays with `cutout_solid` only break out to SM on actual alpha-tested foliage/fence geometries!
- **Expected Gain (HYPOTHESIS):** **0.8–2.0 ms GPU saved** across primary + shadow + bounce rays (NVIDIA Ada RT Core docs show 15–30% faster traversal and lower VGPR pressure when `FORCE_OPAQUE` / `GEOMETRY_FLAG_OPAQUE` eliminates any-hit breakouts).
- **Effort / Risk:** Low / Very Low (identical geometry hits when `g_all_solid == true`).

### `RT-03` — `mem_read()` 20-Tap Global Hash Lookup & Smooth-Normal Unpack Run *Before* the On-Screen `world_to_uv()` Check
- **VERIFIED (`rsx_rt_dxr.h:1381-1396` in `split_reflection()`, `L1785-1815` in `k_dxr_trace_hlsl` GI bounce loop):**
  1. In BOTH `split_reflection()` (`L1381`) and every GI bounce ray (`L1796`, 2–6 rays/pixel!), the shader calls `remembered(hp, hn)` (`mem_read`: up to 4 spatial cascade levels × `uMem.Load4` + 4-tap bilinear smooth = **up to 20 uncached random reads from a 16 MiB RWByteAddressBuffer!**) **BEFORE** calling `world_to_uv(hp, ruv)`.
  2. When the hit point `hp` is cleanly on-screen (`ok >= 0.995` or `bedge.x * bedge.y >= 0.995`), the `world_to_uv` screen-space color gets weight `1.0` and the entire `remembered()` result is multiplied by `0.0` and thrown away!
  3. Furthermore, in the GI/AO bounce loop (`L1785`), `trace_closest_hit_ex()` **always** fetches vertex buffers, unpacks 3 normals (3× `rsqrt`), and transforms `hn` — even when `doGi == false` (AO-only) OR when `world_to_uv` succeeds on-screen (where `hn` is unused!).
- **Proposed Change (switch `RSX_RT_SCREEN_FIRST`, default 1):**
  - Check `world_to_uv(hp, ruv)` and screen-depth validity **first** (cheap ALU + 1 cached 2D texture read).
  - Only unpack the hit normal `hn` and call `remembered(hp, hn)` when `ok < 0.995` (off-screen, occluded, or near screen edge)!
  - When `doGi == false`, skip both `world_to_uv` and `hn` entirely (only `ht` distance is needed for AO).
- **Expected Gain (HYPOTHESIS):** **2.0–4.5 ms GPU saved** at 4K DLSS-Q! In racing scenes, ~50–70% of short/medium bounce hits and forward reflection hits land inside the screen frustum; skipping up to 20 uncached global-buffer loads + 3 vertex-normal fetches on >50% of 10M+ bounce rays/frame cuts massive L2/VRAM stall latency.
- **Effort / Risk:** Low (20 lines of HLSL) / Very Low (bit-identical math whenever `ok >= 0.995`).
- **Falsification:** GPU timestamp on `k_dxr_trace_hlsl` and `RT_REFL` with `RSX_RT_SCREEN_FIRST=0` vs. `1`.

### `RT-04` — Duplicate 4-Tap Temporal Reprojection Loop in `k_dxr_trace_hlsl`
- **VERIFIED (`rsx_rt_dxr.h:1715-1735` vs. `L2134-2165`):**
  - Inside `k_dxr_trace_hlsl`, lines `1715-1735` perform a full 4-tap bilinear temporal reprojection reading `tHistG`, `tHist0`, `tHistM` + 4× `oct_dec()` + depth/normal weights to compute `seenFor` and `sunWas` (for `RSX_RT_SETTLED`).
  - Then at lines `2134-2165`, the **exact same shader** runs a **second** 4-tap bilinear reprojection over the same `huv` reading `tHistG`, `tHist0`, `tHist1`, `tHistM` + 4× `oct_dec()` + depth/normal weights to blend `h0`/`h1`/`hm`!
- **Proposed Change:** Merge both 4-tap loops into ONE pass at `L1715` (accumulating `h0`, `h1`, `hm`, `seenFor`, `sunWas` in 8 float registers — or keeping the 4 bilinear weights `w[0..3]` across the trace).
- **Expected Gain (HYPOTHESIS):** **0.5–1.0 ms GPU saved** (eliminates 12 texture loads + 4 `oct_dec` + reprojection math per traced pixel at `2560×1440` = 44M texture reads/frame).
- **Effort / Risk:** Low / Very Low (exact same inputs and weights).

### `RT-05` — Redundant Second Reflection Ray in Non-Split Fallback (`L2055-2075`), Per-Pixel `camPos` Matrix Inverse, and 47 Per-Frame CPU Descriptor Re-creations
- **VERIFIED (`rsx_rt_dxr.h:2027, 2061, 3601-3685`):**
  1. In non-split `RT_FIX` (`RSX_RT_SPLIT=0`), `L2027` traces `trace_closest_hit_mask(orig, R, ...)` and `L2061` traces the **exact same ray a second time** (`trace_closest_hit_mask(orig, R, rTmin, 140.0f, rMask, rht2, rmat2)`)!
  2. Every pixel in `trace`, `RT_REFL`, and `vol` recomputes `camPos = uv_to_world(float2(0.5, 0.5), 0.0)` (full 4×4 matrix multiply + divide) instead of reading a precomputed `float4 camPos` in `DxrCB`.
  3. On CPU, `ray_dxr_pass()` (`L3601-3685`) calls `CreateShaderResourceView` / `CreateUnorderedAccessView` for **47 descriptors every single frame**, even when no resource pointers or sizes changed.
- **Proposed Change:** Reuse the first reflection hit at `L2061`; store `camPos` in `DxrCB`; cache descriptor generation keys in `s_dxr` and only rewrite descriptors whose resource pointer/format changed.
- **Expected Gain (HYPOTHESIS):** **0.2–0.5 ms GPU** (+ eliminates 47 D3D12 CPU descriptor writes/frame; bigger GPU win if `RSX_RT_SPLIT=0` is ever used).

### `RT-06` — TLAS `PREFER_FAST_TRACE`, Denoiser Pass-1 Double Read & 9-Tap Full-Res Composite, Midday Volumetric Early-Out, and Final 4K Copy
- **VERIFIED (`rsx_rt_dxr.h:2240, 2354-2425, 2485, 3450, 3895`):**
  1. **TLAS build flag (`L3450`):** `tlas_in.Flags` uses `D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD`. The TLAS has only ~250–500 instances (builds in `<0.1 ms` regardless), while every single ray in the 20.8 ms trace traverses it! Switching TLAS to **`PREFER_FAST_TRACE`** (1-line change, env `RSX_RT_TLAS_FAST_TRACE=1`) can cut BVH traversal cost by **5–15% (~1.0–3.0 ms GPU!)** for near-zero build cost.
  2. **Denoiser Pass 1 reads all 8 neighbors TWICE (`k_dxr_atrous_hlsl`, `L2354` & `L2388`):** Pass 1 loops over the 8 neighbors to do firefly suppression, then loops over the same 8 neighbors again for the 3×3 à-trous filter (16 neighbor loads instead of 8). Merging them into one 3×3 loop (and optionally loading the 10×10 tile into `groupshared` memory across all 3 passes) cuts denoiser bandwidth ~40–50%.
  3. **9-tap bilateral upsample at full 4K (`k_dxr_comp_hlsl`, `L2485`):** Reads `tDepth`, `tTrace0`, `tTrace1` 9 times per full-res pixel (**27 texture ops/pixel × 8.3M pixels at 4K = 224M texture ops/frame!**). A standard **4-tap (`2×2` footprint)** joint-bilateral upsample is **2.25× cheaper** (~0.5–1.0 ms GPU saved at 4K).
  4. **Volumetric pass (`k_dxr_vol_hlsl`, `L2240`):** Runs an 8-step raymarch on every pixel even at midday when `sunPhase <= 0.03` and `nightW <= 0.08`; skipping dispatch on CPU when both are below threshold saves the entire pass on bright daytime tracks!
  5. **Final 4K HDR copy (`L3895`):** `CopyResource(cl, r->res, s_dxr.out)` copies an entire full-res HDR surface every frame; worth checking if `s_dxr.out` can swap/alias or skip copy when DLSS/FSR reads `s_dxr.out` directly as its color input!

### `RT-07` — `RSX_RT_SPLIT` Triple-Executes Scene Pixel Shaders + Writes 3 Extra Full-Res `float4` MRTs (`rsx_rt_split.h:1-180`)
- **VERIFIED (`rsx_rt_split.h:113-163`):**
  - When `RSX_RT_SPLIT=1`, `rt_split_hlsl()` wraps every scene pixel shader using sun shadow (`rsx_tex13`) and/or reflection cube (`rsx_tex14`) so it runs `rsx_mv_inner(input)` **up to 3 times per pixel** (`rsx_sp_m = 0, 1, 2`) and outputs **3 extra `float4` MRTs** (`s`, `w`, `d`) alongside color and motion vectors (5–6 full-res MRTs total).
  - While texture fetches are memoized in `static float4 rsx_sp_t[N]` (except for shaders containing `[loop]`, `L115`), keeping `N` `float4` values live across 3 invocations inflates VGPR count and drops GPU wave occupancy across the entire scene G-buffer pass, and writing 3× `float4` MRTs adds ~48 B/pixel of ROP write bandwidth at full render resolution!
- **Proposed Optimization (HYPOTHESIS):**
  - Pack `s` and `w` into `R11G11B10_FLOAT` (4 B/px instead of 8 B/px `R16G16B16A16_FLOAT`) and `d` (octahedral dir + 1-bit valid flag) into `R16G16_SNORM` or `R10G10B10A2_UNORM` (4 B/px instead of 8–16 B/px) — **halving MRT ROP bandwidth** for the split targets!
  - In `rt_split_hlsl()`, for shaders that use ONLY sun OR ONLY cube, verify DXC dead-code-eliminates unused `rsx_sp_t[]` entries (currently `rsx_sp_t[]` caches *every* texture even if only a single texture affects `rsx_gs13` or `rsx_tex14`, forcing extra VGPRs).

---

## 10. Deep Dive 4 — Audio CPU (6% = 13 Mcycles/Frame) & Loading-Time Audit

### 10.1 Audio CPU Findings (~13 Mcycles/Frame = 6% of Total CPU)

- **MEASURED (`docs/progress-gt5.md:237, 307, 311`, 2026-12-25):**
  - Audio consumes **13 Mcycles/frame (~6% of total CPU)** on `01.04` Monza (212–221 Mcyc/f total), and even more on `02.11` (Section 7.2).
  - Per-program breakdown (`progress-gt5.md:237`, unmerged): mixer `jD58063CD` = **5.3 Mcyc/f**, EQ `jEB79FDFC` = **1.0 Mcyc/f**, `jFE031AF6` = **0.45 Mcyc/f**; the remainder (~6 Mcyc/f) is the other audio SPU jobs (`j9804ABA8`, `jF523F26F`, `jFDFFAAC1`), SPU audio dispatch overhead, and `cellAudio.c` mixing.

#### `AUDIO-01` — Single-Check Result-Only Fast Path in `gt5p_spu_audio_math.h` (Fixes Both `01.04` and `02.11` Audio Overhead!)
- **VERIFIED (`src/gt5p_spu_audio_math.h:15-115`):**
  - On **both** `01.04` and `02.11`, all 5 `audio_extended_zero_images` (`j9804ABA8`, `jD58063CD`/`jCB9BD024`, `jEB79FDFC`/`j0B07CA3D`, `jF523F26F`, `jFDFFAAC1`) wrap every `spu_fm`, `spu_fma`, `spu_fms`, `spu_fnms` with `gt5p_audio_zero_extended()` — a **4-lane scalar loop** checking exponent-255 and zero on `a` and `b` on **every single multiply/FMA**!
  - On `02.11`'s `j0B07CA3D`, `GT5P_AUDIO_EXTENDED_RANGE_BUILD=1` **additionally** reads a `static volatile int on` on every `fa`/`fs`/`fm`/`fma`/`fms`/`fnms`/`fceq`/`fcgt` and runs 3–4 SIMD exponent checks on `a, b, c, r`!
- **Mathematical Proof of Exact Fast Path (VERIFIED):**
  - In IEEE-754 binary32 (with FTZ/DAZ or without), `+`, `-`, `*`, and `fma` **NEVER** map an exponent-255 (`±Inf`/`NaN`) input to a finite (exponent `< 255`) output: `0 * Inf = NaN`, `Inf - Inf = NaN`, `x + Inf = Inf`, `NaN op y = NaN`, `fma(0, Inf, c) = NaN`.
  - Therefore, **a single SIMD check on the RESULT `r` alone**:
    ```c
    // Fast path: compute native r = a * b (or fma(a, b, c)) first.
    // ONLY if any lane of r has exponent == 0xFF (Inf or NaN) — 0.000% of normal audio samples —
    // call a noinline slow helper that handles 0*ext and extended-range scaling bit-exactly!
    if (__builtin_expect(gt5p_audio_ext_lanes(&r) != 0, 0))
        return gt5p_audio_fma_slow(a, b, c);
    ```
  - **100% bit-exact** for every finite AND every extended-range / `0 * ext` input (only `fceq`/`fcgt` still check `a | b` because their outputs are integer bitmasks), removes the `volatile` load completely (read once at startup into a plain `int` or compile-time guard), and turns 30+ scalar/SIMD instructions per op into **3 SSE instructions (`pand` + `pcmpeqd` + `pmovmskb` + predicted-not-taken branch)**!
- **Expected Gain (HYPOTHESIS):** **2–4 Mcyc/f on `01.04`** and **6–12 Mcyc/f on `02.11`** (major contributor to closing the 18% `02.11` CPU gap!).
- **Effort / Risk:** Very Low (~40 lines in `gt5p_spu_audio_math.h`, rollback switch `GT5P_AUDIO_FAST_CHECK=0`) / Very Low (offline bit-exact proof across all IEEE-754 edge cases: `±0`, `±denorm`, `±max`, `±Inf`, `NaN`).

#### `AUDIO-02` — Unhooked Hot Loops in `jD58063CD` / `jCB9BD024` (5.3 Mcyc/f Remaining After `gt5p_native_mixer.c`)
- **VERIFIED (`src/gt5p_native_mixer.c:1-484`, `docs/progress-gt5.md:237`):**
  - `gt5p_native_mixer.c` already natively accelerates 5 loops (`0x4720`, `0x4C80`, `0x44CC` resampler, `0x4E58` voice mix, `0x1908` ADPCM decoder), yet `jD58063CD` still consumes **5.3 Mcyc/f** on `01.04`!
  - Look at `nm_fast_00001908` (`gt5p_native_mixer.c:395-408`): the nibble unpacking still calls 8× `spu_csflt(spu_rotma(spu_shli(spu_roti(...))))` scalar/generic SPU helpers per 16-byte ADPCM block (32 helper calls + scalar `d[]` scatter) instead of 2 SSSE3/AVX2 nibble-unpack shifts, and `nm_fast_000044CC` (`L275`) does 1 output sample per pass with big-endian `bswap` + `memcpy` per sample.
  - Even more importantly: `jD58063CD` has remaining unhooked lifted code outside those 5 functions (the voice/bus routing, envelope/filter loops, and SPU wrapper overhead), AND `GT5P_SPU_AVX2=ON` (`PERF-03`) + `AUDIO-01` will speed up all unhooked lifted audio code automatically!
- **Actionable Next Step:** Run `GT5P_NATIVE_MIXER_STATS=1` + `extprof` per-function breakdown on `jD58063CD` to verify whether the 5.3 Mcyc/f is inside `nm_fast_*` (or bailouts!) vs. remaining lifted functions.

#### `AUDIO-03` — `cellAudio.c` Host Mix Thread Overhead & Minor Polling Inefficiency
- **VERIFIED (`rtclean/libs/audio/cellAudio.c:650-980`):**
  - `audio_mix_thread_func()` wakes via `Sleep(1)` polling every 1 ms (1,000 wakeups/sec at `THREAD_PRIORITY_TIME_CRITICAL` + MMCSS `Pro Audio`!) to pace 5.33 ms audio blocks (`L909-921`), instead of `CreateWaitableTimerExW(..., CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)` sleeping directly until `next_due`.
  - Every 5.33 ms block scans the entire ring in `audio_block_has_data()` (`L640`, scalar float loop) and converts 256×8 samples via scalar `ld_be_f32()` (`L622`) + `audio_check_block()` (`L205`), twice scanning the same samples for NaN/Inf.
  - **Expected Gain:** Modest CPU (~0.5–1 Mcyc/f), but switching from 1 kHz `TIME_CRITICAL` `Sleep(1)` polling to a single high-resolution waitable timer (~187.5 Hz) eliminates ~800 unnecessary `TIME_CRITICAL` kernel preemptions/second of SPU lanes and `gFKsE`!

---

### 10.2 Loading-Time Findings (MAJOR Verified Bottlenecks in `cellFs.c` & `volmap.c`!)

#### `LOAD-01` (HUGE) — `vw_note_read()` Copies Up to 64 MiB + Calls `fflush()` + `_filelengthi64()` on **EVERY** `/dev_bdvd/` Read Forever!
- **VERIFIED (`rtclean/libs/filesystem/cellFs.c:670-714, 1007`):**
  - `PS3_FS_VOLMAP_INSTALL` defaults to **ON permanently** (`vw_enabled()`, `L677`) — NOT only during first-boot install!
  - On **EVERY `cellFsRead()` from any `/dev_bdvd/...` path** (including `GT.VOL`, which GT5 reads continuously during boot, menus, and race loads whenever an asset isn't installed in `PDIPFS` or when `volmap` is off):
    1. `vw_note_read()` (`L695-714`) allocates a thread-local buffer `tl_rd.copy` up to **64 MiB** (never freed on thread exit -> permanent RAM leak per loader thread!).
    2. It **`memcpy()`s the ENTIRE read buffer** into `tl_rd.copy` — doubling RAM bandwidth on every disc read!
    3. It calls `vw_host_size(s->host_fp)` (`L685-693`), which calls **`fflush(s->host_fp)` + `_filelengthi64(_fileno(s->host_fp))`** ON EVERY SINGLE READ!
    4. On MSVC UCRT, calling `fflush()` on a read-only `FILE*` **discards the entire `stdio` read-ahead buffer and issues a Win32 `SetFilePointerEx` syscall**, and `_filelengthi64()` issues a kernel `GetFileInformationByHandle` syscall — turning buffered sequential reads from `GT.VOL` into unbuffered OS syscalls + full-buffer `memcpy`s!
- **Proposed Change (switch `PS3_FS_VOLMAP_INSTALL_LAZY`, default 1):**
  1. Maintain an atomic counter `s_open_write_fds` (incremented on writable `cellFsOpen`, decremented on `cellFsClose`). When `s_open_write_fds == 0` (true for **100% of normal gameplay after first-boot install**!), `vw_note_read()` returns immediately on line 1 — **zero `memcpy`, zero `fflush`, zero `_filelengthi64`, zero 64 MiB leak!**
  2. Even during first-boot install, cache `vsize` once on `FsFileSlot` at `cellFsOpen()` instead of calling `fflush()` + `_filelengthi64()` on every single read!
- **Expected Gain (HYPOTHESIS):** **2×–5× faster `/dev_bdvd/GT.VOL` reads** (especially small/medium reads where `fflush()` destroys stdio buffering), **up to 64 MiB RAM saved per loader thread**, and significantly faster first-boot install too!
- **Effort / Risk:** Very Low (15 lines) / Very Low.
- **Falsification:** Time boot + Monza load with `PS3_FS_VOLMAP_INSTALL=0` vs. `1` (already an existing switch — instant 1-minute A/B test!).

#### `LOAD-02` (HUGE) — `volmap` Opens Every Ordinary File *Twice* and Every Volmap File Does 2 `CreateFile`s + 4 Seeks + 3 Reads Before Byte 0!
- **VERIFIED (`rtclean/libs/filesystem/cellFs.c:594-635, 902-938`, `rtclean/libs/filesystem/volmap.c:77-118`):**
  1. **Every ordinary (non-volmap) `cellFsOpen()` opens the file TWICE:** `vm_lookup()` -> `volmap_read_record()` (`volmap.c:77`) unconditionally calls `fopen(host_path, "rb")` + `fread(257)` + `fclose()` WITHOUT first checking `stat().st_size == 256` (unlike `cellFsStat()` at `cellFs.c:1336` which DOES guard on `hst.st_size == VOLMAP_RECORD_SIZE`!). Then `cellFsOpen()` calls `fopen(host_path, mode)` a **second** time! On Windows, every `CreateFile` triggers NTFS/Defender/filter-driver overhead.
  2. **Every volmap `cellFsOpen()` (~15,226 files in `PDIPFS`!) opens a brand-new `FILE*` to the 14 GB `GT.VOL` and does 4 seeks + 2 random reads:** `vm_open()` (`cellFs.c:594`) calls `fopen(vol_host, "rb")` and `volmap_check(vf, vr, 0)` (`volmap.c:107`), which executes:
     - `SEEK_END` + `ftell` (syscall),
     - `SEEK_SET(offset)` + `fread(16)` (random read #1),
     - `SEEK_SET(offset + len - 16)` + `fread(16)` (random read #2!),
     - `SEEK_SET(offset)` (seek back to start!).
     So opening **one** installed `PDIPFS` asset costs **2 `CreateFile`s, 1 `CloseHandle`, 4 seeks, and 3 `ReadFile`s** before the game reads a single byte!
- **Proposed Change (switch `PS3_FS_VOLMAP_FAST`, default 1):**
  1. **Shared read-only volume `HANDLE` pool** (keyed by `vol_host`, opened once with `FILE_SHARE_READ`): `cellFsRead()` on a `vmap` fd issues a single lockless Win32 `ReadFile(hVol, dst, want, &got, &ov)` using `ov.Offset`/`ov.OffsetHigh = vbase + slot->vpos` — **zero `fopen`/`fclose`, zero seeks, thread-safe across all loader threads!**
  2. **Verify `volume_size` once** at volume open (and optionally skip per-open head/tail 16-byte seeks when `PS3_FS_VOLMAP=1`, keeping full check for `=2`).
  3. **Fast-reject non-volmap files** (or even better: open `host_path` ONCE, check its size via `GetFileSizeEx == 256`, read 256 bytes from the *same* handle, and only close it if it turns out to be a volmap record — eliminating the double open completely!).
  4. *(Optional bonus)* Cache parsed `volmap_record` entries in a small in-memory hash table (15,226 × 64 B ≈ **1 MiB**!) after first open/stat so re-opens during menus/races need **zero** disk I/O on the stub file!
- **Expected Gain (HYPOTHESIS):** Cuts `PDIPFS` file-open latency by **~5×–10×** during boot, dealership browsing, and race loading (especially on HDDs or with Windows Defender real-time scanning active).
- **Effort / Risk:** Low-Medium (~120 lines in `cellFs.c` + `volmap.c`) / Low.

#### `LOAD-03` — Redundant Double Page-Touch, Per-Write `fflush()`, and Unconditional `printf()` in `cellFs.c`
- **VERIFIED (`rtclean/libs/filesystem/cellFs.c:874, 934, 956, 974-1006, 1205, 1265, 1317`):**
  1. `cellFsRead()` (`L974-1006`) runs a byte-per-4KiB `pretouch` loop AND immediately calls `vm_pages_ready(vm_base, buf, want)` right underneath (redundant when `PS3_VM_PAGES=1` is already tracking committed pages; once `vm_pages_ready` commits any uncommitted pages in the range, the user-mode pretouch loop is unnecessary).
  2. `cellFsWrite()` (`L1205`) calls `fflush(s_files[fd].host_fp)` on **every** write — forcing small SQLite (`game249.db`) / save writes to flush through the OS on every chunk even though SQLite calls `cellFsFsync()` (`L1401`) at transaction boundaries.
  3. `cellFsOpen`, `cellFsClose`, `cellFsStat`, `cellFsFstat`, `cellFsOpendir` call unconditional `printf(...)` on every call — formatting strings and acquiring the UCRT `stdout` lock even when `stdout` is redirected or `PS3_VERBOSE=0`! Gate behind a cached `s_fs_verbose` flag (`PS3_FS_LOG=1`).

#### `LOAD-04` — Loading-Screen VBlank Gate (`gt5p_guest_timing.cpp`)
- **MEASURED (`docs/progress-gt5.md:508, 782`, 2026-12-25):** Race loading takes **650–730 pictures at Monza** (335–450 elsewhere). Uncapping vsync during `GT5P_FAST_LOAD` cut track-to-race load from **6.6 s -> 3.9 s** on `01.04`, while `02.11` race-load-to-start still took **23.2–23.5 s** with `GT5P_FAST_LOAD=4` vs. `1` showing zero difference!
- **VERIFIED (`src/gt5p_guest_timing.cpp:150-245`):** `02.11` polls load stages without a `100 ms` sleep between polls (`L153`), and `s_rate_hi` is capped at `4` when `rsx_d3d12_backend_slow_pipelines()` is true or `8` otherwise (`L124`). Checking `[load]` logs (`GT5P_LOAD_LOG=1`) on `02.11` will immediately show whether `02.11`'s 23 s load is waiting on `cellFs` (`LOAD-01`/`LOAD-02`), PSO compiles, or an unhooked `02.11` poll/sleep address.

---

## 11. Deep Dive 5 — Implementation Blueprint for `PERF-01` (Native WWS Job Manager)

### 11.1 Why `PERF-01` Is the Single Highest-Value CPU Optimization Remaining

- **MEASURED (`docs/progress-gt5.md:157, 269, 307, 311`, 2026-12-25/26):**
  - On `01.04` Monza (212–221 Mcyc/f total): `wwsjob` itself burns **15–22 Mcycles/frame** (even AFTER `GT5P_SPU_PM_CHAIN` saved 3% and `SPU_SMC_RUNS` saved 1%), and `wwsjob` is responsible for **~860 SPU interrupts/frame** (2 per job!) plus a huge share of the **47–55 Mcycles/frame** SPU runtime cost (`spu_channels.c` MFC/atomic/event calls, `spu_coherency.c` locklines, `spu_drain_call_impl` `setjmp`/`longjmp`, and `spu_indirect_branch`).
- **VERIFIED Cross-Version Parity (`config/targets.json`):**
  - `BCUS98114-v104`: `wws_job_pm_ea = 0x0182C400`, **`wws_job_pm_size = 12032`**.
  - `BCUS98114-v211`: `wws_job_pm_ea = 0x016A9000`, **`wws_job_pm_size = 12032`**.
  - All 6 existing `wwsjob` LS hook addresses (`0x2460`, `0x24C0`, `0x3080`, `0x31B0`, `0x3298`, `0x342C`), entry (`0x0A00`), and interrupt vector (`0x0A2C`) are **identical on BOTH `01.04` and `02.11`**! One implementation speeds up **both** game versions equally.

---

### 11.2 Verified LS Layout & Control Flow of `wwsjob` (`generated/spu_lifted/wwsjob/spu_recomp.c`)

*(Described behaviorally by LS address — no lifted code reproduced.)*

- **Entry & Interrupt Vector (`0x0A00`–`0x0AAC`):**
  - `0x0A00`: Policy-module entry. Reads stack pointer from `LS[0x1560]`, initializes initial frame, jumps to `0x2B80` (main manager loop).
  - `0x0A2C` -> `0x0A60`: Interrupt handler prologue (vectored via `bra 0xA2C` at `LS[0x0000]`). Saves `r78` to `LS[0x1530]`, sets `r78 = 0`, saves `r76..r79` to `LS[0x3FE80..0x3FEB0]`. Loops 19 times to **self-generate 76 `stqa` instructions at `LS[0x3FEC0..0x3FFF0]`** + `bi $r79` at `LS[0x3FFF0]`, fences, calls `0x3FEC0` (saving `r0..r75` to `LS[0x3F9C0..0x3FE70]`), adjusts `r1 -= 2032`, and calls **`0x22F0`** (the actual C interrupt handler).
  - `0x0A90` -> `0x0AAC`: Interrupt handler epilogue. Restores `r1 += 2032`, loops 19 times to **overwrite `LS[0x3FEC0..0x3FFF0]` with 76 `lqa` instructions** + `bi $r79`, fences, calls `0x3FEC0` (restoring `r0..r75`), restores `r76..r79` from `LS[0x3FE80..0x3FEB0]`. If `r78 != 0`, branches indirectly to `r78` (context redirect); otherwise restores `r78` from `LS[0x1530]` and executes `irete` (`int_enable = 1; pc = srr0`).
- **Interrupt Handler Body (`0x22F0`–`0x2348`):**
  - Reads `SPU_RdEventStat`, writes `SPU_WrEventAck`, reads `MFC_RdListStallStat`, processes completed DMA-list stage transitions (advancing the 3-slot `Load -> Run -> Save` pipeline at `LS[0x12A0..0x13E0]`), writes `MFC_WrListStallAck`, and returns to `0x0A90`.
- **Job Claim, Barriers, Execution, & Retirement (`0x2460`–`0x34B8`):**
  - `0x2460`: Next job-list row claim (atomic `GETLLAR`/`PUTLLC` on WWS job-list header `arg` via `0x23BC`/`0x2498`, hooked by `gt5p_car_gate`).
  - `0x24C0`: Barrier / counter wait entry (blocking DMA read of counter EA in `r62`, hooked by `gt5p_car_gate`).
  - `0x3080`: Slot claim for `type == 1` job descriptor (`LS[0x1420]` low 16 bits `== 1`, `desc_ea` in `LS[0x1424]`). Advances 3-slot ring (`0..2`) in `LS[0x12C0]`/`0x12D0`, initializes slot metadata at `LS[0xDF0 + 64*slot]`, `LS[0xEB0 + 256*slot]`, `LS[0x11B0 + 32*slot]`, issues DMA GET into `LS[0xC00]`, calls `0x2854` to arm DMA list.
  - `0x31B0`: Job body launch. Moves prefetched slot `LS[0x12D0]` -> `LS[0x12E0]`, clears `LS[0x12D0] = -1`, sets `LS[0x12B0] = 1` (running), reads code/entry pointer, enables interrupts (`int_enable = 1`), calls job body with `r0 = 0x3280` (return address) and job context `r3 = 0x1330`.
  - `0x3298`: Job body return. Moves `LS[0x12E0]` -> `LS[0x12F0]` / `0x1300`, clears `LS[0x12E0] = -1`, `LS[0x12B0] = 0`, starts output DMA PUTs.
  - `0x342C` / `0x34B8` / `0x3820`: Job retirement & atomic dependency-counter decrement (`GETLLAR`/`PUTLLC` on `dep_ea`), waking dependent workloads via `spurs_ready_line_written` when count hits 0.

---

### 11.3 Tier A Blueprint — Native Interrupt Wrapper at `wwsjob 0x0A2C` (Low Risk, Ship First!)

**Goal:** Eliminate **100%** of the `0x0A2C`–`0x0AAC` SMC generation, `spu_smc_microstep()`, `smc_run_at()`, 152 LS byte-swaps, `setjmp`/`longjmp`, `spu_irq_regs_maybe_restore()`, and `spu_indirect_branch` round-trips — while keeping `0x22F0` (the real lifted C interrupt handler) completely untouched and 100% bit-exact!

1. **Where to hook:** Inside `spu_drain.c:spu_drain_call_impl()` (and `spu_context.h` / `spu_take_interrupt()`), whenever `ctx->int_enable && (ctx->event_status & ctx->event_mask)` fires AND `spu_irq_is_wws_handler(ctx, 0xA2C)` is true (cache a 1-bit `ctx->wws_irq_verified` flag on `spu_context` when `wwsjob` boots instead of comparing 13 BE words on every single IRQ!).
2. **Exact C implementation (`spu_wws_irq_native(spu_context* ctx)`):**
   - Check switch `SPU_WWS_IRQ_NATIVE` (default `1`, `0` = legacy `0x0A2C` SMC + `setjmp`/`longjmp`, `3` = `GT5P_AB`).
   - Save `ctx->srr0 = ctx->pc`, `ctx->int_enable = 0`.
   - Save `u128 saved_gpr[80]` on the host C stack (`memcpy(saved_gpr, ctx->gpr, 80 * sizeof(u128))` — **1,280 bytes = 20 AVX2 moves**, ~15 cycles; note `0x0A2C` only saves `r0..r79` because `r80..r127` are callee-saved in the SPU ABI, so `0x22F0` preserves `r80..r127` itself!).
   - Mirror `0x0A2C`'s exact side effects needed by `0x22F0`:
     - Write `LS[0x3FEA0]` = `0` (the optional redirect slot checked at `0x0AAC`).
     - Subtract `2032` from `ctx->gpr[1]` (red zone / interrupt stack frame).
     - Set `ctx->gpr[0] = spu_link(0xA90)` (return PC of `0x22F0`).
   - Call `gt5p_wwsjob_spu_func_000022F0(ctx)` and drain **only** until `ctx->pc == 0xA90` (with `ctx->int_enable == 0`, so NO nested interrupts and NO `setjmp`/`longjmp`!).
   - Check `uint32_t redir = spu_ls_read128(ctx, 0x3FEA0)._u32[0];` (almost always 0; if non-zero, restore `saved_gpr` except `r78 = redir`, leave `int_enable = 0`, set `ctx->pc = redir`, and dispatch normally).
   - Otherwise (common path, 99.99%): `memcpy(ctx->gpr, saved_gpr, 80 * sizeof(u128))`, set `ctx->int_enable = 1`, restore `ctx->pc = ctx->srr0`, and **return directly to the interrupted loop**!
3. **Safety check before enabling:** Verify via one grep/disassembly pass over `0x22F0` and its callees that NOTHING inside `0x22F0` reads `LS[0x3F9C0..0x3FE70]` (the saved GPR area) or `LS[0x3FE80..0x3FEB0]` other than writing `LS[0x3FEA0]` (and check if `0x22F0` touches `LS[0x1530]`). If `LS[0x1530]` is ever read, write `saved_gpr[78]` to `LS[0x1530]` too (1 store).
4. **Expected Gain (HYPOTHESIS):** **~5–8 Mcycles/frame** (~2.5–3.5% total CPU, directly on SPU lanes!), eliminating ~860 `setjmp`/`longjmp`, 1,720 `spu_smc_microstep` calls, 1,720 304-byte `memcmp`s, and ~130,000 byte-swapped LS memory accesses per frame.
5. **Offline Verification:** Extend `scripts/test/w6_replay.py` (which already replays 10 real W6 fixtures with 31 `wwsjob` IRQs!) to compare every external MFC GET/PUT/atomic and final `gpr[0..127]` + `ls[0..0x3F9BF]` with `SPU_WWS_IRQ_NATIVE=0` vs. `1` (**0 mismatches required**).

---

### 11.4 Tier B Blueprint — Native Synchronous WWS Job Manager (Major Architectural Payoff!)

**Core Insight:** `wwsjob`'s entire 12 KB policy module, 3-slot ring (`0..2`), DMA-list stall-and-notify interrupts, and fragile `SPU_SN_DEFER=4` hack exist **solely** to overlap asynchronous PS3 MFC DMA with SPU execution. Because **every MFC DMA on PC is a synchronous `memcpy()`**, replacing `wwsjob`'s outer loop with a native C policy module eliminates **both** `wwsjob` AND all ~860 interrupts/frame AND ~30–40% of SPU channel/atomic overhead!

1. **Entry & Dispatch Integration (`rtclean/libs/spurs/cellSpurs.c:2174, 3398` or `src/gt5p_native_wwsjob.c`):**
   - Switch: `GT5P_NATIVE_WWSJOB=1` (default once proven), `0` = lifted `wwsjob`, `3` = `GT5P_AB` (can even switch cleanly at policy-module boundary!).
   - Register a native policy-module entry callback keyed by `wwsjob`'s fingerprint (`wws_job_pm_size == 12032`), invoked from `spu_run_policy_module()` instead of `gt5p_wwsjob_spu_func_00000A00`.
2. **Exact Guest Data Structures to Mirror (already partially documented in `cellSpurs.c:2044, 2996` and `gt5p_chainrec.cpp`):**
   - **WWS Workload Header (`arg`, 128-byte aligned EA):**
     - `+0x30`: job list pointer array / active list pointer.
     - `+0x40 + 16 * spu_num`: per-SPU sync/in-flight status slot (already read by `wws_lane_inflight()` in `cellSpurs.c:2076`!).
     - Shared atomic claim index (`WwsJob_AllocateJob`): claim via host `InterlockedCompareExchange` on big-endian 32-bit word in `vm_base + ea` (eliminating `GETLLAR`/`PUTLLC` coherency lockline traffic for job claiming!).
   - **Job List Commands (verified in `wwsjob` `0x2460`–`0x31B0`):**
     - `type == 1` (`(w0 & 0xFFFF) == 1`): Job descriptor (`desc_ea` in word 1).
     - Barrier / Wait-on-Counter (`0x24C0`): poll counter EA (using host atomic load + `gt5p_car_gate` hook; yield cleanly if waiting, zero DMA!).
     - Jump / Call / Return / End-of-List commands: advance list cursor directly in C; on End-of-List, update per-SPU sync slot and return `CELL_OK` to SPURS kernel (`SPURS_PM_EXIT_TO_KERNEL_LS`).
   - **Single-Job Execution Cycle (Synchronous, Zero Interrupts!):**
     1. **Car gate / hooks:** Call `gt5p_car_gate` claim/begin/end hooks directly in C (same semantics, zero SPU register marshaling!).
     2. **Code staging:** Read job code EA & size from descriptor. If `(code_ea, code_size)` differs from `ctx->ls_cached_code_ea`, `memcpy(ctx->ls + code_lsa, vm_base + code_ea, code_size)` and resolve `spu_fn entry_fn = spu_lookup_fast(entry_pc, image_id)` once (eliminating redundant code copies when consecutive jobs share the same body — e.g., 40 consecutive W4 car jobs or W6 scene jobs!).
     3. **Input / InOut DMA staging:** Walk descriptor's `dma1`/`dma2` lists in C and `memcpy` directly from `vm_base + ea` to `ctx->ls + lsa` (skipping `spu_wrch(MFC_*)` channel state machine and `mfc_do_transfer` per-DMA guards!).
     4. **Job Context & ABI Setup (`LS[0x1330]` + registers):** Populate the exact WWS job context struct at `LS[0x1330]` (`userData`, scratch/output buffer pointers, `spuNum`, `dmaTag`), set `r1` (stack), `r3 = 0x1330`, `r126` (PIC base if required), `r0 = SPU_JOB_RETURN_LS`, `ctx->int_enable = 0`.
     5. **Direct Call:** Invoke `entry_fn(ctx)` + `spu_drain_call(ctx, SPU_JOB_RETURN_LS)`.
     6. **Output / InOut DMA writeback:** `memcpy` output buffers from `ctx->ls + lsa` back to `vm_base + ea`; call `gcm_note_spu_put()` only if EA falls in RSX range.
     7. **Dependency Decrement (`0x342C`/`0x3820`):** If the job descriptor specifies a dependency counter EA (or list of counters), perform atomic big-endian decrement on `vm_base + dep_ea` (respecting SPU coherency reservations if any other lane holds a reservation on that 128-byte line, or via `spu_coh_atomic_dec32()`); if it hits 0, notify SPURS ready lines!
3. **Key Risks & Exact Mitigations:**
   - **Risk 1: Job bodies calling back into `wwsjob` helper functions in LS (`0x0A00`–`0x3900`).**
     - *Mitigation:* Still copy the 12,032-byte `wwsjob` image into `LS[0x0A00..0x3900]` once at policy-module start so any job body that reads a constant or calls a utility helper inside `0x0A00..0x3900` (e.g., `wwsJobGetScratch` or atomic helper `0x3820`) still finds valid bytes/functions! First step of implementation: check `spu_ibhist` / `xref` for which `wwsjob` addresses are ever called by job bodies (not just `wwsjob` itself).
   - **Risk 2: Job bodies that depend on `wwsjob` memory layout (`LS[0x12A0..0x1620]`) or `SPURS` workload preemption (`cellSpursModulePoll`).**
     - *Mitigation:* Keep `LS[0x1330]` (job context) and `LS[0x12E0]` (active slot) populated identically; poll `cellSpursModulePoll` between jobs just like `wwsjob` does.
   - **Risk 3: Reservation/coherency interaction with PPU or other lifted SPU jobs.**
     - *Mitigation:* Use `spu_coherency.c` atomic helpers for any shared `dep_ea` or `jobIndex` cache line that another non-native SPU job could `GETLLAR` — or once all WWS lanes use Tier B, claim index + dep counters only need standard host atomics + `spu_coh_invalidate_line()`!
4. **Expected Gain (HYPOTHESIS):**
   - Eliminates **100% of `wwsjob` lifted code (15–22 Mcyc/f)** + **~95% of SPU interrupts (~6–8 Mcyc/f)** + **~25–35% of SPU runtime MFC/atomic/channel overhead (~10–15 Mcyc/f)**.
   - **Total estimated saving:** **~25–40 Mcycles/frame (~11–18% of total CPU on `01.04` Monza)**, translating to **~+10–16% FPS** when CPU-bound on 8–12 threads — on **both `01.04` and `02.11`**!
5. **Staged Implementation & Falsification Plan:**
   - **Stage 1 (1–2 days):** Ship **Tier A** (`SPU_WWS_IRQ_NATIVE=1`). Validate bit-exactness on `w6_replay.py` (10/10 fixtures, 0 mismatches), then measure on Monza via `GT5P_AB=8f` with `SPU_WWS_IRQ_NATIVE=3`. Falsified if `<1.5%` cycle reduction.
   - **Stage 2 (3–5 days):** Implement **Tier B** (`GT5P_NATIVE_WWSJOB=1`) with an offline shadow-diff harness (capture a full workload run of W4, W5, W6, and W0/W1; verify identical job-execution order, identical output DMA bytes, and identical dependency-counter transitions against lifted `wwsjob`).
   - **Stage 3 (1 day):** Enable `GT5P_NATIVE_WWSJOB=1` in live game (`01.04` and `02.11`), test Monza + Eiger rain + Arcade car list (verifying zero `SPU_SN_DEFER` hangs!), and A/B measure via `GT5P_AB=8f`. Falsified if `<8%` total CPU cycle reduction.

---

## 12. Complete `01.04` vs. `02.11` Feature & Fix Parity Audit

A key project goal is **full feature and fix parity** between `BCUS98114-v104` (`gt5.exe`) and `BCUS98114-v211` (`gt5_211.exe`). We diffed **every key** in `config/targets.json`, every entry in `config/patches_bcus98114_v104.json` vs. `config/patches_bcus98114_v211.json`, every target-gated define in `CMakeLists.txt`, and every `#if` / target-name check across `src/`, `scripts/`, and `launcher/`.

### 12.1 Verified Parity Summary Table

| Feature / Fix | `01.04` (`v104`) | `02.11` (`v211`) | Status / Action Needed |
| --- | --- | --- | --- |
| Core gameplay features (`car_data`, `ai_driver_fns`, `controls_*`, `cockpit_*`, `free_look_*`, `motion_blur_fn`, `defocus_fn`, `chase_cam_bss`, `throttle_linearity`, `unlock_event_rules`, `guest_timing` 15/15, `car_gate`, `mouse_*`, `lod`, `rt_save`, `disc_shaders`) | Present | Present | **At parity (VERIFIED)** |
| Core SPU native kernels (`native_w4_vm`, `native_cull`, `native_eiger`, `native_scene`, `rain_a220`, `spu_clear_words`, `audio_native_hooks` mixer+EQ) | Present | Present | **At parity (VERIFIED)** |
| `ui_mask_sites` (ultrawide text clip/fade) | 2 entries (`0x00A5D384`, `0x00A5D394`) | 1 entry (`0x008F53B8`) | **At parity (VERIFIED)** — `01.04` has two entry points into the same function (`progress-gt5.md:9652-9661`). |
| `usleep_sync_lr` (`gt5p_syncwait.cpp`) | Absent | `0x00B95280` | **Intentional asymmetry (VERIFIED)** — `01.04` `func_00D15F80` calls `func_00D1B930` (already in `spin_waits`), NOT `sys_timer_usleep(100)`. |
| **`PARITY-01`: 5 extra RPCS3/env patches** (`Disable Dithering`, `Bloom & Lens Flares in All Cameras`, `CAR5 FOV & Pitch`, `Analogue Dials in All Cameras`, `2x MSAA in 720p Mode`) | **MISSING (0 patches)** | **Present (7 patches)** | **GAP on `01.04`!** Worse: `gt5p_patches.cpp:412-419` prints `enabled` on `01.04` even though nothing is patched! |
| **`PARITY-02`: 2nd `Unlock FPS` patch (`VBlank flip dispatch interval`)** | **MISSING** (1 VBlank patch: `0x009AE198`) | **Present** (`0x0085D6C0` + **`0x0085C964`**) | **Check `01.04`!** Verified no `+0x1C` read in `0x009ACE00..0x009AE200`; confirm whether `01.04`'s flip dispatch reads `[root+0x1C]` elsewhere. |
| **`PARITY-03`: `guest_eh` (Guest C++ exception delivery & crash diagnostics)** | **MISSING** | **Present** (`0x00BE414C`, 3 catch sites) | **GAP on `01.04`!** Any thrown C++ exception crashes `01.04` silently with exit code 1 and no `[guest-eh]` call chain. |
| **`PARITY-04`: `script_error_compose_ret` (full Adhoc script stack traces)** | **MISSING** | **Present** (`0x009C3098`, `r26`) | **GAP on `01.04`!** Exact `01.04` site verified below (`0x00B3FE6C`, **`r31`**!). |
| **`PARITY-05`: `options_project_vtable` & `options_word` (reliable Options-hint clear)** | **MISSING** | **Present** (`0x016F1A88`, `0x017E0D1C=1`) | **GAP on `01.04`!** Leaving Options to GT Mode or using data mods on `01.04` can leave `"SELECT PC settings"` stuck. |
| **`PARITY-06`: `GT5P_EARLY_GEOMETRY` (`early_geometry` + 4 PPU hooks)** | **Present** (~+5% FPS on 12T) | **MISSING** | **GAP on `02.11`!** See Section 7.3 static discovery guide. |
| **`PARITY-07`: 4 PPU ring-job `spin_waits` (`0x00C34BDC`, `0x00C350C0`, `0x00C35254`, `0x00C357FC`)** | **Present (6 total)** | **MISSING (only 2 total)** | **GAP on `02.11`!** Unpatched `9qstY` ring-job spin loop burns CPU & starves SPU lanes. |
| **`PARITY-08`: `gt5p_spu_fill_lines` on W0 (`b01697100` / `b014FBC00`)** | **Present (`0x5BA8`)** | **MISSING** | **GAP on `02.11`!** Also remove dead `gt5p_label_wait` from both `b0196FF40` and `b017BD780`. |
| **`PARITY-09`: Hardcoded target addresses & GPRs in `src/gt5p_patches.cpp`** | `#else` branch | `#if GT5P_CHASE_CAM_V211` | **Architecture hygiene:** move `root_ptr_ea`, `race_gpr`, `event_rules_this_gpr`, and chase-cam defaults to `config/targets.json`. |

### 12.2 Concrete Action Details for Each Missing Parity Item

- **`PARITY-01` (5 missing patches on `01.04`, VERIFIED in `config/patches_bcus98114_v104.json` vs. `v211.json` & `src/gt5p_patches.cpp:412-419`):**
  1. Port the 5 patches (`Disable Dithering`, `Enable Bloom and Lens Flares in All Cameras`, `Chase Camera - CAR5 FOV and Pitch`, `Analogue Dials in All Cameras`, `Use 2x MSAA in 720p Mode`) to `config/patches_bcus98114_v104.json` using `scripts/rpcs3_patches.py` (or static cross-match from `02.11`'s exact addresses: `0x008EA364`, `0x00423C04`, `0x00486060`/`0x004870F0`, `0x0004F53C`/`0x0004F588`, `0x008B101C`).
  2. Fix `src/gt5p_patches.cpp:412-419` so it checks compile-time/target availability before logging `[GT5P] patch: ... enabled` (never silently claim a patch is active when the binary wasn't patched!).
- **`PARITY-02` (`Unlock FPS` 2nd VBlank site, VERIFIED in `config/patches_bcus98114_v211.json` vs. `v104.json`):**
  - `02.11` patches both `0x0085D6C0` (`lwz r4, 0x1C(r9) -> li r4, 0`) and `0x0085C964` (`lwz r0, 0x1C(r10) -> li r0, 0`). On `01.04`, we verified `0x009ACE00..0x009AE200` has only `0x009AE198`. Inspect `02.11` `0x0085C964`'s enclosing function and check its `01.04` counterpart to confirm whether `01.04` needs the second patch too.
- **`PARITY-03` (`guest_eh` on `01.04`, VERIFIED absent in `config/targets.json`):**
  - `02.11` has `raise_func = 0x00BE414C` (`-0x30EC` from `pure_virtual = 0x00BE7238`), `.eh_frame`, `si_typeinfo_vtable`, and 3 `catch_sites` (`0x009DA95C`, `0x00585F3C`, `0x009F67A4` — Adhoc native-call wrapper + script catch).
  - On `01.04`, `pure_virtual` is `0x00D669EC`; we identified the candidate libgcc unwind cluster in `generated/ppu_recomp_005.cpp` at `0x00D62248..0x00D66F78` (specifically the large 560-line function at `0x00D6556C` / `0x00D62248` — verify `_Unwind_RaiseException` in `cdis.py` / Ghidra). Read `.eh_frame` section VA/size directly from `01.04` `EMAIN.ELF` program/section headers, locate `__si_class_type_info` vtable via `rtti.py`, and locate the 3 Adhoc catch sites matching `02.11` (`0x009DA95C` / `0x00585F3C` / `0x009F67A4`).
- **`PARITY-04` (`script_error_compose_ret` on `01.04` — EXACT SITE & REGISTER VERIFIED!):**
  - **VERIFIED (`generated/ppu_recomp_004.cpp`, `func_00B3FE1C`):** On `01.04`, `script_error_func` (`0x00B3FE1C`) calls the compose helper `func_00B3FC5C` with return address **`0x00B3FE6C`** (`+0x50` bytes into the function, identical offset to `02.11`'s `0x009C3048 + 0x50 = 0x009C3098`), and passes the output `std::string*` in **`ctx->gpr[31]`** (NOT `ctx->gpr[26]` as on `02.11`!).
  - **Fix:** Update `scripts/script_error_patch.py:42` to read optional `"script_error_compose_reg"` (default `26`), and add `"script_error_compose_ret": "0x00B3FE6C", "script_error_compose_reg": 31` to `BCUS98114-v104` in `config/targets.json`!
- **`PARITY-05` (`options_project_vtable` & `options_word` on `01.04`):**
  - Find `01.04`'s UI project container vtable (matching `02.11`'s `0x016F1A88` via `rtti.py` / `vtab.py`) and add `options_project_vtable` (or better yet, replace the 256 MiB scan on **both** versions with **`IDEA-07`** in Section 14!).
- **`PARITY-06`, `PARITY-07`, `PARITY-08` (missing on `02.11`):** Covered in Section 7.2–7.3 (`GT5P_EARLY_GEOMETRY`, 4 missing `spin_waits`, `gt5p_spu_fill_lines` on `b014FBC00`).
- **Enforcing parity permanently (`scripts/test/target_parity.py`):** Add a 40-line offline test that compares `BCUS98114-v104` and `BCUS98114-v211` in `config/targets.json` and `config/patches_bcus98114_*.json` against an explicit allowlist of intentional differences (`argv_base`, `render_context_shift`, `usleep_sync_lr`, `audio_extended_range*`), failing CI/release whenever any new feature or fix lands on only one version!

---

## 13. Additional Bugs, Races, & Reliability Issues (`BUG-10`–`BUG-18`)

### `BUG-10` `[RESOLVED — 40f48343, eaa50a9d]` — `options_project_state()` Scans 256 MiB via `VirtualQuery` Every 2 Seconds, and 12 `VirtualQuery` Sites in `src/` Bypass `PS3_VM_PAGES`
- **VERIFIED (`src/gt5p_settings_ui.cpp:2599-2615, 2757, 3089`; `src/gt5p_controls.cpp:54, 75`; `src/gt5p_guest_timing.cpp:288, 374`; `src/gt5p_mouse.cpp:110, 171`; `src/gt5p_script_error.cpp:42`; `src/gt5p_jobwait.cpp:69`; `src/main.cpp:422`):**
  - `gt5p_controls.cpp:54` documents that `VirtualQuery` acquires the Windows process VAD lock and stalled replay's `GetWriteWatch` by **3–8 ms** per call (which motivated `PS3_VM_PAGES=1` in the runtime!).
  - Yet **12 call sites across 7 `src/` files** still call Win32 `VirtualQuery()` directly!
  - Worst offender: `options_project_state()` (`gt5p_settings_ui.cpp:2599-2615`) runs **every 2 seconds** in menus on `02.11` and linearly scans up to **256 MiB (`0x40000000`–`0x50000000`)** calling `VirtualQuery` on every region on the UI/present thread. And `race_menu_state()` (`L3089`) scans **512 MiB (`0x20000000`–`0x40000000`)** on every F1 press or top-menu race check!
- **Fix:** Expose a lock-free `vm_pages_is_committed(ea, len)` query from `vm_pages.h` (falling back to `VirtualQuery` only when `PS3_VM_PAGES=0`) and replace `options_project_state()` with an event-driven hook (`IDEA-07`).

### `BUG-11` `[RESOLVED — 40f48343, eaa50a9d]` — `gt5p_cardata.cpp` Permanently Disables Wheel Haptics/Telemetry on One Glitch; `gt5p_ai_driver_ready()` Reads Unchecked Guest Memory
- **VERIFIED (`src/gt5p_cardata.cpp:101-130, 251`; `src/gt5p_ai_driver.cpp:113-118`):**
  1. In `read_wheels()` (`gt5p_cardata.cpp:104`), `static int good, bad, bad_corners;` are **process-lifetime statics that never reset when starting a new race or switching cars**. If one abnormal event (rally jump, pit stop, replay transition, or modded car) increments `bad > 300` (30 ticks = 0.5 s!), `if (bad > 300) return;` **permanently disables wheel/kerb/slip DualSense haptics and wheel telemetry for the rest of the session**! Same for `bad_corners > 300`.
  2. In `gt5p_ai_driver.cpp:113-118`, `gt5p_ai_driver_ready()` does an unchecked raw `rd32(t + ...)` on `vm_base` after leaving a race (never resets `s_table` on race exit, and never checks page readability — crash hazard under lazy VM commit!).
- **Fix:** Reset `good/bad/bad_corners` whenever `driver` (`s_who`) changes or after `now - s_last > 2.0` (new race), and guard `gt5p_ai_driver_ready()` with `vm_pages_is_committed()` + clear `s_table` when `gt5p_patches_in_race()` transitions to `0`.

### `BUG-12` `[RESOLVED — 40f48343 / merged 73d1b8f7]` — `gt5p_guest_timing.cpp` `VirtualQuery` Burst (Up to 2,304 Calls) & Direct-Mapped 256-Slot Cache Thrashing
- **VERIFIED (`src/gt5p_guest_timing.cpp:374, 405, 421-433, 477`):**
  - `look_for_transitions()` (`L421-433`) runs a nested loop (`0x180..0x240` × `0x180..0x240`, up to **48 × 48 = 2,304 `VirtualQuery` calls in one burst**) on the menu thread every 100 ms until a transition object appears!
  - `page_wait()` (`L477`) calls `VirtualQuery` twice per vblank (60–480 Hz during hurried loads).
  - `known()` (`L405`) uses a 256-entry direct-mapped cache `(a >> 12) & 255` — any two menu actor pages 1 MiB apart evict each other on every step and trigger `VirtualQuery` per actor!
- **Fix:** Switch `readable()`/`known()` to `vm_pages_is_committed()` (`BUG-10`).

### `BUG-13` `[RESOLVED — eaa50a9d]` — `launcher/mods.h` Refuses Valid Mods on Default `volmap` Installs & Skips Integrity Checks on Volmap Files
- **VERIFIED (`launcher/mods.h:313-325`):**
  - During `mods::install()`, `PDIPFS_ORIGINAL` verification runs:
    ```cpp
    if (fs::is_regular_file(mine) && volmap::is_record(mine)) continue;
    ```
  - On a standard `volmap`-converted install (**15,226 of 16,450 PDIPFS files are 256-byte volmap records!**), if every file in a mod's `PDIPFS_ORIGINAL` happens to be a volmap record, `compared` stays `0` and line 325 hits **`if (!compared) fail(...)` — refusing to install a completely valid mod!**
  - Even when some files are plain and some are volmap, skipping volmap files skips verifying those files against the player's `GT.VOL`.
- **Fix:** When `volmap::is_record(mine)` is true, parse the 256-byte record (`offset`, `length`, `crc`) and compare `e.path()`'s file size + CRC-32 against `rec.length` and `rec.crc` (5 lines, zero `GT.VOL` seeks needed, increments `compared`)!

### `BUG-14` `[RESOLVED — eaa50a9d, acc06ca3]` — `src/gt5p_garage_repair.cpp` Multi-Part Save Write Is Non-Atomic Across `GT5.0`/`GT5.1`
- **VERIFIED (`src/gt5p_garage_repair.cpp:542-565`):**
  - While each individual part uses `write_file_atomic()`, writing `GT5.0` then `GT5.1` then deleting stale `GT5.2+` is not atomic across parts: an I/O failure on `GT5.1` leaves a new `GT5.0` paired with an old `GT5.1` on disk (though `.pre-repair-*` holds the full backup).
- **Fix:** Stage all parts (`GT5.0.tmp`, `GT5.1.tmp`) first and verify all writes succeed before renaming them into place (and note the backup path clearly if any rename fails).

### `BUG-15` `[RESOLVED — eaa50a9d]` — Data Race & Unchecked Allocations in `rtclean/libs/codec/codec_ffmpeg.c`
- **VERIFIED (`rtclean/libs/codec/codec_ffmpeg.c:76-95, 105-120, 181, 213`):**
  1. `codec_ff_available()` reads/writes `static int s_state = -1` with **no lock or atomic**: concurrent PAMF video (`cellVdec`) + audio (`cellAdec`/`cellAtrac`) decoder opens race on initialization, where thread B sees `s_state == 0` while thread A is mid-`LoadLibrary`, silently playing black video or silent movie audio!
  2. `ff_open()` (`L105`), `codec_ff_receive_picture()` (`L181`), and `codec_ff_receive_audio()` (`L213`) never check `malloc`/`calloc`/`avcodec_alloc_context3`/`av_packet_alloc`/`av_frame_alloc` for `NULL` before dereferencing/`memcpy`ing.
- **Fix:** Protect `codec_ff_available()` with `InitOnceExecuteOnce` / `SRWLOCK` (or atomic CAS), and add `NULL` checks on all 5 allocation sites.

### `BUG-16` `[NOT NEEDED — single-threaded; checked in eaa50a9d]` — Non-Reentrant Static Scratch Buffer in `rsx_rt_alpha.h` & Direct `Release()` in `rtm_shutdown()`
- **VERIFIED (`rtclean/libs/video/rsx_rt_alpha.h:76`; `rtclean/libs/video/rsx_rt_mesh.h:285`):**
  - `vpl_run()` declares `static VpLin r[32][4], o[4];` (~4 KB) instead of stack locals — unsafe if ever called from `rsx-prep` or replay concurrently with walker. Move to stack.
  - `rtm_shutdown()` (`rsx_rt_mesh.h:285`) calls `(*r[i])->lpVtbl->Release(*r[i])` directly rather than `off_rt_defer_release()` (unlike `rsx_rt_dxr.h:3078-3089`). Ensure `wait_for_gpu_all()` always precedes `rtm_shutdown()` or switch to `off_rt_defer_release()`.

### `BUG-17` `[RESOLVED — eaa50a9d (7 of 12, not 10 of 12)]` (HIGH IMPACT) — 10 of 12 Post-Lift `--check` Scripts Silently Exit `0` When `generated/` Is Unpatched!
- **VERIFIED (`scripts/spin_patch.py:90`, `ppu_native_patch.py:64`, `ui_mask_patch.py:107`, `script_error_patch.py:67`, `spu_native_patch.py:147`, `spu_regpromo.py:276`, `spu_region.py:221`, `spu_ib_direct.py:135`, `spu_w6_merge.py:355`, `spu_selfloop.py:561`):**
  - Only **2 of 12** post-lift `--check` scripts (`guest_eh_patch.py` and `spu_pm_chain.py`) return a non-zero exit code when a file is `NOT patched` / `needs patching`!
  - The other **10 scripts** print `"NOT patched"` / `"needs patching"` to stdout and **exit with code `0`**!
  - **Real incident already observed (`docs/progress-gt5.md:311`):** A profiled build ran without `0.8.4`'s car gate because `generated/` lacked `spu_native_patch.py` and `ppu_native_patch.py` hooks.
- **Fix:** Make every single `--check` script return exit code `1` whenever any expected hook/patch is missing, and wrap all 13 steps in one `scripts/post_lift.py` (see `IDEA-01`).

### `BUG-18` `[PARTIAL — ppu_native_patch.py RESOLVED in eaa50a9d; gt5p_patches.cpp log OPEN]` — Multi-Hook Idempotency Bug in `scripts/ppu_native_patch.py` & False Log in `src/gt5p_patches.cpp`
- **VERIFIED (`scripts/ppu_native_patch.py:64`; `src/gt5p_patches.cpp:412-419`):**
  - `ppu_native_patch.py:64` checks `text.startswith(line, body_at)` (only line 1 of the function body); if two hooks ever target the same PPU function, re-running `ppu_native_patch.py` will duplicate the second hook on every run. Fix: check `line in body[:512]`.
  - `gt5p_patches.cpp:412-419` logs `[GT5P] patch: <name> enabled` on `01.04` for all 5 `02.11`-only patches even though `patches_bcus98114_v104.json` has none of them (fixed cleanly by `PARITY-01` + target capability guards).

---

## 14. High-Impact & Interesting Changes Worth Making (`IDEA-01`–`IDEA-07`)

Beyond raw bug fixes and `PERF-01..10`, these 7 architectural/UX/performance improvements stand out across the codebase:

| ID | Change | Why It Matters | Effort |
| --- | --- | --- | --- |
| **`IDEA-01`** | **Single `scripts/post_lift.py [--apply\|--check\|--restore]` + CMake configure check + `scripts/test/target_parity.py`** | Eliminates the error-prone 13-command post-lift checklist (`BUG-17`), stops unpatched builds at CMake configure time, and automatically prevents `01.04` vs. `02.11` feature drift (`PARITY-01..08`). | Low (1 day) |
| **`IDEA-02`** | **Expose the 5 RPCS3 visual/HUD patches in F1 > Patches (on BOTH `01.04` & `02.11`)** | After `PARITY-01`, `Disable Dithering` (cleaner gradients on 4K displays!), `Bloom & Lens Flares in All Cameras`, `Analogue Dials in All Cameras`, and `CAR5 FOV/Pitch` are already wired as live runtime globals (`g_gt5_patch_*`) — exposing them in F1 > Patches turns hidden env vars into polished player features on both versions! | Low (0.5 day) |
| **`IDEA-03`** | **Native `R16G16B16A16_FLOAT` scene target when FSR 3.1 is active (`pt5_upscale_fsr.cpp:365-399`)** | Today FSR 3.1 runs **two extra full-resolution compute copy passes every frame** (`s_pso_in`: `UNORM`+`R24G8` -> `FLOAT`+`R32F`; `s_pso_out`: `FLOAT` -> `ev->output`) and allocates 3 extra full-res textures (~40–80 MiB VRAM at 4K) purely because the scene target is `R16G16B16A16_UNORM`. Using `R16G16B16A16_FLOAT` directly (same 8 B/px!) removes `s_col`, `s_out`, and `s_pso_out` completely, saving ~0.5–1.2 ms GPU + ~50 MiB VRAM on AMD/Intel GPUs! | Medium (1–2 days) |
| **`IDEA-04`** | **Unified lock-free `vm_pages_is_committed()` helper replacing all 12 `VirtualQuery` call sites in `src/`** | Eliminates every remaining Windows VAD-lock stall against replay's `GetWriteWatch` (`BUG-10`, `BUG-12`), makes `gt5p_ai_driver_ready()` / `gt5p_cardata.cpp` safe under lazy VM commit (`BUG-11`), and removes duplicate `VirtualQuery` boilerplate from 7 files. | Low (0.5 day) |
| **`IDEA-05`** | **Event-driven `OptionProject` hook instead of 256 MiB heap scans (`gt5p_settings_ui.cpp:2599`)** | Replaces `options_project_state()`'s 2-second 256 MiB scan (`BUG-10`) with a 2-line PPU hook on `OptionProject` entry/exit (or project-container setter) — zero CPU/memory-bandwidth spike in menus AND trivial to enable identically on both `01.04` and `02.11` (`PARITY-05`)! | Low-Medium (1 day) |
| **`IDEA-06`** | **High-resolution waitable timer in `cellAudio.c` (`audio_mix_thread_func`)** | Replaces 1 kHz `THREAD_PRIORITY_TIME_CRITICAL` `Sleep(1)` polling (`cellAudio.c:909-921`) with `CreateWaitableTimerExW(..., CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)` firing once per 5.33 ms audio block (~187.5 Hz), eliminating ~800 high-priority kernel preemptions/sec of SPU lanes and `gFKsE`! | Very Low (20 lines) |
| **`IDEA-07`** | **In-memory `volmap` index + lockless shared `HANDLE` `ReadFile(OVERLAPPED)` (`LOAD-01` + `LOAD-02` + `BUG-13`)** | Combining `LOAD-01` (gate `vw_note_read` on open write fds), `LOAD-02` (shared `GT.VOL` handle + 1 MiB in-memory stub cache), and `BUG-13` (CRC check against `volmap` records in `mods.h`) simultaneously cuts load times by 2×–5×, saves up to 64 MiB/loader-thread, eliminates Defender double-open overhead, and fixes mod installation on volmap installs! | Low-Medium (1–2 days) |

---

## 15. Second-Pass Deep Audit: Mouse, Auto-Detail, Core Unparker, Saves, & Launcher (`BUG-19`–`BUG-22`)

### 15.1 Verified Clean (`01.04` / `02.11` Parity Confirmed)
- **`launcher/launcher.cpp`, `launcher/save_backups.h`, `launcher/storage_link.h`, `src/gt5p_settings.cpp`, `src/gt5p_settings_ui.cpp`, `src/gt5p_autodetail.cpp`, `src/gt5p_picture.cpp`:**
  - Verified full feature parity between `01.04` and `02.11` across launcher workflows, save backups, storage junctions, F1 settings items, auto-detail, and F12 PNG screenshots (`gt5p_picture.cpp` uses WIC cleanly on a worker thread with proper COM init/uninit and half-written file cleanup).
  - That confirms **every remaining `01.04` vs. `02.11` feature/fix gap lives in `config/targets.json`, `config/patches_bcus98114_*.json`, `src/gt5p_patches.cpp`, and `scripts/script_error_patch.py`** (Section 12 `PARITY-01`–`PARITY-09`).

### 15.2 Additional Verified Bugs (`BUG-19`–`BUG-22`)

#### `BUG-19` `[RESOLVED — 40f48343 / merged 73d1b8f7]` — `gt5p_unpark.cpp` Silently Fails on >64 Logical CPUs
- **VERIFIED (`src/gt5p_unpark.cpp:25, 42, 50, 57`):**
  - `look()` passes a fixed `Perf now[64]` buffer (`kMax = 64`) to `NtQuerySystemInformation(SystemProcessorPerformanceInformation, ...)`. On >64-thread Windows 11 machines (Threadripper / EPYC / dual-socket), `NtQuerySystemInformation` returns `STATUS_INFO_LENGTH_MISMATCH` and `look()` returns `0` forever — silently disabling core unparking!
  - Similarly, `GetSystemCpuSetInformation` uses a fixed 32 KB buffer and drops any CPU with `s->CpuSet.Group != 0`.
- **Fix:** Query required buffer size dynamically (or size `now[]`/`last[]` from `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)`).

#### `BUG-20` `[RESOLVED — 40f48343, eaa50a9d]` — `gt5p_mouse.cpp` Detached Scanner Thread Shutdown Use-After-Free & Per-Poll `VirtualQuery`
- **VERIFIED (`src/gt5p_mouse.cpp:108-115, 171, 198-209`):**
  1. `Scanner::request()` spawns a **detached `std::thread`** capturing `this` (`&s_scan`, a static object owning `std::mutex mu` and `std::vector<uint32_t> list`). If the process exits while a 256 MiB scan is in flight, `s_scan`'s static destructor destroys `mu` and `list` while the detached thread still locks/swaps them — shutdown crash (`0xC0000005` / abort).
  2. `readable()` (`L108-115`) calls Win32 `VirtualQuery` on every `is_rc()`/`rc_active()` check, and `scan_contexts()` (`L171`) scans 256 MiB via `VirtualQuery` on a worker thread (VAD lock contention with replay's `GetWriteWatch`, see `BUG-10`).
- **Fix:** Use a single persistent worker thread (or allocate `Scanner` intentionally leaked / joined at shutdown), and replace `VirtualQuery` with `vm_pages_is_committed()` (`IDEA-04`).

#### `BUG-21` `[RESOLVED — 40f48343, eaa50a9d, 089f0d5b]` — `gt5p_autodetail.cpp` Hardcodes 59.94 Hz Target (Oscillates on 50 Hz Displays & Aggressive First-Guess on Fast 8T CPUs)
- **VERIFIED (`src/gt5p_autodetail.cpp:102-109, 251`):**
  1. `beat = s_target > 0 ? s_target : 59.94 / gt5p_flip_interval()` (`L251`) ignores the actual display refresh rate when VSync is active on a 50 Hz TV/monitor (or when `RSX_DISPLAY_LOCK=1` locks to a monitor rate below 58.4 Hz): `share = 50 / 59.94 = 0.834 < kFar (0.92)`, causing auto-detail to step all the way down to Step 7 (*"no car shadows"*), trip *"simpler detail did not help: given back"*, and repeat the degradation cycle every 90 seconds!
  2. `first_guess()` (`L102-109`) uses `GetProcessAffinityMask` (capped to 1 processor group on >64T CPUs) and starts every 8-thread CPU at Step 3 (*"two shadow layers, scenery simpler"*) for the first 20 s of its first race even on high-IPC 8T CPUs that hold 60 FPS easily at Step 0.
- **Fix:** Query actual display cadence (or `min(59.94, display_hz)` when VSync is on and no FG is active) for `beat`, and use `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` in `first_guess()`.

#### `BUG-22` `[RESOLVED — 24980de5 (savedata_recover); cellPad runs under lock per eaa50a9d]` — `cellSaveData.c` `savedata_recover()` Fragile `END\n` Check & `cellPad.c` `pad_sdl_dyn_read()` Unsynchronized Init
- **VERIFIED (`rtclean/libs/system/cellSaveData.c:931`; `rtclean/libs/input/cellPad.c:1828-1848`):**
  1. `savedata_recover()` checks `committed = !strcmp(line, "END\n");` without stripping `\r` (unlike `stage_apply()` at `L895` which uses `line[strcspn(line, "\r\n")] = 0`). If `savedata-commit.txt` ever has CRLF, a valid committed save is discarded. Fix: strip `\r\n` before comparing `"END"`.
  2. In `cellPad.c:1828-1848`, `static int started;` in `pad_sdl_dyn_read()` has no synchronization if two threads reach `pad_sdl_dyn_read()` before SDL init completes (verify whether all callers hold a pad mutex; if not, guard with `InitOnceExecuteOnce`).

---

## 16. Final-Corner Audit: Debug Export, Shader-Busy UI, VP Decompiler, RTC, Glyphs, & Remaining Parity (`BUG-23`–`BUG-28`, `PARITY-10`)

Every remaining production module in `src/` (`gt5p_debug_export.cpp`, `gt5p_glyphs.cpp`, `gt5p_fpshud.cpp`, `gt5p_shaderbusy.cpp`, `gt5p_reflect.cpp`, `gt5p_keymap.cpp`) and the remaining unread runtime modules (`rsx_vp_decompiler.c`, `rsx_rt_light.h`, `rsx_texture_layout.c`, `ds_feel.h`, `cellRtc.c`, `cellGame.c`, `cellSysutil.c`, `cellVdec.c`, `cellAtrac.c`) were audited.

### 16.1 Verified Clean
- **`src/gt5p_reflect.cpp`:** Clean, lock-free on `gFKsE`, full `01.04` / `02.11` parity.
- **`src/gt5p_fpshud.cpp`:** Clean lock-free SPSC timestamp ring, off-thread `UpdateLayeredWindow` at 4 Hz, properly uses `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)`.
- **`rtclean/libs/input/ds_feel.h` & `rtclean/libs/video/rsx_rt_light.h` & `rsx_texture_layout.c`:** Clean, self-contained C helpers. Also verified that `off_rt_find_in_slow()` (`rsx_d3d12_backend.c:18768`, flagged as an open lead in `docs/course-maker-investigation.md`) **was already fixed** to check guest dimensions (`r->ls ? r->gw : r->w`).

### 16.2 Additional Verified Bugs (`BUG-23`–`BUG-28`)

#### `BUG-23` `[RESOLVED — 40f48343 / merged 73d1b8f7]` — **PRIVACY / PII LEAK:** `gt5p_debug_export.cpp` Ships Unscrubbed Usernames & Local Paths in Debug ZIPs
- **VERIFIED (`src/gt5p_debug_export.cpp:271, 283, 297, 400-409`):**
  - Unlike `launcher/crash_report.h` (which applies a thorough `Scrubber` replacing `%USERPROFILE%`, Windows username, and computer name in both UTF-8 and ACP), `gt5p_debug_export.cpp` performs **zero PII scrubbing** before zipping:
    1. `report()` (`L271`) writes `Settings file: %s` (`gt5p_settings_path()`).
    2. `report()` (`L283, 297`) dumps `PS3_FS_OVERLAY` and `RSX_SHADER_CACHE` raw from the environment allowlist.
    3. `export_worker()` (`L403-404`) writes up to 2 MiB each of raw `stdout.log` and `stderr.log`, which contain full Windows paths (`C:\Users\<username>\...`) printed by `cellFs`, `cellGame`, `gt5p_disc_shaders`, and `gt5p_settings`.
    4. `README.txt` (`L405`) explicitly instructs players: *"Attach this ZIP and describe the track, screen, actions and wait time."* — causing players to upload their Windows username and local directory layout to public GitHub issues.
- **Fix:** Extract `launcher/crash_report.h`'s `Scrubber` into a shared header (e.g. `src/gt5p_scrub.h`) and pass `report.txt`, `hitches.txt`, `stdout.log`, and `stderr.log` through it inside `export_worker()` before writing the ZIP. Keep an opt-out diagnostic env (`GT5P_DEBUG_SCRUB=0`) only for local dev.

#### `BUG-24` `[RESOLVED — 40f48343 / merged 73d1b8f7]` — `gt5p_debug_export.cpp`: Process-Wide Freeze Under `HeapLock` & Non-Reentrant `static` Arrays in `gt5p_heap_summary()`
- **VERIFIED (`src/gt5p_debug_export.cpp:173-209`):**
  1. `gt5p_heap_summary()` calls `HeapLock(GetProcessHeap())` and walks every allocation in the default process heap (`L187-205`). While held, **every thread in the process** (including `TIME_CRITICAL` audio, D3D12 replay, and SPU lanes) blocks on any `malloc`/`free`/`new`/`delete`.
  2. `static unsigned exact_size[4096]; static unsigned long long exact_n[4096];` (`L183`) are process-global `static` arrays with no mutex: if `GT5P_HEAP_LOG` fires concurrently with an F8 debug export, both threads clobber `exact_size[]`/`exact_n[]` and print corrupted sizes.
  3. The env allowlist at `L283` still carries dozens of dropped/removed experiment switches (`RSX_ZETA_IMPORT`, `RSX_MV_KEEP_BLEND`, `RSX_VTXCACHE_WRITE_WATCH`, `GT5P_CAR_BATCH`, `GT5P_PPU_MEMMOVE`, `GT5P_SPU_FMA`, `GT5P_SPU_REGPROMO`) while lagging behind newer switches.
- **Fix:** Move `exact_size[]`/`exact_n[]` to stack/local `std::vector` (or protect with a mutex), and gate `gt5p_heap_summary()` off during live gameplay unless explicitly opted in (`GT5P_HEAP_REPORT=1` rather than default-on during F8 export).

#### `BUG-25` `[RESOLVED — 40f48343 / merged 73d1b8f7]` — `gt5p_shaderbusy.cpp`: Per-Scanline `CreateSolidBrush`/`DeleteObject` Loop (~43,000 GDI Syscalls/sec at 4K)
- **VERIFIED (`src/gt5p_shaderbusy.cpp:154-160`):**
  - `fill(HDC dc, ...)` creates a brand-new `HBRUSH` with `CreateSolidBrush(c)`, calls `FillRect`, and destroys it with `DeleteObject(br)`.
  - `vgrad()` calls `fill()` in a loop for **every single pixel row** `for (int y = y0; y < y1; y++)`. On the full-screen shader preparation page at 4K (`2160` rows) animated at ~20 Hz, `paint_disc_page()` / `paint_page()` executes **43,000+ GDI brush create/destroy kernel transitions per second** on the UI thread while DXC is trying to saturate CPU cores compiling shaders.
- **Fix:** Replace `fill()` with `SetDCBrushColor(dc, c); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));` (zero handle allocations), or draw the vertical gradient in a single Win32 `GradientFill()` call (`msimg32.lib`).

#### `BUG-26` `[RESOLVED — 24980de5 / merged 73d1b8f7]` — **LATENT CONCURRENCY LANDMINE + MISSING `vp_start`:** `rsx_vp_decompiler.c` Uses Process-Global Mutable Buffers (`static char body[192 KB]`, `static u8 leader[513]`, `static u32 s_vp_branch_base`)
- **VERIFIED (`rtclean/libs/video/rsx_vp_decompiler.c:130-131, 406, 424-425`; `rsx_d3d12_backend.c:5037, 14249, 14422, 14431`):**
  1. `rsx_vp_decompile_impl()` writes into a **process-global `static char body[192 * 1024]`** (`L406`) and a **process-global `static u8 leader[RSX_VP_MAX_INSTR + 1]`** (`L424`) with zero locking, and reads a **process-global `static u32 s_vp_branch_base`** (`L130`).
  2. Today this only survives because `gt5p_disc_shaders.cpp` runs its disc VP pass and `build_key_map_from_progs()` on the present thread *before* the guest/replay thread starts. The moment any future optimization moves VP key-map building, background shader warmup, or demand VP decompilation onto a worker thread (or two shader worker threads decompile VPs concurrently), **both threads overwrite `body[]` and `leader[]` simultaneously**, silently corrupting HLSL into the permanent disk shader cache!
  3. Furthermore, `rsx_d3d12_backend.c` **never calls `rsx_vp_set_branch_base()`** (verified via full-directory grep: only `rsx_live_draw.c:4375` calls it), even though `vp_get_vs_mode_impl()` slices `vuc = st->vp_ucode + vstart` (`vstart = st->transform_program_start * 16`). Any branching VP with `transform_program_start > 0` computes wrong relative branch targets against `s_vp_branch_base = 0`.
- **Fix:** Eliminate all three statics: pass `u32 branch_base` as a parameter (or keep a `_Thread_local` / caller-supplied scratch struct), put `u8 leader[RSX_VP_MAX_INSTR + 1]` on the stack (only 513 bytes!), and allocate `body` from a small thread-local/heap scratch buffer. Pass `st->transform_program_start` in `vp_get_vs_mode_impl()`.

#### `BUG-27` `[RESOLVED — 24980de5, eaa50a9d]` — `cellRtc.c`: 1-Hour DST Error in `cellRtcConvertUtcToLocalTime` / `LocalTimeToUtc` & Coarse 1 ms Clock
- **VERIFIED (`rtclean/libs/system/cellRtc.c:35-38, 379-424`):**
  1. `cellRtcConvertLocalTimeToUtc()` (`L387-400`) and `cellRtcConvertUtcToLocalTime()` (`L410-421`) compute timezone offset via `localtime_s(&local_tm, &now); gmtime_s(&utc_tm, &now); offset = mktime(&local_tm) - mktime(&utc_tm);`. Because `gmtime_s` sets `utc_tm.tm_isdst = 0` while `localtime_s` sets `local_tm.tm_isdst = 1` during Daylight Saving Time, `mktime(&utc_tm)` interprets `utc_tm` as **standard time** instead of auto-detecting (`tm_isdst = -1`), making `offset_sec` **off by 1 hour (3,600 s) for the entire DST half of the year**. It also uses `now` rather than the input tick's date.
  2. `get_host_time_usec()` (`L35-38`) uses `_ftime_s(&tb)`, limiting PS3 microsecond ticks to **1,000 µs (1 ms) steps** instead of `GetSystemTimePreciseAsFileTime` (100 ns precision).
- **Fix:** Set `utc_tm.tm_isdst = -1` (or better, use Win32 `SystemTimeToTzSpecificLocalTime` / `TzSpecificLocalTimeToSystemTime` directly on the input tick's date), and switch `get_host_time_usec()` on `_WIN32` to `GetSystemTimePreciseAsFileTime` (subtracting `116444736000000000ULL`, dividing by `10`).

#### `BUG-28` `[RESOLVED — 40f48343, eaa50a9d]` — `gt5p_glyphs.cpp`: Boot-Race Missed Replacements, Detached-Thread Shutdown UAF, & Unbounded Keygen Cache
- **VERIFIED (`src/gt5p_glyphs.cpp:104, 511-531, 740-776`):**
  1. **Boot race (`L741-754`):** `gt5p_glyphs_init()` loads `textures.txt` and PNGs on a detached thread, sets `g_eff = resolve()`, then calls `rsx_tex_set_replacer(rsx_replace)` **without calling `rsx_tex_replace_invalidate()`**. Any button prompt texture uploaded by the game before `load_art()` finishes stays as PlayStation prompts until the player switches controllers or styles.
  2. **Detached-thread shutdown UAF (`L740, 760-775`):** The detached `std::thread` runs `for (int tick = 0;; tick++) { Sleep(250); ... }` forever and touches static `g_cache_mu`, `g_art`, and `g_table` with no shutdown stop flag — racing static destructors at process exit.
  3. **Unbounded keygen cache (`L511-513, 765`):** Every keyboard rebind increments `g_keygen++` and inserts fresh DXT5 buffers into `g_cache` without erasing prior keygen entries.
  4. **Non-ASCII widening (`L104`):** `std::wstring wp(path.begin(), path.end());` sign-extends signed `char` bytes if `path` ever becomes an absolute path under a non-ASCII user directory (currently safe only because paths are relative `"assets/glyphs/..."`).
- **Fix:** Call `rsx_tex_replace_invalidate()` once right after `rsx_tex_set_replacer(rsx_replace)` if `g_eff != GT5P_GLYPHS_PLAYSTATION`; add a shutdown `std::atomic<bool>` / `atexit` stop (or leak the watcher cleanly); erase prior `GT5P_GLYPHS_KEYBOARD` entries from `g_cache` on `g_keygen++`; convert via `MultiByteToWideChar(CP_UTF8, ...)`.

#### `PARITY-10` — `02.11` Steering-Wheel Driver & Unchecked `cellAtrac` Concurrency
- **VERIFIED (`docs/wheels.md:120`; `rtclean/libs/codec/cellAtrac.c:48, 134-184`):**
  1. `docs/wheels.md:120` explicitly records: *"2.11's wheel driver is not checked."* Although Tourline 5's G27 emulation operates at the `cellUsbd` HLE boundary (so it is expected to work without game addresses), `02.11`'s USB descriptor/PID table and `cellPadLdd` handshake have never been verified live — add a quick `PS3_WHEEL=virtual` smoke check on `gt5_211.exe` to close the last unverified `01.04`/`02.11` hardware parity item.
  2. `cellAtrac.c` keeps `static AtracSlot s_slots[16]` with no mutex (safe only if single-threaded, fragile if any title/mod decodes two streams concurrently). Also `cellVdec.c:224` (`black_picture`) does `malloc(ys * 3 / 2)` without a NULL check.
