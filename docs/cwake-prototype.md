# Completion wake for `9qstY`'s job-list wait (m132): protocol prototype, offline only

Status: private, default-off prototype with offline and protocol tests only. Never run in the game. No performance
claim. Root review passed after the fault-path correction below; one four-run live screen is authorized.

This is a new hypothesis, not a pass of m131's predeclared rule.
- **What m131 measured** (docs/diagnosis-m128.md section 8): each wait of `9qstY`'s loop `func_00C350C0` is for one
  `Wws_Job/ElemSetUpdate` (W2) job. The job's commit usually lands during a 100 us timer step that lasts about
  520 us.
- **The idea:** let that step also end when the commit is published.
- **What it is not:** the 1,151 ms commit-to-probe sum is observed interval mass, not a ceiling. A different wake can
  change scheduling, later work and CPU demand.

## Mechanism

**Unchanged:**
- the guest loop and its exits;
- the pause and yield phases and the spin counter;
- the 100 us high-resolution timer (`GT5P_SPIN_SLEEP_US`);
- priorities, affinity, queue policy, SPU job order and the existing coherence watchers.

No guest memory is written, no busy polling is added, and there is no `WaitOnAddress` (no coarse 1 ms fallback).

**Changed only in a private build and only with `GT5P_CWAKE=1`, in scope.** A timer step waits on
`{the same timer, one event}`. The event is set by a commit watch on the waited job-list header line when the waited
row reaches the target.
- Successfully armed steps retain the same configured timer as the missed-notification fallback. That is
  not a wall-time return bound: protocol overhead and OS scheduling can delay expiry or resumption.
- The guest re-checks its own predicate after every return, so an early or wrong wake can only cost one more loop
  pass.

### Protocol (`src/gt5p_cwake_core.h`)

Waiter, one timer step:
1. Evaluate the guest's predicate (`jw_eval`, tested against an independent model of the disassembly in m131). If
   the loop would exit, return without waiting. If the guest's header is not the registered line, fall back:
   nothing has blocked, and the caller runs the original step.
2. `ResetEvent`, store line, `q` and target, then `armed = 1` (`InterlockedExchange`, a full fence).
3. Re-evaluate. If it is done: disarm and return.
4. `SetWaitableTimer`, then `WaitForMultipleObjects({timer, event})`. On arm failure, disarm and return one
   bounded `SwitchToThread` yield, counted as `timer-after-fail`. Do not retry the legacy path, which ignores
   a persistent arm failure and can wait forever. Any failed step invalidates a live screen.
   - The timer fired: done.
   - The event fired: cancel the timer.
   - The wait failed: `WaitForSingleObject(timer)`, still bounded by the timer.
5. Disarm (`InterlockedExchange`).

Commit watch: the runtime's existing `spu_coh_watch_line` callback. It runs under the lock-line lock after the
store is visible, for PPU coherent stores, `PUTLLC` commits and DMA puts. It does:
- a full fence;
- if armed, the line matches, `min(row +2..+0xE) >= target`, and `CAS armed 1 -> 0` succeeds: `SetEvent`.

**Why no wake is lost.** The waiter stores `armed` before it re-reads the row. The committer stores the row before
it reads `armed`. Both have full fences, so at least one sees the other.
- If the waiter's re-read sees the commit, it does not block.
- Otherwise the watch sees `armed` and signals, and the auto-reset event stays signalled until the block consumes it.
- The CAS bounds signals to one per arm.

**Stale signals.** A signal landing after the waiter returned by timer is cleared by the next arm's `ResetEvent`. A
`SetEvent` racing that reset costs one spurious early return. It is counted, and it is never a missed wake.

**Cases the watch does not see.** Status and generation exits, writes to other lines and PPU plain stores to an
unreserved line: the timer still ends the step, exactly as today.

**Row reset or reuse (ABA).** A wake from another generation's fill only causes a guest re-check. Completion is
always decided by the guest's own predicate.

**Lifetime.** There is one process-lifetime slot with one auto-reset event, created once by the bound thread and
never closed. The watch reads only the slot and the 16-byte row: it allocates nothing, logs nothing, takes no lock
and calls no guest code.
- If the event cannot be created, the scope fails permanently and every step falls back.
- No per-wait objects exist.

**Known cost and hazard, stated rather than hidden.** The `SetEvent` is a kernel call made while the lock-line lock
is held, once per arm at most: 131 ns per signal in the synthetic test, uncontended. Waking `9qstY` there can let
it, or the scheduler's wait boost, preempt the committing lane while it still holds the lock. That is the same shape
as m130's ready-count wakes under the lock.
- The prototype does not move the wake after the unlock: that would be the runtime-wide change m130 closed.
- Lock-hold effects are unmeasured. The live screen below can only see them as clock, CPU or pacing changes.

### Scope (`src/gt5p_cwake.cpp`): all must hold, otherwise the original step, counted by reason

- the spin call comes from the lifted loop `func_00C350C0` (`.pdata` begin of the return address);
- the wait function's guest caller (LR in its frame, `r1+0xA0`) equals `GT5P_CWAKE_CALLER`;
- the thread's name in the runtime's thread table (`g_ppu_threads`, by host tid) equals `GT5P_CWAKE_THREAD`;
- the guest queue's header `*(queue+0x80)` equals `cellSpurs_wkl_hd_ea(GT5P_CWAKE_WID)`. That is this process's own
  registration, re-checked every step; no constant header address is compiled in.
- **One waiter thread:** the first matching thread binds the slot and registers the watch once, under the lock-line
  lock. A second matching thread makes the scope ambiguous, and everything falls back for the rest of the process.
