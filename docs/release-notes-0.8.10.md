# Project Tourline 5 — v0.8.10 Release Notes (2026-12-29)

Reliability fixes for `0.8.9`, faster renderer frame preparation, smoother behaviour when other PC programs are busy, and first-class Wine / Proton compatibility for Linux and Steam Deck. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves, and prepared shaders stay as they are: this update does not prepare the shaders again.

## Repaired

- **Launcher startup on PCs without a recent Visual C++ Redistributable:** bundled `msvcp140_atomic_wait.dll` alongside the other Visual C++ runtime DLLs (`0.8.9` omitted it, so `tourline5.exe` failed to start on systems missing an up-to-date VC++ 2015–2022 Redistributable). Packaging now checks every shipped executable's MSVC runtime imports automatically.
- **Crash on CPUs without AVX2 when RAM is above 12 GB (#136):** kept car parts (`GT5P_CAR_KEEP`) emitted an AVX2 instruction (`vpbroadcastq`) on Sandy/Ivy Bridge CPUs (such as Core i5-2500). It now uses `sse4.1,aes` with a runtime CPUID guard and a portable 64-bit fallback for CPUs without AES-NI.
- **No more freezes while other programs are busy:** menus could stand still for seconds, and loading screens could stall until another busy program (such as a virus scan or update) finished, because the game's frame-thread low moments and workers ran at Windows' idle priority. They now run below normal (`PS3_PPU_PRIO_REST=below`) and shader builders in races one step under them (`RSX_SHADER_WORKER_PRIO_RACE=lowest`).
- **More reliable `F1` race pause (`01.04` and `02.11`, including Master Mod):** opening `F1` during a race now checks live driving and menu-render state instead of relying only on the `RaceStart` file marker and an `mListBox` scan, and mouse-pointer tap cleanup can no longer cancel `F1`'s Start pulse.
- **Ray tracing in heavy snow scenes:** falling snow particles (such as Ahrweiler - Winter) could flood the ray tracer's 2,048-instance scene cap and drop FPS sharply. Small non-world particle swarms, tiny dummy/irradiance cubemaps on blended draws, and single-frame BLAS build bursts are now guarded, and a per-frame `[dxr]` log bug from `0.8.9` is fixed.

## Performance

- **Faster renderer frame preparation and lower memory use (`01.04` and `02.11`):**
  - Skips redundant volatile-texture snapshot scans on 99.5% of draws (`RSX_TEX_SNAP_FAST`), caches per-unit texture constant-buffer metadata lazily (`RSX_VP_CB_TEX_CACHE`), adds a persistent 2,048-table static SRV descriptor pool with `GetDesc`-free descriptor writes (`RSX_SRV_TABLE_POOL`, `RSX_SRV_FAST_DESC`), skips allocating the unused interpreter mirror descriptor heap (`RSX_SRV_MIRROR_LAZY`), and trims split-submit FP constant copies (`RSX_SPLIT_FPCB_PARTIAL`).
  - Measured on crowded uncapped Monza (`01.04`, `GT5P_AB=8f`, 312 pairs): **`+4.84% ± 1.98%` FPS** with less CPU work on `rsx-prep` (`-8.9%` cycles) and `present-tables` (`-6.0%` cycles).

## Linux (Wine / Proton)

- **Automatic Wine / Proton compatibility (`PT5_WINE`):** detects Wine via `ntdll!wine_get_version` to disable expensive `MEM_WRITE_WATCH` page-fault tracking, skip Windows core-parking and Event Log polling, add Linux Home (`Z:\home`) and Removable/SD Card (`Z:\run\media`) shortcuts in the controller file browser, fall back to software Direct2D if hardware D2D fails (`PT5_UI_D2D_SW`), keep the install directory strictly read-only (`upscale_logs_dir`), and include Wine/kernel info in problem reports. See [docs/linux-wine.md](linux-wine.md).
- **Experimental Linux AppImage packaging (`scripts/release/package_appimage.py`):** reproducible packager and manual CI workflow bundling the Windows player ZIP with pinned 64-bit Wine, VKD3D-Proton, and DXVK for community Linux testing.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo. DLSS or FSR Quality helps most.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- Not yet live-tested by us on Linux hardware (Wine/Proton and AppImage paths are verified offline on Windows and awaiting community Linux testing) or inside Ahrweiler - Winter itself (verified on Chamonix, Kyoto, and Bern plus offline tests).

## Going back

| Change | Switch |
| --- | --- |
| Non-AVX2 AES fallback (force portable hash) | `GT5P_CAR_KEEP_AES=0` |
| Busy-PC priority fix | `PS3_PPU_PRIO_REST=idle`, `RSX_SHADER_WORKER_PRIO_RACE=idle` |
| Live `F1` race pause | `GT5P_SETTINGS_PAUSE_LIVE=0` |
| DXR snow/particle swarm guards | `RSX_RT_SWARM_CAP=0`, `RSX_RT_GLASS_CUBE=0`, `RSX_RT_NEW_MESHES=0` |
| Renderer frame-prep & SRV pool optimizations | `RSX_TEX_SNAP_FAST=0`, `RSX_VP_CB_TEX_CACHE=0`, `RSX_SRV_TABLE_POOL=0`, `RSX_SRV_FAST_DESC=0`, `RSX_SRV_MIRROR_LAZY=0`, `RSX_SPLIT_FPCB_PARTIAL=0` |
| Wine / Proton adaptations | `PT5_WINE=0`, `PT5_APPIMAGE=0`, `RSX_UPSCALE_LOGS_IN_EXE=1` |

## Download

*(Filled in after the release build completes.)*

## Checks

*(Filled in after the release gate and virus scan complete.)*
