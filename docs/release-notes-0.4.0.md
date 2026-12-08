# Project Tourline 5 — v0.4.0 Release Notes (2026-12-09)

## Highlights

### Performance & Smoothness
- **Main CPU walker 2D inline-transfer fast path (`GCM_WALK_2D_FAST`, `08186f8`):**
  - Fast-paths NV3062 surface setups and NV308A inline-transfer bursts with single-resolution batched copies (100% guest-memory bit-exact; `GCM_WALK_2D_FAST=0` rollback).
  - Cuts `walker_active_ms` by `0.41–0.60 ms/frame` across 12/12 matched pairs (`+1.61%` Monza 01.04, `+2.18%` Eiger, `+4.29%` Monza 2.11).
- **W6 multi-core split with PPU CPU isolation (`GT5P_W6_SPLIT`, `18a7e2e`):**
  - Bounded 2-lane `wid=6` execution paired with host-avoid PPU affinity (`GT5P_W6_SPLIT=0` rollback, automatic `<=4`-CPU guard).
  - Wins 4/4 scenes on both FPS and race-clock ratio (`+7.46%` Monza 01.04, `+2.84%` Rome, `+1.36%` Monza 2.11; Monza 01.04 `>25 ms` frames `-33%`).
- **Parallel background menu PSO warmup & SSE4.1 RT init (`RSX_WARMUP_BG_FAST`, `6ad358f`):**
  - Cuts background menu PSO warmup from `~16–27 s` to `~1.5 s` (`6,359` recipes) and cuts Kyoto first-appearance `record_ms` max by `82%` (`54.07 -> 9.73 ms`, `0` frames `>100 ms`).

### New Features (Both 01.04 and 02.11)
- **Live LOD & Shadow/Pass Controls (`F1 > DETAIL`, `0026b2f`):**
  - Game-side PPU hooks (zero overhead at defaults) persisted under `[detail]` in `gt5p_settings.toml`:
  - `Car detail` (`10–400%`), `Track detail` (`10–400%`), `Simplest models` (`Off/On`), `Cars in shadows` (`On/Off`), `Cars in reflections` (`On/Off`), `Shadow distance` (`10–100%`), and `Shadow cascades` (`Auto / 0..4`).
- **Cockpit Field of View (`F1 > GAME`, `fa03938`):**
  - Live vertical cockpit FOV control with **Absolute** (`35°–90°` vertical, 16:9 horizontal angle shown) and **Relative** (`-10°` to `+40°` offset from each car's native FOV) modes.
- **Garage Save Repair (`F1 > System > Repair garage save`, #64, #73, #98, #105, `2d629ac`):**
  - Repairs corrupted/incomplete `T_GARAGE` entries in `GT5.0` that triggered `ADHOC(nil object cannot be used as HObject.) global_status/Garage2.ad:75` crashes, saving an automatic backup before rewriting.

### Fixes
- **2.11 update failure in GUI launcher (#103, `444431b`):** Accepts verified headless RPCS3 `0xC0000409` teardown when `installed=1` and fresh `RPCS3.log` confirms successful `BCUS98114` installation (`PT5_RPCS3_HEADLESS_TEARDOWN_FIX=0` rollback).
- **HDR cockpit raindrop blowout (#111, `cc71cf6`):** Doubled `WB_SLOT` (`16384 -> 32768`) so `64x64` spherical environment map readbacks are no longer silently dropped under `RSX_HIGH_PRECISION=1`.
- **Washed-out dark maroon/chrome car reflections on wet tracks (#112, `75a4b74`):** Suppressed `SET_SHADER_PACKER` linear-to-sRGB write encode on float render targets (`RSX_FLOAT_SRGB_WR=1` rollback).
- **v0.3.8 fixes included (`5adb417`):** Photo Mode display readback, capture scaling, and cold-cache FP16 accumulation wait (#106).

---

## Verification Summary

- **PGO fit (Gate 0):** `0` stale/hash-mismatch functions (`0` hot stale) on both `BCUS98114-v104` (`1,065` unexercised) and `BCUS98114-v211` (`523` unexercised) clean release builds.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`) — **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `50.91` | `49.30` | `+3.29%` | `15.82 / 30.57` | `0.88` | `51.50` | `4.13` | `49.3` | **PASS** |
| `solo_tt_104` | `59.94` | `59.88` | `+0.11%` | `4.47 / 7.25` | `0.00` | `5.67` | `5.01` | `0.0` | **PASS** |
| `monza_211` | `51.47` | `47.99` | `+7.25%` | `13.02 / 21.11` | `3.67` | `41.38` | `4.07` | `27.0` | **PASS** |

- **Unified Player ZIP:** `project-tourline-5-v0.4.0-windows-x64.zip` (`134` files, no game data, SHA-256 `efb06fdd2ae6048db34f855dda0850448fb41288f9b30a53c81e0b82ea524c16`).
