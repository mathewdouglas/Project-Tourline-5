# Saved Monza replay: clean baseline, unstable controls, OS trace and diagnosis (m128, 2026-12-02)

Four steps, in the order authorised: a clean source-fit PGO candidate, unchanged-vs-unchanged replay controls, an OS
scheduling/CPU/GPU trace, and a diagnosis with one proposed intervention. **Step 3 is not complete:** an elevated
Windows trace could not be taken from this session (below); everything here that concerns scheduler state comes from a
coarse outside sample, labelled as such, not from context-switch events or CPU stacks.

Coordinator review: **step 1 is complete; step 2 established instability but did
not resolve its cause; step 3 is blocked; step 4 is provisional, not a completed
limiting-chain diagnosis.** The priority experiment below remains a proposal.

**Update after the second elevated capture (`m128-etw2`):** step 3 now has a real trace, analysed in section 4 with its
limits (heavy observer and host-load effect, GPU execution time unavailable). Section 5 replaces the provisional
ranking with a trace-based one and one proposed, unimplemented intervention. Sections 3 and 3a are kept as written.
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

## 3a. Provisional diagnosis before the trace (kept as written)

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

## 4. Trace analysis of `m128-etw2` (step 3)

Reader: `scripts/diag/etw_m128.py` (synthetic check `scripts/test/etw_m128.py`, 8/8). It reads xperf's own text,
extracted for the window only (`xperf -a dumper -range`, the stack-walk provider from the window to the end of the
trace for the compressed stack definitions, and `-a process -thread -image`). The 2.3 GB ETL was never dumped whole.
Report: `scratch/pv/m128-etw2.analysis.{txt,json}`. The derived dumps (1.7 GB) went to the Recycle Bin; the
commands in the reader's header regenerate them in about a minute. ETL and `capture.json` are kept for review.

**Window.** Trace time 10.900-16.090 s. The stop marker (clock 15000-15133 ms, trace 16.206 s) and the route's
clock log (12000 -> 15000 ms took 5.228 s wall) place replay 12.0-15.0 s there, within about +-0.12 s.

**Coverage and quality.**
- **Losses:** xperf processes the trace without `-tle`, so no lost events or buffers are recorded. One invalid event
  lies in the rundown (40.4 s), outside the window.
- **Events in the window:** CSwitch 590k, ReadyThread 314k, SampledProfile 58.6k (922-963 per CPU per second,
  nominal 1 kHz). Game samples: 36,837.
- **Stacks:** all 1,300 stack keys referenced by game samples resolved, each to the first definition after its
  reference. Every `gt5.exe` frame fell inside the candidate's map.
- **Stack limits:** busy threads have 85-94% of samples with a user stack, and 8-12% of those end outside `ntdll`
  (truncated). Kernel frames are not symbolised, and most kernel-mode samples have no user part; for `9qstY` that is
  199 of its 248 kernel samples. About 0.1-0.4% of frames are impossible for their thread (a PPU render pass in lane
  stacks) and are treated as unwind aliases.
- **GPU:** there is no DmaPacket start/stop (hardware GPU scheduling), so **GPU execution time is unknown**. Three
  D3D12 queues each took 501 packets in the window, submit-to-complete p50 12.0 ms and p90 14.8 ms, with at least
  one packet outstanding 32% of the window. There were 83 game presents (16/s) against VSync at 100/s. Nothing here
  points at the GPU as the limit, but its busy time was not measured.
- **Thread names:** log names can belong to an earlier thread with the same reused id (`spurs-jc/109168` runs PPU
  code). The reader assigns each thread a role from its own stacks.

**The trace changed the run a lot.** Same 12-15 s segment:

| | clock/wall | FPS | frames per replay s |
|---|---|---|---|
| a1-a4, c1-c2, o1, y1-y2 (no trace) | 0.775-0.940 | 22.3-23.5 | 24.3-29.3 |
| p1-p2 (fence perturbation) | 0.723-0.747 | 21.2-21.9 | 28.4-30.3 |
| **etw2 (traced)** | **0.574** | **16.3** | 28.4 |

- **Busier host:** other processes held 25-40% of every CPU, about 4.2 cores: SignalRGB, WMI, WizTree, Defender,
  DWM, WebView2, PowerShell. The controls' sampler saw about 1.5 other threads running (sampler excluded), and their
  pre-run checks read 10-13% whole-host CPU.
- **Trace overhead:** the trace recorded 183k game syscalls/s and a stack walk on every context switch, ready event
  and sample.
