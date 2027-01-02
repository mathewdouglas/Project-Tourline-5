<p align="center">
  <img src="assets/banner.png" width="1280"
       alt="Project Tourline 5. The PT5 logo centered over a mountain circuit at dusk. Unofficial PC port of Gran Turismo 5, built on your PC from your own game.">
</p>

# Project Tourline 5

**Gran Turismo 5: unofficial PC port (static recompilation)**

[![No game files](https://github.com/mathewdouglas/Project-Tourline-5/actions/workflows/no-game-files.yml/badge.svg)](https://github.com/mathewdouglas/Project-Tourline-5/actions/workflows/no-game-files.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
![Status: Playable](https://img.shields.io/badge/status-playable-brightgreen)
[![Release](https://img.shields.io/github/v/release/mathewdouglas/Project-Tourline-5?label=release)](https://github.com/mathewdouglas/Project-Tourline-5/releases)
[![Downloads](https://img.shields.io/github/downloads/mathewdouglas/Project-Tourline-5/total)](https://github.com/mathewdouglas/Project-Tourline-5/releases)
![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-0078D6)
![Linux x86_64](https://img.shields.io/badge/platform-Linux%20x86__64-E95420)
![Direct3D 12](https://img.shields.io/badge/graphics-Direct3D%2012-555)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/mdoug)

**[Getting started](#getting-started)** · **[Linux](#on-linux)** · **[In-game settings (F1)](#in-game-settings-f1)** · **[Known issues](#known-issues)** · **[Roadmap](ROADMAP.md)** · **[Progress](docs/progress-gt5.md)**

An unofficial port of **Gran Turismo 5** (PS3, US disc `BCUS98114`) to PC (Windows x64 and Linux x86_64). It is a static recompilation: the game's own code, translated ahead of time to native x64, then run with a Direct3D 12 renderer (translated to Vulkan via VKD3D-Proton on Linux). No emulator runs while you play.

> **Status: Playable.** The latest release is **v0.9.2**. Both **01.04** (default) and **02.11** ship in one unified player ZIP. Solo races and menus run at a locked ~60 FPS (`solo_tt_104` ~59.95 FPS), and full 16-car crowded Monza starts run ~59.9 FPS on both versions (reference i5-12400F + RTX 4060) with game shaders built from your disc once before the first start. Features include **experimental Hardware DXR 1.1 Ray Tracing** (`RT Shadows`, `RT Standard`, `RT Full` + screen-space modes, live quality selector, and `F4` live toggle), **live resolution switching** without restart (`720p`–`4K`), **4× upscaled rain spray & tire smoke**, DirectInput steering wheels with force feedback ([docs/wheels.md](docs/wheels.md)), NVIDIA DLSS / DLAA / Frame Generation & AMD FSR 3.1, native hover-based mouse control in menus with wheel scrolling (**F1 > CONTROLLERS**), DualSense hardware adaptive triggers, in-game language selection (**F1 > GAME**), live Replay Motion Blur & Depth of Field toggles, multi-mod overlay stacking in `tourline5.exe`, a GT5-styled in-game FPS & telemetry indicator (**F1 > VIDEO**), RecompLauncher integration with achievements ([docs/recomplauncher.md](docs/recomplauncher.md)), live LOD/shadow controls (**F1 > DETAIL**), live cockpit FOV (**F1 > GAME**), a 30/60 FPS frame cap, and an in-game garage save repair tool (**F1 > SYSTEM**). Player builds are on the [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases) page; see the [v0.9.2 release notes](docs/release-notes-0.9.2.md), [CHANGELOG.md](CHANGELOG.md), and [ROADMAP.md](ROADMAP.md).

This tree continues [Tourline Prologue](https://github.com/mathewdouglas/Tourline-Prologue). Both are built with [ps3recomp](https://github.com/sp00nznet/ps3recomp), from the [sp00nznet/GT5P](https://github.com/sp00nznet/GT5P) port of Gran Turismo 5 Prologue.

## Requirements

- **Your own US disc copy** of Gran Turismo 5, **BCUS98114** (disc version `02.00`; setup also takes the `04.00` XL Edition, for 02.11 with your own update packages; not tried on a real one yet), as a folder containing `PS3_GAME` (with `PS3_GAME\INSDIR` and the full `USRDIR\GT.VOL`) or as a **decrypted** `.iso`, which is read in place. Encrypted images do not work, and the port does not decrypt them. By default the port runs the **01.04 update** from your disc's `INSDIR/DATA000.PKG`; **02.11** is also supported when you supply your own 2.11 update installation.
- **Windows 10 or 11, 64-bit** with a **Direct3D 12** GPU, **or 64-bit Linux** with a **Vulkan 1.3** GPU (recent Mesa RADV/ANV or NVIDIA driver; see [docs/linux-wine.md](docs/linux-wine.md)).
- **CPU:** 6-core / 12-thread or better for the 60 FPS tier; 4-core CPUs can use the 30 FPS cap (**F1 > SYSTEM > Frame cap**).
- **Internet connection during first-time setup** (to fetch the pinned official RPCS3 build used only to unpack your disc's update). No game files, firmware, or keys are included, and your disc folder is never modified.

## Getting started

### With the player download

1. Download the latest player ZIP (`project-tourline-5-v0.9.2-windows-x64.zip`) from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases) and extract it anywhere, keeping the folder together.
2. Run **tourline5.exe**. Its window works with a controller, a keyboard or a mouse and lists what is still needed.
3. Choose your extracted GT5 disc folder (the one containing `PS3_GAME`) or your decrypted `.iso`. Keep the default storage folder (`%LOCALAPPDATA%\ProjectTourline5`) or choose an empty one (including an external SSD): saves, settings, and shader caches live there.
4. Choose **Set up**. It downloads the pinned official RPCS3 build, installs the 01.04 update from your disc, decrypts the executable, copies the verified files into storage, and deletes RPCS3 again.
5. **Play**. Next time Play is chosen already. The launcher closes when the game opens and only comes back after a crash.

To use your own RPCS3 instead of downloading it, or to import an existing `01.04` or `02.11` installation, use the buttons on the **Game data** row.

### On Linux

**Option 1 — Self-contained AppImage (recommended for standalone Linux, v0.9.0+):**

1. Download `Project-Tourline-5-v<version>-linux-x86_64.AppImage` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases). It bundles Wine, VKD3D-Proton, and DXVK — no separate Wine or Steam setup is needed, only a Vulkan 1.3 GPU driver.
2. Make it executable and launch it:
   ```sh
   chmod +x Project-Tourline-5-v*-linux-x86_64.AppImage
   ./Project-Tourline-5-v*-linux-x86_64.AppImage
   ```
3. Choose your extracted GT5 disc folder (`PS3_GAME` — the controller file browser includes **Linux Home (`Z:\home`)** and **Removable / SD Card (`Z:\run\media`)** shortcuts), choose **Set up**, and then **Play**.
4. Saves, `gt5p_settings.toml`, mods, shaders, and unpacked game data are stored in `~/.local/share/tourline5` (override with `PT5_DATA_DIR`), separate from the Wine prefix (`$PT5_DATA_DIR/prefix`). Pass `--pt5-check` to verify host Vulkan drivers or `--pt5-reset-prefix` to recreate only the Wine prefix.

**Option 2 — Steam / Steam Deck (Proton), Lutris, or Heroic:**

1. Download and extract the Windows player ZIP (`project-tourline-5-v*-windows-x64.zip`) from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases).
2. Add `tourline5.exe` as a Non-Steam Game in Steam and set **Properties → Compatibility** to **Proton Experimental** (or **Proton 9+**), or launch it in Lutris/Heroic with VKD3D-Proton and DXVK enabled.
3. On NVIDIA RTX GPUs, add `PROTON_ENABLE_NVAPI=1 %command%` in Steam Launch Options to enable DLSS/DLAA (otherwise AMD FSR 3.1 is selected automatically).

See [docs/linux-wine.md](docs/linux-wine.md) for full Linux details, environment switches, and troubleshooting.

### With RecompLauncher

Import the player folder, open **Easy Setup**, drop your extracted disc folder into the disc input, leave the other inputs empty, and press Play. Preparation runs unattended and integrates saves, disc identity, mods, and achievements. See [docs/recomplauncher.md](docs/recomplauncher.md).

### Afterwards

The launcher's pages:

- **Settings**: picture, detail, controllers and sound before you start, with presets that suit your PC. All settings are in the game, `F1`.
- **Mods**: add ZIP files (or drop one on the window), order them, turn them off.
- **Saves**: go back to an earlier career save. The launcher backs your save up when it has changed (the newest 10, plus one a day for up to 7 days).
- **System**: check or choose the game files, move storage, look for a newer release (checked once a day; **Update now** puts it in place, and it can do that by itself if you turn it on), report a problem.
- **After a crash** it comes back with safe mode and a problem report.
- "Skip this window next time" starts the game right away; hold `Shift`, or Start on a controller, to get the window back. RecompLauncher never shows it.
- The `.cmd` files beside it (**Change storage**, **Change game files**, **Restore a save**, **Check for updates** and others) still work and will be removed in a later version.
- See [docs/setup.md](docs/setup.md) for the full setup flow and switches. Source builds put the same launcher in `build\tourline5.exe` (also opened by **Setup and play.cmd**).

### Developer layout

Direct developer launches remain supported:

1. Put the extracted disc where the port reads it: `input/pkg/PARAM.SFO` and `input/pkg/USRDIR/` (including `GT.VOL`). `/dev_bdvd/PS3_GAME/` maps to `input/pkg/`.
2. Decrypt `dev_hdd0/game/BCUS98114/USRDIR/EBOOT.BIN` to `input/EMAIN.ELF` (`input/v211/EMAIN.ELF` for `02.11`), and write `BCUS98114-v104` (or `BCUS98114-v211`) to `input/target`.
3. Copy a finished install to `gamedata/dev_hdd0/game/BCUS98114`. `/dev_hdd0/` maps to `gamedata/dev_hdd0/`.
4. Run **build\\gt5.exe** (or **build\\gt5_211.exe**).

## In-game settings (F1)

Keyboard controls work when no controller is connected: arrows, `Z` Cross, `X` Circle, `A` Square, `S` Triangle, `Q`/`W` L1/R1, `1`/`2` L2/R2, `Enter` Start, `Tab` Select. In Photo Travel and Photo Mode the mouse looks around, zooms and shoots, and `W` `A` `S` `D` walk; the prompts there show the keys.

Press **F1** in-game to open settings (saved in `gt5p_settings.toml` in your storage folder). Press **F3** for the performance overlay, **F4** to toggle Ray Tracing live, and **F8** anytime to export a debug report ZIP (with a top-right confirmation toast). With **F1** > System > Help > Record for a report turned on, the ZIP also holds the last 10 seconds as a video and, in or after a race, the game's own replay of it.

- **DETAIL (live LOD & shadow/pass controls, 01.04 & 02.11):**
  - **Car detail** (`10–400%`) and **Track detail** (`10–400%`): independent LOD switching distance multipliers.
  - **Simplest models**: forces GT5's roughest model LOD (`forceRoughestLOD`).
  - **Cars in shadows** and **Cars in reflections**: toggle car rendering in shadow and reflection passes.
  - **Shadow distance** (`10–100%`) and **Shadow cascades** (`Auto` or `0–4`).
  - Zero runtime overhead when left at defaults.
- **GAME:**
  - **Language** (`English`, `Japanese`, `French`, `Spanish`, `Portuguese`, `Portuguese (BR)`), **Replay motion blur** (live), **Depth of field** (live), skip opening movie, player name, anisotropy, smooth colour.
- **COCKPIT:**
  - **Cockpit FOV mode** (`Absolute` / `Relative`) and **Cockpit field of view** (`35°–90°` vertical with 16:9 horizontal readout, or `-10°` to `+40°` relative to each car's native FOV; applies live on both `01.04` and `02.11`).
  - **Seat height**, **Seat position**, **Seat side** and **View tilt**: where the driver's eye is, live, for all cars.
- **HDR:** HDR10 output for monitors in HDR mode (off by default, restart), **Paper white** and **Peak brightness** (live).
- **SYSTEM:**
  - **Frame cap**: `60 FPS` or `30 FPS` (for 4-core CPUs or consistent 30 FPS pacing; applies live).
  - **Low-end mode**: lowers port extras for weaker PCs.
  - **Repair garage save**: scans `GT5.0` for corrupted/incomplete `T_GARAGE` entries that cause `Garage2.ad:75` crashes, saves a timestamped backup, and repairs the garage cleanly.
- **VIDEO & SHADERS:** **live resolution switching** (`720p` / `1080p` / `1440p` / `4K`, no restart required), ultrawide, VSync/VRR, live-swappable NVIDIA DLSS / DLAA, AMD FSR 3.1, Frame Generation from both, and SMAA, **Experimental Ray Tracing** (`Off`, `Contact AO`, `AO + Reflections`, `RT Shadows`, `RT Standard`, `RT Full` + `Performance 0.5x` / `Balanced 0.75x` / `Ultra 1.0x` quality selector, live `F4` toggle), DXC (default) or FXC shader compiler ([docs/dxc.md](docs/dxc.md)), and **Draw while compiling** (on by default).
- **CONTROLLERS, FEEDBACK, HOTKEYS, WHEEL & WHEEL MAP:** trigger dead zones/curves, keys and controller buttons for game speed, AI driver, ray tracing and pictures, optional SDL vibration / Xbox trigger rumble / DualSense trigger resistance, and DirectInput steering wheels with GT5's native force feedback via emulated Logitech G27 (`Auto`, `G29/G923 PS`, `G920/G923 Xbox`, `G25/G27/DFGT`, `Thrustmaster`, `Custom`) plus interactive binding ([docs/wheels.md](docs/wheels.md)).
- **PATCHES:** optional live gameplay patches (looser chase camera, throttle linearity, 02.11 unlock FPS).

For **DualSense triggers**, enable SDL controllers and select **Responsive** (plus **Low / Medium / Strong** strength) in **F1 > FEEDBACK** — both apply live. Use L2 for braking and R2 for acceleration. In races they follow the car: L2 firms up along its travel and pulses when ABS works or a wheel locks; R2 flutters with wheelspin, kicks on a gear change and stutters on the limiter. If your triggers change gears instead, they click.

**DualSense haptics** (Light / Medium / Strong) replace plain vibration in races with a feeling for each wheel, over USB or Bluetooth: kerbs, bumps, grip going away, grass, gear changes and hits, each on its own side. **DualSense lights** can show the revs. Details: [docs/dualsense.md](docs/dualsense.md).

The default is **Off**. Existing enabled settings keep **Fixed** resistance. In `[input]`, set `adaptive_triggers = "responsive"` and `adaptive_trigger_strength = "low"|"medium"|"strong"`. Bluetooth users may need to power-cycle the controller before using DirectInput in another app.

## Mode status

| Mode | Status | Notes |
| --- | --- | --- |
| **Arcade Mode** (Single Race, Time Trial, Drift Trial) | Playable | Solo and small grids hold ~60 FPS; crowded 16-car grids average just under 60 FPS, with some late frames. |
| **GT Life / Career** (A-Spec, Licences, Special Events, Dealership, Garage) | Playable | Full progression and saves supported on both `01.04` and `02.11` (with Master Mod overlay on `02.11`). |
| **B-Spec** | Playable | Offscreen RT pool expanded with sample-aware LRU eviction (`0.7.2`) to prevent the track minimap from disappearing mid-session (#49). |
| **Replays** | Playable | Live **Replay motion blur** and **Depth of field** toggles in `F1 > GAME` (`0.7.2`, #118) remove replay smear/ghosting with DLSS/FSR/Frame Generation. |
| **Photo Mode** | Playable | Takes and saves photos. The overexposed picture (#106), black photos with Master Mod and a rare crash after saving (#108) are repaired in `0.8.12`. |
| **2P Split Screen** | Partial | Playable; scissored offscreen RT colour clears added in `0.7.2` (#107). |
| **Course Maker** | Playable | Track generation and driving work; PSN track export is out of scope. |
| **Online / LAN** | Out of scope | PSN services for GT5 shut down in 2013. |

## Known issues

- **Crowded 16-car grids:** solo races and menus hold ~60 FPS, while full 16-car Monza starts average ~59.9 FPS on both versions in the release check (reference i5-12400F + RTX 4060), with some late frames. Reaching a locked 60 FPS on crowded grids is still open ([ROADMAP.md](ROADMAP.md)).
- **4-6 GB GPUs (e.g. RX 570):** use **FSR Quality** (or 720p) instead of FSR Native AA (`dlaa`) at 1080p to avoid GPU bottlenecks (#120); DXGI video memory budget trimming now auto-enables on GPUs with 6 GB or less VRAM (`RSX_VRAM_BUDGET=0` to disable).
- **02.11 update support:** shipped in the unified ZIP and supported on par with 01.04, including multi-mod overlay stacking (#125).
- **Upscaling & AA:** NVIDIA DLSS, AMD FSR 3.1 (any DX12 GPU), Intel XeSS (from `0.8.8`), Frame Generation from NVIDIA or AMD (AMD's 2x on any DX12 GPU), and SMAA are all shipped and live-swappable in `F1 > VIDEO`.
- **Online services:** PSN online features are not part of this port.
- **Antivirus heuristics:** release builds are scanned with VirusTotal before publishing (see [docs/release-av.md](docs/release-av.md)), though generic ML heuristics on large unsigned recompiled binaries can occasionally trigger a single-vendor false positive.

See [CHANGELOG.md](CHANGELOG.md), [docs/release-notes-0.9.2.md](docs/release-notes-0.9.2.md), [ROADMAP.md](ROADMAP.md), and [docs/progress-gt5.md](docs/progress-gt5.md) for details.

## Building from source

A source build requires your own game dump, Windows 10/11 x64, Visual Studio 2022 (C++ workload), LLVM 18+ (`clang-cl`), CMake 3.20+, Ninja, and Python 3.10+.

Run `.venv\Scripts\python scripts/setup_runtime.py` first to prepare the pinned runtime and GT5 compatibility patch in `../ps3recomp-tourline5` (`--check` verifies it). `scripts\build.cmd` uses that checkout unless `PS3RECOMP_DIR` is set, and stops if it does not match (`GT5P_RUNTIME_CHECK=0` skips the check). Fetch third-party files with `scripts/get_dxc.py`, `scripts/get_fidelityfx.py`, `scripts/get_smaa.py`, `scripts/get_sdl2.ps1`, and `scripts/get_ffmpeg.ps1`. `scripts/get_ccache.py` is optional: it adds a compile cache, so a repeated clean build or a second checkout takes the lifted code from the cache (`-DGT5P_CCACHE=OFF` turns it off). Per-build addresses live in [config/targets.json](config/targets.json).

From your own disc and decrypted `01.04` executable (`BCUS98114-v104`, `code_end = 0x011752A4`), in Git Bash. `lift_spu_jobs.py` also needs the SPU images captured from your own game in `analysis/spu/dump` and `analysis/spu/taskdump`; its header says how to capture them.

```bash
echo BCUS98114-v104 > input/target

python scripts/jumptables.py --write
python scripts/code_labels.py --write
T=${PS3RECOMP_DIR:-../ps3recomp-tourline5}/tools
python $T/find_functions.py input/EMAIN.ELF --json --seed-json config/extra_seeds_bcus98114_v104.json --output analysis/functions.json
python -c "import json; f=json.load(open('analysis/functions.json')); json.dump([x for x in f if int(x['start'],16) < 0x11752A4], open('analysis/functions_code.json','w'))"
python scripts/gen_hle_stubs.py input/EMAIN.ELF analysis/hle_stubs.json
python $T/ppu_lifter.py input/EMAIN.ELF --functions analysis/functions_code.json --output generated --code-end 0x11752A4 --header-name ppu_recomp.h --source-name ppu_recomp.c --hle-stubs analysis/hle_stubs.json --insn-patches config/patches_bcus98114_v104.json

# Post-lift steps: all of them, in this order, after every lift
python scripts/setjmp_patch.py
python scripts/lift_spu_jobs.py
python scripts/spin_patch.py
python scripts/ppu_native_patch.py
python scripts/ui_mask_patch.py
python scripts/script_error_patch.py
python scripts/guest_eh_patch.py
python scripts/spu_native_patch.py
python scripts/spu_region.py
python scripts/spu_ib_direct.py
python scripts/spu_w6_merge.py
python scripts/spu_selfloop.py
python scripts/spu_pm_chain.py
python scripts/spu_regflow.py

python $T/gen_hle_nids.py --all --out src/gen/ppu_hle_nids.cpp
scripts/build.cmd -DGT5P_TARGET=BCUS98114-v104
```

`code_labels.py --write` is required: it seeds computed-goto labels in the script VM so boot does not stop after the warning screen. Generated sources live in gitignored `generated/`. For 02.11, use its `code_end`, seeds and instruction patches from `config/targets.json`. Release builds run the same steps from a clean clone with `scripts/release/clean_build.py`.

| Target | What it is |
|--------|------------|
| `BCUS98114-v104` | US disc, update 01.04 (default target). |
| `BCUS98114-v211` | US disc, update 02.11 (see [docs/plan-gt5-v211.md](docs/plan-gt5-v211.md)). |
| `BCUS98114` | US disc, version 01.00 (kept for reference; consoles run 01.04+ after install). |

## AI, licence, disclaimer

Project Tourline 5 is developed with AI coding agents. The maintainer reviews their work before merging it. Numbers in [docs/progress-gt5.md](docs/progress-gt5.md) and release notes are measured directly on the port.

The port's own code, tools, and documentation are [MIT](LICENSE). The licence covers nothing of the game itself. **Gran Turismo** is a trademark of Sony Interactive Entertainment. This is a fan project and is not affiliated with, endorsed by, or connected to Sony Interactive Entertainment or Polyphony Digital.

**You need your own copy of the game.** This repository contains only the port's source, tools, and documentation — no game code, data, assets, keys, or firmware. `scripts/check_no_game_files.py` blocks those files on every push.

Gran Turismo 5 is © Sony Interactive Entertainment.
