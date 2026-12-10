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
| **4** | 3-scene live perf suite | Interleaved `n>=3` per arm (with `--baseline-exe`) or `n>=3` vs stored clean baseline on: `monza_104` (01.04 crowded Monza SLS Car 37, `2–12 s`), `solo_tt_104` (01.04 High Speed Ring solo Time Trial, `2–12 s`), `monza_211` (2.11 crowded Monza, `2–12 s`) | Fails on any run error, `disjoint > 0`, or FPS drop `> 3.0%` vs reference |

### Reported Metrics (per scene)
For every scene, Gate 4 prints and saves (`D:\pt5-replay\r_gate\last_gate_report.json`):
- `FPS` (mean & per-run, vs reference & delta %)
- `walker_active_ms` (`mean` and `p99.9`)
- `walker_wait_spu_ms` (`mean` and `p99.9`)
- `replay_work_ms` (`mean` and `p99.9`)
- `gpu_ms` (`mean`)
- `QPC >25 ms` (per-run mean and total)
- `dropped` (DXGI `PresentCount` delta) and `disjoint` (`dxgi_hr != 0`)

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

- **v0.4.2 — Gate 4 `monza_211` (`43.35` vs `47.99 FPS`, `-9.67%`):** Accepted by Mathew as a cold shader cache. The #93 colour clamp changes the source of every fragment program that reads COL0/COL1, so 0.4.2 recompiles those programs, while the gate's stored 2.11 cache was warmed by 0.4.1. The gate runs rose `40.3, 42.2, 47.6`; two interleaved batches, each starting from a fresh copy of the stored cache, rose the same way (`43.0 ... 52.6` and `43.2, 45.0, 49.4, 52.5`) with draws per frame unchanged (~1,930). On the warmed cache, alternating `n=3`: 0.4.2 `52.7, 52.3, 52.0` (mean `52.37`) against 0.4.1 `53.0, 52.3, 50.3` (mean `51.87`). `RSX_ZPASS_QUERY=0` (#113) made no consistent difference. Gates 0–3, `monza_104` (`-1.34%`) and `solo_tt_104` (`+0.11%`) passed. Evidence: `D:\pt5-release\gates_042`, `D:\pt5-release\ab_042_211`.
- **v0.3.7 — Gate 4 `monza_104` (`41.96` vs `43.51 FPS`, `-3.56%`):** Accepted by Mathew as host/thermal drift. Both the `n=5` baseline (`44.42, 44.26, 43.06, 42.42, 43.40`, mean `43.51 FPS`, `gpu_ms 4.87 ms`) and the immediately following Gate 4 check (`42.78, 40.87, 42.24`, mean `41.96 FPS`, `gpu_ms 5.17 ms`) ran the identical `build/gt5.exe` binary back-to-back over ~21 continuous minutes (`0` disjoint). Gates 1–3, `solo_tt_104` (`59.68` vs `59.88`, `-0.33%`), and `monza_211` (`45.96` vs `45.69`, `+0.58%`) all passed.
- **v0.3.7 — Known regression (accepted), `rome_city` walker CPU (`59.33 → 57.64 FPS`, `-2.86%`, 95% CI `[-3.68%, -2.04%]`):** Clean `n=5` alternating interleaved re-test (`v0.3.6` vs `0.3.7`, 30 s cooldown) showed about `+1.15 ms/frame` walker CPU on `0.3.7` (also `~+1.0 ms` on `eiger_weather`, where FPS stayed flat at `59.58 → 59.35`, `-0.37%`). Not thermal drift; root cause not yet bisected; accepted by Mathew for `0.3.7` to be investigated for the next release. The single `333.6 ms` Eiger hitch (`walker_wait_main 322.85 ms` on frame `5610`) did not reproduce in the `n=5` re-test (`0` frames `>100 ms` on either arm).