- **Consequence:** absolute ready and wait shares below are inflated and are not control-condition numbers. The
  structure (who waits where, on what, behind whom) is what this trace establishes.

**Threads** (share of the 5.19 s window; ready split by how the thread became ready):

| thread | Win prio | run | ready: preempted | ready: after wake | ready: own yield | wait |
|---|---|---|---|---|---|---|
| W6 lane 0 | 10/11 | 75.8 | 3.6 | 0.3 | 0.3 | 20.0 |
| W4 lanes 0-3 | 10/11 | 72-73 | 3.2-3.8 | 0.1 | 0.4-0.5 | 23 |
| sound job chain | 12/11 | 49.8 | 0.3 | 1.3 | 0.2 | 48.3 |
| `present` | 11/10 | 49.1 | 1.3 | 5.6 | 0 | 43.9 |
| `present-replay` | 12/11 | 47.8 | 0.1 | 0.1 | 0 | 51.7 |
| W5 lane 0 | 11/10 | 28.9 | 0.2 | 2.6 | 0.3 | 67.9 |
| **`gFKsE`** (63896) | 8 (1 at 416 of 11,000 switch-ins) | 26.4 | **38.8** | 5.2 | 0.1 | 29.2 |
| **`9qstY`** (98204) | 8 (boosts 11/15) | 25.9 | **33.2** | **10.9** | **12.9** | 17.0 |
| SPURS kernel | 11/10 | 17.8 | 1.0 | 7.3 | 0.8 | 73.1 |

How the two guest threads were identified:
- **`gFKsE`:** 63896 runs the PDIScene render passes (`func_009F90E4`) in 34% of its samples, the documented signature
  of the frame thread.
- **`9qstY`:** 98204 is the other heavy guest-priority-2240 thread; it is named by elimination, since the log has no
  host ids for guest threads.

The lanes are not short of CPU (ready about 4%). Both guest threads are.

**`9qstY`: work, a polled wait on SPU work, and CPU denial.**
- **Its CPU is real work.** Only 2.1% of its samples are inside the poll below; its leaf functions are spread over
  lifted PPU code.
- **Polled wait on a job list.** 98.9% of its returns from yielding, and 88% of its returns from waking, resume at
  `gt5p_spin_pause` <- `func_00C350C0`, the ring-job completion poll. That poll reads the minimum of a job list's
  per-SPU progress halfwords against a target (spin-patched, Phase 40). `gt5p_spin_pause` pauses 32 times, yields 32
  times, then sleeps in 100 us timer steps. Its waker is the timer: 22% of its readiers are `idle/DPC`, the rest are
  threads the timer interrupt happened to land in, without a user stack. No completion signal reaches it. Yield
  (12.9%), sleep (most of the 17.0% wait) and most of the after-wake ready time (10.9%) are this wait, together
  roughly 40% of the window. **Which job list it waits for is not in the trace.**
- **CPU denial.** It is preempted while runnable for 33.2% of the window, and only 3.4% of those preemptions are at
  the poll. Over its denied time (2.29 s x CPUs 2-5 = 9.2 CPU-s), the CPUs ran:

  | holder | CPU-s |
  |---|---|
  | other processes | 3.73 |
  | W4 lanes | 1.67 |
  | guest PPU threads (`gFKsE` 0.41) | 1.03 |
  | `present` | 0.65 |
  | sound job chain | 0.64 |
  | unnamed game threads | 0.52 |
  | W6 lane | 0.48 |
  | SPURS kernel | 0.33 |
  | idle | 0.02 |

  - **Holder priority:** 87% of that time was held by a higher-priority thread, 10% by an equal one.
  - **Holder code (samples):** other processes 41%, game threads in kernel mode 15%, `spu_lockline_lock` spinning
    5.9%, the rest spread over lane bodies, the FIFO walker and natives.

**`gFKsE`** resumes after waking mostly inside `spurs_group_kick` (56%, from `func_00C334E8`), readied by the SPURS
kernel thread (72%). It is preempted while runnable for 38.8% of the window.

**Global lock-line spin (demonstrated wasted CPU).** `spu_lockline_lock` takes one global flag (`g_lockline`) for
every lock-line operation: SPU GETLLAR/PUTLLC, coherent PPU stores and SPURS ready-count writes.
- **Cost:** 2,645 of 36,837 game samples (7.2%, about 0.5 core) are in it, and 94% of those sit on the
  `pause`/re-test loop at `+0xA0..+0xB1`. That is spinning on a held lock, not work.
