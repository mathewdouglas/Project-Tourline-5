# Scene preparation experiments on 0.6.1

All four experiments are opt-in. No game was launched for this checkpoint.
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
with the 01.04 release C flags. Full engine linking is outstanding.

The production queue ran 60,000 synthetic draws in each mode, including
wraps, clears, immediate draws and VP updates. No unexpected mismatches.
The generated changes used 18,705,640 of 114,720,000 fixed-state bytes.
One deliberate corruption after the run verified detection and recovery.
The material and scene tests compile production helpers with stub device
state. They exercise collisions, generation changes, descriptor validity,
index ranges, ordering holes and two distinct view constant slots.
Sync tests include completion before arm, timer fallback and a changed
command list at the same head. These checks establish no live speedup.

## Live plan pending user approval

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
