# Project Tourline 5 — v0.3.8 Release Notes (2026-12-07)

## Highlights

- **RSX command-walker regression fixed (`d8c7e0b`):**
  - Compiled out the Step I (`g_s2b_stepi_on`) and replay-capture (`g_rsx_rcap_active`) hot-loop diagnostic hooks from release builds behind `#ifdef RSX_STEP_I_BUILD` and `#ifdef RSX_REPLAY_CAP_BUILD` (default OFF).
  - Rebuilt both `BCUS98114-v104` and `BCUS98114-v211` engines with fresh PGO profiles (`0` stale/hash-mismatch functions), eliminating the PGO profile invalidation that caused the `v0.3.7` walker CPU regression (`+0.50 ms` shipped / `+1.15 ms` dev) and restoring `rome_city` to `v0.3.6` speed or better.
- **Photo Mode capture & scaling fixed (#106, `790c76b`):**
  - Reads back the rendered display buffer and preserves the photo viewport at lower render resolutions (including 720p), fixing black and stretched captures so saved photos (`1620x1080`) and thumbnails (`216x216`) are full-size and unstretched.
- **Photo Mode cold-shader-cache tint fixed (#106, `583f05b`):**
  - Uses the bounded offscreen PSO wait for the one-shot FP16 Photo Travel accumulation initializer draw even when the photo target exceeds the window, fixing green/magenta channel tinting caused by stale VRAM NaNs on a cold shader cache.

## Known Open Items

- Photo Mode camera shake is native PS3 game behaviour.
- Occasional capture streaks reported in #106 have not reproduced in testing.

---

## Verification Summary

- **PGO fit:** `0` stale/hash-mismatch functions on both `BCUS98114-v104` and `BCUS98114-v211` clean release builds.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`cum_hash = 0x883481B649F0CC9D`, `sha256 = 630752f8fe4d7e1a...`) — **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Photo Mode 720p cold-cache check (`BCUS98114-v104`):** Full-size unstretched `1620x1080` photo and `216x216` thumbnail with clean colors and `0` `CMD_CHECK` / `PSO FAIL` errors.
