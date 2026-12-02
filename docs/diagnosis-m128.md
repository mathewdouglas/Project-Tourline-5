# Saved Monza replay: clean baseline, unstable controls, OS trace and diagnosis (m128, 2026-12-02)

Four steps, in the order authorised: a clean source-fit PGO candidate, unchanged-vs-unchanged replay controls, an OS
scheduling/CPU/GPU trace, and a diagnosis with one proposed intervention. **Step 3 is not complete:** an elevated
Windows trace could not be taken from this session (below); everything here that concerns scheduler state comes from a
coarse outside sample, labelled as such, not from context-switch events or CPU stacks.

Coordinator review: **step 1 is complete; step 2 established instability but did
not resolve its cause; step 3 is blocked; step 4 is provisional, not a completed
limiting-chain diagnosis.** The priority experiment below remains a proposal.

**Update after the second elevated capture (`m128-etw2`):** step 3 has a real trace, analysed in section 4 by reader
v2. v2 uses exact `.pdata` function extents, validates the exe and map, resolves stacks in log order and takes thread
identity from the run log; v1's stack-derived figures are superseded. The analysis keeps its limits: a heavily perturbed
run, and no GPU execution time. Section 5 states what this run establishes and proposes one unimplemented, within-run
test. Sections 3 and 3a are kept as written.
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

## 4. Trace analysis of `m128-etw2` (step 3, reader v2)

The first reading of this trace (reader v1, commit `7d7ddc9`, report kept as `scratch/pv/m128-etw2.analysis.v1.*`)
had two attribution faults, found in review and fixed here. Its scheduling figures (run, ready, wait, holders) did
not depend on them and are unchanged; its stack-derived figures are replaced below.
- **Symbols by the preceding map entry.** v1 charged every address to the preceding map symbol, with no check of the
  exe, its unwind data or aliases.
- **Stack references paired by event time.** v1 paired each StackWalkRef with the first definition of its key after
  the event's time. A reference is logged when its stack is captured, later than its event for user stacks, and keys
  are recycled. Against xperf's own association, 9,024 of 31,590 sample stacks (29%) came out different, some with
  kernel frames for a user reference.

**Reader v2** (`scripts/diag/etw_m128.py`, synthetic checks `scripts/test/etw_m128.py`, 16/16):
- **Binary check:** it refuses unless the candidate's map timestamp, the exe's PE TimeDateStamp and the trace's image
  record agree (`0x6b0f9dbc`), the trace image size equals SizeOfImage (`0x16a22000`), and the exe/map SHA-256
  equal `capture.json`'s.
- **Function extents:** a code address belongs to the `.pdata` range containing it (107,343 entries; chained entries
  followed to their primary). It is named by every map symbol at that start. A start with no symbol is
  `unnamed@<rva>`; none was seen in the window.
- **Addresses outside `.pdata`:** these are `no-unwind` and charged to nothing. That is 459 leaf samples, 1.2% of
  game samples. The most common sit just past `spu_lockline_unlock` (89) and in the `spu_coh_is_reserved` area (113);
  these names are hints only, since the addresses are in no function's range.
- **IP convention:** a sampled IP is looked up as is; caller frames are return addresses, looked up at address - 1.
- **Sample stacks:** taken from xperf itself (`-stacktimeshifting`, which joins the kernel and user parts after each
  sample).
- **Resume and readier stacks:** resolved from the keys in log order (the next definition after the reference in the
  stream).
- **Cross-check against xperf:** on the 31,590 game samples that have references, the user part is identical in
  every case where both have one: 29,503 fully identical, 1,184 differing only in kernel frames. xperf gives no user
  part for 903. There were 0 references ambiguous (two keys for one event) and 0 unresolved among the 27,112 site
  stacks.
- **Identity:** taken directly from the run log. `gFKsE` is guest tid 27 (`m128-etw2.err` line 274), host thread
  63896 (line 277). `9qstY` is guest tid 29 (line 287), host thread 98204 (line 288). Both have guest priority 2240
  and are one thread instance each in the trace.
- **Reused host ids** are flagged, using the last binding. For example, 109168 was `spurs-jc` at line 207 and is
  guest thread 32 (`n3FKY`) from line 649; its stacks are PPU code, which agrees. The stacks contradict no binding.
- **Checks:**
  - **Losses:** xperf `-a tracestats` reports 0 lost buffers and 0 lost events.
  - **State conservation:** all 177 game threads with events sum to the window to within 1 us.
  - **CPU occupancy:** all 12 CPUs sum to the window.
  - **Cross-role frames:** 0 lifted-PPU frames on non-PPU threads. v1's "impossible PPU frames in lane stacks" were
    artefacts of its two faults, not unwind aliases.
- **Reproduce:** the commands are in the reader's header; `--exe D:\pt5-pgo128\build_pgo_use\gt5.exe` and the map
  are mandatory, `--capture D:\pt5-diag128\etw2\capture.json` checks the hashes.
- **Disk:** the bounded dumps (window events 1.38 GB, window samples with stacks 0.63 GB, stack definitions 0.27 GB,
  processes 0.04 GB) were regenerated into `D:\pt5-diag128\etw2x` and recycled after the run.

**Window and trace status.** Trace time 10.900-16.090 s is replay 12.0-15.0 s, aligned within about +-0.12 s by the
stop marker and the route's clock log; the clock-to-time mapping is not linear (control segments differ).
- **CPU events:** 922-963 samples per CPU per second; CSwitch 590k and ReadyThread 314k.
- **GPU:** with hardware GPU scheduling there is no DmaPacket start/stop, so **GPU execution time is unknown**. Three
  D3D12 contexts each had 501 packets, submit-to-complete p50 12.0 ms, each with at least one packet outstanding 32% of
  the window. The union over all game contexts is also 32.1%. 83 game Present events; VSync at 100/s.
- **Syscalls:** the game recorded 183k SysCallEnter events per second. That is recorded activity; how much of it is
  the recorder's own cost is not measured.