- **Configuration for the 01.04 replay route** (m131 evidence; executable-specific, never carried to 2.11):
  `GT5P_CWAKE=1 GT5P_CWAKE_THREAD=9qstY GT5P_CWAKE_CALLER=003E7458 GT5P_CWAKE_WID=2`.
- **Counters** go to stderr from the waiting thread at most every `GT5P_CWAKE_LOG_S` seconds (default 10; `0` none):
  steps by outcome, spurious wakes, watch calls and signals, and fallback reasons.

### Integration

`src/gt5p_spin.cpp` takes the wake only when compiled with `GT5P_CWAKE_BUILD`, which CMake never defines, and it
runs only with `GT5P_CWAKE=1`. Without the macro the file disassembles identically to the previous source
(550 instructions, checked by the test). The production objects, the runtime and its patch are unchanged.

The build relinks the clean candidate's other 109 objects; `scripts/diag/cwake_build.py` produces it.

| item | SHA-256 |
|---|---|
| `D:\pt5-cwake132b\gt5.exe` | `DB4195DE687F4230580BAE8340E0F77ACFD59A718AD29BAEC102F7C770A2A5D8` |
| `D:\pt5-cwake132b\gt5.map` | `0AFF1497E32FBC743C7F84141B67DFB14EEE66406199DBC896305E18BC97396E` |
| candidate exe | `007FB68DEFCF888E9CB80F8B5CA59CA143C7874AED37C0A7ECA46F71657E3720` (profile `5A11926F...`) |
| `src/gt5p_spin.cpp` | `38CA0037EFCDDE4E2582BA2C00529E08E5E8E6DB863FE732C6A8F0B82A7A4B89` |
| `src/gt5p_cwake.cpp` | `36FBC9FABE431FDCD2C31BF428C9DF456D1C21B5CA7694EA51A2AB9176623257` |
| `src/gt5p_cwake_core.h` | `950169281A523897E4B8B0593D6C2C883CF73F4C765710BC33E3207C4D44BE02` |

## Tests (`scripts/test/cwake.py <build dir>`: 40 checks, all pass; log `scratch/pv/m132-cwake-tests.txt`)

**A. The protocol core, as compiled for the build**, with real events, high-resolution timers and threads (a critical
section stands in for the lock-line lock).
- **Every ordering of a commit against the waiter:**
  - before arming: no wait;
  - between arm and re-read: the re-read sees it, and the leftover signal does not end the next step;
  - between re-read and block: returns at once by event;
  - while blocked: event, well before the timer;
  - after timeout or disarm: counted unarmed, no signal.
- **No commit, another line, below target:** the timer ends the step.
- **Status and generation exits by writers the watch does not see:** the timer ends the step, then the guest exits.
- **A stale signal after the reset:** one bounded spurious return.
- **Row reuse:** completion decided by the guest predicate.
- **Failures:**
  - no timer: fallback before blocking;
  - a non-timer handle: `SetWaitableTimer` fails, bounded yield, failed-step count and disarm;
  - an invalid event handle: the wait fails, bounded by the timer;
  - a foreign header: fallback.
- **A timer left signalled by an earlier step:** re-arming resets it.
- **Passivity:** the guest-memory checksum is unchanged.
- **Stress:** 20,000 one-job waits against a concurrent producer.
  - Outcomes: none hung, none exited before its job's commit, 0 fallbacks, 0 wait failures, 0 spurious.
  - Steps: 19,461 event, 2,246 timer, 17 done before waiting.
  - Commit to loop exit: median 5 us, p99 63 us.
- **Cost:**
  - watch unarmed: 7.2 ns;
  - armed below target: 6.3 ns;
  - signalling (CAS + `SetEvent`): 131 ns;
  - a step already complete: 4.7 ns.

**B. The private build's actual objects** (`gt5p_spin.cpp.obj` with the macro, `gt5p_cwake.cpp.obj`), linked with the
candidate's real runtime object `spu_coherency.c.obj`.
- **Setup:** a C++ `func_00C350C0` runs the guest loop and calls `gt5p_spin_pause`. A producer commits under the real
  `spu_lockline_lock` and notifies through the real `spu_coh_notify_write` → line watch path. Queue and stack pages
  are read-only.
- **Off, and invalid switches:** no wake, all waits complete. Commit to loop exit, median 0.337 ms.
- **On, in scope:**
  - bound once on the header from the workload table, with events delivered through the real notify path;
  - 4,000 waits, none early; median 0.006 ms;
  - steps: 2,132 event, 1,292 timer, 2 done before waiting, 0 spurious.

  These are synthetic latencies, not a game number.
- **Wrong thread name, wrong caller, wrong workload header:** never bound; each falls back with its own reason; all
  waits complete.
- **Two matching threads:** ambiguous, everything falls back, both complete.
- **Mock limits:** the guest loop, thread table, workload table and producer are harness stand-ins. The lock, the
  notify path and the watch registration are the runtime's real code. No SPU context holds a reservation in the
  harness, so `spu_ch_wake` is never reached there.

**Root fault-path addition:** the actual linked wrapper is also given a non-timer handle while in scope,
  with no producer. It must return a taken/failed step promptly and print `timer-after-fail 1`, proving
  that persistent arm failure does not fall through to the legacy unbounded wait. The original 40-check
  record above predates this addition; revised build identities and rerun results are recorded below.

**C. Regressions.**
- The production spin helper's pause, yield and timer tiers, built with the macro and the wake off, with yield 0
  and 1.
- The off path's machine code against the previous source.
- `scripts/test/lockline_inversion.py`, the Phase 42 protection: default 15.4 ms against 2,389 ms for the old spin.

## Known limits

