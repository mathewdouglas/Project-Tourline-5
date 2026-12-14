# Project Tourline 5 — v0.6.1 Release Notes (2026-12-14)

Feature and performance update for both **01.04** and **2.11**: render-only **Unlock FPS** during races (keeping menus at native speed and race clocks at 1x real time), a **GT5-styled in-game FPS & telemetry indicator**, SPU SIMD / hot-loop V2 fusion and AVX2 index-decode gains, plus opt-in scene-pipeline prototypes.

## Highlights

- **Render-only Unlock FPS (`01.04` & `02.11`, `F1 > PATCHES > Unlock FPS`):** Extends `Unlock FPS` to both `01.04` and `02.11` using render-only VBlank wait overrides and scene-`dt` scaling, gated to races only so menus (Top Menu, GT Life, Arcade, Track Selection, Car Selection, Dealership, Showroom) stay at native 30/60 Hz with normal animation speeds and zero UI flicker while races unlock freely at `1.000x` real time. Pair with **Vsync Off** or **VRR**. Default off, applies live (`GT5_PATCH_UNLOCK_FPS=2` forces all screens for diagnostics).
- **GT5-styled FPS & telemetry indicator (`F1 > VIDEO > FPS indicator`):** Translucent dark-glass top-left HUD bar styled after GT5's telemetry strip (`[video] fps_indicator = "off" | "fps" | "full"`, `GT5P_FPS_INDICATOR`, default `off`, applies live):
  - **FPS only:** compact readout showing game FPS with a GT5 health-tinted accent stripe.
  - **FPS + stats:** game FPS, frame time (`ms`), live Frame Generation FPS (`2x`/`3x`/`4x` when DLSS FG is active, or `OFF`), and total process CPU usage (cores used and `%` of logical CPUs).
  - Runs on a lightweight click-through layered window at 4 Hz with zero per-frame work when off.
- **SPU SIMD helpers, AVX2 index decode & SPU hot-loop V2 fusion (`01.04` & `02.11`):** Adds SPU SIMD helper fast paths, AVX2 index decoding in the renderer, and V2 basic-block/self-loop fusion across hot SPU loops, further cutting frame-time spikes on crowded Monza (`monza_104` `QPC>25` `9.3 -> 6.3`, `monza_211` `54.55 -> 55.15 FPS` and `QPC>25` `38.0 -> 29.7`).
- **Opt-in scene-pipeline & 2.11 event-wait prototypes:** Adds experimental default-off switches (`RSX_PREP_DELTA=1..4`, `RSX_MATERIAL=1..4`, `RSX_SCENE_LIST=1..4`, `PS3_USLEEP_SYNCWAIT=3/4`) and `scripts/dev_bench.py` for ongoing CPU optimization work (`docs/scene-pipeline.md`). All four remain opt-in / default off for 0.6.1.

---

## Verification Summary

- **Build:** Clean lift and fresh profile-guided builds of both engines from `8641397` (01.04 and 2.11).
- **PGO fit (Gate 0):** `0` `hash_mismatch` and `0` `hot_stale` functions on both `BCUS98114-v104` and `BCUS98114-v211` (`1,208` unexercised) — **PASS**.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.5.1/0.6.0) — **PASS**
  - **Gate 3 (B0 MFC golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, shipping defaults, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `59.32` | `49.30` | `+20.33%` | `7.20 / 20.34` | `2.74` | `43.49` | `3.96` | `6.3` | **PASS** |
| `solo_tt_104` | `59.95` | `59.88` | `+0.12%` | `3.12 / 4.97` | `0.03` | `6.94` | `5.55` | `0.0` | **PASS** |
| `monza_211` | `55.15` | `47.99` | `+14.94%` | `6.86 / 21.12` | `6.59` | `40.29` | `4.38` | `29.7` | **PASS** |

- **Live FPS HUD check:** Verified `GT5P_FPS_INDICATOR=2` on `01.04` (`gt5p_fpshud` `395 × 30` at top-left, crisp rendering, `0` errors).
- **Unified Player ZIP:** `project-tourline-5-v0.6.1-windows-x64.zip` (`134` files, `228,146,592` bytes, no game data, SHA-256 `5ef63f68f7ef037d47ea9cf52a01d3bde50543f14df8d2b9b67543b9f96b11ca`).
- **Windows Defender:** `0` threats in the ZIP or its extracted contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/64`, `gt5.exe` `1/67`, and `gt5_211.exe` `1/56` (Webroot `W32.Malware.gen`, same single-engine heuristic as 0.4.2–0.6.0); `tourline5.exe` `2/69` (APEX `Malicious`, Microsoft `Trojan:Win32/Wacatac.C!ml` — unsigned launcher ML false positive, cleared by local Windows Defender); all 12 DLLs `0`.