**This run was perturbed.** Replay 12-15 s ran at clock 0.574 and 16.3 FPS, against 0.775-0.940 and 22.3-23.5 in the
untraced controls. Other processes held 25-40% of every CPU (SignalRGB, WMI, WizTree, Defender, DWM, WebView2,
PowerShell). Everything below is what happened **in this run**. It does not establish that the critical path, or
the mix of CPU holders, is the same in quiet controls with only the magnitudes smaller: contention and
dependencies can both change.

**Threads** (share of the window; ready split by how the thread became ready; host priority at switch-in):

| thread (log identity) | prio | run | ready: preempted | after wake | own yield | wait |
|---|---|---|---|---|---|---|
| W6 lane 0 | 10/11 | 75.8 | 3.6 | 0.3 | 0.3 | 20.0 |
| W4 lanes 0-3 | 10/11 | 72-73 | 3.2-3.8 | 0.1 | 0.4-0.5 | 23 |
| sound job chain | 12/11 | 49.8 | 0.3 | 1.3 | 0.2 | 48.3 |
| `present` | 11/10 | 49.1 | 1.3 | 5.6 | 0 | 43.9 |
| `present-replay` | 12/11 | 47.8 | 0.1 | 0.1 | 0 | 51.7 |
| `gFKsE` (63896) | 8 (1 at 416 switch-ins) | 26.4 | 38.8 | 5.2 | 0.1 | 29.2 |
| `9qstY` (98204) | 8 (boosts 11/15) | 25.9 | 33.2 | 10.9 | 12.9 | 17.0 |
| SPURS kernel | 11/10 | 17.8 | 1.0 | 7.3 | 0.8 | 73.1 |

**`9qstY` in this run.**
- **Running, 1.34 s.** Of its samples, 6.2% have `func_00C350C0` (the ring-job completion poll, spin-patched) on the
  stack and 5.8% `gt5p_spin_pause`. Its kernel-mode samples (18%) come mainly from `gt5p_spin_pause` (73), then
  `spurs_ready_line_written` (34) and guest priority changes (`host_apply_prio_ex` 11, `sys_ppu_thread_set_priority`
  7). The rest of its CPU is spread over lifted PPU code.
- **Yielding, 0.67 s.** 99.4% of returns from its own yields resume at `gt5p_spin_pause` <- `func_00C350C0`.
- **After waking, 0.56 s ready; waiting 0.88 s, nearly all UserRequest.**
  - 88.1% of its returns from waits resume there too; 6.3% resume at `sys_ppu_thread_set_priority` and 3.4% at
    `sys_ppu_thread_get_priority`. `gt5p_spin_pause` escalates to 100 us high-resolution timer sleeps, and its
    readiers carry no completion signal: 22% are idle/DPC, and most of the rest are threads the timer interrupt
    landed in, with no user stack.
  - Together these show a timer-polled wait on SPU job-list progress in this run.
  - The job list, its producers, and the delay between completion and the poll seeing it are **not in the trace**.
- **Preempted while runnable, 1.72 s.** Over its non-yield ready time (2.29 s x CPUs 2-5), CPUs 2-5 ran:

  | holder | CPU-s |
  |---|---|
  | other processes | 3.73 |
  | W4 lanes | 1.67 |
  | guest PPU threads (incl. `gFKsE` 0.41) | 1.37 |
  | `present` | 0.65 |
  | sound job chain | 0.64 |
  | W6 lane | 0.48 |
  | SPURS kernel | 0.33 |
  | idle | 0.02 |

  - **Holder priority:** a higher-priority thread held the CPU 87% of that time, an equal one 10%.
  - **Holder code (leaf samples):** other processes 41%, game kernel mode 15%, `spu_lockline_lock` 5.9%, the rest
    spread.

**`gFKsE` in this run.** It runs the PDIScene render passes (`func_009F90E4` in 45.7% of samples).
- **Wake sites:** 67.6% of its returns from waits resume in `spurs_group_kick` (from `func_00C334E8`), and 77% of
  its wakes come from the SPURS kernel thread.
- **Preemption:** preempted while runnable 38.8% of the window.

**`spu_lockline_lock` spinning (demonstrated CPU, attribution proven).**
- **Extent:** `.pdata` gives `[0x477dc50, 0x477df10)`.
- **Where the samples fall:** 2,645 of 36,837 game leaf samples fall inside it. 2,512 of them (95.0%) are at
  `0x477dcf2/dcf4/dcfb/dd01`, inside the loop `0x477dcf0-0x477dd03`. Disassembly
  (`llvm-objdump -d --start-address=0x14477dc50 --stop-address=0x14477df10 gt5.exe`) shows that loop is
  `pause; inc; cmp $0x1000; jae; mov g_lockline; test; jne`, a spin on the one global flag `g_lockline`
  (`0x155421a60` in the map). Another 79 samples sit right after its first `xchg`.
- **By thread:** 391, 386, 382 and 372 in the four W4 lanes, 357 in the SPURS kernel thread, 311 in W6, 170 in W5,
  66 in `gFKsE`.
- **Interpretation:** about 0.5 core of CPU spent waiting for a lock in this run. Who held the lock, and for how long,
  is not in the trace.

## 5. Diagnosis and one proposed intervention (step 4)

What this trace establishes, for this perturbed run only. Shares are of the window, not control-condition values.
1. **`9qstY` was mostly not running:** 25.9% running, 44% ready without a CPU (mostly behind higher-priority game
   threads and other processes), and about 40% in a timer-polled wait on SPU job-list progress. Whether CPU access
   limits the replay clock in quiet conditions is **a hypothesis**, not shown. The fence result (section 3a) and this
   wait both say that the threads holding its CPUs are also the ones it waits for.
2. **`g_lockline` spinning burned about 0.5 core**, mostly in lanes and the SPURS kernel thread.
   - This is CPU work that a shorter wait or a lower-contention lock could remove.
   - It is separate from item 1: freeing that CPU would not by itself move it to `9qstY`.
   - Lock striping stays excluded by the earlier coordinator decision, and hold times are unmeasured.
