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
| Larger index buffer for photos | none in this version (corrected: `RSX_VPIB_MB` was named here, but `0.8.12` does not read it) |
| Photo Mode's camera is kept for the picture | `GT5P_CAMERA_KEEP=0` |
| Snow left out of the rays | `RSX_RT_SPECK=0` |

## Download

`project-tourline-5-v0.8.12-windows-x64.zip`: 237,801,685 bytes, no game data.
SHA-256 `5ed70278b0a47f936045db7262b2e441702c6f58bc52442531ec5b8318eefb9b`

## Checks

- Built from `ac2ee9e3` with fresh PGO profiles for both engines.
- Photo Mode on `02.11` with Master Mod, ray tracing off: 12 of 12 saved photos are right, and none crashed; with `0.8.11` the same 12 are black. With the released engines, three more on each version (01.04 without the mod): all right.
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.93 FPS on 01.04 and 59.94 FPS on 02.11.
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each, in turn with `0.8.8`:

| Race | 0.8.12 | 0.8.8 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.94 FPS | 59.93 FPS |
| Alone on the track, 01.04 | 59.94 FPS | 59.94 FPS |
| Full field at Monza, 02.11 | 59.93 FPS | 59.63 FPS |

- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 detection each, of 63, 67 and 68 (`Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.8.11`).
  - `pt5_upscale_xess.dll`, our small bridge to Intel XeSS: 1 of 70 (`Microsoft=Trojan:Win32/Wacatac.C!ml`), a label from machine learning. The file differs from the one in `0.8.11`, which had no detection, only in its build date.
  - `tourline5.exe` (0 of 70) and the other 14 DLLs: no detections.
  - We believe these are false positives.
