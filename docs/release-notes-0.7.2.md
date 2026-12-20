# Project Tourline 5 — v0.7.2 Release Notes (2026-12-21)

Rendering, stability, and polish update for both **01.04** (`gt5.exe`) and **2.11** (`gt5_211.exe`): fixes the disappearing in-game track map (#49), adds scissored offscreen render-target colour clears (#107), live Replay Motion Blur & Depth of Field toggles (#118), automatic DXGI VRAM budgeting on `<= 6 GB` GPUs (#120), native Steam Controller HIDAPI support (#78), RecompLauncher parity, and a full Mode Status Matrix.

## Highlights

- **In-game track map fix (`#49`, `01.04` and `2.11`):** expanded the offscreen render-target pool (`MAX_OFF_RTS=128`, default `RSX_RT_SLOTS=96`) and switched eviction from lowest-index unused to true sample-aware LRU (`max(last_use, last_sample)`), preventing the minimap and other sampled-only RTs from being evicted mid-session during B-Spec or HUD churn (rollbacks: `RSX_RT_SLOTS=48`, `RSX_RT_LRU=0`).
- **Live Replay Motion Blur & Depth of Field toggles (`#118`, `F1 > GAME`):** toggle GT5's `SceneMotionBlurRenderer` (`GT5P_MOTION_BLUR=0|1`) and `DefocusEffectRenderer` (`GT5P_DEPTH_OF_FIELD=0|1`) live mid-replay to eliminate replay smear/ghosting (especially with DLSS/FSR/Frame Generation) or out-of-focus blur. Both default to `On`.
- **Scissored offscreen RT & MRT colour clears (`#107`):** partial RSX colour clears on offscreen render targets and MRTs (such as split-screen viewport clears) now honour the host-scaled scissor rectangle instead of clearing the whole surface (`RSX_RT_CLEAR_SCISSOR=0` rollback).
- **Auto DXGI VRAM budget on `<= 6 GB` GPUs (`#120`):** automatically enables DXGI VRAM trimming on 4–6 GB GPUs (e.g. RX 570 4 GB) when `RSX_VRAM_BUDGET` is unset (`RSX_VRAM_BUDGET=0` disables; 8 GB+ GPUs unchanged).
- **Steam Controller HIDAPI hint (`#78`):** enables `SDL_JOYSTICK_HIDAPI_STEAM=1` so Valve Steam Controllers are discovered natively through SDL2 (`PAD_SDL_STEAM_HIDAPI=0` rollback).
- **RecompLauncher parity & docs:** exposed `Language` (#50), `DualSense Trigger Strength`, `Replay Motion Blur`, and `Depth of Field` in `recomplauncher.json`, added a full Mode Status Matrix to `README.md`, and updated `ROADMAP.md` and `.recomp.json`.

## Verification Summary

- **Build:** clean lift and profile-guided builds of both engines (`01.04` and `2.11`) from tag `v0.7.2` (`8784f98d`) using the 0.7.0 training profiles (`0` lifted PPU/SPU functions stale).
- **Unified Player ZIP:** `project-tourline-5-v0.7.2-windows-x64.zip` (`142` files, `231,509,668` bytes, no game data, SHA-256 `9bd117b3dcfcc87c1d52d6c821c281ca8489685b1e9672312519ee0fc1290ab9`).
- **Windows Defender:** `0` threats.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/64`, `gt5.exe` `1/67` (`Webroot=W32.Malware.gen`, the same single-engine heuristic as 0.4.2–0.7.1); `tourline5.exe`, `gt5_211.exe`, and all 14 shipped DLLs `0` detections.

## Requirements and getting started

Download `project-tourline-5-v0.7.2-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) and [CHANGELOG.md](../CHANGELOG.md).