3. **The poll's detection latency is unknown.** There is no completion-to-observation edge in the trace, and timer
   lateness and ready delay can exceed the 100 us step, so no bound is claimed. (v1's "at most 0.15 s" is withdrawn.)
4. **Not established:** GPU execution time; the job list behind `func_00C350C0`; the recorder's share of the 183k
   syscalls/s; and the holder mix in quiet controls (it cannot be had by subtracting other processes from this run).

**One bounded next intervention, proposed, not implemented:** a within-run alternating test of one thread's Windows
priority, so that boot-to-boot drift and replay content cancel instead of being compared against a 0.15 A/A range.
- **Switch** (new, default off): `GT5P_PPU_PRIO_THREAD=<guest name>:<level>[:<period s>]`.
  - It sets that one guest thread (by name from `sys_ppu_thread_create`) to `<level>` (for example `normal`, base 10
    in this ABOVE_NORMAL process, the lanes' base), and re-applies it after every `sys_ppu_thread_set_priority` the
    guest makes. `9qstY` calls that itself, and `gFKsE` shares its guest priority, so `PS3_PPU_PRIO_LOW_MAX` cannot
    separate them.
  - With a period it alternates between the default mapping and `<level>` every `<period>` replay seconds, logging
    each switch with the replay clock.
  - A level equal to the default makes a no-op toggle.
- **Runs:** three on a quiet host (the same pre-check as the controls), with no ETW and no outside sampler.
  1. A no-op toggle (`:lowest:3`, default level both phases), which measures the within-run segment spread.
  2. `:normal:3` starting with the default.
  3. `:normal:3` starting with `normal`.

  Runs 2 and 3 are opposite in phase, so each replay segment is seen in both states.
- **Reading, fixed before the runs:** compare clock/wall per 3-replay-second segment between the two phases of the
  same segment across runs 2 and 3.
  - **Support:** the `normal` phase is faster in at least 8 of 10 segment pairs, and the mean difference exceeds the
    largest absolute phase difference of the no-op run.
  - **Against:** it is slower on the same terms.
  - Anything else is inconclusive.
  - Frames per replay second and CPU per replay second are reported beside the clock; no speed-up or cost is
    predicted.
- **Stop:** after these three runs, or at any start-up stall or freeze. Not tested with fewer than 5 CPUs.
- **Risk:** in this run the threads that would yield to `9qstY` are the ones whose SPU work it polls for. The test
  measures that trade; it does not assume a sign.
- **Separately:** cutting spin CPU in `spu_lockline_lock` (for example sleeping sooner) would be a different change,
  judged by CPU saved, not by redistribution. It is not proposed here.

## 6. Priority screen of `9qstY` (m129): inconclusive

This was one bounded, temporary diagnostic perturbation, run on root's instruction. It is not an optimisation, a
default, or a release build. The design and the reading below were written before any run
(`scratch/pv/m128-predeclared.txt`) and the code was committed first (`7cb8eec`).

**What was built.**
- **Runtime hook:** `patches/experiments/prio-screen/runtime.patch`, outside the production patch, adds a default-off
  override inside the runtime's guest-to-host priority mapping. While armed, the one live guest thread with an exact
  name runs at a fixed Windows level. Every application of the mapping (creation, and the guest's own
  `sys_ppu_thread_set_priority`) goes through it, so the guest's calls keep the active phase and get the mapping back
  in default phases. No other thread, affinity or process class is touched.
- **Controller:** `src/gt5p_prio_screen.cpp`, not in CMake.
  - It reads nothing from guest memory before the `RaceStart` milestone.
  - It then requires a first replay-clock reading of at most 2000 ms and a clock that never goes back.
  - At each 3-replay-second clip boundary over 2-32 s it sets the target, and logs: clip, clock, QPC, host tid,
    guest priority, requested and effective (`GetThreadPriority`) level, guest priority calls, and process CPU.
  - It restores the mapping after the last clip or on any failure.
- **Tests before any run:** `scripts/test/prio_screen.py`, 28 checks, all on the objects actually linked.
  - 16 controller cases: off; four invalid options; both phases; no-op; a stale pre-onset word never read; onset
    missed; clock back; thread not unique.
  - 12 runtime cases with real Windows threads: mapping when off; arming only the named thread; guest calls keep
    NORMAL and are counted; a guest band change, then disarm restores the new mapping; duplicate name refused; no
    match; finished thread.
- **Build provenance:** `scripts/diag/prio_screen_build.py`, record in `D:\pt5-prio129\build.json`.
  - The diagnostic exe `68B65714...` is a relink of the clean candidate's 110 objects (`007FB68D...`, profile
    `5A11926F...`) plus two new objects. The patched `sys_ppu_thread.c` was compiled at its own path with the same
    flags and profile; its edited functions carry no matching profile records. The patch was then reversed and the
    source hash re-checked (`2DBDF5A7...`).
  - The new objects sit first in `.text`, so code layout differs from the candidate. **These numbers are not
    clean-release performance.**
  - The candidate, its map and profile, and every older protected artefact are unchanged.

**Runs:** in the predeclared order, each behind the quiet-host gate (host CPU 6-12% before, 11-16% after), with no
ETW and no outside sampler. The same exe ran in all four, on the m128 replay route, all valid:
- 10 clip lines plus a restore each, one matching thread, requested equal to effective at every boundary;
- the host tid equal to that run's own log binding of `9qstY`;
- no abort, no anomaly lines.

The guest called `set_priority` on `9qstY` about 2,890 times per clip (about 965/s) in every arm alike, always at
guest priority 2240.

| clip | no-op 0 | no-op 1 | n_k | normal | default | d_k | FPS normal / default | CPU s per replay s normal / default |
|---|---|---|---|---|---|---|---|---|
| 0 | 0.889 | 0.947 | -0.057 | 1.007 | 0.919 | +0.088 | 54.4 / 56.1 | 7.24 / 8.16 |
| 1 | 0.891 | 0.965 | -0.075 | 0.980 | 0.999 | -0.018 | 56.2 / 56.6 | 7.74 / 7.43 |
| 2 | 0.827 | 0.909 | -0.082 | 0.998 | 0.889 | +0.108 | 42.9 / 43.6 | 7.69 / 8.63 |
| 3 | 0.913 | 0.912 | +0.001 | 1.003 | 0.990 | +0.013 | 27.8 / 27.4 | 7.81 / 8.06 |
| 4 | 0.957 | 0.942 | +0.015 | 1.000 | 0.909 | +0.091 | 23.0 / 23.0 | 7.86 / 8.53 |
| 5 | 0.900 | 0.917 | -0.017 | 0.976 | 0.974 | +0.002 | 25.1 / 24.7 | 8.00 / 8.13 |
| 6 | 0.873 | 0.909 | -0.035 | 0.999 | 0.889 | +0.110 | 40.3 / 40.0 | 8.30 / 8.95 |
| 7 | 0.920 | 0.944 | -0.024 | 0.980 | 0.987 | -0.008 | 43.1 / 43.4 | 8.01 / 7.73 |
| 8 | 0.943 | 0.921 | +0.023 | 0.999 | 0.892 | +0.107 | 44.0 / 42.2 | 7.95 / 8.51 |
| 9 | 0.893 | 0.922 | -0.029 | 0.989 | 0.993 | -0.004 | 47.1 / 46.7 | 7.94 / 7.99 |

**Predeclared reading: inconclusive.**
- d_k > 0 in 7 of 10 clips (support needs 8).
- Mean d_k is +0.049 clock/wall, below the across-boot null spread of 0.083 (the largest same-clip no-op difference).
- **Adverse or neutral outcomes:** d_k < 0 in 3 clips (-0.018, -0.008, -0.004). FPS is unchanged: mean +0.01, lower
  in 5 of 10. CPU per replay second is higher with normal in 2 of 10 clips.
- Whole-run clock (not the predeclared metric): no-op 0.900 and 0.928; active phase 0 0.994; phase 1 0.941.

**What the pattern shows, descriptively.** None of this replaces the reading above.
- **Even clips:** normal in phase 0 against default in phase 1, d_k = +0.088 to +0.110 in all five.
- **Odd clips:** normal in phase 1 against default in phase 0, d_k = -0.018 to +0.013. Phase-0's boot ran near real
  time in every clip, its default clips included (0.974-0.999). With a clock that cannot much exceed 1.0, there was
  little room left to show a difference.
- **Every normal clip** was at 0.976-1.007. The 20 no-op clips were at 0.827-0.965, and the default clips of the
  active runs at 0.889-0.999.
- **CPU per replay second** was lower in 8 of 10 normal clips (mean -0.36 CPU-s per replay second), consistent with
  less polling at real-time speed. That was not predeclared and is not a CPU-saving claim.

**Limits.**
- Clips are not independent replicates: a phase change carries over into the next clip, and adjacent clips differ in
  workload.
- Boot-to-boot drift remains (the no-op spread is 0.083). Two active runs cannot separate a boot that runs fast
  throughout from a phase effect.
- This does not prove starvation, and no follow-up campaign is run (per instruction).

**Evidence kept:**
- `scratch/pv/m129-{n0,a0,a1,n1}.*` (route logs, clock, frames, CPU), `m129-reading.json` and `m129-host.jsonl`;
- `D:\pt5-pgo128` untouched;
- `D:\pt5-prio129` (exe, map, the two objects, DLLs, `build.json`; 345 MB), kept for review.

## 7. Lock-line cost on a quiet host (m130): material but modest; no intervention passes the predeclared bar

One bounded diagnostic, run on root's instruction after m129. It is not a wait-policy change. The design and its reading
were written before any run (`scratch/pv/m128-predeclared.txt`, m130), and the code and tests were committed first
(`fe0162d`).

**What was built** (default off, outside the production patch and the build):
- **Runtime probe:** `patches/experiments/lockline-prof/runtime.patch`, applied to `runtime/spu/spu_coherency.c`.
  - Until it is first armed, lock and unlock each read one extra global.
  - Armed, `spu_lockline_lock` runs an instrumented copy of the production loop. The exchange, the
    test-and-test-and-set spin, `SwitchToThread`, `Sleep(1)` after `SPU_LOCKLINE_SLEEP_US`, the `[lockline]`
    warning and the owner fields are all unchanged, so the Phase 42 protection is kept.
  - Counters live in a per-thread slot (`src/gt5p_llprof_core.h`), keyed by call site (return address) and the
    SPURS workload the thread was running. They are folded only after release. Nothing prints, allocates or locks
    while `g_lockline` is held.
  - Each acquisition records:
    - hold and wait wall time (TSC);
    - pause iterations, yields and sleeps;
    - for contended acquisitions only, `QueryThreadCycleTime`, reported as bounds on wait CPU;
    - the first holder seen. That read is racy, so a zero or changing owner counts as "transition", not as a
      holder;
    - sparse backtraces.
- **Controller:** `src/gt5p_llprof.cpp`, not in CMake.
  - It reads no guest memory before `RaceStart`, then needs an onset of at most 2000 ms and a monotonic clock.
  - It arms for replay 12-15 s and records process and per-thread CPU at both edges.
  - Mode `off` takes the same snapshots without arming. That is the same-exe probe-off control.
- **Build:** `scripts/diag/llprof_build.py` produced `D:\pt5-llprof130\gt5.exe` (`00392B88...`).
  - It is the clean candidate's 110 objects (`007FB68D...`, profile `5A11926F...`) plus two new objects. The
    patched file was compiled with the candidate's flags and profile; the edited lock and unlock carry no matching
    profile records.
  - The patch was reversed afterwards and the source hash re-checked (`2ADD50A2...`).
  - Layout differs from the candidate. **These are not clean-release numbers.**
- **Tests before any run:** `scripts/test/llprof.py`, all on the linked objects, all pass.
  - Exclusion (8 threads x 100k, armed and unarmed).
  - Accounting identities, exact call sites and workload key, contention pairs, backtraces.
  - A 50 ms hold: the waiter names the holder's site, and it spun, yielded and slept.
  - Window edges: taken unarmed and released armed; taken armed and released disarmed; unarmed holder shows as a
    transition; nothing folds once disarmed.
  - The **Phase 42 inversion regression, unarmed and armed**: every waiter got the lock within about 16 ms.
  - Controller: off, invalid options, mode off and on, a stale pre-onset word, onset missed, clock back, window
    skipped.
  - `QueryThreadCycleTime` counts TSC ticks of a running thread (ratio 0.98), which the CPU bounds assume.
  - Cost of an uncontended lock+unlock: 13 ns never armed, 13-14 ns disarmed after arming, 34 ns armed.

**Runs:** three, in the predeclared order on a quiet host (11-12% CPU before), same exe, production defaults, no ETW
and no outside sampler. All were valid.

| run | window clock/wall | window FPS | CPU s per replay s | whole-run clock | whole-run FPS |
|---|---|---|---|---|---|
| m130-f0 (off) | 0.949 | 23.7 | 8.23 | 0.923 | 39.6 |
| m130-p1 (probe on) | 0.952 | 23.8 | 8.24 | 0.929 | 40.6 |
| m130-f2 (off) | 0.902 | 23.8 | 8.51 | 0.927 | 40.4 |

**Observer effect:** not detected. p1's CPU per replay second (8.24) is within the off runs (8.23 and 8.51), and the
off-off drift (0.28) exceeds the extra cost measured for uncontended probe pairs; it does not bound the
total observer effect or prove its absence. The probe numbers are still "under the probe": armed acquisitions
cost about 20 ns more, and contended ones make two extra kernel queries plus sparse backtrace captures.

**Probe reading (p1, replay 12-15 s, 3.15 s wall, process 7.85 cores):**
- **Acquisitions:** 1.25 M/s; 11.6% contended. 37% of contended acquisitions are "transition" (holder unattributed).
- **Lock busy (sum of holds / window):** **13.3%**. Holds: p50 at most 103 ns, p99 at most 410 ns, p99.99 at most
  26 us, longest 1.7 ms.
- **Instrumented contended-path CPU bracket:** **0.205-0.215 cores**, 2.6-2.7% of process CPU. This subtracts
  hold wall time from the cycle interval for its lower endpoint. That interval also includes probe work:
  kernel-query overhead and some sparse backtraces are not subtracted. It is not a strict lower/upper bound
  on exclusive production wait CPU. The QTCT/TSC conversion is calibrated empirically on this machine.
  Wait wall time is 0.25 waiter-threads on average. The
  waits are almost all spinning: 9.8 M pause iterations, 966 yields, 13 sleeps; p50 at most 0.8 us, p99 at most
  6.6 us.
- **Predeclared verdict:** spin cost is **"material"** (lower bound ≥ 0.10 cores) but **not a serialization candidate**
  (lock busy < 20%). These are screening thresholds on the probe measurements, not proof that lock-related
  critical-path stalls are absent. The earlier ETW spin samples and this instrumented cycle bracket use
  different methods and conditions; their figures are not a measured reduction.

**Holders** (share of total hold time):

| site function | share of hold | mean hold | acquisitions | max hold |
|---|---|---|---|---|
| `spu_wrch` (SPU GETLLAR/PUTLLC/PUTLLUC/event ack) | 69.6% | 96 ns | 0.96 M/s | |
| `cellSpursReadyCountStore` (PPU ready-count stores, `9qstY` and `gFKsE`) | 15.2% | **3.2 us** | 6.3 k/s | 1.33 ms |
| `vm_write64`/`32`/`8`/`16` (PPU coherent stores, mostly `func_00D42090` < `func_00D2F1A8`) | 10.1% | | | |
| `ppu_stdcx64` | 2.9% | | | |

By workload, the `spu_wrch` holds are W6 28%, W4 21% and W5 14%.

**Contenders** (wait CPU upper bound):
- W4's four lanes 337 ms (they wait 20.7% of their acquisitions);
- W6 87 ms;
- W5 58 ms;
- the SPURS kernel 50 ms;
- the W0-W2 lanes about 70 ms;
- PPU coherent stores and `stdcx` about 39 ms.

**Who blocks whom** (first holder seen, wait wall time):
- `spu_wrch` blocked by `cellSpursReadyCountStore`: 7,561 waits, **270 ms**;
- `spu_wrch` blocked by `spu_wrch`: 209,003 waits, 182 ms;
- `spu_wrch` blocked by a transition: 127 ms.

In total, waits whose first holder was a ready-count store come to **344 ms of the 792 ms wait wall time (43%)**,
from 1% of the acquisitions.

**The ready-count store's long holds:**
- `spurs_ready_store` holds the lock across a one-byte store and `ef_line_end`, which calls `spu_coh_notify_write`.
  For every SPU context holding a reservation on that line, the notify raises `SPU_EVENT_LR` and calls
  `spu_ch_wake`, which is `WakeAllConditionVariable`, all still under the lock.
- Its hold times are bimodal:
  - `gFKsE`: most of 17,182 under 0.4 us, about 1,080 at 1.6-6.6 us;
  - `9qstY`: 2,349 of 2,784 at 1.6-6.6 us.
- There is also a tail of about 200 holds at 100-420 us and a few up to 1.3 ms.
- **Hypothesis, not measured:** the microsecond mode is the condition-variable wake issued under the lock. The long tail
  is the LOWEST-priority PPU holder being preempted inside its critical section. Neither was separated by this probe.

**Existing critical-section behaviour:** unchanged.
- The 1 ms `Sleep(1)` fallback fired 13 times in the window, so the Phase 42 protection was rarely triggered on this quiet
  host. It was regression-tested armed and unarmed.
- No `[lockline]` long-wait warnings were printed.

**Next step: none justified by the predeclared rule.**
- The rule needed one holder site with ≥ 50% of hold time or of wait CPU, holding work that need not be under the lock.
  - `spu_wrch` has 69.6% of hold, but its sections are about 100 ns line commits that belong under the lock.
  - The ready-count store has the removable-looking work: condition-variable wakes under the lock. It has only 15% of
    hold time and 43% of wait **wall** time. The probe did not attribute wait **CPU** to the first holder.
- If root wants one more step, the best-supported candidate is: **issue the `spu_ch_wake` calls of
  `spu_coh_notify_write` after `spu_lockline_unlock`**, keeping the event store and reservation drop under the lock.
  - No CPU-saving ceiling is established: the 43% figure attributes wait wall time to a racy first holder,
    not wait CPU. Multiplying it by the overall cycle bracket is not valid, and an acquisition may see
    several holders before it succeeds. Shorter holds might also affect the critical path; that was not measured.
  - It has a real hazard: a context unregistered between unlock and wake (the GH3 use-after-free noted in
    `spu_coherency.c`). It would need a lifetime guarantee first.

**Coordinator review:** retain the quiet-probe observations and the stop decision. The conditional-wake
lifetime hazard is real: unregistering a transient context is currently serialized by this same lock.
No wake-after-unlock prototype, wait-policy change or production performance gain is approved by this result.
The recorded CPU bracket includes probe work; the former sub-0.1-core saving ceiling is withdrawn.

**Evidence:**
- `scratch/pv/m130-{f0,p1,f2}.*`: route logs, clock, frames, CPU, `.llp` dumps.
- `m130-p1.read.json` and `m130-host.jsonl`.
- `D:\pt5-llprof130`: exe, map, the two objects, DLLs and `build.json`; 345 MB, kept for review.
- The candidate (`007FB68D`) and every protected artefact are untouched. The runtime source is restored, and the
  `scratch/runtime` tree is clean.

## 8. The job-list wait of `9qstY` (m131): one W2 job per wait; most of each wait is after the job's commit

One bounded investigation, on root's instruction after m130. Goal: name the work that keeps `9qstY`'s poll
`func_00C350C0` from returning, and split each wait into (a) jobs queued but not claimed, (b) jobs in flight, and
(c) completion committed but seen later. The plan and predeclaration are in `scratch/pv/m128-predeclared.txt`
(m131). The code and tests were committed before any run (`b9a59de`).

**The wait, from the disassembly** (`scripts/cdis.py 0x00C3503C`, `0x00D1AB10`; exact):
- `func_00C350C0` is not a function. It is the loop head of the wait at `0x00C3503C`.
  - The lifter split that function into fragments. `func_00C350C4` trampolines into `func_00C350C0`, which holds
    the spin-patched loop; every failed pass calls `gt5p_spin_pause`.
  - Two other fragments, `func_00C3508C` and `func_00C350B0`, keep unpatched copies of the loop. The m128 trace saw
    yields only through the patched one.
- **Callers.** 14 call sites call `0x00C3503C`: `func_00C35198`, `func_00D7AA94`, `func_00D7AC88`, `func_00D7AF18`,
  `func_00D7B010`, `func_00D93D68`, `func_00D97148`, `func_00D9BA78`, `func_01162178` and `func_0116CB50`. Which of them
  `9qstY` uses is a live question.
- **Wait object** (`r3`, kept in `r31`):
  - `+0x10`: the target;
  - `+0x14`: the generation;
  - `+0x18`: the status (negative = done);
  - `+0x2C`: the queue.
- **Queue** (`r30`):
  - `+0x80`: the WWS job-list header EA;
  - `+0xDC`: the current generation;
  - `+0xE0`: the ring base. One bit of the u64 there selects a lock taken around the loop.
- **Exit predicate**, evaluated each pass. The loop exits when:
  1. the status is negative; or
  2. the generation has left the 3-deep window (`(u32)(gen(obj) - gen(queue) + 2) > 2`); or
  3. `min(be16 row+2 .. row+0xE) >= target`, where:
     - `q = (d + 3 + ring) mod 3` (a signed remainder);
     - `row = header + 0x40 + 16*q`.

  On exit the loop sets the status sign bit.
- **Row meaning.**
  - `+2` is the queue's claim cursor: the policy module's claim path (`wwsjob 0x23BC`..`0x2498`) increments it with
    `PUTLLC`.
  - `+4..+0xE` hold one halfword per SPU: the lowest job index that SPU has in flight, `0xFFFF` for none.
- **The three cases map onto the row:**
  - (a) unclaimed: only the cursor is below the target;
  - (b) in flight: some SPU's halfword is below the target, so job `marker` of that queue is in flight;
  - (c) completed, seen later: the minimum reached the target in a committed write the poll had not yet re-read.
- **Where completion becomes visible.** Every claim and retire is a `PUTLLC` on the header line, so it reaches
  `spu_coh_notify_write*`. Under the lock-line lock that calls the runtime's line watch (`spu_coh_watch_line`).
  - That commit is the completion publication, not an entry hook.
  - A plain PPU store to the line while no SPU holds a reservation on it does not reach the watch. That gap is
    explicit in the analyzer.

**The recorder** (default off; private build only; nothing in CMake):
- **Parts:**
  - `src/gt5p_jobwait_core.h`: the logic, shared with the tests;
  - `src/gt5p_jobwait.cpp`: the controller and dump;
  - `src/gt5p_spin.cpp`: a hook compiled in only with `GT5P_JOBWAIT_HOOK`, so the production object is unchanged;
  - `scripts/diag/jobwait_build.py`: the relink.
- **Window gating:** the same as m130 (after `RaceStart`, onset at most 2000 ms, clock monotonic, replay 12-15 s).
  Both modes take the same edge snapshots, and both sample the existing `RSX_GPU_TIME` result once a millisecond.
- **In mode on, for the window only:**
  - **Waiter side.** A `gt5p_spin_pause` call is recognised by its return address. `RtlLookupFunctionEntry` must name
    `func_00C350C0` exactly. For such a call the hook reads, from the guest registers:
    - the wait's identity: object, queue, header, `q`, target and both generations;
    - three guest callers.

    After the call it evaluates the guest's own predicate on the same bytes. Calls from other sites are only counted.
  - **Producer side.** Every committed write to each workload's header line is copied: bytes `+0x30..+0x7F`, with
    TSC, writer thread and workload.
    - When an SPU's marker moves to a job index, that job's list entry and descriptor `+0x10` (code EA) are read,
      from pages already seen committed (`VirtualQuery` once per page).
    - Nothing is read from an uncommitted page, and the recorder never writes guest memory.
- **Analyzer** (`scripts/diag/jobwait_read.py`):
  - It replays each waited row in lock order (`seq`), not TSC order.
  - The commit is the first write taking the minimum from below the target to at least the target.
  - It rejects, and counts, instead of matching by time:
    - row resets (ABA);
    - waits that began before arming or are still open at disarm;
    - identity flags;
    - a start state already satisfied;
    - commits later than the probe read by more than 50 us;
    - unwatched lines.
- **Tests, all pass before any run:**
  - `scripts/test/jobwait.py` (on the linked objects): 20,000 random states against an independent model of the
    disassembly; episode and line logic; passivity through read-only guest pages; window edges; costs.
  - `scripts/test/jobwait_read.py`: 14 adversarial cases (identity, generation, order, window).
- **Costs:**
  - pause-path call: 45-49 ns unarmed, about 125 ns armed at the target site, about 74 ns armed at other sites;
  - header commit copy: 56-78 ns, under the lock.

**GPU timestamps** (`RSX_GPU_TIME`, read in `rsx_d3d12_backend.c`; audited, not measured live):
- **The interval.** One timestamp pair per replayed frame, on the frame's main direct command list.
  - The begin is the first command after its `Reset` (`gpu_time_begin`). The end is after the output pass, frame
    generation evaluation and write-backs, just before `Close` (`gpu_time_end`).
  - It is resolved into a 16-byte readback buffer. It is read at the next frame's start, after `wait_for_gpu`, into
    `g_rsx_gpu_ms_last`, `_sum` and `g_rsx_gpu_n`.
  - The sum is reset only by the `[present-prof]` line, and only when that profiler is on.
- **What it covers.**
  - With `RSX_REPLAY_SPLIT` (default on) the list is submitted twice. The pair therefore spans both parts and the
    GPU gap while the second half is still being recorded. It also includes the fragment-constant and end-of-frame
    copy lists executed between them.
  - It excludes the early copy list (`RSX_FRAME_COPY_EARLY`), which runs before the begin, and the separate frame
    generation and present lists.
  - It is a span of one queue's command list on the GPU clock. It is not busy time, not ETW queue latency, and not
    total GPU execution across engines.
- **What would be recorded.** The controller only reads `g_rsx_gpu_n` and `g_rsx_gpu_ms_last`, giving one value per
  completed frame with its QPC, plus the counter and sum at the window edges. No new GPU query is added.

**Live run: discovery `m131-d0` failed; the recorder never armed.**
- **The run:** mode on, replay window 12-13 s, quiet host (11.2% CPU before).
- **The failure:**
  - From early in boot, the opening-movie decoder logged 3,006 `get_buffer() failed`. m129 and m130 logged none.
  - The game then died during the opening movie with `ACCESS VIOLATION: write at host 0x0`. The guest chain was
    `func_00D803D4` < `func_00C348B0`.
  - Only the recorder's start-up line was printed; there was no `[jobwait] start`.
- **Likely cause: system commit exhaustion.**
  - After the game exited, Windows reported 3.3 GB of free commit out of 65.4 GB.
  - One desktop application held 31.3 GB of commit.
  - This is a hypothesis: the commit state during the run was not recorded.
- **The recorder's share.** It committed about 90 MB of tables at process start. It now commits them only when the
  window opens, and a failed commit stops it instead of arming it.
  - Rebuilt exe: `D:\pt5-jobwait131b\gt5.exe` `514FB0FC...`, map `E246597B...`.
  - Tests pass again on its objects.
  - The `332319E4...` build of the failed run was recycled; its hashes are above and in the predeclaration.
- `m131-d0` stays recorded as a failed-before-arm attempt. Its cause is likely but not proven.

**What the recorder can and cannot time.** The episode end is the recorder's own extra read of the predicate, made
right after `gt5p_spin_pause` returns and before the guest's next load: the "probe".
- Commit-to-probe timestamps an extra predicate evaluation after the helper returns. It is not a measured guest
  observation or return, nor a strict bound on guest detection latency or runnable delay.
- Commit TSCs after the probe (within 50 us) are flagged and excluded from the delay figures, never counted as delay.
- Sleep-step wall time mixes timer granularity with the time the thread waits for a CPU. Without OS events the two
  cannot be separated.

**Revised attempt, after the user quit SignalRGB.** One more discovery run, then the predeclared set, all on
`514FB0FC`. Before and after each run a memory sample was logged (`scratch/pv/m131-mem.jsonl`). A run was refused if
free commit was under 8 GiB, an operational headroom check only.
- **Memory:** free commit was 17.4-19.0 GiB before and after every run. Available RAM was 1.4 GiB before d1 and
  3.9-4.4 GiB afterwards. Paging during the runs was not measured, and free commit is not free RAM.
- **`m131-d1`** (discovery, on, replay 12-13 s): valid, with no drops.
  - Its window ran at clock/wall 0.516 against 0.91-0.95 in every other run, with available RAM at 1.4 GiB before it.
    It is read as perturbed and is used only for identity and the row rate, as predeclared.
  - Buffer caps for the set, from its rates: 736,002 rows and 302,625 jobs.
- **The set**, replay 12-15 s: all three runs valid, no row or job drops, `settled=1`.

| run | mode | window clock/wall | window FPS | CPU s per replay s | GPU frames | GPU span mean / p95 ms | whole-run clock | whole-run FPS |
|---|---|---|---|---|---|---|---|---|
| m131-f0 | off | 0.942 | 24.6 | 8.57 | 78 | 7.19 / 8.16 | 0.926 | 41.3 |
| m131-p1 | on | 0.951 | 23.8 | 8.43 | 75 | 7.08 / 8.11 | 0.927 | 41.8 |
| m131-f2 | off | 0.910 | 24.6 | 8.60 | 80 | 7.00 / 8.08 | 0.935 | 41.5 |

- **Observer effect: not excluded.**
  - p1's CPU per replay second is 0.15 below both off runs, against a 0.03 difference between them. Its window FPS is
    0.8 below both, which agree exactly.
  - `9qstY`'s own CPU in the window: 0.29 cores in p1, against 0.33 and 0.34 in the off runs.
  - The hook's measured cost cannot explain a CPU decrease. These small differences stay unexplained, so p1's wait
    figures are read as "under the probe".
- **Coverage limit in p1.** `9qstY`'s episode table (2,048 entries) filled 2.25 s into the 3.15 s window. The 47,868
  spin calls after that were counted but not recorded, so the readings cover replay about 12.0-14.1 s.
  - Within that span, 2,041 of 2,048 episodes were matched, covering 1,340.1 of 1,340.2 ms of wait time.
  - Rejected: 5 superseded, and 2 with no commit before the probe.
  - The d1 window, fully covered, has the same shape.

**What `9qstY` waits for (p1, replay about 12.0-14.1 s; identity exact, delays wall time under the probe):**
- **List.** Every recorded wait (2,048 of 2,048) is on workload 2's WWS job list.
  - Header `0x4024E080`, queue rows 0 and 2 (the ring alternates).
  - The run log names the workload `Wws_Job/ElemSetUpdate` (`AddWorkloadWA data=0x4024E080`).
  - Guest callers `0x003E7458` < `0x003E89F4` < `0x00291C70`.
- **Jobs.** Each wait is for exactly one job (target = cursor + 1 in 2,042 of 2,048). All 2,795 job entries in the
  window point at one descriptor, entry `0x00500001_422493C0`.
  - **Missing edge:** the body image. This list's descriptor `+0x10` holds `00000200 61020100`, not a code address, so
    the code EA is elsewhere in the descriptor and the recorder did not read it.
  - Completing commits came from W2's lane 0 in 2,034 waits, and from lanes 1, 3 and 4 in the other 7.
- **Rate.** 911 waits per covered second. `9qstY` spends 59.6% of the covered wall time in this wait. The gap from the
  end of one wait to the next wait's first spin call is 36 us at the median (p90 225 us).
- **Each wait, median (p90):**

| part | median | p90 |
|---|---|---|
| unclaimed (job queued, no SPU has it) | 15 us | 23 us |
| in flight on the SPU | 68 us | 92 us |
| first spin call to the completing commit | 83 us | 117 us |
| commit to probe | 448 us | 932 us |
| whole wait | 536 us | 1,007 us |

- **Share of matched wait time:** unclaimed 3.1%, in flight 11.0%, commit-to-probe 85.9%.
- **Where the commit lands.** It falls inside the last spin call in 2,030 of 2,041 waits. That call was a timer sleep
  step in 1,993 of them.
- **Sleep steps.** One step requests 100 us (`GT5P_SPIN_SLEEP_US`) but lasts 523 us of wall time at the median (p10
  407, p90 992).
- **Reading.** In this window the job itself finishes about 83 us after the wait begins. The wait then continues
  until the poll's timer step returns, about half a millisecond on this host.
- **This is case (c) at the probe**, with the limits above:
  - It is not proven that a shorter step would let the guest see completion sooner by the same amount, because ready
    time is mixed into the step.
  - It is not proven that the replay clock would gain from it.

**GPU spans** (`RSX_GPU_TIME`, all three set runs, the per-frame values the controller saw):
- **Values:** mean 7.0-7.2 ms, p95 8.1 ms, max 8.25 ms, about 75-80 frames in each window. That is 16.4-17.2% of the
  window's wall time against frame intervals of about 41 ms.
- **What the span is:** a span of the frame's main command list. It includes the split-submission recording gap and
  the copy lists executed between the two parts. It excludes the early copy list and the frame generation and
  present lists. It is not busy time.
- **Reading:** with those caveats, the GPU span is well below the frame interval in this window.

**Next target:** none is named under the predeclared rule.
- The rule allowed one only if in-flight time (with one body) or unclaimed time reached 50%. Neither does: 11.0% and
  3.1%. The rule did not anticipate case (c) dominating.
- **Candidate for root's decision, not implemented:** wake this one poll (`func_00C350C0` on W2's `0x4024E080` row)
  on the completing commit, instead of a 100 us timer step that lasts about 520 us. For example, the line watch
  already sees the commit under the lock and could signal the waiter.
