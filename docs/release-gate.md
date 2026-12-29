# Gran Turismo 5 — Per-Release Acceptance & Regression Gate

The per-release gate script ([`scripts/test/release_gate.py`](../scripts/test/release_gate.py)) validates correctness and performance across both **01.04** and **2.11** in a single command. It exits `0` on PASS and non-zero on any failure.

## Quick Start

```powershell
# Standard release check against the stored clean baseline (n=3 per scene)
python scripts/test/release_gate.py

# Interleaved A/B check (ABABAB, n>=3 per arm) against an explicit baseline binary
python scripts/test/release_gate.py `
  --exe build\gt5.exe `
  --baseline-exe D:\pt5-replay\bin\gt5_baseline.exe `
  --exe211 D:\pt5-replay\bin\gt5_211_clean.exe `
  --baseline-exe211 D:\pt5-replay\bin\gt5_211_baseline.exe `
  --n 3

# Re-record the stored clean baseline (clean build only, no compiled-in diagnostics)
python scripts/test/release_gate.py --record-baseline --n 3
```

## Gates Enforced

| # | Gate | Requirement | Pass / Fail Rule |
|---|---|---|---|
| **1** | Offline replay digest | 60-frame Monza capture (`D:\pt5-replay\monza-v104-sls-2-12`) via `rsx_replay_bench_clean.exe` | Exact match `0x97FC2E5D8F8F2BC4` |
| **2** | 600-frame backbuffer hash | 600-frame Monza capture (`D:\pt5-replay\monza-v104-sls-600f`) via `RSX_BB_HASH_FILE` | All `600/600` frames present; combined SHA-256 and cumulative hash match [`config/release-gate-baseline.json`](../config/release-gate-baseline.json) |
| **3** | B0 MFC golden test | 8,000 mid-race W6+W4 ops (`D:\pt5-replay\b0\w6w4_midrace.bin`) via `b0_mfc_golden.exe` at shipping defaults | `mismatches=0` (`PASS`) |
| **4** | 3-scene live perf suite | Interleaved `n>=3` per arm (with `--baseline-exe`) or `n>=3` vs stored clean baseline on: `monza_104` (01.04 crowded Monza SLS Car 37, `2–12 s`), `solo_tt_104` (01.04 High Speed Ring solo Time Trial, `2–12 s`), `monza_211` (2.11 crowded Monza, `2–12 s`) | Fails on any run error, `disjoint > 0`, or FPS drop `> 3.0%` vs reference. The game's AI drives the car in both Monza scenes (`GT5P_AI_DRIVER=2`), unless a build or the stored baseline in the comparison is older than the AI driver |
| **4b** | One frame at a time | One Monza race per engine with `RSX_FRAMES_IN_FLIGHT=1`, the default with four or fewer logical CPUs (0.8.7 hung the graphics card there) | The race clock reaches 11 s with `disjoint = 0`; not a speed test |
| **4c** | The race's files scanned | One 01.04 Monza race with `RSX_RACE_PREDICT=1 GT5P_DISC_PAIRS=0`: the scan that is on only with a graphics driver that builds pipelines slowly (0.8.7 to 0.8.10 crashed there: #135, #137). Needs `disc-keys-v1.bin` or the disc catalog in the game root's shader cache | At least 12 files scanned, the race clock reaches 11 s with `disjoint = 0`; not a speed test |

### Reported Metrics (per scene)
For every scene, Gate 4 prints and saves (`D:\pt5-replay\r_gate\last_gate_report.json`):
- `FPS` (mean & per-run, vs reference & delta %)
- `walker_active_ms` (`mean` and `p99.9`)
- `walker_wait_spu_ms` (`mean` and `p99.9`)
- `replay_work_ms` (`mean` and `p99.9`)
- `gpu_ms` (`mean`)
- `QPC >25 ms` (per-run mean and total)
- `dropped` (DXGI `PresentCount` delta) and `disjoint` (`dxgi_hr != 0`)

## Gate 6: Soak Lane (optional, `--soak` / `--soak-only`)

The 1.0 stability bar is a 2-hour soak at 1x speed on three tracks with no crash, no hang and no input-lag growth. The soak lane runs that check.

```powershell
# Full soak: 120 race minutes on each of solo_tt_104, monza_104, monza_211 (about 7 hours)
python scripts/test/release_gate.py --soak-only --game-root C:\path\to\01.04-root `
  --exe build\gt5.exe --exe211 D:\pt5-replay\bin\gt5_211_clean.exe

# Short harness check on one track
python scripts/test/release_gate.py --soak-only --soak-minutes 6 --soak-scenes solo_tt_104
```

