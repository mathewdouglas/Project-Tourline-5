# Project Tourline 5 — v0.7.1 Release Notes (2026-12-21)

Quality-of-life, controls, and launcher update for both **01.04** (`gt5.exe`) and **2.11** (`gt5_211.exe`): native hover-based menu mouse selection with mouse wheel scrolling, live-swappable F1 settings, dynamic DualSense hardware triggers with Low/Medium/Strong strength, in-game language selection (#50), multi-mod overlay stacking (#125), and friendlier launcher setup (#116, #126).

## Highlights

- **Native hover-based menu mouse & wheel scrolling (`01.04` and `2.11`):** hovering over items in GT5's menus (`mListBox`, `mListBox3D`, `mIconBox` — Top Menu, Arcade Mode, Difficulty, Track List, Car List, Dealership, Garage) now selects them directly with zero D-pad presses, and the mouse wheel scrolls long lists directly (`GT5P_MOUSE_WHEEL=0` off; `GT5P_MOUSE_NATIVE=0` restores fast D-pad steering; `GT5P_MOUSE_LEGACY=1` restores original D-pad steering). Moving the cursor outside the game window immediately stops menu steering.
- **Dynamic DualSense triggers & strength option (`F1 > CONTROLLERS`):**
  - **Responsive** mode now uses DualSense hardware vibration (`0x06`) and realistic pedal bite/play zones: L2 has ~12% hydraulic slack before progressive braking resistance plus hardware ABS pulsing (`16–28 Hz`) over game rumble; R2 has ~8% free play, progressive throttle load, and hardware surface/traction buzz (`20–38 Hz`) under power + rumble (`PAD_ADAPTIVE_LEGACY=1` restores the previous flat curve).
  - **DualSense trigger strength (`Low` / `Medium` / `Strong`, default `Strong`):** scales both `Fixed` and `Responsive` modes live from F1 (`input.adaptive_trigger_strength`, `PAD_ADAPTIVE_STRENGTH=1|2|3`).
- **9 more F1 settings apply live:** `Upscaler` (Automatic / DLSS / FSR 3.1), `Video memory budget`, `Trigger deadzone`, `Trigger response`, `DualSense triggers`, `Xbox trigger rumble`, `SDL controller vibration`, `Pause forces in background`, and `Frame rate cap` (30 / 60 fps) all take effect immediately without restarting.
- **Language selector (`F1 > GAME > Language`, #50):** switch PS3 system language (`English`, `Japanese`, `French`, `Spanish`, `Portuguese`, `Portuguese (BR)`) via `PS3_SYSTEM_LANG` / `game.language` (restart to apply).
- **Multi-mod overlay stacking (`tourline5.exe`, #125):** stack up to 8 active mods in load order (e.g. Sound Mod 2.0 layered on top of Master Mod 2.01) instead of deactivating the previous mod on install; toggle, reorder (`Change load order`), or remove individual mods in `Manage mods` (`PT5_MOD_STACK=0` rollback).
- **Friendlier launcher setup (#116, #126):**
  - Choosing a non-empty storage folder now offers to create a `"Tourline 5"` subfolder inside it instead of failing (`PT5_STRICT_STORAGE=1` rollback).
  - Disc folder validation unwraps a single nested folder containing `PS3_GAME`, flags unextracted `.iso`/`.7z`/`.zip`/`.rar` files, and clearly explains when a `BCUS98114` disc is `01.00` instead of the required `02.00` (XL Edition / Spec 2.0) dump (`PT5_STRICT_GAME_FOLDER=1` rollback).

## Verification Summary

- **Build:** clean lift and profile-guided builds of both engines (`01.04` and `2.11`) from tag `v0.7.1` (`a280c015`) using the 0.7.0 training profiles (`0` lifted PPU/SPU functions stale).
- **Unified Player ZIP:** `project-tourline-5-v0.7.1-windows-x64.zip` (`142` files, `231,520,392` bytes, no game data, SHA-256 `d672eda794f08e3ad426c60ad31fe562d3d2d49c75756960269bee74f93a8815`).
- **Windows Defender:** `0` threats.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/62`, `gt5.exe` `1/64`, `gt5_211.exe` `1/67` (`Webroot=W32.Malware.gen`, the same single-engine heuristic as 0.4.2–0.7.0); `tourline5.exe` `1/68` (`APEX=Malicious`); all 14 shipped DLLs `0` detections.

## Requirements and getting started

Download `project-tourline-5-v0.7.1-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) and [CHANGELOG.md](../CHANGELOG.md).
