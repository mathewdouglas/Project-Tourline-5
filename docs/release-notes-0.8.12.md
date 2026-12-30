# Project Tourline 5 — v0.8.12 Release Notes (2026-12-30)

Repairs Photo Mode, and ray tracing in Ahrweiler - Winter. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves, and prepared shaders stay as they are: this update does not prepare the shaders again.

## Repaired

- **Photo Mode, while a photo is taken (#106):** the picture flashed and looked far too bright, and the finished photo came up red, shifted and smeared for two seconds. Now the screen fades to black and the photo appears as it will be saved. The saved file was right before, too, except with Master Mod (see below).
- **Black photos with Master Mod (`02.11`):** with ray tracing off, every photo came out black, on the screen and in the saved file. They are right now. Photos that were saved black cannot be brought back.
- **A crash after saving a photo (#108):** the game could delete the photo's camera while a picture was still being prepared from it. They wait for each other now. The crash is rare; if you still see it, please send a debug report.
- **Ray tracing in Ahrweiler - Winter:** the falling snow made this Photo Travel place very slow with ray tracing on. The repair in `0.8.10` did not work there; this one was tested with the save of the player who reported it. The snow still falls as before.

Measured in Ahrweiler - Winter on an i5-12400F and RTX 4060, ray tracing Full, Ultra:

| Setting | Before | 0.8.12 |
| --- | ---: | ---: |
| 1080p, DLSS Quality | 16 to 43 FPS | 60 FPS (the game's limit) |
| 4K without DLSS, FSR or XeSS | 5 to 8 FPS | 21 to 24 FPS |

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo, and at true 4K. DLSS or FSR Quality helps most.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- On Linux we have only seen the launcher open; the game itself is not tested by us there.

## Going back

| Change | Switch |
| --- | --- |
| Photo Mode's picture | `RSX_PHOTO_SCREEN=0`, `RSX_TEX_PITCH_CHECK=0` |
| Larger buffers for photos | `RSX_VPIB_MB=16`, `RSX_VTXGPU_MB=48` |
| Photo Mode's camera is kept for the picture | `GT5P_CAMERA_KEEP=0` |
| Snow left out of the rays | `RSX_RT_SPECK=0` |

