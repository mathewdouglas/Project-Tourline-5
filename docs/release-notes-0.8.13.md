# Project Tourline 5 — v0.8.13 Release Notes (2026-12-31)

Less CPU work in races, and mouse and keyboard in Photo Travel and Photo Mode. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves, and prepared shaders stay as they are: this update does not prepare the shaders again.

## New

- **Mouse and keyboard in Photo Travel and Photo Mode.** Places, positions, the prompts and the camera menu can be clicked. While you frame a photo:

| To do this | Use |
| --- | --- |
| Look around | Drag with the left button |
| Zoom | Mouse wheel |
| Take the photo | Click the picture, or `Space` |
| Back | Right click |
| Walk, slower | `W` `A` `S` `D`, with `Shift` |
| Tilt the camera | `Q`, `E` |
| Focus, camera menu, AE lock | `F`, `C`, `V` |

  The wheel also changes the value under the arrow and turns the car on the car map. The prompts show these keys, or your controller's buttons. If the mouse is too fast, set `GT5P_MOUSE_PHOTO_SPEED=50`.
- **The log names what made a race stutter.** Once a minute a `[pace]` line has the FPS, the long pictures and what the three longest probably waited for. Please add the log to reports about stutter.
- **Debug export includes all your settings.** It has the settings file, without your player name, and every switch that is set. Before, many were missing, such as Unlock FPS and automatic detail.

## Faster

- **Less CPU work in races:** 29 of the PS3's SPU programs are built in a new way. At a crowded Monza, without the FPS limit, on an i5-12400F and RTX 4060:

| Version | FPS | CPU work |
| --- | ---: | ---: |
| 01.04 | about +4% | about -8% |
| 02.11 | about +5% | about -9% |

- **02.11 races load about half a second sooner on PCs with four logical CPUs.** We saw no difference with twelve, or on 01.04.
- **Sound comes first:** with four logical CPUs, the longest wait of the sound work fell from 8 to 9 ms to 2 to 3 ms, so there is more in reserve when the PC is busy. This does not change the FPS.

## Repaired

- **More room for photos with Master Mod:** on PCs with more than 12 GB of memory the buffer for detailed car models is larger. `RSX_VPIB_MB`, which `0.8.12` named but did not read, works now.
- **Linux AppImage (experimental):** the game's window uses X11 or XWayland when there is one, and the first start no longer builds shaders for three to four hours.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo, and at true 4K. DLSS or FSR Quality helps most.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- The photo keys go by letter. On keyboards that are not QWERTY, `W` `A` `S` `D` may not lie together.
- On Linux we do not test the game ourselves. One player of `0.8.12` stays on a black screen after the title (#134); the cause is not known.

## Going back

| Change | Switch |
| --- | --- |
| Mouse and keyboard in the photo screens | `GT5P_MOUSE_PHOTO=0` |
| SPU programs built in the new way | `GT5P_SPU_WHOLE=0` |
| Native file unpacking | `GT5P_UNPACK=0` |
| Sound comes first | `PS3_SOUND_FIRST=0` |
| Lines about stutter in the log | `GT5P_PACE_LOG=0` |
| All settings in the debug export | `GT5P_DEBUG_SETTINGS=0` |
| Larger buffers for photos | `RSX_VTXGPU_MB=48`, `RSX_VPIB_MB=16` |
| Linux: window, first start | `PT5_WINE_WAYLAND=1`, `GT5P_DISC_PAIRS=1` |

## Download

`project-tourline-5-v0.8.13-windows-x64.zip`: 244,128,099 bytes, no game data.
SHA-256 `401cd968afc13419a94b52b1c3a89ad58c739e2894d87ed64a5d227639395b92`

## Checks

- Built from `2b1b8d1b` with fresh PGO profiles for both engines.
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.93 FPS on 01.04 and 59.63 FPS on 02.11.
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each, in turn with `0.8.8`:

| Race | 0.8.13 | 0.8.8 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.93 FPS | 59.94 FPS |
| Alone on the track, 01.04 | 59.94 FPS | 59.95 FPS |
| Full field at Monza, 02.11 | 59.87 FPS | 59.46 FPS |

- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 detection each, of 63, 67 and 66 (`Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.8.12`). We believe it is a false positive.
  - `tourline5.exe` and all DLLs: no detections. The label on `pt5_upscale_xess.dll` in `0.8.12` is gone.