- Never run in the game. Live acceptance, lock-hold effects, lane preemption and CPU demand are unmeasured.
- **One thread, one workload, one caller.** Other waits of the same function, other spin sites and 2.11 always take
  the original step.
- The watch fires only for writes that reach the notify functions. Writers it does not see fall back to the timer,
  so they can never cause a wrong completion.
- The registration is checked every step, but the watch stays on the first bound line for the process. If the
  workload were re-registered at a new header, every step falls back (reason `line`).
- Fallback counters from threads other than the bound one are approximate: unsynchronized increments.
- The test harness's guest loop, thread table and producer are not the game. Part B is an integration test of the
  real objects with mocked game state.

## Root-reviewed build and live screen (authorized, not yet run)

Root corrected one exception path: a failed timer arm must not retry the legacy unbounded timer wait. It now
yields once and counts a failed step. The revised actual-object suite passes 41 checks, including the new linked
wrapper failure case, the 20,000-wait stress, off-path machine-code identity and Phase 42 inversion regression.
Those are offline results, not live correctness or performance.

- Revised executable: `D:\pt5-cwake132-review\gt5.exe`, SHA-256
  `72A5A4653F176A0B9D8F13BDAB6A0CE4F40D1497E1DE38E45C1412BBD4B7A58A`.
- Revised map SHA-256: `C671059BB0A37EFBD3D62C03EF13EF9D87CA7B20F02036C5427112ED90960974`.
- Revised core-header SHA-256: `7A490C5A55BDBC77C2BAB3C056EC09763D5EBA9A2C8B16129A078A3E534ABFA4`.
- Production candidate, runtime and patch remain unchanged. The initial build/hash table above is historical.
- The event protocol and configured fallback do not bound OS resumption latency or prove a game-clock gain.

- **Executable:** `D:\pt5-cwake132-review\gt5.exe` (`72A5A465...`). The only difference between arms is `GT5P_CWAKE` (`0`
  or `1`, with the scope variables above in both). No recorder and no profilers (RSX_DRAWPROF/REPLAYPROF and
  PRESENT_PROF unset or 0), production defaults otherwise.
- **Route:** the saved Monza replay, exactly as m129-m131 (`gt5boot.ps1 -Route replay -FrameTest -Cpu -SampleDelay 2
  -Settle 30`).
