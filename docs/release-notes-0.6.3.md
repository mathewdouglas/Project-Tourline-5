# Project Tourline 5 — v0.6.3 Release Notes (2026-12-17)

Shader stutter update for both **01.04** and **2.11**. The port now builds the game's shaders **from your own GT5 disc, once, before the game starts**, and saves the graphics pipelines races need, so first visits and race starts compile far less.

## Highlights

- **Precompile game shaders (`F1 > SHADERS > Precompile game shaders`, default When needed):** on the first start of 0.6.3, and again after a graphics driver or renderer change, the port reads the shader programs of every car and track from your GT5 disc and builds them before the game starts. A full-window page shows progress (about 9 minutes once on a 6-core CPU). Press Enter to stop it; the rest continues at the next start. Nothing is shipped with the port: the programs come from your disc and go into your local shader cache. Cold Monza: 01.04 compiled 123 shaders instead of 1,343 and spent 17.5 s in the graphics driver instead of 46.9 s; 2.11 compiled 613 instead of 2,572.
- **Race pipelines saved once:** after the shader pass, the port prepares the pipelines races use and adds them to the race preparation list. Later race loads build them before the start, not during the race, with no extra startup time. Monza, later launches: 01.04 race-time driver builds about 1,000 -> 70 and race-start shader badge 27 -> 12 s; 2.11 888 -> 189 and p99 frame time 52 -> 38 ms.
- **Fewer shader variants and no vanishing draws:** texture states that used to be baked into each shader now come from per-draw constants (about one pixel shader per program), and draws whose shader is still compiling are drawn when it is ready instead of being skipped. The first start of 0.6.3 rebuilds every cached pipeline once because the renderer's root signature changed.

## Known limits

- The pipeline lists were learned from one Monza race per engine. Other tracks and cars still build some pipelines during the race; High Speed Ring on 2.11 went from 887 to 226.
- The race comparisons are single runs on one machine (i5-12400F, RTX 4060) with a shared NVIDIA driver cache, and 2.11 Arcade opponents are random each boot.
- The shader pass takes several minutes on its first run. Players who prefer to skip it can set it to Off in F1.

---

## Verification Summary

- **Build:** clean lift and fresh profile-guided builds of both engines from `51bbb99` (01.04 and 2.11).
- **PGO fit:** `0` `hash_mismatch` functions on both engines (`1,295` unexercised).
- **Release Gate:** run in full on the first candidate (`c241496`). `51bbb99` changes only how the race pipeline step handles pipelines with no cache files, so the gate was not repeated for it.
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4`, **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.5.1-0.6.2), **PASS**
  - **Gate 3 (B0 MFC golden test, shipping defaults):** **PASS**
  - **Gate 4 (live perf, `n=3`):** `monza_104` `59.88` FPS (`+21.47%`), `solo_tt_104` `59.95` (`+0.11%`), `monza_211` `55.12` (`+14.87%`), **PASS**
- **Race pipeline step, release 01.04 exe:** on a cache that had finished the shader pass, it verified `999` pipelines (`0` mismatches) in 3.8 s, added `996` to the race list, skipped `3` without cache files, and marked the step done. Monza then ran at `57.2` FPS with `0` renderer command errors.
- **Unified Player ZIP:** `project-tourline-5-v0.6.3-windows-x64.zip` (`134` files, `229,310,469` bytes, no game data, SHA-256 `19c9b3d5d562b03784004d42d9a389e475786e0f2f2934b9dd29945cbaa158b8`).
- **Windows Defender:** `0` threats in the extracted contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/62`, `gt5.exe` `1/66` and `gt5_211.exe` `1/66` (Webroot `W32.Malware.gen`, the same single-engine heuristic as 0.4.2-0.6.2). `tourline5.exe` and all 13 DLLs were not flagged.

## Requirements

- Windows 10 or 11, 64-bit, with a DirectX 12 GPU.
- **CPU:** 6-core / 12-thread or better for the 60 FPS tier; 4-core CPUs can use the 30 FPS cap (**F1 > SYSTEM > Frame cap**).
- Your own copy of Gran Turismo 5 (BCUS98114), extracted from your disc.
- **Internet connection during first-time setup** (to fetch the pinned official RPCS3 build used only to unpack your disc's update). No game files, firmware, or keys are included, and your disc folder is never modified.

## Getting started

Unchanged from 0.6.2: download `project-tourline-5-v0.6.3-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings; the first start of 0.6.3 runs the shader pass. See the [README](../README.md) for the full steps, including RecompLauncher.
