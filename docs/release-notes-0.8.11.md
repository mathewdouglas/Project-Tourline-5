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
