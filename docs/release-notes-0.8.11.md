# Project Tourline 5 — v0.8.11 Release Notes (2026-12-30)

Fixes a crash that stopped some players from loading any race, and helps slower PCs hold 60 FPS. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves, and prepared shaders stay as they are: this update does not prepare the shaders again.

## Repaired

- **Crash while a race loads (#135, #137, #139, #140):** on PCs whose graphics driver is slow to prepare shaders, the game could close with "access violation in ucrtbase.dll" at every race, with or without mods. This was a fault in the game since `0.8.7`, not in your PC. If you set `GT5P_RACE_PIPELINES=0` to get around it, please remove that again: the setting it turns off makes your first laps smoother.
- **A rare crash right after the start:** the searches for steering wheels and for controllers could get in each other's way inside Windows. They take turns now. A wheel plugged in later is still found within seconds.
- **A full disk during setup** is named as such again in every case, with what to do.

## Slower PCs

Automatic detail (`F1` > Detail, off unless you turn it on) holds 60 FPS better:

- **Slow processor:** it sees how busy the processor is and simplifies distant cars before the frame rate drops, not after. Shadows, scenery and crowd stay much longer than before.
- **Slow graphics card:** with DLSS, FSR or XeSS on, it draws the 3D picture one mode smaller at a time while the card cannot keep up, and returns to your mode when there is room.
- **Changing the DLSS or FSR mode** no longer stops the picture for up to a tenth of a second.

Measured on an i5-12400F and RTX 4060 in a full field at Monza:

| Case | 0.8.10 | 0.8.11 |
| --- | ---: | ---: |
| 3 processor cores, seconds below 58 FPS in a 75 s race | 3.0 | 1.0 |
| 2 processor cores, seconds below 58 FPS in a 75 s race | 4.8 | 3.8 |

At 4K with ray tracing and FSR Quality, with the graphics card at its slower speed, drawing the smaller picture gave 58.6 FPS instead of 50.0. These are single races on one PC with cores switched off, not tests on a real older PC or handheld.

## Linux (Wine / Proton)

- **The experimental AppImage** uses a newer Wine (11.23), with which setup and its error messages work. Starting it twice during the first start no longer damages its Wine folder. What Wine reports goes to `logs/appimage.log`, which problem reports include.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo. DLSS or FSR Quality helps most.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- A graphics card that is too slow at 720p without an upscaler has almost nothing left to turn down.
- On Linux we have only seen the launcher open; the game itself is not tested by us there.

## Going back

| Change | Switch |
| --- | --- |
| Automatic detail's earlier steps | `GT5P_AUTO_DETAIL_LADDER=1`, `GT5P_AUTO_DETAIL_EARLY=0` |
| Automatic detail's smaller picture | `GT5P_AUTO_DETAIL_SCALE=0` |
| DLSS and FSR mode change without a pause | `RSX_UPSCALE_KEEP=0` |
| Wheel and controller searches in turn | `PS3_DINPUT_LOCK=0` |
| AppImage log | `PT5_APPIMAGE_LOG=0` |

## Download

`project-tourline-5-v0.8.11-windows-x64.zip`: 237,853,726 bytes, no game data.
SHA-256 `2058121bc1bd8afc01ca82cc37fe0efad1e0bec806858d84a08174deb324fcba`

## Checks

- Built from `1b1c59a2` with the PGO profiles of `0.8.10`: the game code of both engines is the same as then, and five of our own functions changed, none of them critical for speed.
- The crash: with the graphics driver taken for a slow one, `0.8.10` closes while a 02.11 race loads. `0.8.11` reads all 32 files of the race and runs at 59.63 FPS. The same check passed on 01.04 (59.94 FPS).
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.93 FPS on both versions.
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each. `0.8.10` was raced the day before:

| Race | 0.8.11 | 0.8.10 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.93 FPS | 59.93 FPS |
| Alone on the track, 01.04 | 59.94 FPS | 59.94 FPS |
| Full field at Monza, 02.11 | 56.18 FPS* | 56.95 FPS* |

  \* One of the three races was slow in each version. In `0.8.11` it was the first with a new shader folder (48.87 FPS; the others 59.75 and 59.92). Raced again that way, twice each, both versions are the same: 51.67 and 50.14 FPS against 50.89 and 50.22.
- Windows Defender on our PC: no threats found.
- VirusTotal: the ZIP, `gt5.exe` and `gt5_211.exe` have 1 detection each, of 67, 68 and 67 (`Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.8.10`). `tourline5.exe` (0 of 70) and all 15 DLLs have none. We believe the detections are false positives.
