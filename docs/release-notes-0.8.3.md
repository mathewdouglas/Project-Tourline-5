# Project Tourline 5 — v0.8.3 Release Notes (2026-12-24)

A sharper picture at every resolution, controllers that feel the car, and steadier input delay. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## Picture

- **Races, replays and 3D menus show their full width of detail.** Even at 4K they had only 1280 columns of real detail across, and looked blurry, most of all at 21:9 (#129, #130). DLSS and FSR pictures are sharper too.
- **Sharper shadows and car reflections** on graphics cards with 6 GB or more. `F1 > DETAIL` has more steps, and the game's own size.
- **Sharper tyre smoke, dust and spray.**
- **No more black dots and dashes along car doors and bonnets** above 720p.
- **DLSS and FSR turned on in `F1` are sharp at once.** Distant textures stayed blurry until the next start.
- **Black cars at Le Mans and other tracks with changing weather** should be gone (#117). We could not see the fault ourselves, so please tell us.
- **Some materials had no shadows on them;** now they do.

## Controllers

- **DualSense haptics:** `F1 > CONTROLLERS > DualSense haptics` (Light, Medium, Strong) replaces plain vibration in races. Each wheel has its place in your hands: kerbs, bumps, a tyre about to let go, locked and spinning wheels, grass, gear changes and hits. **Off by default,** because it has not been tried on a real controller yet. Please try it and tell us how it feels.
- **DualSense triggers** set to `Responsive` follow the car: the brake pulses with ABS, the throttle flutters with wheelspin.
- **Other controllers** can take their vibration from the car as well, and Xbox trigger rumble follows brakes and wheelspin.
- **Hotkeys on the controller** (#90): game speed, AI driver, ray tracing and saving the picture, with one button or two together such as L3 + R3. Off by default.

## New

- **Save the picture:** `F12` writes a PNG to `Pictures\Tourline 5`.
- **GT5 XL Edition (US disc `04.00`):** setup makes 02.11 from it with the official update packages you provide. Not tried on a real disc yet.
- **Data for dashboards, bass shakers and motion rigs:** `GT5P_TELEMETRY=dirt` or `outgauge`, for programs such as SimHub.

## Smoother

- **Steadier input delay with vsync on.** The game's clock now follows monitors of about 60, 120, 180 or 240 Hz. In a race on our 60 Hz test, frames waited a steady 18 ms or so for the screen; before, that drifted between 11 and 43 ms. Single frames can still be shown twice when one is late, about as often as before in that test. Faster monitors have only been simulated.
- **Frame Generation no longer costs speed while it is paused,** on a display that is too slow for generated frames.
- **No clicks when the sound falls behind** on a busy PC.
- **Sleeping CPU cores are woken** while the game is slow.

## Known issues

- **The first start after the update builds a few shaders again.** This can cause a few short stutters.
- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, set `RSX_FRAMES_IN_FLIGHT=1` and please send a debug report.

## Going back

| Change | Switch |
| --- | --- |
| Full width of detail | `RSX_SCENE_COPY=0` |
| Shadows, reflections, smoke | `RSX_SHADOW_SCALE=1`, `RSX_REFLECTION_SCALE=1`, `RSX_SMOKE_SCALE=1`, or `F1 > DETAIL` |
| Missing shadows on some materials | `RSX_SHADOW_TEXEL=0` |
| Small triangles on cars | `GT5P_KEEP_SMALL_TRIS=0` |
| Texture sharpness follows DLSS and FSR | `RSX_LIVE_MIP_BIAS=0` |
| Reflections at tracks with changing weather | `RSX_CUBE_RT_SLOTS=4` |
| Triggers follow the car | `PAD_DS_CAR=0` |
| Clock follows the monitor | `RSX_DISPLAY_LOCK=0` |
| Paused Frame Generation | `RSX_FG_PAUSE_FREE=0` |
| Sound, CPU cores, memory questions | `AUDIO_CONCEAL=0`, `GT5P_UNPARK=0`, `PS3_VM_PAGES=0` |
| XL Edition disc | `PT5_DISC_0400=0` |

## Download

`project-tourline-5-v0.8.3-windows-x64.zip`: 177,642,090 bytes, no game data.
SHA-256 `13eca156edb2988fbb04e0c67544eed60d7e6726c70f699208452375fd8e5598`

## Checks

- Built from the tag `v0.8.3` (`82bc3a3f`) with fresh profiles for both engines, 0 stale functions.
- Release gate: passed. Replay pictures identical over 60 and 600 frames, 8,000 SPU memory operations with no mismatch.
- Races, three runs each, alternating with 0.8.2 on an i5-12400F and RTX 4060, capped at 60, ray tracing off. Average, and the middle run in brackets:

| Scene | 0.8.3 | 0.8.2 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 58.3 FPS (58.1) | 56.9 FPS (58.5) |
| 01.04 solo time trial | 59.9 FPS (59.9) | 59.9 FPS (59.9) |
| 02.11 crowded Monza | 58.4 FPS (58.3) | 56.5 FPS (58.5) |

- That is about the same speed: 0.8.2 had one slow run at each Monza, which lowers its average.
- Windows Defender: no threats found.
- VirusTotal:
  - The ZIP: 1 of 63 engines (`Webroot=W32.Malware.gen`). `gt5.exe`: 1 of 68, and `gt5_211.exe`: 1 of 65, the same label as in 0.8.2.
  - `tourline5.exe`: 1 of 69 (`APEX=Malicious`, as in 0.8.2).
  - All DLLs in the ZIP: no detections. The two Microsoft detections of 0.8.2 are gone.
  - We believe these are false positives.