- **What it drives.** Each scene uses Gate 4's route, with Cross held for the whole race. `solo_tt_104` is a High Speed Ring Time Trial, `monza_104` is the crowded 01.04 Monza race and `monza_211` is the same race on 2.11. Game-speed overrides (`GT5P_GAME_SPEED*`) are removed from the environment, so every scene runs at 1x.
- **Races that end.** A Monza Arcade race with Cross held ends by itself after about 63 minutes of race clock, and the game then plays the replay at 30 FPS (both engines, 0.5.0). Monza soaks are therefore capped at 55 minutes (`--soak-no-cap` keeps `--soak-minutes`). For Monza, everything after the race end is cut before scoring: the end is a race-clock fall of more than 60 s after at least 3,600 frames of steady advance. Time Trial is not cut, since its clock may reset per lap. A Monza race that ends before 95% of the requested time fails with "race ended by itself".
- **Combined runs.** `--soak` adds the lane after Gates 0-5 in a normal gate run. `--soak-only` runs it alone, without the replay fixtures or a baseline file.
- **`--game-root`.** Sets `GT5P_ROOT` for the 01.04 scenes when the checkout has no `input\` folder, as in a worktree.
- **Host check.** A scene is not started below 8 GB free commit or 15 GiB free disk on the output drive. It is reported as failed instead.
- **Race start.** The race starts at the first race-clock run that advances steadily for at least 600 frames and 5 s, at its first second of motion. Boot values, the still grid and Monza's countdown run (about 5 s, then a reset) are skipped. Present gaps are also checked over the 30 s before the start, so a stall on the grid counts.
- **Stall dumps.** A present gap of `--soak-stall-dump-ms` (1000; 0 off) writes a stall dump with the main thread's callers to the game's `.err` log in `scratch\pv` (`stall_dump_log` in the report). Dumps below the hang limit are evidence only.
- **Windows.** The early window starts one window after the race starts, to allow for warm-up. The late window is the race's last window. Each window is 300 s (`--soak-window-s`), or a quarter of the race when the race is shorter than 20 minutes.

| Fails on | Rule (default) |
|---|---|
| Crash | `[GT5P] EXCEPTION` in the log, the game exiting early, or a race shorter than 95% of the requested time |
| Hang | A `[stall] no present` report, or a present gap above `--soak-max-gap-ms` (2000) |
| Not 1x | Race clock / wall below `--soak-min-clock` (0.97) or above its mirror (1.03). Measured from the early window to the end; lap resets are skipped. |
| Frame-time growth | Late median frame interval above early × 1.10, or late p99 above both early × 1.10 and early + 2 ms (`--soak-max-growth-pct`) |
| Input-lag growth | Present queue (frames presented minus frames DXGI reports displayed) more than `--soak-max-queue-growth` (1.0) frames above the early window. Walker active + replay work per draw also fails if it rises above both early × 1.10 and early + 0.5 µs. Per frame it follows the number of cars near the camera (6.6-11.2 ms/frame through one Monza race with no trend), so per draw is the comparison. |
| Memory growth | Working set (sampled once a minute) grows by more than `--soak-max-ws-growth-mb` (768 MB) after the first window |
| Telemetry | Any `dxgi_hr != 0` frame |

The present queue is a proxy for latency. It counts frames held between the game and the display. It does not measure input-to-photon time, and with `RSX_PRESENT_SYNC=0` (as in Gate 4) it measures the swap chain's backlog only.

Results go to `last_soak_report.json` (`--soak-only`) or the `soak` key of `last_gate_report.json`. Each scene records its early, late and overall windows, the longest gap, the working-set samples and the failure reasons. The frame CSV stays in the output folder. Only the last window shot is kept in `scratch\pv`.

## Baseline Hygiene & Instrumentation Band

- The stored baseline in [`config/release-gate-baseline.json`](../config/release-gate-baseline.json) **must** come from a clean build with no compiled-in diagnostics (`GT5P_W4_PUB_SHADOW`, `GT5P_CHAIN_REC`, `GT5P_SPINOBS_BUILD`, `GT5P_WALKACCT_BUILD`, `GT5P_CWAKE_BUILD`, `GT5P_JOBWAIT_HOOK` all undefined) and no runtime profiler flags (`SPURS_LANE_CYC`, `RSX_STEP_I`, `RSX_DRAWPROF`, `RSX_REPLAYPROF`, `GT5P_PRESENT_PROF` all off).
- Gate 4 enables only `RSX_FRAME_CSV` + `RSX_GPU_TIME=1` (already default ON) to collect per-frame telemetry.
- Note on `monza_104` variance: crowded Monza has ~`1.4–1.8 FPS` per-run standard deviation (~`3.5–4%`). Always use `n>=3` (and interleaved `--baseline-exe` when testing a candidate change) rather than single-run `n=1` checks across sessions.

## Shipping Flag Defaults & Env-Var Kill Switches

Every optimization flag retains its runtime environment-variable kill switch:

| Flag | Default | Kill Switch / Override | Scope |
|---|---|---|---|
| `RSX_PREPASS_KEYFIX` | **ON** (`1`) | `RSX_PREPASS_KEYFIX=0` | Front A1: prepass PSO key fix |
| `RSX_PREPASS_NOPSO` | **ON** (`1`) | `RSX_PREPASS_NOPSO=0` | Front A2: skip redundant PSO creation in prepass |
| `RSX_PSO_LAST_FAST` | **ON** (`1`) | `RSX_PSO_LAST_FAST=0` | Front A3: fast last-PSO lookup |
| `RSX_FPLK_CONTENT` | **ON** (`1`) | `RSX_FPLK_CONTENT=0` | Front A3: content-based `fplk` env filtering |
| `RSX_SRV_FAST` | **ON** (`1`) | `RSX_SRV_FAST=0` | Front A4: fast SRV binding path |
| `RSX_IX_FAST` | **ON** (`1` desktop; `0` on `<=4` logical CPUs) | `RSX_IX_FAST=0` / `=1` | SSE4.1 BE index decode + WC store fusion |
| `RSX_VCB_WB` | **ON** (`1` desktop; `0` on `<=4` logical CPUs) | `RSX_VCB_WB=0` / `=1` | WB-local vertex constant bank prep |
| `GCM_WALK_2D_FAST` | **ON** (`1`) | `GCM_WALK_2D_FAST=0` | Walker NV3062/NV308A inline-transfer fast path inside `GCM_WALK_FAST`/`GCM_FIFO_BURST` |
| `GT5P_W6_SPLIT` | **ON** (`1` -> 2 lanes; `2..4` explicit) | `GT5P_W6_SPLIT=0` | Bounded unpruned W6 (`wid=6`) multi-core split + host-avoid affinity (`present`, `present-replay`, lanes off guest PPU CPUs when `>4` CPUs) |
| `RSX_WARMUP_BG_FAST` | **ON** (`1`) | `RSX_WARMUP_BG_FAST=0` | Parallel low-priority background menu PSO warmup (`RSX_WARMUP_BG_THREADS` override, yields to live demand builds) + SSE4.1 `off_rt_get_impl` pixel init |
| `PT5_RPCS3_HEADLESS_TEARDOWN_FIX` | **ON** (`1`) | `PT5_RPCS3_HEADLESS_TEARDOWN_FIX=0` | Launcher (`tourline5.exe`): accept headless RPCS3 `0xC0000409` teardown with empty stderr when `installed=1` and fresh `log/RPCS3.log` confirms `GUI: Successfully installed ... title_id=BCUS98114` (`#103`) |
| `SPU_MFC_FAST` | **OFF** (`0`) — *parked, re-test at 0.8.0* | `SPU_MFC_FAST=1`, `SPU_MFC_FAST_GET=0`, `SPU_MFC_FAST_PUT=0`, `SPU_MFC_FAST_TAG=0` | B0: W6-only host MFC fast path |

