# Project Tourline 5 — v0.3.7 Release Notes (2026-12-07)

## Highlights

- **Front A renderer fast paths enabled by default (`fa0fe1e`):**
  - Prepass PSO key fix (`RSX_PREPASS_KEYFIX=0` to disable)
  - Skip redundant PSO creation in prepass (`RSX_PREPASS_NOPSO=0` to disable)
  - Fast last-PSO lookup and content-based `fplk` env filtering (`RSX_PSO_LAST_FAST=0`, `RSX_FPLK_CONTENT=0`)
  - Fast SRV binding (`RSX_SRV_FAST=0` to disable)
  - Verified bit-exact on the offline Monza replay digest (`0x97FC2E5D8F8F2BC4`) and `600/600` per-frame backbuffer hashes (`0x883481B649F0CC9D`).
- **RecompLauncher integration (`1523d7b`):** adds RecompLauncher save management, disc identity metadata (`launcher/recomplauncher.json`), and mod folder support (`docs/recomplauncher.md`).
- **Per-release acceptance gate (`scripts/test/release_gate.py`):** single-command verification covering offline replay digest, 600-frame backbuffer hash, B0 golden test, and a 3-scene live performance suite (`docs/release-gate.md`).
- **Offline replay benchmark fix (`scripts/bench/rsx_replay_bench.cpp`):** uses 64-bit `_fseeki64`/`_ftelli64` so `>2 GiB` captures (such as the 3.55 GB 600-frame Monza capture) load cleanly.
- **W6 host MFC fast path (`SPU_MFC_FAST`, default OFF):** present for opt-in testing (`SPU_MFC_FAST=1`, with per-op kill switches `_GET=0`, `_PUT=0`, `_TAG=0`), parked for re-test at 0.8.0 after failing the flip-ON CI and `walker_active p99.9` criteria.

---

## Verification Summary

### Release Gate (`scripts/test/release_gate.py`)
- **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
- **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`cum_hash = 0x883481B649F0CC9D`, `sha256 = 630752f8fe4d7e1a...`) — **PASS**
- **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Gate 4 (3-scene perf suite vs `n=5` clean baseline):**
  - `solo_tt_104`: `59.68` vs `59.88 FPS` (`-0.33%`, `0` disjoint) — **PASS**
  - `monza_211`: `45.96` vs `45.69 FPS` (`+0.58%`, `0` disjoint) — **PASS**
  - `monza_104` (**accepted waiver**): `41.96` vs `43.51 FPS` (`-3.56%`, `0` disjoint). Accepted as host/thermal drift: both the `n=5` baseline (`44.42, 44.26, 43.06, 42.42, 43.40`, `gpu_ms 4.87 ms`) and the immediately following gate run (`42.78, 40.87, 42.24`, `gpu_ms 5.17 ms`) executed the identical `build/gt5.exe` binary back-to-back over ~21 continuous minutes.

### Other-Track Interleaved A/B (`v0.3.6` vs `0.3.7`, `n=3` per arm, VSync OFF)
All 4 non-Monza tracks passed (CI-aware, `0` crashes, `0` hangs, `0` disjoint, no new visual faults):

| Track | `v0.3.6` FPS | `0.3.7` FPS | Delta (95% CI) | `>33.4 ms` (A → B) | `QPC >25 ms` (A → B) | Status |
|---|---:|---:|---|---:|---:|---|
| Rome (City, Tab 2 Track 0) | 58.25 | 55.57 | -4.61% `[-16.49%, +7.28%]` | 1.7 → 1.7 | 14.7 → 8.3 | PASS |
| High Speed Ring (Tab 0 Track 0) | 59.87 | 59.89 | +0.03% `[-0.31%, +0.37%]` | 1.0 → 0.0 | 1.3 → 0.3 | PASS |
| Eiger Nordwand Weather (Tab 0 Track 6) | 59.13 | 53.96* | -8.75% `[-35.13%, +17.62%]` | 1.0 → 7.3 | 3.7 → 17.0 | PASS |
| World Circuits Long (Tab 1 Track 5) | 59.94 | 59.66 | -0.47% `[-1.73%, +0.78%]` | 0.0 → 1.0 | 0.3 → 2.3 | PASS |

*\*Eiger `B-2` had a single 333.6 ms host hitch (`47.29 FPS`); `B-3` matched `A-3` (`59.13` vs `59.08 FPS`, `0` frames `>33.4 ms`).*

### Known Regression (Accepted)
- **`rome_city` walker CPU regression (accepted for 0.3.7):** A clean `n=5` alternating `AB/BA` interleaved re-test (`v0.3.6` vs `0.3.7`, 30 s cooldown, GPU `40–46 °C`) measured `59.33 → 57.64 FPS` (`-2.86%`, 95% CI `[-3.68%, -2.04%]`), caused by about `+1.15 ms/frame` walker CPU on `0.3.7` (`wk 9.50 → 10.65 ms`, `cpu 9.30 → 10.54 ms`). The same `~+1.0 ms` walker increase also appeared on `eiger_weather` (`wk 8.41 → 9.43 ms`), where FPS stayed flat (`59.58 → 59.35 FPS`, `-0.37%`, 95% CI `[-1.76%, +1.02%]`). This is not thermal drift; root cause is not yet bisected; accepted by Mathew for `0.3.7` and scheduled for investigation in the next release.
- **Eiger `333.6 ms` hitch:** The single `333.6 ms` hitch observed on `eiger_weather` `B-2` (`walker_wait_main 322.85 ms` on frame `5610`, `pso = 0`) did not reproduce in the `n=5` re-test (`0` frames `>100 ms` on either arm; max `22.7–26.0 ms` on `0.3.7`, `23.4–37.1 ms` on `v0.3.6`).

### 30-Minute Crowded-Race Soak (Monza 01.04, Front A ON, Shipping Defaults)
- **Result:** **PASS** — `0` crashes, `0` hangs, `107,003` presented frames over 30 minutes.
- **5-minute FPS buckets:** `59.65 → 59.72 → 59.37 → 59.63 → 59.32 → 58.99 FPS` (steady, no sustained decline).
- **Memory:** Start (`t=3.0m` race entry) `WS 3,163.2 MB` / `Private 3,884.6 MB` (`t=4.0m` settled `WS 3,663.0 MB` / `Private 3,896.1 MB`) → End (`t=36.2m`) `WS 3,633.9 MB` / `Private 4,026.3 MB`.
