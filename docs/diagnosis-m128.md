# Saved Monza replay: clean baseline, unstable controls and provisional diagnosis (m128, 2026-12-02)

Four steps, in the order authorised: a clean source-fit PGO candidate, unchanged-vs-unchanged replay controls, an OS
scheduling/CPU/GPU trace, and a diagnosis with one proposed intervention. **Step 3 is not complete:** an elevated
Windows trace could not be taken from this session (below); everything here that concerns scheduler state comes from a
coarse outside sample, labelled as such, not from context-switch events or CPU stacks.

Coordinator review: **step 1 is complete; step 2 established instability but did
not resolve its cause; step 3 is blocked; step 4 is provisional, not a completed
limiting-chain diagnosis.** The priority experiment below remains a proposal.
Neither steady FPS nor a slowly advancing HUD timer proves that simulation
steps were discarded, rather than delayed or affected by replay pacing.

Predeclaration, written before each set of runs: `scratch/pv/m128-predeclared.txt`. Compact evidence: `scratch/pv/m128-*`.

## 1. Candidate (clean source-fit PGO)

| | |
|---|---|
| Sources | `81c4f8e` (HEAD before this milestone; the compiled sources are unchanged by later commits), runtime `scratch/runtime` `a7ac927d` = tracked patch |
| Profile | 6 runs: hsr, rome, eiger, carlist, monza on defaults + monza `RSX_IX_FAST=0 RSX_VCB_WB=0` (the <=4-CPU path); `5A11926F...` |
| Fit | 0 functions the profile no longer fits, 21 with no record (same as the accepted `9B0A3BEF` build) |
| Executable | `D:\pt5-pgo128\build_pgo_use\gt5.exe` `007FB68DEFCF888E9CB80F8B5CA59CA143C7874AED37C0A7ECA46F71657E3720` |
| Map | same link (`GT5P_PGO_MAP=1`), `70C50B7E01E4515C...`; map and PE timestamp both `6b0f9dbc` |
| DXC | paired `dxcompiler.dll` `F79943B0...`, `dxil.dll` `62736E99...` (same as `build\`) |
| Options | every `GT5P_*`, `PS3RECOMP_DIR`, `CMAKE_BUILD_TYPE` cache entry identical to `build\`; `/O2 /Ob2 -msse4.1`, profile by `pgocc.py` |

Built with `GT5P_PGO_STAGE=D:\pt5-pgo128` (new: profile, raw counts and both PGO builds outside the checkout), so the
default profile `9b0a3bef`, `build\gt5.exe` `4ceff838` and `build_pgo_use\` `37a03222` were not touched. The
instrumented build ran out of memory at 2 jobs (two lifted PPU chunks at once, `LLVM ERROR: out of memory`) and finished
at 1 job; the optimised build used 1 job. 02.11 was not rebuilt.

## 2. Replay controls (pinned fixture, replay clock 2-32 s, production defaults)

All runs: the candidate, `GT5P_W6_REENTER` and `PS3_HOST_AVOID_PPU` unset, `RSX_DRAWPROF=0 RSX_REPLAYPROF=0
GT5P_PRESENT_PROF=0` (0 profiler lines, 0 anomaly lines in every log), host idle 8-14% before each run, warm cache
(warm-up run `w` discarded).

| Run | Clock / wall | FPS | Frames per replay s | CPU s per replay s | Notes |
|---|---|---|---|---|---|
| a1 | 0.861 | 37.99 | 44.1 | 8.75 | |
| a2 | 0.823 | 38.19 | 46.4 | 9.26 | |
| a3 | 0.879 | 37.46 | 42.6 | 8.68 | |
| a4 | 0.733 | 32.11 | 43.8 | 9.28 | 3.9 s of shader blob reads during loading (others 0.4-1.7 s); more resident pipelines |
| o1 | 0.797 | 37.67 | 47.3 | 9.52 | outside sampler, not pinned |
| c1 | 0.900 | 37.53 | 41.7 | 8.57 | outside sampler on CPUs 0-1 |
| c2 | 0.830 | 37.91 | 45.7 | 9.19 | outside sampler on CPUs 0-1 |
| y1 | 0.891 | 37.05 | 41.6 | 8.52 | `SPURS_LANE_CYC=1` |
| y2 | 0.828 | 38.19 | 46.1 | 9.19 | `SPURS_LANE_CYC=1` |

**Not stable by the declared rule** (a1-a4: clock range 0.146 > 0.03; CPU per replay second 7.5% > 5%). Over all
unperturbed runs the clock spans 0.73-0.90. No difference smaller than that is read as an effect below.

What the drift is, measured:
- **The clock is decoupled from the presented frame rate.** FPS stays 37.0-38.2 while the clock moves 0.80-0.90
  (a4 aside). Frames per replay second therefore rise when the clock falls (41.6 -> 47.3). The renderer keeps its
  approximate presented cadence; what varies directly in these records is
  guest clock advance per wall second. No independent per-step discard event
  was recorded, and steady FPS does not establish absence of dropped frames.
- **Work that follows simulated time is constant per replay second; most CPU follows wall time.** With `SPURS_LANE_CYC`:
  W6 (`b0173BF00`) makes 495 / 493 passes per replay second in the fast and slow run, its cost per pass rising 2.02 ->
  2.22 ms with CPU about equal to wall (it runs, it does not wait). W4 passes follow presented frames (about 1.78 a
  frame in both). Across the outside-sampled runs, every lane, present and sound-chain thread uses a constant share of
  a core per *wall* second (W6 lane 0: 0.84-0.87; W4 lanes 0.72; `present-replay` 0.60-0.63; `present` 0.57-0.58), so
  per replay second they cost more in slow runs. Fit over the 7 unperturbed runs with process CPU: CPU per replay s
  = 4.95 + 3.39 / clock (R² 0.62).
- **The simulation thread's CPU follows simulated time and its access to a CPU varies.** `9qstY` (guest simulation
  thread, host priority 8, mask `0x3C` = CPUs 2-5) uses 0.37-0.38 CPU s per replay second in every run; its share
  of wall time falls with the clock (0.344 at 0.900, 0.313 at 0.830, 0.294 at 0.797). In the outside sample it is
  *ready* (runnable, not running) 28.3% / 35.9% (pinned sampler, c1 / c2) and 44.9% (unpinned, o1) of samples.
  These are fractions of coarse query observations, not measured elapsed
  ready-time fractions. Periodic sampling can be biased; pinning demonstrably
  changes the observer's interaction with the game.
- **Live race on the same build** (one run, `m128-l1`; note: the outside sampler was attached unpinned by a harness
  error, so it is not an unobserved control): race clock 0.995 (10-20 s), 0.999 (20-30 s), 1.000 (30-45 s), 6.5 ->
  4.6 -> 4.0 CPU s per simulated second, 56.5 FPS. The replay is a heavier regime: W4 lanes 0.8-0.9 CPU s per replay
  second against about 0.4 in the heaviest live window, 7.6 busy cores against 4.0-6.5.
- **The clock word.** It moves in 1/60 s steps (16/17 ms, sampled every ~50 ms) and was checked against the HUD in
  m126. It reports guest race time; console playback speed for this recording
  was not measured here. A presented-frame cadence model
  (each frame advancing its vblanks, capped) predicts 0.87-0.89 for every run and does not explain the spread, which
  supports investigating guest-clock progress separately from presented FPS.
  It does not establish the mechanism of slow clock advance.
- **Unresolved run-regime factors:** each run appends a race-session file in the fixture's pinned shader cache, which
  feeds the next loading gate's prepared set (resident pipelines 2,517-3,070 at the end of the runs); disk-cache state
  at loading (a4). Neither was varied here.

## 3. OS scheduling, CPU stacks and GPU: manual elevated capture still needed

Read-only checks: Medium integrity, no `SeSystemProfilePrivilege`, Administrators deny-only, no WPR or kernel logger
session running. `wpr -start CPU -filemode` fails: "Failed to enable the policy to profile system performance"
(exit -984068079); nothing was left recording. No context-switch, ready-thread, sampled-stack or GPU-timestamp
evidence exists for this candidate. The GPU fence wait in `[present-thread]` (0.2-1.8 ms a frame) is not GPU
execution time, and the gap is kept.

Prepared for the user, `scripts/diag/etw_capture.ps1` (elevated only):
- **Safety:** refuses if any WPR recording or the NT Kernel Logger is active. Uses its own unique `-instancename`, last
  on every `wpr` call, and cancels only that instance.
- **Fresh run only:** refuses a pre-existing log, and accepts only a `gt5.exe` from the given path started after the
  script, reading its VM base from that run's stdout log.
- **Triggers:** arms only at the replay's onset (the `RaceStart` line in the run's log, then a first clock reading at
  most 2000 ms and a clock that never goes back). Starts `-start CPU -start GPU -filemode` `-LeadMs` (6000) before
  `-StartMs` and fails if the start marker is already past `-StartMs`; stops at `-StopMs`, at most 10 s after
  `-StartMs`. QPC/clock-stamped markers align ETW time with the clock, with the marker's own latency kept.
- **Hard limits:** cancels on an unreadable, reset or stalled clock, more than 25 s of wall time, temp files over 4 GB,
  or under 15 GB free.
- **Tests:** `scripts/test/etw_capture_selftest.ps1`, 16 checks without elevation (stand-in `wpr`, file-played clock):
  refusal, success, stall, reset, unreadable, wall limit, failing marker, start never reached, stale pre-onset value,
  clock going back before the start, arm line, start later than `-StartMs`.
- **First elevated attempt (`m128-etw1`, 2026-12-02), failed safely:** the clock word read 104962 about 8 s into boot,
  long before the replay, so the first version started WPR during boot (`wpr -start` took 3.9 s); the word then read
  0 through loading and the stall check cancelled the script's own instance after 3 s. No trace was kept
  (`D:\pt5-diag128\etw1\capture.json` records it). The replay run itself did not complete (the game window was closed
  during race loading). The onset arming, lead and late-start check above were added for this.

The non-elevated substitute, `scripts/diag/os_state.exe`, reads every game thread's kernel state, wait reason, CPU
time and context switches through `NtQuerySystemInformation`. It costs 14.2 ms per call on this machine (whole system),
so it can only sample every 250 ms (6-7% of a core). It cannot name the thread holding a CPU, gives no stacks, and
misses short intervals. Pinned to CPUs 0-1 (`OS_STATE_AFFINITY=3`), it showed less sim-thread ready time than
unpinned (28-36% vs 45%): part of o1's figure was the sampler itself.

The first manual elevated attempt (`m128-etw1`) did start WPR, but armed during
boot on an unrelated pre-replay value (104962 ms). WPR startup took 3.9 wall
seconds; the word then became zero and the own-instance stall guard cancelled
the capture. No ETL was retained. The replay route also ended during loading,
so it supplies no playback measurement. `D:\pt5-diag128\etw1\capture.json`
retains the failed attempt; it is not evidence for a performance diagnosis.

The helper now waits for the fresh run's RaceStart milestone, requires an
initial clock near zero, and starts WPR before the target window to allow its
startup latency. It also rejects a reset across WPR startup or either marker,
and requires the entire start-marker bracket to precede the target window.
The stand-in tests include a reset during delayed WPR startup. These are
non-elevated tests (17 checks after the coordinator's startup/marker guards).

The second manual attempt (`m128-etw2`) subsequently completed: `arm_clock=0`,
WPR requested at 6000 ms, returned at 7450 ms, start-marker bracket 7450-7566 ms,
stop-marker bracket 15000-15133 ms. `capture.json` reports `result=ok`, matching
candidate/map hashes and an ETL of 2,326,790,144 bytes. This establishes capture
completion and coverage of the intended 12-15 s window, not a diagnosis. The
full ETL includes startup/rundown outside that window and must be filtered for
analysis; event losses, stack/ready-event coverage and observer impact remain
to be checked. No further elevated attempt is needed unless that validation
finds a specific missing record. Retain the ETL until the analysis is reviewed.

## 4. Provisional diagnosis (awaiting step 3)

**Guest-clock progress and CPU access of `9qstY` are investigation targets;
the current limiting dependency is not yet identified.** FPS is approximately
steady except a4 while the clock varies, and this thread's CPU per replay
second is approximately constant. It is runnable in many coarse observations
on the four guest CPUs. This supports investigating scheduling, but neither
identifies a CPU holder nor quantifies denied CPU time or removable delay.
Lanes/present/sound may compete at higher observed host priorities (12-14
against 8); priority numbers alone do not prove the causal edge.

**Diagnostic perturbation (predeclared, then stopped):**
All state percentages below are fractions of coarse observations, not elapsed
ready/wait time measurements or a traced dependency breakdown.

- **Setup:** `PS3_HOST_AVOID_PPU=1` plus the outside tool moving every non-guest thread off CPUs 2-5 every 250 ms
  (`OS_STATE_FENCE=3C`; 47-50 moves a run, all non-guest masks `FC3`). Order c1 p1 p2 c2.
- **Effect on the guest threads:** `9qstY` ready fell to 13.0 / 14.8% and `gFKsE` to 9.4 / 5.4%.
- **Effect on the clock:** it fell to 0.767 / 0.721 (controls 0.900 / 0.830), with CPU per replay second +10%.
- **Where the cost went:** lanes and present then waited for CPUs (W6 lane 0 ready 18-28%, `present` 22-29%). The
  simulation and frame threads waited on their own dependencies instead (wait 62-68%).

The combined affinity intervention did not improve playback, and was stopped.
It changes placement throughout the producer/consumer chain, so it does not
isolate simulation-thread priority or establish that CPU denial is the sole
limit. The remaining dependency and CPU-holder questions require step 3.

Ranked questions, without a demonstrated removable-cost estimate:
1. **Simulation thread CPU access** (ready 28-36% pinned).
   - Coarse ready observations cannot be converted to a speedup ceiling by
     `(running + ready) / running`. The earlier 1.8x illustration and implied
     real-time recovery/CPU saving are withdrawn as predictions.
   - A model holding all work and waits constant would be illustrative only;
     the affinity perturbation shows that dependencies can change instead.
2. **Apparent wall-proportional CPU on lanes/present** (regression coefficient
   about 3.4, R² 0.62; not a measured removable overhead bucket).
   - **Unknown:** whether it is spinning/polling or per-pass cost inflating under contention (W6 +10% per pass).
     Only CPU stacks (step 3) separate them.
   - **Not removable** until that is known.
3. **Run-regime factors** (pipeline-cache state, disk at loading): plausible
   contributors to the a4 outlier, not isolated causes. Not ranked.

**One bounded intervention, proposed, not implemented:** investigate a higher
host priority for the guest simulation thread without taking CPUs from anyone.
The required level and affected thread set are not yet established.
- **Switch:** a new value of the existing switch, `PS3_PPU_PRIO_LOW=normal`, scoped by `PS3_PPU_PRIO_LOW_MAX` to the
  simulation thread's guest priority (to be read from the engine's thread table first, not assumed).
- **Test:** the same replay route, balanced c/i/i/c with the predeclared reading:
  - **Support:** clock above the control range by more than 0.03 in both i runs, the sim thread's ready share falling
    and FPS not lower.
  - **Stop:** after one set, and on any start-up stall. Fewer than 5 CPUs are not tested.
- **Risk:** the old history of this band (the frame thread starved at IDLE; lifting the whole band cost about 1 FPS).
  The scope is why `_MAX` is used.
- **Before it:** the elevated trace should name which threads hold CPUs 2-5 while `9qstY` is ready, and whether lane
  CPU is spinning. If the holders are the sound chain or `present-replay` rather than lanes, the intervention changes.
  Also enumerate every guest thread in the proposed `_MAX` band and verify
  the resulting Windows priorities: a threshold is not an exact thread ID,
  and a setting named `normal` does not establish equality with lane priority.

## Exact administrator step (one bounded trace)

In an **elevated** PowerShell, first:

```powershell
cd C:\Users\GGPC\.t3\worktrees\GT5-work\v0.3.4
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\diag\etw_capture.ps1 `
  -Exe D:\pt5-pgo128\build_pgo_use\gt5.exe -Log C:\Users\GGPC\.t3\worktrees\GT5-work\v0.3.4\scratch\pv\m128-etw2.out `
  -Out D:\pt5-diag128\etw2 -StartMs 12000 -StopMs 15000
```

Then, in a normal (not elevated) PowerShell, the same route as the controls:

```powershell
cd C:\Users\GGPC\.t3\worktrees\GT5-work\v0.3.4
scripts\test\gt5boot.ps1 -Route replay -ReplayFixture D:\pt5-replay-session\monza-v104.json -Tag m128-etw2 `
  -Exe D:\pt5-pgo128\build_pgo_use\gt5.exe -FrameTest -Cpu -SampleDelay 2 -Settle 30 `
  RSX_DRAWPROF=0 RSX_REPLAYPROF=0 GT5P_PRESENT_PROF=0
```

Leave the game window alone until the route closes it (about 2 minutes); the capture script prints its result
first. Replay seconds 12-15 are the selected heavy segment. Recording
starts near replay second 6, so the 2-32 s measurement window is traced in part. The trace lands in
`D:\pt5-diag128\etw2\trace.etl` with `capture.json`. Compare the traced run's clock and CPU per replay second with the
controls before reading absolute numbers. The ETW reader for this trace (context switches by CPU 2-5 while `9qstY`
is ready; sampled stacks of W6 lane 0, W4 lanes and `present` mapped through the candidate's map and `.pdata`) is
written against the real trace, not before it.
