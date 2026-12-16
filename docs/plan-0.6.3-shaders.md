# 0.6.3 plan: shader compilation and the shader system (draft, 2026-12-16)

Goal (user): drastically cut the time spent compiling shaders, stop compiling
from tanking FPS and stuttering, and make repeat loads of the same race
compile nothing. Rethink the architecture if needed, as 0.6.0 did for the
frame.

Nothing here is measured for 0.6.3 yet. The numbers below come from saved
0.6.2 screening runs (`D:\pt5-release\061-perf\spu-062`, 01.04 Monza,
i5-12400F + RTX 4060) and docs/dxc.md.

## What the saved runs already show

- **Cold cache, 01.04 Monza** (`s62c-104-neon-cold1checka0`): 1,318 DXC
  compiles and about 6,700 pipeline misses over the boot. One 5 s window at
  race start had 1,642 misses. In the race the pipeline queue sat at 480-610
  pending for over 30 s, building about 19 pipelines a second with 4 helpers.
  Meanwhile the interpreters drew about 700,000 fragment and 709,000 vertex
  draws. Replay itself spends little: HLSL generation 120-340 ms and DXBC
  14-56 ms per 5 s at the peak.
- **Warm cache, same route** (`s62-104-062-u1/u2`, `s62-211-*`): no new
  shaders learned, yet every boot still builds 700-1,300 pipelines in the
  driver, with up to 331 pending in the 01.04 race. This is the likely
  "repeat load still compiling": the DXIL is cached, but the driver pipeline
  objects are rebuilt each process. The badge cannot tell the two apart.
- **The process runs at a fixed CPU total** (about 8.3 of 12 logical CPUs,
  progress-gt5.md 2026-12-15). Every millisecond a compile or pipeline thread
  runs during a race is taken from the lanes, replay or the game's own threads.
  That is why compiling tanks FPS even at idle priority: SMT siblings share
  the core.
- **De-specialising alone is not a win.** `RSX_DRAW_SAMPLERS` (one pixel
  shader across sampler states) made cold Monza slower: 50.4 -> 47.9 FPS,
  more HLSL time and 6% more `.dxbc` files. The sampler combinations did not
  repeat enough to pay for heavier compiles. `RSX_FP_SOURCE_MEMO` showed no
  net benefit either. Any variant reduction must be targeted by measured
  fan-out.

## Phase 0: measure (first, about 2 days)

Every compile and pipeline build gets a reason, logged per race load:

1. new fragment/vertex program code;
2. known code, new state variant (which key field: `exp32`, cube, unnorm,
   `ghi`, `shd`, `unhi`, dither, samplers, mask pass);
3. DXIL cached, driver pipeline built (cold, or blob missing/rejected);
4. built before but evicted (resident cap, scope swap);
5. not in the set the loading gate prepared;
6. offscreen or vertex-pending waits (the hitches).

Runs: cold, then the same race three times in one session and across boots,
then a new car on a known track, on both engines. Also split the FPS cost
during compiling into CPU contention, interpreter GPU/CPU cost and waits
(compile threads pinned or capped, interpreter forced with a warm cache).

Metrics kept for the rest of the work:
- time until the queue is empty;
- frames over 25 ms during the first 60 s of a race;
- FPS for the first 60 s, cold versus warm;
- pipelines built and DXC compiles on the second and third load (target 0).

## Phase 1: repeat loads build nothing

Fix what Phase 0 finds. Candidates:
- **Persist driver pipelines properly.** Use `ID3D12PipelineLibrary1` (one
  driver-native file) for the race and menu sets instead of rebuilding them
  each boot. Fill it at the loading gate and on exit. Version it by GPU and
  driver (existing `gpu-stamp.txt`).
- **Record draws the interpreter served** into the race session, so their
  pipelines are prepared next time.
- **Keep the race set resident** across reloads in one session.

## Phase 2: compile off the frame, structurally

The 0.6.0-style change: move shader work out of the game's CPU budget during
races.
- **Shader service process.** A helper process (`pt5shaderd`) runs DXC and
  builds pipelines on its own D3D12 device for the same adapter. It returns
  DXIL and cached pipeline blobs; the game's own creation then hits the
  driver cache. The OS schedules it as a separate process, so it can use
  EcoQoS / below-normal priority and CPU sets away from the lanes. A DXC or
  driver crash no longer takes the game down. Shared-memory queue; protocol
  versioned; switch `RSX_SHADER_SERVICE` (in-process stays the fallback).
- **Frame-budget scheduling.** During a race, hand out compile work only while
  the frame has slack (replay and walker idle), and never wait on a pipeline
  in a race. Offscreen thumbnails keep their bounded waits.

## Phase 3: prepare before the race, not during it

- **Per-car and per-track sets.** The car is known at car select and the track
  at track select. Record the pipelines each race draws keyed by car and
  track, and prepare exactly that set while the menus run. Today one global
  most-recent set of up to 4,096 is prepared.
- **First-launch library.** Done 2026-12-17: the pass reads the player's
  GT.VOL in the engine and builds before start (`GT5P_DISC_SHADERS`, F1 >
  SHADERS > Precompile game shaders); see progress-gt5.md. Earlier note: The disc holds about 8,100 distinct fragment
  programs (docs/shader-precompile.md). Compile their learned variants in the
  background on first launch and after a driver change (service process,
  idle priority), before the first race. Never shipped: derived from game data.

## Phase 4: targeted variant reduction and a cheaper cold path

