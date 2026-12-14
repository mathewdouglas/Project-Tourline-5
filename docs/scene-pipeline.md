# Scene preparation experiments on 0.6.1

All four experiments are opt-in. See the [Monza results](#monza-results) below.
Use the refreshed runtime patch on 5244db9 together with the matching GT5
source. The sync hook references the new runtime header even when disabled.

## Material reuse

`RSX_MATERIAL=2` compares a nonadjacent owner against a fresh resolution
using the existing SRV checker. Keep RSX_SRV_CACHE and RSX_SRV_SHARE enabled.
Use `RSX_SRV_SHARE=2` to also check adjacent owners. Inspect both
`[srv-share]` and `[material]` counters. A persistent 2048-entry pipeline
index is checked against the ordinary hash lookup. A key match requires
the current shader identity, sampler and complete canonical PSO key.
`RSX_MATERIAL=1` consumes matches. Cache collisions fall back to ordinary
lookup. The pipeline index is cleared with the underlying table.

Texture views have 512 candidate slots per replay. They never survive a
frame boundary. Hits require equality of the sampled texture records,
targets, capture state, resource generation and invalidation epoch.
Depth, self, cube, scaled, missing and other special views are excluded
from extended sharing. Existing adjacent sharing retains its original rules.
This split lets a pipeline survive across frames without holding old GPU
descriptors. Shader identity and key normalization still run on lookup.

## Draw state

`RSX_PREP_DELTA=2` requires async prep. Indexed and array draws carry a
mask of changed 64-byte blocks and the original full snapshot for checking.
The worker always uses the original in this mode. Mode 1 drops the reference
copy. FIFO order defines the previous version. Both sides keep separate
mirrors so clears and immediate draws cannot change that version. The
initial draw is full. VP code and constants retain their existing protocols.
Counters exclude headers, debug copies, constants and other record types.
The comparison, packing and reconstruction work can outweigh bandwidth
savings. No CPU or affinity defaults changed for small machines.

## Scene list

`RSX_SCENE_LIST=2` builds a frame-local list after texture preparation and
checks eligible geometry and bindings at submission. Mode 1 consumes
validated entries. Original ordinals preserve clear, readback and query
ordering. Exclusions include reduced viewports, depth-only draws, special
texture views, inline fetch, interpreter draws and the detected HUD boundary.
SceneView holds a geometry reference and a separate vertex-constant slot.
Only the mono view is submitted. A second view needs real camera transforms,
visibility, per-eye targets and handling for view-dependent effects. The
list does not prove geometry was produced independently of the guest camera.

## Completion wait

`PS3_USLEEP_SYNCWAIT=3` applies only to the known 02.11 poll at LR
0x00B95280. Recompute the command count, require outstanding work and
a stable row, arm the progress notification and recheck immediately.
For the 100 us call allow up to 400 us of requested timer time before
returning to the guest predicate. Actual Windows wakeups can be later.
Other calls retain the previous fallback. Mode 1 is the original default.
This coalesces polls. It retains the guest completion check and can delay
a poll when a store is missed. The aggregate short-syscall timer alone
cannot attribute waits to this hook.

## Offline checks

With PS3RECOMP_DIR set to a freshly patched runtime, run
`python scripts/test/scene_pipeline.py` and `python scripts/test/syncwait.py`
under the shared test lock. The renderer translation unit also compiled
with the 01.04 release C flags. Both engines subsequently linked.

The production queue ran 60,000 synthetic draws in each mode, including
wraps, clears, immediate draws and VP updates. No unexpected mismatches.
The generated changes used 18,705,640 of 114,720,000 fixed-state bytes.
One deliberate corruption after the run verified detection and recovery.
The material and scene tests compile production helpers with stub device
state. They exercise collisions, generation changes, descriptor validity,
index ranges, ordering holes and two distinct view constant slots.
Sync tests include completion before arm, timer fallback and a changed
command list at the same head. These checks establish no live speedup.

## Monza results

2026-12-14, cebddf7. Both engines were built incrementally using the
existing 0.6.1 PGO directories. SHA256 prefixes are 0FFB522BF7F082
(01.04) and 22BBE18C112D42 (02.11). The profiles predate the changes.
Both arms include the compiled experiments. No comparison with a separate
unmodified executable was made. Unlock, frame generation and sync to
display were off. Runs were serialized using the Monza release routes.

Two verification boots used all three renderer checks, RSX_CMD_CHECK
and RSX_SRV_SHARE=2 with the stock wait. Both had nonzero coverage and
no observed mismatches. By draw five million, including menus and loading,
the delta payload accounted for 1,235,118,104 and 1,214,113,176 bytes
respectively out of 9,560,000,000. This excludes verification copies,
headers, VP updates and CPU-side comparisons. The screenshots showed
plausible races. Pixel equality and stereo rendering were not tested.

The [24 timed boots](scene-cpu-monza.csv) are in execution order. In IDs,
b means defaults, m material, d delta queue, l scene list, w dependency
wait. A 4 suffix uses CPU mask 55. On that mask p enables the existing
prep worker alone, and d requires enabling that worker too. The final
number is a repetition. The 01.04 route uses car 37 and 02.11 uses car 10.
Do not compare the two versions as identical scenes.

* **02.11 individual switches.** The first shared control started with
  zero fast lookup entries and created 279 pipelines. The last created
  13. CPU improvements in this screen are confounded by cache state.
  In the dedicated warm W/B/B/W repeat (runs 3 and 4), all four boots
  loaded 2,338 entries. Mean process CPU per frame was 127.022 ms
  stock and 127.014 ms with W. CPU seconds per simulated second were
  7.574 and 7.589. Pair directions split. No repeatable saving.
* **01.04 renderer combination.** Both initially cold runs slowed the
  race clock below 0.98x. In the subsequent MDL/B/B/MDL block, stock
  averaged 59.74 FPS and 120.26 CPU ms/frame, MDL 59.93 and 122.53.
  Intervals over 25 ms fell in both pairs (6 to 3 and 3 to 2). MDL
  also created fewer pipelines in each pair. CPU directions split.
* **02.11 four logical CPUs.** One boot per arm, all initially cold.
  Stock ran at 37.84 FPS and 97.90 CPU ms/frame. The worker alone
  ran at 32.65 and 115.83. All changes with the worker ran at 33.43
  and 110.17. Without worker or deltas, MLW ran at 37.91 and 100.55.
  A process affinity mask cannot reproduce a different physical CPU.

No default changes. No dropped presents or disjoint reports in the
measured windows. No full-CPU combined 02.11 confirmation was pursued
after the individual CPU reductions failed to repeat reliably.

## v2 refinements and unlocked Monza results (2026-12-14)

All four areas were refined with opt-in v2 modes while removing the three
renderer flags from the shader fast-lookup tag so baseline and opt-in arms
share identical warmed lookup tables:

* **`RSX_PREP_DELTA=3/4` (direct dirty-state tracking):** Producer-local
  write tracking (`rsx_mark_written` / `rsx_take_written` in
  `rsx_commands.c`) records modified texture, vertex-attribute, and
  `vertex_data4f` blocks at register-write time, eliminating full-snapshot
  packing and 64-byte `memcmp` on every draw. Mode 4 verifies every draw
  against a full snapshot.
* **`RSX_MATERIAL=3/4` (upstream material resolution):** Tracks `BoundMasks`
  (`volume`, `cube`, `high`) at texture-bind time into `FR->prepared[d]`,
  checks `s_resolved[2048]` (`MaterialInputs`) before mask trimming in
  `vp_get_fp_pso`, and avoids double-copying `MaterialViews` on SRV share
  hits. Mode 4 verifies precomputed masks and resolved pipelines.
* **`RSX_SCENE_LIST=3/4` (direct draw-preparation integration):** Captures
  `SceneGeometry` into `FR->prepared[d]` during draw recording, finishes
  `table` in `scene_finish()` during SRV prep, and consumes it directly
  without rebuilding or revalidating in mode 3 (mode 4 validates).
* **`PS3_USLEEP_SYNCWAIT=4` (event-based 02.11 completion wait):** Replaces
  the 100 us timer poll on the single owner thread with a Windows Event
  signaled by `ps3_syncwait_note`, with a post-registration recheck and a
  2 ms bounded timeout.

Offline tests (`scripts/test/scene_pipeline.py` modes 0-4 and
`scripts/test/syncwait.py` including mode 4) and clean 5244db9 runtime
patch application passed. Live verification (`104-check2-v1`,
`211-check2W-v1`, mode 4 + `RSX_CMD_CHECK=1` + `RSX_SRV_SHARE=2`) passed
with 0 mismatches across 6.5M (01.04) and 6.0M (02.11) draws and 2.5M /
2.0M scene entries.

Matched-cache Monza results (`ux-*` rows in [scene-cpu-monza.csv](scene-cpu-monza.csv)):

* **01.04 unlocked (`GT5_PATCH_UNLOCK_FPS=1`, 2,158 lookup entries on all
  5 runs, `b / MDL / mdl / MDL / b`):** v2 `MDL` beat both baseline and v1
  in 2/2 pairs on every targeted stage: `replay_work_ms` (`9.62->9.34`,
  `9.29->9.15`; v1 `9.63`), `draw_pso_ms` (`2.38->2.26`, `2.36->2.25`; v1
  `2.48`), `predraw_srv_ms` (`3.30->3.16`, `3.11->3.04`), `walker_cpu_ms`
  (`5.33->5.25`, `5.33->5.20`; v1 `5.55`), `walker_wait_replay_ms`
  (`0.98->0.70`, `0.69->0.60`), and total process CPU/sim-s (`8.656->8.611`,
  `8.735->8.674`). Unlocked FPS averaged `74.45 -> 74.57` (split 1/2)
  because `walker_wait_spu_ms` rose as replay/walker finished earlier
  (SPU-limited at ~74.5 FPS).
* **02.11 unlocked (`GT5_PATCH_UNLOCK_FPS=1`, 2,338 lookup entries on all
  6 runs, `b / W / MDLW / MDLW / W / b`):** `PS3_USLEEP_SYNCWAIT=4` (`W`)
  improved 2/2 pairs substantially: FPS `59.09/62.03` (mean `60.56`) to
  `66.16/68.11` (mean `67.13`, **+6.57 FPS / +10.9%**), CPU/frame
  `134.85/137.16` to `128.05/125.17 ms/f` (**-9.40 ms/f / -6.9%**), p99
  `31.10/29.57` to `28.06/25.97 ms`, and `>25 ms` frames `5.50%/5.44%` to
  `2.65%/1.65%` (**-60.7%**). Adding v2 `MDL` (`MDLW`) held ~67.0 FPS
  while further trimming `walker_cpu_ms` (`5.48/5.30 -> 5.17/5.18`) and
  `draw_pso_ms` (`2.40/2.37 -> 2.20/2.29`), though `MDLW-w2` had 1 dropped
  present.
* **02.11 capped 60 FPS (`b / W / W / b`, 2,338 entries) and 4-CPU
  (`GT5P_CPU_MASK=55`, `b4` vs `MLW4`):** In capped mode, `W-capped2` beat
  both controls (`59.65` vs `59.19/58.80` FPS, `128.16` vs `132.53/129.93`
  CPU ms/f), but `W-capped1` regressed to `52.87` FPS (`p99 44.73 ms`,
  `walker_wait_spu 6.29 ms`) because `WaitForSingleObject(event, 2)` hit
  the 2 ms timeout frequently (`timeout=3677` vs `wakes=1265`). On 4 CPUs,
  `MLW4` cut `draw_pso_ms` (`2.13->1.65`) and `replay_work_ms` (`7.00->6.53`),
  but the 2 ms wait timeout raised `gfkse_blk` (`12.24->13.21`), leaving
  FPS `38.71 -> 37.89`. Tightening `WaitForSingleObject` from `2 ms` to
  `1 ms` still produced a capped regression in 1 of 2 runs (`W-m1capped1`
  `59.29` FPS / `p99 24.97 ms`, `W-m1capped2` `54.30` FPS / `p99 43.54 ms`,
  `timeout=6234` vs `wakes=952`) because millisecond-granularity Windows
  waits still stall unobserved polls by 1-2 ms. All switches remain default
  OFF for 0.6.1.

### Reproduction

Use `python scripts/diag/scene_cpu.py <frame.csv> ...` and a sibling
`.times` per boot. During these runs an external sampler read the game
process's GetProcessTimes kernel plus user seconds every ~100 ms with
time.perf_counter() in milliseconds on Windows. It logged one pair per
line with whitespace separation. The reader interpolates cumulative
CPU at the first and last present-return QPC in race seconds [2, 10).
This common window avoids the shortened 02.11 logs. CPU per frame uses
the number of present intervals. CPU per simulated second divides by
race-clock progress, and cores divides by elapsed host seconds. This
includes the entire process and does not measure GPU or system power.
The p99 uses inclusive interpolation. Test with `python scripts/test/scene_cpu.py`.
Local evidence is under `D:/pt5-release/061-perf/scene-cebddf7`.

## Protocol for further tests

1. Coordinate exclusive access with the other thread. Use one game at a
   time, separate logs and warmed shader cache copies. Keep the same
   clock, FPS unlock off, frame generation off, identical race and settings.
2. Check both targets first in comparison modes. Require real nonzero
   coverage, no unexpected mismatches, command errors or PSO failures,
   correct disc and car, race clock and comparable captured race images.
   Check the 02.11 wait separately with syscall and producer timing.
3. Time each passing switch separately using the same binary in
   OFF/ON/ON/OFF order. Use the stock wait as control. Compare presented
   intervals, CPU per simulated second, replay, walker and waits in a
   common complete race window. Separate crowded seconds 8-10.
4. Repeat promising combinations on a four-thread mask. Use a matched
   async-prep control for deltas and also compare with the stock small-CPU
   configuration. Reject pacing or clock regressions. A mask does not
   reproduce a different physical CPU.