- **By thread:** about 380 in each W4 lane, 357 in the SPURS kernel thread (41% of its samples), 311 in W6, 170 in
  W5, 66 in `gFKsE`.
- **Not measured:** who holds the lock and for how long. The lock has no trace events.

**Other readings.**
- **Lanes:** W4 and W6 lane time is lifted SPU body (about 53%), natives (9% in W4), channel/coherency runtime about
  22% (lock spin included) and kernel 6-8%. The 0.84-0.87 core of W6 lane 0 in the controls is mostly execution,
  not idling.
- **Present path:** `present-replay` spends 22% of its samples in `rsx_fp_code_identity_cached`, and `present` 17%
  in `d3d12_draw_indexed`. These are on the frame path, not the clock path.

## 5. Diagnosis and one proposed intervention (step 4)

Ranked by what this trace shows. Every item is a removable-delay bound, not a speed-up estimate; that the clock
would rise was not shown.

1. **`9qstY` is denied CPU while it has work.** In this trace it is runnable without a CPU for 44% of the window
   (33.2% preempted, 10.9% after wakes) against 25.9% running. 87% of that time it is behind higher-priority
   threads; it is the lowest-priority busy thread on CPUs 2-5 (Windows 8, against 10-12). In quiet controls the
   other-process share would be much smaller, which leaves the game's own higher-priority threads as the main
   holders. The fence perturbation (section 3a) removed those holders wholesale and slowed the clock.
   This trace shows why that can happen: about 40% of `9qstY`'s time is a wait on SPU job-list progress made by
   those same threads.
2. **Global lock-line spinning:** about 0.5 core of game CPU, 7.2% of game samples, mostly on lane and SPURS kernel
   threads, at lane priority. It occupies 5.9% of CPUs 2-5 while `9qstY` waits. It is demonstrated waste.
   Splitting the lock was excluded by an earlier coordinator decision, and the lock's hold times are unmeasured.
3. **The polled completion wait at `func_00C350C0`.** The removable part is detection latency: at most one 100 us
   timer step plus timer slack per sleep. There were 1,531 resumes at the site, so the bound is about 0.15 s of
   5.19 s (3%). Completion instants are not in the trace, so this is an upper bound only. The job list is unknown.
4. **Not the game:** host load and the trace itself (section 4). This applies to any later traced comparison.

**One bounded intervention, proposed, not implemented:** run exactly the simulation thread at the lanes' Windows
priority instead of below it. Nothing else's priority or CPU set changes.
- **Switch:** a new env switch naming one guest thread, for example `GT5P_PPU_PRIO_THREAD=9qstY:normal`. It would
  apply `THREAD_PRIORITY_NORMAL` in this ABOVE_NORMAL process (base 10, the lanes' base), only to the guest thread of
  that name, at creation and after every `sys_ppu_thread_set_priority`. Unset means today's mapping.
- **Why not `PS3_PPU_PRIO_LOW_MAX`:** it is a guest-priority threshold. `gFKsE` and `9qstY` share guest priority 2240,
  so it cannot separate them.
- **Cost bound:** `9qstY` ran 1.34 s of the 5.19 s window (about 0.26 core). Running it at round-robin with the lanes
  takes at most that from them, against about 1.7 cores of non-guest game threads the fence moved off CPUs 2-5 (in this trace CPUs 2-5 were about 60% game, about 0.7 core of it guest threads).
- **Test:** replay route, quiet-host gate (whole-host CPU at most 18% before each run, as m128-run does), four
  balanced pairs (c i i c, i c c i, ...). No ETW and no outside sampler in the measured runs.
- **Reading, decided now:** support needs the clock higher in 4 of 4 pairs, with a mean gain above 0.05. A
  difference inside the 0.15 A/A range in fewer pairs is inconclusive. FPS must not fall in more than one pair.
- **Stop:** after the four pairs, or at any start-up stall or freeze. Not tested with fewer than 5 CPUs.
- **Optional explanation run:** one lighter trace of the same segment (CPU sampling + CSwitch/ReadyThread, no
  syscall provider) under the switch.
- **Risk:** a starved lane delays the job list `9qstY` itself polls (item 1). The history of this band also applies:
  the frame thread was starved at IDLE, and lifting the whole band cost about 1 FPS.

**Unknowns kept:**
- which job list `func_00C350C0` waits for, and its producers;
- GPU execution time;
- kernel-mode attribution: about 15% of game samples are kernel mode, and some of that is trace overhead;
- holders and hold times of `g_lockline`;
- `9qstY`'s identity, which rests on elimination;
- control-condition magnitudes of every share above.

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