- Remove only the key fields Phase 0 shows fan out most per program, as
  runtime constants. Gate on compile count and cold FPS, as `RSX_DRAW_SAMPLERS`
  was (and failed).
- Interpreter: measure its GPU and CPU cost per draw. Speed up the encode and
  the common program classes so a cold race stays near warm FPS while the
  service catches up.

- Step 2 measurement (progress-gt5.md): 557 of 647 extra pixel texts differ
  only by one unit's shadow-compare and border wrappers; per-unit runtime
  flags for those would cut about 30% of cold pixel compiles. Every text
  changes, so every player recompiles once: schedule it as its own step.
  Done in step 3 (`RSX_FP_DYN_UNITS`): texts per program 1.54 -> 1.31, race
  pixel compiles 797 -> 548. Next largest split: texel-address scaling of
  units 4-15 (230 of the 303 extra texts left).
  Done in step 4 (`RSX_FP_DYN_SCALE`, `RSX_FP_DYN_SAMPLERS=2`): 1.05 texts
  per program (46 extra). The remaining per-load cost is driver pipelines
  per program and output state, and programs not seen before.
- Interpreter: shipped class list done (step 2). Its GPU cost does not limit
  the cold race (GPU median 4.6 ms; the walker is the limit).

### Ideas from gt5-recomp (MIT, reviewed 2026-12-16)

Its stand-in interpreter matches ours. Two ideas fit here; neither is
adopted yet:

- Prepare from the programs the game actually loads. It notes each pipeline
  by guest program bytes plus translation inputs instead of the HLSL hash
  (so lists survive generator changes), and compiles programs found in
  guest memory as the game loads them, on idle cores. That avoids a
  shipped list's scale problem (thousands of cars, hundreds of tracks).
- Variant prediction (moot after step 4: one text per program): from all programs in the game files it predicts the
  likeliest texture-unit sets (4 sets cover 44% of real texts, 16 cover
  72%). Removing the shadow/border fan-out above would make such a
  prediction much more exact. Credit and notice required if code is taken.

Step 5 (measured 2026-12-16):
- Repeat loads compile only new content.
- Driver pipeline time is mostly first builds of new shaders (50-130 ms
  each). Shader-text variants, builder count, compile cap and race priority
  do not shorten the race-start queue.
- Fixed instead: the replay's per-draw cost for pending draws (interpreter
  encode cache, pending memo). See progress-gt5.md step 5.
- Open: about 25 s of interpreted draws at a cold race start, following new
  content.

Driver seeding (2026-12-17, measured, off). The driver keeps each compiled
shader stage: a throwaway pipeline per new pixel or vertex shader (generic
other stage, fixed state) makes its real pipelines cost about 0.6-0.8 ms
instead of 55-120 ms (`RSX_PSO_SEED` 2/4). Seeding when the DXBC is ready
(`RSX_PSO_SEED_EARLY=1`) and the same-shader gate (`RSX_PSO_SEED_GATE=1`)
gave no gain on a cold load: the real builds are queued at that same moment
and the race start is CPU-bound and paced by new content. Seeding has to
happen before the content is drawn (loading screen, idle menus, the disc).

Shaders from the disc (2026-12-17, measured). All live vertex programs and
94% (Monza) / 70% (High Speed Ring) of fragment programs are on the disc;
the offline library pass reproduced 91% of Monza's pixel shaders (with
learned state profiles; 60% with another route's) and 100% of its vertex
shaders. Seeds from the disc cut a cold Monza load's driver builds from
60.7 to 9.0 ms mean and its race badge from 40 to 24 s. Car shaders are
in each car's own files, so a race's set is known at loading. Whole disc:
about 114,000 seeds, about 25 min on 4 threads plus 17 min of DXC.

sRGB per draw and unit types from the disc (2026-12-17, measured).
sRGB decode and the output encode are per-draw bits (`RSX_FP_DYN_SRGB`);
cube and volume units come from the programs' SHDS sampler types
(`RSX_SHADER_LIBRARY_RULE=3`). One pixel shader per program reproduces 97%
of Monza's and 91% of HSR's reachable live ones. Next: the precompile option
(F1, first boot), reading the player's own GT.VOL as Prologue did.

Pixel variants (2026-12-17, measured). The extra variants were the
renderer's per-texture-unit states, not weather. Predicting them from the
program (units 4-15 by unit number, units 0-3 from how each lookup is
made; `RSX_SHADER_LIBRARY_RULE=2`) gives one state per program and
reproduces 76% (Monza) / 59% (HSR) of live pixel shaders, 87% / 78% when
units 0-2 also try linear. Whole disc 33,397 pixel shaders instead of
103,894. The rest needs each texture's sRGB flag from the car files.

## Robustness (throughout)

- One cache index with checksums and atomic replacement; a corrupt or stale
  file is rebuilt, never trusted.
- An F8 report section: queue state, reasons by class, cache sizes and the
  driver stamp.
- The "Compiling shaders" badge says what is happening (compiling,
  preparing pipelines, interpreter drawing).
- Synthetic tests for each new path (WARP), and the release gate's image
  hashes stay exact.

## Acceptance for 0.6.3

- Second and third loads of a race: 0 DXC compiles and 0 in-race pipeline
  builds, on both engines.
- Cold first race: the queue is empty within 10 s of the race start, and
  first-60 s FPS is within 10% of warm.
- Release gate Gates 1-4 pass unchanged.