## Shader cache after shader changes

Gate 4 copies its stored shader cache (2.11: `D:\pt5-replay\s6\v211_shadercache`) into the output folder. When a release changes generated shader source (the decompiler, the HLSL generator, or a default that changes the text), that cache is cold for the changed programs and the first runs compile in the background, which reads as an FPS loss. Before Gate 4, warm the candidate on a copy of the stored cache (or compare interleaved against the previous release on one cache) and report which.

## Accepted Waivers

- **v0.5.0 — Gate 4 `monza_211` (`45.64` vs `47.99 FPS`, `-4.88%`):** Accepted by Mathew as the same cold shader cache as v0.4.2: the gate's stored 2.11 cache still predates 0.4.2's colour clamp. Gate runs rose `42.57, 45.48, 48.87`. On the cache those runs warmed, alternating `n=3`: 0.5.0 `49.45, 53.31, 52.25` (mean `51.67`) against 0.4.2 `51.42, 52.04, 51.77` (mean `51.74`). Gates 0–3, `monza_104` (`+5.73%`) and `solo_tt_104` (`+0.11%`) passed. Evidence: `D:\pt5-release\gates_050` (`ab211.log`). Refresh the stored 2.11 cache before the next release.
- **v0.4.2 — Gate 4 `monza_211` (`43.35` vs `47.99 FPS`, `-9.67%`):** Accepted by Mathew as a cold shader cache. The #93 colour clamp changes the source of every fragment program that reads COL0/COL1, so 0.4.2 recompiles those programs, while the gate's stored 2.11 cache was warmed by 0.4.1. The gate runs rose `40.3, 42.2, 47.6`; two interleaved batches, each starting from a fresh copy of the stored cache, rose the same way (`43.0 ... 52.6` and `43.2, 45.0, 49.4, 52.5`) with draws per frame unchanged (~1,930). On the warmed cache, alternating `n=3`: 0.4.2 `52.7, 52.3, 52.0` (mean `52.37`) against 0.4.1 `53.0, 52.3, 50.3` (mean `51.87`). `RSX_ZPASS_QUERY=0` (#113) made no consistent difference. Gates 0–3, `monza_104` (`-1.34%`) and `solo_tt_104` (`+0.11%`) passed. Evidence: `D:\pt5-release\gates_042`, `D:\pt5-release\ab_042_211`.
- **v0.3.7 — Gate 4 `monza_104` (`41.96` vs `43.51 FPS`, `-3.56%`):** Accepted by Mathew as host/thermal drift. Both the `n=5` baseline (`44.42, 44.26, 43.06, 42.42, 43.40`, mean `43.51 FPS`, `gpu_ms 4.87 ms`) and the immediately following Gate 4 check (`42.78, 40.87, 42.24`, mean `41.96 FPS`, `gpu_ms 5.17 ms`) ran the identical `build/gt5.exe` binary back-to-back over ~21 continuous minutes (`0` disjoint). Gates 1–3, `solo_tt_104` (`59.68` vs `59.88`, `-0.33%`), and `monza_211` (`45.96` vs `45.69`, `+0.58%`) all passed.
- **v0.3.7 — Known regression (accepted), `rome_city` walker CPU (`59.33 → 57.64 FPS`, `-2.86%`, 95% CI `[-3.68%, -2.04%]`):** Clean `n=5` alternating interleaved re-test (`v0.3.6` vs `0.3.7`, 30 s cooldown) showed about `+1.15 ms/frame` walker CPU on `0.3.7` (also `~+1.0 ms` on `eiger_weather`, where FPS stayed flat at `59.58 → 59.35`, `-0.37%`). Not thermal drift; root cause not yet bisected; accepted by Mathew for `0.3.7` to be investigated for the next release. The single `333.6 ms` Eiger hitch (`walker_wait_main 322.85 ms` on frame `5610`) did not reproduce in the `n=5` re-test (`0` frames `>100 ms` on either arm).

