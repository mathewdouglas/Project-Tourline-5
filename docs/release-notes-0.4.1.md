# Project Tourline 5 — v0.4.1 Release Notes (2026-12-09)

## Highlights

- **Low-core simulation pacing fix (`GT5P_SIM_PRIO_BOOST`, `61bdef4`):**
  - Keeps `GT5P_FEW_CPUS` intact on 4-thread CPUs (preserving the opening-movie cold-boot fix) while temporarily boosting GT5's simulation thread (`9qstY`) to `THREAD_PRIORITY_HIGHEST` during catch-up ticks (`dvbl > flip_interval()`), restoring after 180 on-cadence vblanks (`GT5P_SIM_PRIO_BOOST=0` rollback).
  - Lifts 4-core/4-thread (`GT5P_CPU_MASK=55`) crowded Monza real-time pace from `0.7245x` to **`0.9898x`** (`0.7243x -> 0.9927x` with 30 FPS cap; `4c/8t` holds `0.9985x`; HSR solo & Arcade race at 30 FPS hold `0.9990x`).
- **Low-core regression gate lanes (`scripts/test/release_gate.py --low-core`, `61bdef4`, `2b7fda5`):**
  - Added automated `4c/8t`, `4c/4t` cold-boot-to-race, and `4c/4t` + 30 FPS cap (`RSX_PRESENT_SYNC=1`) lanes.
- **Launcher frame-cap sync (`f376b90`):**
  - Exposed **Video → Frame Cap** (`60 fps` / `30 fps`) in `launcher/recomplauncher.json`, reading and writing the same `performance.frame_cap` key in `gt5p_settings.toml` as `F1 > SYSTEM > Frame cap`.
- **Documentation & Roadmap (`3c4d976`):**
  - Updated `README.md` with current requirements, setup, and F1 settings (live LOD/shadow, cockpit FOV, frame cap, garage save repair) and rewrote `ROADMAP.md` for the `0.4.x` to `1.0.0` plan.
- **Cache warm-up & RAM/paging measurements (`notes/0.4.1-cache-ram.md`, `c0efce8`, `2b7fda5`):**
  - Second-launch warm-up CPU share measured at `16.17%` (`+785.7 MiB` resident, `3.51 GiB` post-warmup; verified no paging under kernel-bound 16 GB / 12 GB Job Object commit caps), pulling free-after-warm-up / low-RAM sizing into `0.5.0`.

---

## Verification Summary

- **PGO fit (Gate 0):** `0` stale/hash-mismatch functions (`0` hot stale) on both `BCUS98114-v104` (`1,065` unexercised) and `BCUS98114-v211` clean release builds.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`) — **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, `n=3`, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `50.65` | `49.30` | `+2.74%` | `15.63 / 31.26` | `1.14` | `41.61` | `3.94` | `59.0` | **PASS** |
| `solo_tt_104` | `59.95` | `59.88` | `+0.12%` | `4.55 / 6.96` | `0.00` | `7.53` | `4.96` | `0.0` | **PASS** |
| `monza_211` | `49.74` | `47.99` | `+3.65%` | `13.46 / 22.20` | `3.87` | `43.78` | `4.12` | `44.7` | **PASS** |

- **Unified Player ZIP:** `project-tourline-5-v0.4.1-windows-x64.zip` (`134` files, no game data, SHA-256 `00ca3ffe4945e900e9b98f33c57756c93a94885482dbb77941d928c2ca0a0efc`).
