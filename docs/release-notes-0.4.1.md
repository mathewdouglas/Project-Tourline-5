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

*(Pending final 0.4.1 clean build & Release Gate pass.)*