- **Gates before each run:**
  - free commit at least 8 GiB (`m131-run.ps1`'s memory sample, before and after);
  - quiet host, CPU at most 18%;
  - one game at a time.
- **Order:** off, on, on, off (two pairs, AB/BA).
- **Stopping:** stop at the first stall, crash, gate failure or invalid run; no reruns. An active run is invalid if
  the target does not bind/signal, becomes ambiguous, reports any `timer-after-fail`, or its CPU window is not
  covered by the replay clock. Out-of-scope fallback reasons are expected; target-scope failures are not.
- **Primary** (`scripts/diag/cwake_ab.py`, from the route's own `cpu.json` sample window and clock log):
  - replay clock/wall over the sample window;
  - process CPU per replay second.
- **Secondary:**
  - whole-run clock;
  - FPS, median and p99 frame interval, and late share;
  - `[cwake]` counters, which must show `state=1`, events delivered, spurious and fallback counts;
  - anomaly lines.
- **Adverse outcomes to report regardless of sign:**
  - clock lower in an on run than in both off runs;
  - CPU per replay second higher;
  - p99 or late share worse;
  - any stall, crash or `[lockline]` long-wait warning;
  - `state=2`;
  - fallback counts dominating.
- **Reading, fixed by root before any live run.**
  - Older runs are context, not a noise calibration: they used other relinks, memory regimes or a recorder.
  - Both pairs must improve clock/wall by at least 0.02 and reduce CPU per replay second by at least 2%.
  - The mean clock advantage must exceed the absolute difference between the two fresh off controls; the mean
    CPU reduction must likewise exceed their absolute CPU difference. These are conservative screen rules,
    not significance tests; two controls do not characterize the full drift distribution.
  - Every FPS/pacing adverse outcome is reported; no promising classification if FPS falls more than 2%
    in both pairs or a safety/validity gate fails.
  - Anything else is "no material effect shown" or "invalid", as appropriate. Two pairs cannot establish a
    release gain; a promising screen only justifies a separately reviewed confirmation.

## Live screen result (m132, 2026-12-03): invalid at the first run; stopped

- **Predeclared before launch:** `scratch/pv/m128-predeclared.txt` (m132), including the tags, hashes, scope
  variables, gates and the root reading rules above.
- **`m132-f0`** (OFF arm, `GT5P_CWAKE=0`, so the prototype was inert):
  - **Gates passed:** free commit 18.5 GiB of 48.9, RAM available 3.6 GiB, host CPU 9.3%.
  - **What failed:** the replay route's scripted menu navigation diverged after GT Life. The game logged the
    `Transmission` milestone at 47.5 s where m131's runs reached `ReplayTheater`; in m131 `Transmission` only
    appeared after the replay loaded. `gt5boot.ps1` then stopped with "Replay details were not reached."
  - **No fault signs:** no crash, stall dump, access violation or `[lockline]` warning.
  - **Cause:** unknown. Correction (root review): my earlier suggestion that a connected controller or
    focused-window input was merged into the scripted presses was unsupported and is contradicted by the source.
    `gt5boot.ps1` sets `PAD_HOLD_MERGE=0` on the replay route and refuses any override. The runtime's `cellPad.c`
    honours it, and `pad_poll_keyboard` returns once scripted input is active. The run wrapper also strips every
    inherited `PAD_*` variable before launch.
  - **Timing in both runs:** the CROSS fires at GT Life + 13.5 s, after five DOWN taps at +7 to +11 s and a LEFT at
    +12 s. Root's log reading: m132-f0 MusicDecode 24.8 s, GTLife 34.0 s, Transmission 47.5 s; m131-f0 MusicDecode
    24.0 s, GTLife 33.1 s, ReplayTheater 46.6 s.
- **Stopped per the rules:** the run counts as invalid; no rerun; `m132-n1`, `m132-n2` and `m132-f3` were not run.
- **Live evidence:** none for or against the completion wake. No ON arm ran, so nothing about live binding, events
  or performance is known.
- **Kept:** the logs (`scratch/pv/m132-f0.*`, `m132-set.txt`, `m132-mem.jsonl`, `m132-host.jsonl`) and the review
  exe `D:\pt5-cwake132-review`. The superseded `D:\pt5-cwake132b` was recycled after the review exe's hash was
  re-verified.

## Route diagnosis after m132-f0 (m133, 2026-12-03): two menu-only diagnostics; cause not found, no screen

Root authorized up to two off-arm, menu-only diagnostics, with no performance inference, and one new screen only if a
deterministic, source-backed harness fix was found. Both diagnostics used `D:\pt5-cwake132-review` (`72A5A465...`)
and passed the gates (free commit 18.8 GiB; host CPU 11.2% before d2). Both runs were stopped with no game left
running.
- **What was checked, from source:**
  - The run wrapper strips every inherited `PAD_*` variable, so `PAD_NO_KEYBOARD` and `PAD_HOLD_STICK` cannot leak
    in.
  - `gt5boot.ps1` sets `PAD_HOLD_MERGE=0` on the replay route.
  - A `PAD_HOLD` press in `cellPad.c` is a pure wall-clock window, `rel >= from && rel < to` against
    `GetTickCount64`, with no latch. A 120 ms tap the game does not poll inside is lost silently. That is a
    mechanism, not shown to have happened.
- **The fixture is not fully restored:** it restores eight pinned files. `USRDIR/db/system.db`, `dev_hdd1/game249.db`,
  `tmp_save_work.dat` and the cache persist and change every run. That is a candidate source of drift between runs,
  not shown to matter.
- **`m133-d1`** (normal route; sparse real GPU backbuffer dumps, `CELLMARK_DUMP=50 SKIP=1500 EVERY=30`, plus
  `PAD_FILE_LOG=1`): it **navigated correctly**, reaching Replay Theater at GT Life + 13.5 s and RaceStart.
  - The dumps (`scratch/pv/m133-d1-sheet.png`, `m133-d1-column.png`) show the GT Life page visible from about
    +3.7 s. The cursor stepped Profile, Community, (off-crop), "M...", then the LEFT landed on Replay Theater and the
    CROSS entered it.
  - So every tap counts. Presents were steady at about 19 ms through every tap window in d1, m132-f0 and the four
    m131 runs. Present hitches therefore do not explain a lost tap in m132-f0; alignment is approximate, about
    ±0.5 s.
- **`m133-d2`** (`scratch/pv/m133-d2.ps1`; the same environment as the replay route with one DOWN tap removed, the
  position a single lost tap would leave): the CROSS opened **neither** Replay Theater **nor** the `Transmission`
  file (`5B/PF`) within 150 s. A single lost DOWN therefore does not reproduce m132-f0's signature. Other
  alternatives (an extra tap, a different start item, persisted menu state) were not tested: no attempts were left.
- **Outcome:** the route cause and a deterministic fix are unknown after the two authorized diagnostics. Per the
  rules, no screen was run. The completion wake still has no live evidence. Evidence: `scratch/pv/m133-*`; the raw
  dump BMPs (133 MB) were deleted after the contact sheets were kept.

## Hardened route delivery and its validation (m134, 2026-12-03): validation failed closed at the first command; stopped

- **What changed (`a942222`, test scripts only, no engine change):** `PAD_HOLD` now only boots and enters GT Life.
  - The GT Life and Replay Theater steps go through cellPad's existing `PAD_FILE` path, one acknowledged command at a
    time. They keep the same buttons, counts and offsets (`Get-GT5ReplayNav`), anchored to the host's observation of
    the `GTLife` and `ReplayTheater` milestones. Milestone lines are flushed when printed, and the host polls every
    50 ms.
  - Sender (`Send-GT5PadCommand` in `scripts/test/gt5replay.ps1`): it refuses to overwrite an unconsumed command and
    writes once. It then waits for the file to empty and for exactly one NEW matching `PAD_FILE press` line past
    every earlier one. A different mask, a timeout or process exit throws, and nothing is repeated. Admissions are at
    least 300 ms apart.
  - An admission means the runtime's pad poll took the mask, which it then holds for 4 positive reports. It is not
    proof that the guest UI acted on it.
  - Play (Left, Cross) uses the same sender. The single Select is unchanged apart from an empty-file guard.
  - `scripts/test/replay_fixture.ps1` uses a fake engine thread to check repeated commands, a stale
    acknowledgement, timeout, no overwrite, exit and a wrong mask.
- **`m134-v0`** (the one authorized OFF validation on `72A5A465...`, sparse `CELLMARK_DUMP=80 SKIP=1500 EVERY=30`):
  - **Gates passed:** free commit 18.5 GiB, host CPU 6.0% before and 11.8% after.
  - The run reached `GTLife` at 34.0 s. The **first DOWN was refused** with "Route command file still holds an
    unconsumed command".
  - **Cause, in the harness:** `gt5boot.ps1` initialises the file with `Set-Content ''`, which writes a bare CRLF
    (2 bytes). The guard tested `Length > 0`. The fake checks had initialised with 0 bytes, so they missed it.
  - It failed closed: no navigation command was written, the game was stopped, and there were no anomalies or
    profiler lines.
- **Fix, after the stop and not run:** the guard now treats whitespace-only content as empty. cellPad admits only a
  nonzero mask, so a CRLF is never a pending command. A check for the CRLF initialisation was added (25 checks pass).
- **Stopped per the rules:** the validation failed, so there was no rerun, no predeclaration and no screen. The route
  hardening is still unvalidated in the game, and the completion wake still has no live evidence.
- **Cleanup:** 28 dump BMPs (74 MB) deleted; the empty folder `D:\pt5-m134-dumps` remains because the tool refused to
  remove the directory. Logs kept: `scratch/pv/m134-v0.{out,err}`, `m134-mem.jsonl`, `m134-host.jsonl`, `m134-run.ps1`.

### Fresh validation and screen (m134-v1, then m134-f0/n1/n2/f3, 2026-12-03): route works; screen INVALID

Hashes and tags were recorded before any attempt in `scratch/pv/m128-predeclared.txt` (m134):
- source `22c054d`, exe `72A5A465...`, map `C671059B...`, `config/targets.json` `AEFE0A88...`, fixture
  `E2AA42B0...`;
- route script hashes;
- the root m132 rules unchanged.

The failed `m134-v0` is preserved.

- **`m134-v1` (OFF route validation, sparse dumps): PASS.**
  - All 13 navigation commands were admitted once each, 30-67 ms after writing.
  - `ReplayTheater` came at GT Life + 13.6 s; `ReplaySelected` and `ReplayDetails` 15 ms apart; then `ReplayLoad` and
    `RaceStart`; exactly one Select admission.
  - The dumps show the GT Life cursor walk, the Replay Theater list and the details of the pinned replay: Single Race,
    Autodromo Nazionale Monza, Mercedes-Benz SLS AMG '10, 2026/12/02 10:35, top row, focus on Close before Play.
  - Kept: `scratch/pv/m134-v1-sheet.png` and `m134-v1-frame068.png`. The 100 BMPs were deleted.
- **Screen route:** all four arms navigated identically, selected the pinned replay and admitted exactly one Select.
  There were no anomalies, `[lockline]` warnings or access violations.
- **Why the screen is invalid:**
  - **`m134-n1`, the first invalid run:** its CPU sample ends 1 ms after the last replay-clock row. `cwake_ab.py`
    refuses it ("CPU window must be covered"), and the predeclared rule makes an uncovered window invalid. It is a
    timestamp edge, but it is not reinterpreted here.
  - **`m134-f3`:** its POST quiet-CPU gate read 18.5%, over the 18% limit.
  - **Process deviation:** the set script (copied from m132's) checked binding, counters and crashes after each run,
    but not window coverage or the POST host gate. So `n2` and `f3` ran past the first invalid run. Those two
    checks belong in any future set script.
- **ON binding and counter coverage (both ON arms):** each bound once to `9qstY` (caller `003E7458`, wid 2, header
  `4024E080`) with `state=1`, `timer-after-fail 0` and `spurious 0`.

  | arm | steps | event | timer | done-before-wait | signals | fallbacks |
  |---|---|---|---|---|---|---|
  | n1 | 36,379 | 36,078 (99.2%) | 263 | 38 | 36,215 | site 3, caller 61 |
  | n2 | 33,253 | 32,673 (98.3%) | 266 | 314 | 32,823 | site 2, caller 62 |

- **Descriptive only, no classification.** Analyzer rows for f0/n2/f3; n1 from the route's own line, since its
  window was refused:

  | run | clock/wall | CPU s per replay s | FPS | p50 / p99 ms | late % |
  |---|---|---|---|---|---|
  | f0 OFF | 0.962 | 8.13 | 41.2 | 21.0 / 50.8 | 57.3 |
  | n1 ON | 0.999 (route line) | n/a (refused) | 41.6 | 20.9 / 50.2 | 57.2 |
  | n2 ON | 0.994 | 7.79 | 39.4 | 22.4 / 46.0 | 69.9 |
  | f3 OFF | 0.900 | 8.46 | 37.0 | 23.4 / 56.0 | 68.5 |

  - The fresh OFF/OFF spread (0.062 clock, 0.33 CPU s) is itself as large as any ON-OFF difference.
  - Adverse in n2: FPS 39.4 against f0's 41.2, and late share 69.9% against 57.3%.
  - No performance conclusion is supported by this invalid campaign. Live binding and event delivery are
    demonstrated; a clock, CPU or FPS benefit is not established. No further campaign.

### Root harness repair after m134 (offline only)

- The old clock logger stopped at the requested replay time, then captured the CPU window's end. The last clock
  row could therefore precede that endpoint. The runner now takes actual clock observations before the opening
  CPU query and after the closing query. Replay CPU endpoint timestamps are recorded immediately after their
  process CPU reads; per-thread enumeration/formatting does not move the closing endpoint. These operations
  are sequential, not an atomic snapshot. The requested replay stop reading and its 150 ms tolerance remain.
- The analyzer still rejects an uncovered CPU window, and now also rejects nonfinite or backwards clock samples.
  No old rows or measurements are extended, clamped or repaired.
- `scripts/diag/cwake_validate.py` checks individual run validity: PRE/POST quiet-host and free-commit gates,
  CPU/clock coverage, finite metrics, replay identity/camera/executable, anomalies/profilers, and expected ON
  binding/events/state/fallbacks. Unbound state 0 before the target is reached is allowed; state 2 is not.
- `scripts/diag/cwake_set.ps1` runs OFF/ON/ON/OFF using a supplied private per-run script and calls that validator
  after each arm, before allowing another launch. It refuses existing run tags. The per-run script must write
  fresh PRE/POST samples into the exact host/memory logs supplied to the driver. A launch exception or a nonzero
  validator exit stops the set. Successful individual checks do not classify a performance gain.
- `scripts/test/cwake_validate.py`: 29 checks pass, including execution of the runner's actual endpoint fragments
  with a delayed process query, the historical one-millisecond uncovered-window refusal, POST gate failures,
  and actual set-driver runs proving that a launch exception or validation failure prevents a second launch.
- Read-only checking of the unchanged historical files accepts f0/n2 individually and still rejects n1's
  uncovered endpoint and f3's POST host gate. **The original campaign remains invalid.**
- No game run, engine build, runtime/default change or new performance screen. The implementation provider hit
  its usage limit; these coordinator fixes do not transfer the game campaign to another provider.

### m135: root-run replay screen after the harness repair (2026-12-03)

The user explicitly asked the coordinator to run the test while the implementation provider was unavailable.
Predeclaration, identities and script hashes were saved before launch (`scratch/pv/m128-predeclared.txt`, m135;
`m135-provenance.json`). Source `124ce45`, unchanged review exe `72A5A465...`, map `C671059B...`, fixture
`E2AA42B0...`. No engine build or runtime/default change. The new tracked set driver was used with the private
`m135-run.ps1`; no observations, captures, profilers, ETW or sampler were enabled.

**All four arms are valid.** Order OFF/ON/ON/OFF; no warm-up, rerun, failed gate, navigation failure, anomaly,
lock-line warning, timer-arm failure or ambiguous binding. Each selected the pinned replay and admitted exactly
one Select for bumper view. The analyzer accepted actual clock coverage for every CPU window. PRE/POST host
CPU was 9.32-15.24%, free commit 18.84-19.52 GiB, available RAM 3.95-4.33 GiB. One game at a time, and none remains.

| Run | Mode | Clock/wall | CPU s/replay s | FPS | Median / p99 ms | Late % |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| m135-f0 | OFF | 0.882869 | 8.602326 | 38.0 | 23.0 / 52.4 | 74.1 |
| m135-n1 | ON | 0.979698 | 7.627140 | 36.3 | 24.2 / 53.8 | 78.6 |
| m135-n2 | ON | 0.996016 | 7.734375 | 39.1 | 22.6 / 49.7 | 68.2 |
| m135-f3 | OFF | 0.927586 | 8.285417 | 38.5 | 22.7 / 53.1 | 69.8 |

**Predeclared classification: promising screen.**

- Pair 1: clock/wall +0.096829, CPU/replay second -11.34%. Pair 2 (reverse order): +0.068430 and -6.65%.
  Both exceed the +0.02 clock and -2% CPU thresholds.
- Mean clock 0.905228 -> 0.987857; its +0.082629 advantage exceeds the fresh OFF/OFF spread of 0.044718.
  Mean CPU/replay second 8.443871 -> 7.680757 (-9.04%); its 0.763114 saving exceeds the OFF/OFF spread of
  0.316909. Two controls do not describe the full drift distribution.
- **Adverse outcomes:** pair 1 FPS -4.47%, p99 +1.4 ms and late share +4.5 percentage points. Pair 2 FPS +1.56%,
  p99 -3.4 ms and late share -1.6 points. Thus the rule excluding an FPS decline over 2% in both pairs did not
  fire, but this is not an FPS gain: mean FPS 38.25 -> 37.70 (-1.44%), mean late share 71.95 -> 73.40%.
- Mean process CPU per wall second was nearly unchanged (7.640 -> 7.588 cores). The primary benefit shown in
  this screen is more replay simulation per wall second with less CPU per simulated second, not a 9% reduction
  in instantaneous host CPU load or a claim about other races.

Both ON arms bound once to `9qstY`, caller `003E7458`, WID 2, header `4024E080`, state 1. Last printed cumulative
counters: n1 31,521 event outcomes / 289 timer / 26 done-before-wait; n2 27,418 / 212 / 234. Both report zero
timer-after-fail, spurious, thread/wid/line/scope/ctx/core fallbacks; site/caller fallbacks occur out of scope.
These periodic counters include work outside the measurement window, and the last line may precede its end.
They establish live engagement, not a window-specific event percentage or complete latency attribution.

Limits remain: two pairs, one replay and machine, private relink, mutable shared shader/race-session cache,
no live driving-race or 02.11 acceptance. This is a screen result, not release acceptance or proof of a general
performance gain. A separately scoped confirmation is warranted; none was run here. The feature stays private
and default off.

Evidence: `scratch/pv/m135-{provenance,reading}.json`, `m135-reading.txt`, `m135-set.txt`, PRE/POST JSONLs,
per-arm logs/clock/frame/CPU/replay outputs and `m135-chart.html`. About 9 MiB before the chart/report; retained
compact evidence, with no screenshots, engine builds or raw trace captures created. All owned pad files were
removed by the runner; review exe/map hashes are unchanged. Protected baselines/profiles, fixtures and player
storage were not edited by the coordinator. No new performance campaign follows automatically.

### Live race check: m136/m137 setup failures, m138 scope not engaged (2026-12-03)

The user requested a live race check. The unchanged private review engine (`72A5A465...`, map `C671059B...`)
was run through the established automated Monza route (Tab 1, Track 2, Car 37, throttle held). Pinned saves
were restored into the marked disposable replay-test root before each boot; player storage and seed were not
overwritten. Opponents, mutable databases and the shared shader cache were not frozen. This is an automated
starting-field test, not a manually driven lap or the saved replay's exact car/camera/workload.

**Outcome: the live ON run completed cleanly, but the configured wake never bound.** No event-wait step or
signal occurred. The set stopped at that first invalid ON arm; the remaining ON/OFF arms were not run. There
is no valid live optimization A/B and no live performance gain or regression established.

Measurement preparation and deviations are retained explicitly:

- Added `ext_clock rec-quiet`: the existing read-only external clock/CPU sampler without `timeBeginPeriod`.
  It checks memory/CPU reads and can stop on an explicit guest-clock target. The game engine was not rebuilt.
  Source/test commits `e248adc`, `5dcb888`, `d37fe07`; 13 alignment/native sampler tests pass, including a real
  target process and stopping while it remains alive. One PowerShell wrapper smoke also passed.
- Primary window guest 2-32 s; segments 2-12, 12-22, 22-32. CPU/QPC/UTC and presented frames use the same
  interpolated endpoints. No extrapolation, post-arm clock reset, nonmonotonic counter or sampling gap over
  250 ms is accepted. Original `gt5boot` wall-window summaries remain auxiliary and are not substituted.
- **m136-f0 OFF, invalid:** the sampler attempted its last read during game shutdown and exited 3
  (`ReadProcessMemory`, error 299). No ON launched. It remains excluded even though earlier rows exist.
- **m137-f0 OFF, invalid under its onset rule:** the corrected sampler exited 0, but the parser required its
  first raw clock to be at most 2,000 ms. The live word held 4,600 before resetting to zero 0.365 s later.
  No ON launched. This attempt also remains excluded; it was not retrospectively repaired for a gain claim.
- Before any new ON data, the final m138 protocol was recorded: preserve the raw prefix, arm analysis at the
  first observed zero after RaceStart, then require monotonic progression and complete 2-32 s coverage.
  Stop capture at guest 34 s while the game is alive. The earlier m136 trace likewise began at 4,583 then
  reset to zero after 0.496 s. These are observed pre-reset values, not proof of their source.
- The original one-set plan consequently had two failed OFF-only setup attempts before the final fresh set.
  Each stop, correction, fresh tag and rule was recorded in `m128-predeclared.txt` before the next launch.
  Earlier failed attempts were not counted as controls or used to relax performance thresholds.

The final m138 live reading was fixed before launch: ON clock at least paired OFF minus 0.015 in both pairs;
CPU per simulated second saving at least 2% in both and mean saving greater than fresh OFF/OFF drift;
no positive classification if FPS fell over 2% in both pairs. All adverse pacing would be reported. These
rules cannot be applied because ON scope validity failed.

**m138-f0 OFF:** all gates, route, recorder and aligned measurements valid.
**m138-n1 ON:** race and recorder completed; PRE/POST gates passed; no game anomaly/profiler/lock-line warning.
The final counters were state 0, unbound, zero event/timer/done outcomes, zero signals, `fallback site=2,
caller=144` (other fallback categories zero). The caller counter is cumulative and may include boot/menu;
it is not a measurement-window or simulation-thread attribution. The validator rejected missing binding,
and n2/f3 never launched. Fresh set source `d37fe07`, hashes in `m138-provenance.json`.

For completeness, the following are **descriptive race measurements with an inactive ON feature**, not a
performance comparison of two implementations:

| Run | Wake scope | Clock/wall 2-32 s | CPU s/sim s | FPS | p99 ms | Late % |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| m138-f0 | OFF | 0.997331 | 6.092475 | 55.318 | 29.386 | 18.461 |
| m138-n1 | ON requested, never bound | 0.995271 | 6.038876 | 54.782 | 30.306 | 20.606 |

Clock/wall by segment (2-12 / 12-22 / 22-32 s): OFF 0.994782 / 0.998152 / 0.999070; inactive ON
0.994636 / 0.993318 / 0.997869. These do not validate a wake benefit. Native sampler CPU was 0.0625 s and
0.140625 s for the full captures; maximum sample gaps in the primary windows were 67.09 / 67.82 ms.

**Exact source boundary:** `gt5p_spin.cpp` calls this wake only in the timer tier (`i >= 64`); pause/yield tiers
do not call it. `gt5p_cwake.cpp` checks the host spin-call site and saved guest caller before checking thread
name/workload. Therefore this does **not** establish that live `9qstY` uses a different caller: its waits may
finish before the timer tier, use another loop/caller, or not encounter this wait. No per-thread all-tier
identity/phase trace was taken. Do not widen the caller guard from these aggregate counters.

Next bounded question, before any live adaptation: identify the actual live simulation wait and whether it
reaches the sleep tier. No further game campaign or source change to the wake was performed. The replay
finding remains replay-specific; the feature stays private/default off.

Retained: m136/m137 raw failed attempts, m138 provenance/gates/clock/frame/CPU/logs and read-only
`m138-reading.json`; nonblank Monza HUD snapshots taken after the primary window. Invalid attempts and the
inactive ON row are labelled in the result record. Native helper executable/build recipe retained for
reproduction; its disposable object removed. No game or sampler remains running. Protected engines/maps/
profiles, seeds and the rejected folder were not edited.

### m139: what the live simulation thread's job-list wait actually does (2026-12-03)

**Answer: in the live Monza race, `9qstY` enters the same W2 wait (header `4024E080`) about 1,019 times a second,
but never once reaches the spin loop: every wait is already over at its first check. There is no pause, yield or
timer tier for a completion wake to replace, so the replay-scoped wake has nothing to bind to.** The live callers also
differ from the replay's. No new target, guard or activation follows.

**Source audit of the wait** (`func_00C3503C`; disassembly of 01.04 and the lifted code in `generated/`):
- 14 call sites, four of them TOC stubs (`D93D68`, `D97148`, `D9BA78`, `116CB50`) that branch to it. The saved LR
  at `r1+0xA0` is therefore the stub caller's return address. The replay caller `0x003E7458` is in `func_003E741C`,
  after `bl D97148`.
- Entry: if status `*(obj+0x18)` < 0, or the queue `*(obj+0x2C)` is 0, it returns at once.
- If bit 34 of `*(queue+0xE0)` (`rldicl r0,r3,30,63` at `0x00C35078`) is clear, it goes to `C350C4`: one predicate
  check, then a trampoline into the spin-patched `func_00C350C0` only when the job is not done.
- If the bit is set, it goes to `C3508C`: a call to `C450C0`, then its **own copy of the loop whose back edge is not
  spin-patched**, so it never reaches `gt5p_spin_pause` or the wake. `func_00C350B0`'s copy of the loop is
  unreachable (it goes straight to the exit).

**Observer** (private, default off): `src/gt5p_spinobs.cpp`, `src/gt5p_spinobs_core.h`, the `GT5P_SPINOBS_BUILD`
branch of `src/gt5p_spin.cpp`, and `scripts/diag/spinobs_{patch,build,read}.py`.
- **Build:** `D:\pt5-spinobs139b` (`9BCFF8A6...`, map `E5D14BA3...`). It is the clean candidate `007FB68D...` with
  only the spin helper and lifted chunk 005 replaced (the chunk patched as a private copy, never in `generated/`)
  and one object added.
- **Hooks**, all read-only on guest memory:
  - every spin-helper call, counted by tier and identity: thread, site, caller, header, workload;
  - the wait entry, with the path computed from the same reads the guest makes;
  - `C3508C`, counting its iterations.
- **Counters:** a fixed table, written only by the owning thread. A separate thread prints the changed rows every
  second.
- **Tests:** `scripts/test/spinobs.py`, 24 checks, all PASS, on the built objects:
  - exact tiers, paths, iterations, identities and thread name;
  - the reader reproduces the exact deltas;
  - no guest write;
  - the linked chunk calls its hooks, and `C3508C` still has no spin call;
  - the production `gt5p_spin.cpp` disassembles identically to HEAD.
- **Hook cost:** +5 ns per helper call at the `00C350C0` site and +6 ns per wait entry.

**Live window** `m139-o1` (predeclared in `m128-predeclared.txt`):
- Route, gates and clock as in m138: root's runner with only the exe, tag and log names changed.
- PRE/POST gates passed: free commit 17.9 / 18.0 GiB, host CPU 11.45% / 10.57%.
- The clock is valid (`cwake_live.py`): clock/wall 0.9989, 6.04 CPU s per simulated second, 56.7 FPS, p99 24.6 ms.
  These are descriptive only, but close to m138's OFF arm (0.9973, 6.09).
- Observer snapshots cover guest 2,220-31,219 ms (29.0 s wall), with no table overflow.

| thread | wait entries/s | exit at once (path 0) | real job list (path 1) | unpatched C3508C (path 2) | spin-helper calls |
|---|---:|---:|---:|---:|---:|
| `9qstY` | 2,997 | 1,978 | 1,019: W2 `4024E080` from `003E7CE4` (959/s, in `func_003E7C74`), `00583810` (60/s, `func_005836E4`) | 0 | **0** |
| `gFKsE` | 23,963 | 12,956 | 11,007: W1 `40240080` and W0 `40232080`, about 20 callers | 0 | 159: 3 episodes, 2 timer steps |

Reading, against the predeclared cases:
- **Not (a):** no thread took the unpatched `C3508C` path.
- **(b) holds in its strongest form:** `9qstY` made no spin-helper call at all. A path-1 wait that is not done
  trampolines into `func_00C350C0`, whose first back edge calls the helper with i=0 and is counted. So every one of
  the 29,580 live W2 waits in the window ended at `C350C4`'s first check (done, or the status exit).
- **(c), secondary:** even if the loop ran, the callers are `003E7CE4` / `00583810`, not the replay's `003E7458`.
- The m138 ON arm's `site=2, caller=144` cumulative rejections fit this. The caller rejections can be `gFKsE`'s rare
  timer steps at the `00C350C0` site, which the observer read with caller 0 (unexplained). `site` counts other loops
  at boot or in menus.

The replay's 911 waits/s (m131), most of which spent hundreds of microseconds after the commit, were not
reproduced in this live window. The thread named `9qstY` returned without entering the spin helper; the observer
does not distinguish a satisfied progress predicate from the status exit, so it does not prove that each W2 job
had finished. Why the replay differs was not measured. The reported CPU figures (about 7.6 versus 6.0 CPU seconds
per simulated second) are not core occupancy and must not be used as a measured cause of the different waits.

**Observer cost and controls:**
- About 27,000 entry hooks and 5 helper calls per second, times the measured per-call costs, is about 0.02% of one
  core, under the predeclared 0.5% bar. So the matched control `m139-c0` was not run. This estimates hook execution
  only; it excludes the periodic dumper, first-use table setup, changed chunk compilation/layout and scheduling
  effects. Total in-game observer overhead was not measured or excluded.
- The replay reference `m139-r1` was not needed. `gFKsE`'s spin-helper rows in the same live run are an in-game
  positive control for the helper hook, and the entry hook counted every thread's waits.

**Limits:**
- One live route, one 29 s window, opponents not frozen.
- Path 1 does not separate "job done" from the status exit (both end without waiting).
- Thread identity is by name only.

Retained: `scratch/pv/m139-*` (logs, clock, frames, observer JSON, build and test records), the observer build
`D:\pt5-spinobs139b`. The superseded first build `D:\pt5-spinobs139` (same sources before a counter declaration
change) is unused; the tool refused its removal, so it awaits the user.
