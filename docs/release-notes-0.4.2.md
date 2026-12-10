# Project Tourline 5 — v0.4.2 Release Notes (2026-12-10)

## Highlights

- **Dealer car reflections (#93):**
  - Mirror-like paint on standard cars is fixed. The cube map behind the reflections was 2-4 times too bright because compiled shaders used the studio lights' vertex colour (up to 30-40) unclamped; the PS3 and RPCS3 clamp it to 0-1 (`RSX_FP_COLOR_CLAMP=0` rollback). The Viper GTS '99 and Speedster Turbo '00 now match RPCS3 and the reporter's console references.
  - Cube maps sample trilinear instead of 16x anisotropic (`RSX_CUBE_ANISO=1` rollback).
  - Standard cars no longer show rainbow noise or stay black until a pop-in. Both were stale render targets left by the previous car (`RSX_RT_WB_NEWER=0`, `RSX_RT_ALIAS_GUEST=0` rollbacks).
- **Sun glare (#113):** GT5's glare now uses real GPU occlusion counts instead of a fixed "fully visible" answer, so the sky is no longer blown out when the sun is covered (`RSX_ZPASS_QUERY=0` rollback).
- **Split-screen DLSS (#107):** both 2P Battle halves now match; DLSS is bypassed for split targets (`RSX_DLSS_SPLIT_GUARD=0` rollback).
- **Unlock event rules (#104):** F1 > PATCHES > Unlock event rules (off by default) lets you change driving options an event forces, such as ASM in the NASCAR events. Checked on 2.11.
- **Smaller debug reports (#110):** the F3 report's screenshot is downscaled to 1280x720, so 4K reports fit GitHub's 25 MB limit.
- **`cellVideoOutGetDeviceInfo` (#109):** reports the device as ready, with a 59.94 Hz refresh rate.

## Pre-build checks

- 01.04 races on a 0.4.2 runtime test engine (0.4.1 objects plus the six changed runtime files), against the shipped 0.4.1 engine:
  - High Speed Ring: 59.9 FPS on both, the same frames apart from random opponent colours, 0 `CMD_CHECK`, 0 `PSO FAIL`.
  - Eiger Nordwand in rain: 59.5 against 59.6 FPS, the same frames, 0 `CMD_CHECK`, 0 `PSO FAIL`.
- 01.04 dealers and Unlock event rules on 01.04 have not been run.

## After updating

The vertex colour clamp (#93) changes the source of every fragment shader that reads vertex colour, so those shaders compile again the first time they are drawn. The rest of an existing shader cache is reused; nothing needs clearing. Expect a few races with background compiling and some late frames, then the usual frame rate. Old entries for the replaced shaders are never used again; the learned preparation recipes drop them after 14 days unused.

---

## Verification Summary

- **Build:** clean lift and fresh profile-guided builds of both engines from `0aadd51` (01.04 trained on High Speed Ring, Rome and Monza; 2.11 also on the car list).
- **PGO fit (Gate 0):** `0` stale/hash-mismatch functions on both `BCUS98114-v104` (`1,068` unexercised) and `BCUS98114-v211` (`523` unexercised).
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.4.1) — **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, `n=3`, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `48.63` | `49.30` | `-1.34%` | `16.30 / 41.43` | `1.22` | `44.72` | `4.65` | `77.0` | **PASS** |
| `solo_tt_104` | `59.95` | `59.88` | `+0.11%` | `4.45 / 6.35` | `0.00` | `6.32` | `5.57` | `0.0` | **PASS** |
| `monza_211` | `43.35` | `47.99` | `-9.67%` | `13.73 / 36.18` | `6.14` | `70.62` | `5.29` | `103.7` | **WAIVED** |

- **`monza_211` waiver (accepted by Mathew): cold shader cache, not a regression.** The gate's stored 2.11 cache was warmed by 0.4.1 and the shaders #93 changes compile during the runs (gate runs `40.3, 42.2, 47.6`). On the warmed cache, alternating 0.4.2/0.4.1 `n=3`: **`52.37` vs `51.87 FPS`** (0.4.2 `52.7, 52.3, 52.0`; 0.4.1 `53.0, 52.3, 50.3`), with the same draws per frame. Turning off the #113 occlusion queries made no consistent difference. See `docs/release-gate.md`.
- **Unified Player ZIP:** `project-tourline-5-v0.4.2-windows-x64.zip` (`134` files, no game data, SHA-256 `5075e87125f1577048689374b90d9343be3d5c910673a80aff08dd6fc5a717a2`).
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP 1/60, `gt5.exe` 1/68 and `gt5_211.exe` 1/66 (Webroot `W32.Malware.gen`); `tourline5.exe` 2/70 (APEX `Malicious`, Trapmine `suspicious.low.ml.score`); every other file 0. The same single-engine heuristics as 0.3.3 and 0.3.4.
