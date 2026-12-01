# PS3_HOST_AVOID_PPU repaired; W6 re-entry retried on it: still parked (2026-12-02)

**The setting now does what it says. Re-entry with it costs more CPU per simulated second in every pair and lowers the replay clock in both, so `GT5P_W6_REENTER` stays off and parked. The setting stays opt-in, off by default.**

## The fix

Every wake of a pool lane sets its affinity again (race-scope pins, GT5's default): a lane that is not pinned got the whole process mask, which undid what the start hook had set. `cellSpurs.c` now passes all four lane affinity changes through
`g_spurs_lane_allowed_mask` (0: unchanged old behaviour; a pin outside the ceiling becomes free inside it; the scope cache is updated only when the call succeeded). `gt5p_present.cpp` publishes the process's CPUs without the guest's (`0xFC3` here, guest CPUs 2-5)
on the caller's thread, after the main guest thread is registered and before the present thread or any lane exists. `PS3_HOST_AVOID_PPU=0` or empty is now off (any value used to turn it on). It covers pool lanes, group and worker threads and the present thread; **not** the present-replay
thread, the sound chain, the SPURS kernel threads or the renderer's workers. With no guest mask (four CPUs or fewer, guest priorities unmapped) the old fallback 3 is kept.

Tests: `host_avoid_ppu.py` (production lane helper, startup and per-wake blocks: 10 cases, one on the real device; production option, mask and publication: 6 cases), `w6_reentry.py`, `w6_wws_multilane.py` pass. Runtime `a7ac927d`, tracked patch `6f6f775b` (fresh apply on 5244db9:
`cellSpurs.c` identical, tree equal after CRLF normalisation).

**Live masks** (`scripts/diag/lane_affinity.py`: `GetThreadGroupAffinity` and CPU time of the threads the log names, every 2 s, from outside). Setting on: 0 samples of any lane on CPUs 2-5, in the menu (5,458 samples) and in the replay window (2,816), five replay runs; lanes are on `FC3` or pinned to one CPU of it.
Off: 933 of 1,177 menu samples and 432 of 576 window samples on a mask that includes them.

## The retry (`m127-*`, rules written first in `m127-predeclared.txt`)

One executable `b80d5d0a`: the complete **non-PGO** objects of the VRR build (`f33e241`) with the six units changed since recompiled; lifted code identical. Environment differs only. C = avoid 0, re-entry 0; A = avoid 1, re-entry 0; B = avoid 1, re-entry 1, `MAX_EXTRA=1` (a budget
of newly taken lanes a pass, not a concurrency cap). Host mean 8.9-17% before every run (one retry after 23%). No anomaly or profiler lines.

Replay (pinned fixture, replay clock 2-32 s, order w C A B B A, then C; the first C2 failed in the route and was repeated once, after the first live pair):

| | Clock / wall | FPS | CPU s per replay s | Cores | W6 lane 0..3, CPU s per replay s |
|---|---|---|---|---|---|
| C | 0.859, 0.780 | 34.4, 34.4 | 8.81, 9.77 | 7.57, 7.63 | 1.02 / 0 / 0 / 0; 1.10 / 0 / 0 / 0 |
| A | 0.904, 0.849 | 34.0, 33.5 | 8.42, 8.87 | 7.61, 7.53 | 0.75 / .07 / .07 / .05; 0.67 / .20 / .15 / .06 |
| B | **0.771, 0.786** | 34.4, 34.4 | **10.10, 9.84** | 7.78, 7.73 | 0.35 / .42 / .31 / .25; 0.42 / .38 / .20 / .22 |

B against A: clock -0.133 and -0.063 (failure line -0.015), CPU per replay second +20% and +11%, FPS +0.4 and +0.9. Re-entry really moved W6's work to lanes 1-3, with every lane off the guest CPUs. The replay clock itself is not stable
(the warm-up A was 0.913; both arms fell through the session), but B1 is below every A and C run and B2 below all but C2r (0.780). A replay is not a live race.

Live Monza race (race clock word, from onset; A B, then B A, then one undeclared C, after which other load was measured on the host, 32%):

| Seconds | Clock A | Clock B | Clock C | CPU s per simulated s: A, B, C | FPS: A, B, C |
|---|---|---|---|---|---|
| 0-10 | 0.974, 0.996 | 0.985, **0.946** | 0.980 | 7.18 7.30, **7.72 7.52**, 7.34 | 37.3 39.2, 41.0 36.0, 40.5 |
| 10-20 | 0.994, 0.988 | 0.988, 0.996 | 0.980 | 6.61 6.67, **7.19 7.14**, 6.84 | 50.6 50.3, 51.1 48.4, 50.5 |
| 20-30 | 0.997, 0.998 | 0.995, 1.000 | 1.000 | 5.42 5.31, **5.70 5.55**, 5.39 | 59.6 59.5, 59.7 60.0, 59.3 |

Live clock is mixed (one pair +0.011, the other -0.050, the second over the failure line); CPU per simulated second is +3 to +9% in all six comparisons. The FPS gain does not repeat.
Retain rule (clock within 0.005 live and 0.01 replay in both pairs, FPS not lower in any, CPU at most +3%): **failed on every part.** No other budget was tried.

What it says about the contention reading: keeping all free lanes off the guest CPUs did not remove the cost. So lanes on those CPUs are not the only cause, and other unexcluded threads (replay, sound chain, kernel, renderer) were not tested. Nothing here names the thread that occupies a CPU at a lost step.

The setting alone (A against C): replay clock +0.045 and +0.069, CPU per replay second -4 and -9%, FPS -0.4 and -0.9; live, one C, is inside A's own spread. Two pairs, one machine, drifting clock: **information, not a case for a default.**

Coordinator review: the replay's first B already crossed the declared -0.015
stop line. Continuing B/A/C exceeded that set's stop rule; those runs remain
reported, but the extra pair was not needed to reject re-entry. No further
game tests were run during coordinator review. The deleted engine stdout/stderr
cannot be independently re-audited for diagnostics; retained clock, frame,
CPU and affinity records support the endpoint and placement checks above.

Known route fault: in the failed C2 run the runner's `finally` hit "file in use" on its controller file and hid the original error.
The coordinator subsequently added bounded, non-throwing cleanup of only the
runner's uniquely named input file. A locked-file regression verifies that
the original route exception survives; after unlocking, cleanup removes it.
This does not recover the original C2 error or change any performance result.

# W6 re-entry with one extra lane: pilot failed, park the prototype (2026-12-01)

`GT5P_W6_REENTER_MAX_EXTRA=<0..7>` (only with `GT5P_W6_REENTER=1`, still default OFF) caps how many pruned lanes one
pass may **newly** take: 1 when unset, 3 reproduces the first prototype as an explicit control, anything else that is
not one digit 0-7 means 0. It does not cap W6 concurrency: lanes the pass already had and ordinary joins are not
counted, and a lane that found work is no longer pruned in later passes. Generation, live limits, priorities, queue mask,
coalescing, one burst a pass and wake accounting are unchanged. No affinity, priority or timer change.

Tests: `w6_reentry.py` runs the production routines in one process per value: unset switch, rollbacks, budget 3 (the previous
suite), budgets 0 and 1, empty, `9`, `-1`, `1x`; each covers repeated and stale notices, next-pass reuse, failed wake and an
already-running lane (neither uses the budget), live limit reductions, a join afterwards and 300 last-return races.
`w6_wws_multilane.py` unchanged. All PASS. The suite was not run against a budget of 2 or 4-7.

## Functional pair (`m122-f-off`, `m122-f-one`: 400 ms recorder, `RSX_CMD_CHECK=1`)

| | OFF | One extra |
|---|---|---|
| W6 job launches by lane 0/1/2/3 | 886/0/0/0 | 470/423/111/20 |
| Launches on lanes this pass newly took | 0 | 317 |
| Unique committed claims; committed retirements | 886; 886 | 1,024; 1,023 |
| Peak overlapping launch-to-return spans (setup included, not CPU) | 1 | **4** |
| Dispatches that start with more than lane 0 | 2 of 162 | 173 of 511 |
| Dropped records; CMD_CHECK/PSO/FATAL lines | 0; 0 | 0; 0 |

Real work moves and no claim is duplicated (two claims are still open at each window's end; a retirement without an observed
claim is a window edge). The overlap reached four lanes: this is not a two-lane mode. Windows are 400 ms at different moments, so
the counts are not rates. Scene-output publication and consumer lifetime between parallel bodies are still not covered.

## Clock pilot (`m122-off-p`, `m122-one-p`)

One executable (`D:\pt5-one\gt5.exe` `c7ac9837`), non-PGO, Monza. Light recorder: one clock read per vblank, and every half second
process CPU and the clock in one record, so **CPU, clock and frames share endpoints**. Onset is the first vblank whose clock word
moves. 1 kHz sampler off. Host before the runs 8.4 and 9.9% (9 s mean, limit 18%, no retries).

| Interval after the clock starts | | Clock / wall | Steps short | Cores | CPU ms / frame | CPU s / simulated s | FPS | Frames / simulated s | p99, max ms | Late |
|---|---|---|---|---|---|---|---|---|---|---|
| 0-10 s | OFF | 0.9924 | 4 | 7.45 | 175.1 | 7.51 | 42.6 | 42.9 | 48.3, 83.9 | 71.5% |
| | one | **0.9524** | **27** | 7.78 | 177.7 | **8.17** | 43.8 | 45.9 | 37.1, 52.8 | 63.2% |
| 10-20 s | OFF | 0.9990 | 0 | 6.78 | 126.0 | 6.79 | 53.9 | 53.9 | 29.5, 37.0 | 24.5% |
| | one | 0.9956 | 2 | 7.20 | 133.3 | 7.23 | 54.1 | 54.3 | 29.8, 34.0 | 24.6% |
| 20-30 s | OFF | 0.9990 | 0 | 5.21 | 87.0 | 5.22 | 59.9 | 60.0 | 19.9, 22.6 | 1.0% |
| | one | 0.9990 | 0 | 5.50 | 91.7 | 5.50 | 59.9 | 60.0 | 19.0, 20.8 | 0.2% |

- The race runs about 4% slow in the heavy first 10 s, the same order as three lanes did (0.947-0.976). CPU per simulated second
  is +8.7%, +6.6% and +5.5% by interval; per wall second +4.4%, +6.2%, +5.5%.
- Pacing is better early (p99 48 to 37 ms, late 72 to 63%), FPS +1.2 in the first 10 s and unchanged after. The pacing gain
  does not survive the clock: the game does less simulation in that time.
- One pair, one route. The OFF run's 4 steps short matches the earlier OFF runs (1-5), and 27 is far outside them.

**Stopped by the pilot's own rule: it clearly slows the race clock, so no AB/BA pairs and no more values were run.**

## Recommendation

Park the W6 re-entry prototype, switched off and tested, and go to the isolated 02.11 PGO work. What a later attempt would need:
a context-switch trace (elevated WPR; this account has no `SeSystemProfilePrivilege`) to name what holds CPUs 2-5, and a decision
on keeping all free lanes off them. Residual "not running, not waiting" time in the earlier section is not ready-queue evidence.

Source identity: runtime commit of this step, `spurs_w6_reentry.h` `5b4df7fa`; tracked patch `0cc2d897`. Fresh apply on 5244db9 equals
the runtime tree after CRLF normalisation, not byte for byte. Functional build `D:\pt5-onef\gt5.exe`, its hash in `m122-onef-build.txt`.

# W6 re-entry: the race-clock loss (2026-12-01)

**The early race-clock loss is reproduced in the post-fix recorder runs. Increased CPU contention is a
supported explanation, but OS ready-queue state and the exact blocking/preemption edge are not established.** `GT5P_W6_REENTER` stays OFF. One narrow mitigation was tried, did not work and was removed.

## Measurement

`scripts/diag/clock_rec.py` relinks private copies of `cellGcmSys.c`, `sys_timer.c`, `gt5p_spin.cpp` with the current
`cellSpurs.c`/`main.cpp` and a recorder (`GT5P_CLOCKREC=<csv>`, from RaceStart+1.5 s for 45 s; unset = nothing). It
reads the race clock from guest memory at every vblank, found by three memory snapshots: `0x421850BC` is the car's
time in ms, `0x421B40C0` its 60 Hz step count. Both are heap addresses measured on this route only.

**m115 audit.** Its shots came from `PrintWindow` at RaceStart+2 s, then every 10 s, dated by the PNG's write time, so a
reading could be off by a frame plus the save. The clock starts about 7.8 s after the RaceStart marker, so its "first 10 s" was
really 4.2 to 14.1 s after the start. No pause or different start: the recorder sees the clock start at 6.3-6.4 s in
every run. The m115 loss (0.57-0.67 s in that interval) is at the top of the range below, so it was exploratory but right in sign.

## Three post-fix OFF/ON pairs, plus one observer-confounded pilot

Non-PGO, Monza, one executable per pair; before each run the host mean over 9 s had to be at most 18% (all passed on
the first try, 7.5-11.4%); total CPU logged every 2 s throughout. Load outside the game was about 15-16% of the
machine in OFF and ON alike (17.0% in m121 ON, the highest).

| Set | Race clock / wall, first 10 s: OFF, ON | 10-20 s | 20-38 s | Steps lost in 38.6 s | CPU s per simulated s |
|---|---|---|---|---|---|
| m117 (recorder itself cost ~4 ms a vblank in ON) | 0.997, 0.983 | 0.999, 0.996 | 0.999, 0.996 | 2, 14 | 4.96, 5.35 |
| m119 | 0.997, 0.976 | 0.999, 0.989 | 0.999, 0.998 | 1, 21 | 4.90, 5.32 |
| m120 | 0.991, 0.976 | 0.999, 0.997 | 0.999, 0.999 | 5, 15 | 5.00, 5.32 |
| m121 | 0.994, 0.947 | 0.999, 0.979 | 0.999, 0.999 | 3, 43 | 4.92, 5.33 |

Process CPU is over the 94 s sample (`-Settle 48 -Gap 47` takes two gaps), while the clock is measured over the
recorder window. The reported CPU-per-simulated-second figures therefore mix windows and do not establish an
aligned whole-operation efficiency delta. Future comparisons must use CPU and clock endpoints from the same
interval. m117 is an observer-confounded pilot, not an independent confirmation. FPS over the longer sample is
flat (55.8-56.6 either way); the earlier screen found its improvement in the heavy opening.

## What it is not

- **Not lost vblanks:** 2,699 raised, none merged, 2,697-2,699 delivered, in every run, about 0.1-0.5 ms after the tick.
- **Not the timer service:** 2,064-2,119 one-shot fires a run, no rejected pushes, median 5 us late; p99 1.0 ms at
  worst, single maximum 10.5 ms (m117 ON only).
- **Similar running-time share, not proof of equal work per simulation step:** the simulation thread `9qstY` (guest priority 2240, host LOWEST, CPUs 2-5) runs the same share
  of each vblank, 53.2% OFF and 53.6% ON.

## Contention evidence (m121, 4-12 s after the start, 1 kHz samples)

| Share of time | OFF | ON |
|---|---|---|
| `9qstY` running | 53.2% | 53.6% |
| `9qstY` **inferred unscheduled residual: not running, in no lv2/HLE call, not in the port's spin wait** | 19.3% | **38.5%** |
| `9qstY` waiting in its own `lwcond` (slack before the next vblank) | 26.7% | 5.6% |
| `gFKsE` ready / waiting in `sys_cond_wait` (107) / running | 18.4 / 36.5 / 41.8% | 38.0 / 2.6 / 48.1% |
| `gFKsE` not running inside `cellSpursReadyCountStore` | 3.2% | 11.0% |
| Idle, CPUs 2-5 / the other eight | 16.2 / 23.6% | 4.3 / 14.7% |
| Vblanks with CPUs 2-5 under 2% idle | 44 of 479 | 175 of 479 |

From 20 s on (lighter scene) the two runs look alike and no steps are lost. Ready time is inferred: what is left
after running cycles, calls in flight and spin waits. `sys_cond_wait` is 107; 97 and others count as lv2 waits.

Reading: the faster W6 pass removes most of `gFKsE`'s wait, so the frame thread and the rest of the chain run at the same
time as the simulation thread. Both are LOWEST on four CPUs that every free lane (NORMAL) and the host threads may also
use, and those fill up. A step that overruns its vblank is dropped (patterns `0` then `1`, 20 or so a run); the next step
does not make it up. Why the game does not catch up, and which thread occupies the CPU at each lost step, are not traced.

## Mitigation tried, removed

`GT5P_W6_REENTER_AVOID=1` kept lanes woken by the re-entry off CPUs 2-5 (unit-tested; two lanes were on mask `FC3` at
the end). m120: 22 steps lost against 15 ON without it and 5 OFF; `9qstY` ready 32.3% against 33.1%. This single run did not demonstrate a mitigation; it does not rule out those lanes contributing to
contention or establish that placement never matters. Reverted from the runtime; diff kept privately in
`scratch/pv/m120-avoid-rejected.patch`.

## Missing edge and the smallest next test

Which threads hold CPUs 2-5 while `9qstY` is ready is unknown (no context-switch trace). Smallest test: an elevated
context-switch trace (WPR) of 2 s in the 4-12 s window, OFF and ON, naming the running thread on CPUs 2-5 at each ready interval.
If it is the NORMAL-priority lanes as a group, the fitting model is that guest SPUs are separate processors, so **all**
free lanes should stay off the guest CPUs in both OFF and ON. The existing `PS3_HOST_AVOID_PPU` is meant to do this but the lane
pinning code resets the mask for free lanes, so it does not now. That is scheduler-wide and needs its own decision.
Limiting the burst to one extra lane is the cheaper alternative, at the cost of part of the FPS effect.

Source identity: runtime `c2c6b2fe` (`spurs_w6_reentry.h` `b53942e5`, `cellSpurs.c` `0d6c3f66`), tracked patch `4ee764f7`. Fresh apply of the patch
on 5244db9 equals that tree after CRLF normalisation (664 files differ by line ending only). Recorder builds: `D:\pt5-clk4\gt5.exe`
`9f4758a7` (m121; contains the removed placement code, off), `clk3` `fc2bea84` (m120), `clk2` `5394b2a0` (m119), `clk` `e01250d8`
(m117). Raw: `scratch/pv/m117-*` to `m121-*`.

# W6 re-entry prototype: result (2026-12-01)

`GT5P_W6_REENTER=1` (**default OFF**, unset or any other value keeps the old scheduler; 01.04 only).
Runtime `libs/spurs/spurs_w6_reentry.h` and `cellSpurs.c`, enabled from `src/main.cpp` only for
`BCUS98114-v104` and only for the exact registration (instance `0x4FFC2000`, workload 6, PM
`0x0182C400`/12032, queue `0x019E1700`, queue header byte +2F zero). It also needs
`SPURS_PM_ARG64` and `SPURS_CONT_COH` not `0`.

What it does: every eligible lane's arguments are prepared before the pass is published; a committed
ready store sets one pending bit bound to that pass's generation, with no lock taken in the coherence
callback; the kernel consumes it under the existing join lock and wakes pruned, eligible lanes **at most
once per pass**, within live max/ready/nSpus and priorities. Ready-count polling never expands.

## Gates

- `scripts/test/w6_reentry.py` compiles the actual dispatch/join/end routines: disabled and wrong target
  unchanged, excluded arguments, stale token, live reductions, coalescing, budget and reset, event
  failure rollback, 300 notifier/last-return races. PASS.
- `scripts/test/w6_wws_multilane.py` runs the real lifted manager on the real channel/coherence runtime with
  synthetic queues: 400 unique claims by four contexts, type-2 barrier, type-4 switch, list reuse,
  retirement order, forced reservation loss, concurrent retirement, attach/exit rows. PASS.
- Functional run `m112-functional` (400 ms recorder, `RSX_CMD_CHECK=1`): **221 launches on lanes expanded by the
  switch, launches 168/107/108/107 on lanes 0-3** (532/38/1/55 before), 490 unique claims, 490 committed
  retirements, 0 dropped records, 0 CMD_CHECK/PSO/FATAL, intact race frames. Window edges and producer or
  consumer commits are not observed. The header then gained one configure-time guard (`SPURS_CONT_COH`);
  the screen below is the first run of that exact source.
- Not covered: scene-output publication and consumer lifetime between parallel W6 bodies beyond the guest's
  own dependencies; only one route; no long soak.

## Monza screen (same executable `D:\pt5-w6reenter3\gt5.exe` `A461024D...`, non-PGO, diagnostics off, 30 s each)

| Run (in order) | FPS | Median / p99 / max ms | Late | Process CPU/frame | Lanes CPU/frame (sum; busiest) | Walk / CPU ms | Race clock / real |
|---|---|---|---|---|---|---|---|
| OFF a | 44.46 | 20.6 / 49.9 / 134.0 | 51.8% | 153.3 ms | 80.3; 18.2 | 13.35 / 13.11 | 0.991 |
| ON a | 47.23 | 19.1 / 35.7 / 65.9 | 44.1% | 156.1 ms | 85.3; 9.9 | 14.54 / 13.89 | 0.968 |
| ON b | 48.39 | 18.9 / 35.0 / 52.1 | 41.6% | 154.8 ms | 84.0; 9.8 | 14.08 / 13.17 | 0.971 |
| OFF b | 46.44 | 19.8 / 37.0 / 68.8 | 49.0% | 147.4 ms | 77.0; 18.1 | 13.39 / 12.88 | 0.988 |

- **2 of 2 pairs better on FPS** (+2.77, +1.95) and late frames (-7.7, -7.4 points). In the slow first 20 s:
  36.4/36.7 to 41.4/42.1 and 40.0/40.1 to 42.3/43.4 FPS per 10 s.
- **Total CPU rises**: +1.8% and +5.0% per frame, about +0.6 core. Latency is bought with CPU, as expected.
- **Adverse: the race clock ran about 2% slower ON in both pairs** (HUD between the first and last shot over
  20.2 s; 0.934 and 0.944 in ON's first 10 s against 0.982 and 0.972 OFF). Cause not found; CPU contention with the
  guest's timer threads is a hypothesis. FPS alone overstates the gain until that is explained.
- The OFF runs differ by 2.0 FPS from each other, as much as the second pair's gain. Two pairs do not exclude noise.
- Host checks: before 15.4/16.4/13.4/14.4% total CPU, after 25.4/24.5/13.9/14.7% (a single 1 s sample in pair a, which includes
  the checking script itself; other desktop programs were open). Between the two halves of the screen the check
  refused to start ON b once (20.6%); it was replaced by a 9 s mean with the same 18% limit. Pair a and b are therefore
  not checked identically. `m113`/`m114` are incomplete controls and are not used.
- Not measured: W6 body overlap or walker wait during these runs; other routes; four or fewer CPUs; PGO.

Decision needed: whether the clock effect is worth isolating before any wider test. The switch stays off.

# W6 pruning and re-entry diagnostic checkpoint (2026-12-01, before the prototype)

**Confirmed: host pruning can exclude otherwise priority-eligible W6 lanes after
fresh type-1 work becomes claimable.** This is a scheduling opportunity, not a
measured saving or proof that arbitrary W6 bodies may reorder their effects.
**Refuted: W6 is invariably serial, or every four-lane retry finds no work.**
Native M4 remains paused; no scheduler override or native activation was added.

## Instrument and evidence

`scripts/diag/w6_sched.py build OUT --base BUILD` patches checked private copies
of `cellSpurs.c` and lifted `wwsjob`, compiles those two units and a recorder, and
relinks existing objects. Normal sources/runtime/build are only read. The
non-PGO base here was `D:\pt5-w6cap`; private engine
`D:\pt5-w6sched\gt5.exe` SHA256
`78F9AC6F1C1472391B986A1D301B77E4E6050851C7BA0107486C30C2225118FF`.
This is not a source-fit PGO or release performance comparison.

Unset `GT5P_W6_SCHED` leaves the private hooks unarmed. With a private output
prefix, a worker waits for `<prefix>.arm`, opens one 400 ms window and quiesces
before writing `<prefix>.bin`. No production CMake entry or environment switch
was added. Fixed 65,536 x 248-byte records use 15.5 MiB, retained until exit;
reservation/drop counters are atomic, with no added hot-path locks, allocation
or formatting. Timeout retains the buffer and reports INVALID. File output is
after close; native DMA/gather trace guards are untouched (`g_ps3_mfc_trace` is
never enabled). This is not a per-DMA/instruction trace.

Host records include the instance, dispatch generation, queue argument, live
max/ready/nSpus, actual eight guest priority bytes **and their EA**, host table
priorities/owner, lane count, dispatch allow mask, selected/in/run/event/work
bits, eight idle streaks and remaining. Join rejection includes its temporary
remaining reservation, before it is returned. D/j/N/T/W are sampled under the
existing join lock; lane completion and guest fields can still race. Before/
after generation/remaining/busy/ready/max checks detect some races only.
**Neither equal checks nor one record establish a globally atomic snapshot.**

Manager records copy only existing LS/registers, including the actual GETLLAR
header at LS 0x80, queue/list/epoch/progress, virtual SPU number, decoded entry,
dependency result and successful claim. TLS instance/generation/lane comes from
the host lane launch. No new arbitrary queue/model EA reads are made. Site IDs
are instrumentation labels, not sampled PCs: `2460` means after entry decode
before branch 0x2480; legacy ID `24F4` means dependency-result branch **0x2504**;
`24B8` is after successful type-1 PUTLLC status. `250C` is no-job return, `2518`
queue switch, `3080` manager claim handoff, `31B0/3298` launch/return (including
manager setup), `342C` retirement entry, `2CF0` exit path. Retirement entry is
not a committed completion. No producer enqueue hook is claimed.

K records are after the host lazy ready store/barrier. r records are transitions
observed in the existing coherence-write callback, **not exclusively SPU writes**.
Their association with D/E time intervals is a candidate association; they do
not carry an atomic dispatch token or prove producer enqueue/publication order.
The subsequent successful claim supplies stronger evidence of published work.

Private evidence: `scratch/pv/m111-w6sched.{bin,json,out,err}`, screenshots,
frame/CPU records, `m111-build-provenance.json`, `m111-recorder-tests.txt`.
`w6_sched.py read ...bin` reproduces the compact results. Raw queue observations
and fixtures remain ignored. The initial `m110-*` pilot mistakenly set
`PS3_HEADLESS=1`, which skips the backend. Its empty frame log is not accepted as
the rendered race/control result. Headless was unset for m111 because presentation
is necessary to this measurement (setting it to `0` would still enable it).

## Rendered Monza window

One window at the RaceStart milestone +12 s, **401.4142 ms**, 15,184 records,
zero drops, zero quiesce waits; 191 complete passes and two window-edge passes.
The screenshot confirms a moving 16-car race. No extra window was needed.

- PDI instance `0x4FFC2000`, W6 queue `0x019E1700`, max 4, ready 8, nSpus 5.
  Actual priorities at `0x4FFC2BD8`: **07 07 07 07 07 07 00 00**, identical to
  the host table. Dispatch allow FF; requested mask 0F in lane-bit notation.
- 192 dispatches: 144 selected 01, 20 selected 03, 25 selected 09, three selected
  0F. Manager launches by lanes 0/1/2/3: **532/38/1/55**. The 624 complete
  launch-to-return spans peak at four overlapping spans; these include setup
  and are not compute CPU accounting or a body-only overlap measurement.
- 2,505 join attempts, 2,490 no-lane rejections, 48 lane wakes, one teardown
  refusal (an attempt can wake several lanes). Three host snapshots detected
  field changes. The analyzer excludes changed D/N candidates, missing pass
  boundaries, a decision preceding the rejection, and absent successful claims.
- **591 successful type-1 claims in 31 complete passes** followed a rejected
  join and a subsequent type-1 decision while priority/host-mask-eligible lanes
  remained outside `lane_in`. 493 were in passes with no join wake. These are
  claims, not 591 independent parallel jobs or additional CPU-saving units.
- Complete-pass no-job returns: lane 0 had 456 nonzero-dependency and 203 zero-
  entry returns; lanes 1/2/3 had respectively **40/2/60** nonzero-dependency and
  **56/6/57** zero-entry returns. No new per-lane guest eligibility denial was
  observed at these claim exits; an earlier/uninstrumented gate is not excluded.

Representative source-linked sequences:

1. **Pruned after notification:** dispatch 13923 selects 01; lanes 1-3 have idle
   streak 19, though all four priority bytes are 7. K seq699 stores ready 8->8;
   rejected join seq701 still has selected/run 01. Decision seq702 sees a type-1
   entry, queue 1/list `0x4FFB1000`, epoch `0xFFFFFFB2`, cursor/completed 119/119
   with lane-0 inflight 118 and other inflight markers FFFF. Successful claim
   seq703 follows. Recorded gaps are 2.5 us then 0.3 us. `lane_in` cannot change
   within that dispatch, so the absent lanes cannot rejoin through the existing
   scan. The notification is not proof that the entry was already present at K.
2. **Arrival/availability matters:** full retry 13952 gives lanes 0/1 four/five
   launches, but lanes 2/3 see zero entries twice and leave in 7.9/7.0 us. Full
   retry 14016 launches jobs on all four lanes (2/1/1/2). Thus an empty retry
   is not evidence of persistent guest exclusion.
3. **Synchronization refusal:** full retry 14080 has lanes 1-3 each observe a
   type-2 barrier twice with dependency halfword 1 at pointer `0x41260400` +14, then
   leave. Lane 0 later sees that halfword zero, advances, sees zero entries and
   leaves. This particular suffix contains no later type-1 job. Queue draining
   and barrier refusal must remain distinct.

The matched same-executable unarmed Monza run is `m111-w6ctrl`: 42.0 FPS / 6.71
process cores / 87.3 ms maximum interval, versus armed 43.4 FPS / 6.65 cores /
170.3 ms maximum. Both use the same 30 s post-milestone sampling phase, broad
profilers off; the armed recorder occupies only 400 ms of that phase. These short runs
do not exclude observer effect: the recorder adds calls/atomics and extends the
existing join critical section; a 400 ms perturbation is diluted in a 30 s mean.
No FPS gain or zero-overhead claim is made.

## Smallest next implementation/test step (design only)

Use an **opt-in, W6-only ready-notification reconsideration**, bound to the
verified 01.04 instance/PM/queue registration. Keep max/ready/eligible priorities
and queue policy as upper bounds. Before testing it live:

1. Initialize `lane_a` for every eligible lane during dispatch under join_lock,
   including initially pruned lanes: arguments, virtual SPU, working/did_work,
   kick handles, delays and lane-work state. Publish the pass only afterward.
   A mid-pass expansion must never run a stale `lane_a` from an older pass.
2. A committed ready notification sets a coalesced reconsideration bit/epoch;
   consume it outside coherence locks and under the existing join lock. Never
   acquire join_lock in the ready-line coherence callback. Recheck pass identity,
   busy/remaining >0, live bounds and each lane's run bit. Reserve remaining
   before CAS-selecting an eligible idle lane, undo unused reservations, and
   issue exactly one event for each successful 0->1 run transition. Preserve
   lane-return decrement and last-return teardown/wake ordering. Promote a newly
   selected lane into `lane_in` for joins/end-of-pass bookkeeping only with the
   successful reservation/selection; retain real work-based idle accounting.
3. Do not expand from every busy-loop readyCount==8 poll. The window contains
   2,505 join attempts: polling can repeatedly wake lanes into the same blocked
   barrier. Notifications also repeat (845 K plus 731 r), so coalesce bursts and
   bound the first experiment to **one pruned-lane expansion burst per pass**.
   Clear/reset that budget only at pass teardown, not on repeated ready 8 stores.
   An early notification before append may still miss work; that limitation
   should be measured, not hidden with an unbounded retry loop. A later design
   could use a verified publication/claim epoch if the bounded version misses it.
4. Compile a scheduler harness with the actual selection/accounting routines:
   previously excluded arguments, concurrent ready/last-return, CAS failure,
   zero remaining, repeated notification, reduced max/priority and next-pass
   reuse. Require no duplicate context execution, lost wake or remaining leak.
   Then one bounded default-off scheduling A/B is a separate review decision.

The remaining **WWS** contract is narrower than the native rewrite's full
ownership/IRQ contract. Preserve atomic unique `(queue EA, list, epoch, index)`
claim at 0x23A8/0x2498, lane-specific lowest-inflight progress, slot reuse/wrap and
type-4 queue switching; preserve type-2 dependency waits; validate retirement's
atomic lane marker update at 0x34B8 before its dependency releases. Confirm
per-lane attach/exit writes do not overwrite another queue's progress row.
For scene outputs, retain ordered buffer writes/tag completion before the final
GCM link and W5 descriptor/dependency publication, and prove their address/
lifetime contract in the bounded job family exercised. The trace does not
observe every producer commit or consumer read, so it cannot finish that proof.

Existing lifted bodies and IRQ handling remain in use; native M4's mid-pass
interrupt/partial-effect fallback blockers are not new prerequisites for a
bounded scheduler test. Parallel execution should honor guest barriers and
publication dependencies, **not** reproduce every serial allocation address or
unrelated-effect interleaving byte for byte. Atomic allocators alone are still
insufficient. The observed normal multi-lane launches motivate that bounded test
without authorizing arbitrary concurrency or claiming whole-project safety.