- **Hazards:**
  - the wake must not remove the CPU-yielding property that Phase 40 added for other guest threads;
  - it must keep every exit test of the loop;
  - a missed wake must still fall back to the timer.
- **Observed interval mass:** commit-to-probe totals 1,151 ms over 2.25 s of covered wall. This is not a
  counterfactual speedup ceiling or a verified removable guest delay; a changed wake mechanism can change
  scheduling, subsequent work and CPU demand. No performance gain is inferred from that sum.

**Coordinator review:** analyzer checks pass (14/14) and its p1 totals reproduce. The list/workload identity and
post-publication timer-step overlap justify a new, separately evaluated completion-wake hypothesis. They do not
make the original in-flight/unclaimed selection rule pass. Proceed only with a private, default-off protocol
prototype and adversarial missed-wake/lifetime tests first; no production/default change or live speedup claim.
The body image remains unknown and the covered window is truncated by the episode cap.

**Retained evidence** (`scratch/pv`):
- `m131-{d0,d1,f0,p1,f2}`: logs, clock, frames and CPU.
- The dumps `m131-*.jw`, with the d1 and p1 row and job events gzipped (`.jw.rows.gz`, `.jw.jobs.gz`); the analyzer
  reads them.
- `m131-p1.read.json`, `m131-d1.read.json`, `m131-mem.jsonl`, `m131-host.jsonl` and `m131-tests*.txt`.
- The exe folder `D:\pt5-jobwait131b`.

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
