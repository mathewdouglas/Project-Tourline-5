# Project Tourline 5 — v0.9.1 Release Notes (2027-01-01)

Every dial on its own, less delay on 01.04, faster crowded races with ray tracing, and repairs to the lake at Autumn Ring, signs at night and tunnel lamps. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are. From 0.9.0 the launcher can install this version by itself: System > Updates > Update now.

## New

- **Each dial on its own (#145).** The round speedometer, the speed in numbers, the rev counter, the gear and warning lights, the pedals and the boost gauge can be moved, resized or hidden one by one: `F1` > Race display > Part.
- **Round or digital dials in every view (#145),** also in the hood and chase views: `F1` > On screen > Speedometer and rev counter.
- **Race display, finer (#145).** Parts move by single pixels and sizes change by 1%. Hold the button to go faster; it stops by itself at the game's own place.
- **Problem reports with video.** With `F1` > System > Help > Record for a report turned on, `F8` also saves the last 10 seconds as a video, and the game's own replay of the race. Nothing is sent anywhere: the ZIP stays on your PC until you attach it. **The replay holds your driver name.**

## Faster

- **Crowded races with ray tracing:** 19% more FPS in the first 15 seconds of a 16-car race at Monza (RTX 4060, 1440p, Full, DLSS Quality). At night and in snow we measured no difference.
- **Fewer small stutters with ray tracing,** when leaves, fences and grilles come into view for the first time.
- **Less delay between the controller and the picture on `01.04`:** about 12 ms less at 60 FPS, 101 instead of 113 ms from the button to the screen. A finished picture is shown at once instead of one refresh later. In crowded races it goes back by itself when pictures come unevenly. Not with ray tracing, Unlock FPS, the 30 FPS cap or four or fewer CPU threads, and not on `02.11` yet: there, as in those cases, only about 5 ms are gained.
- **Turning ray tracing or the upscaler on or off no longer costs a slow race.** The shaders known from your races are made for the new setting while you are in the menus.

## Repaired

- **The lake at Autumn Ring reflects properly (reported in #146).** It showed blocks with hard upright edges.
- **Road signs and message boards no longer flicker at night (#142),** such as "Attention, junction ahead" and the green signs at Special Stage Route 5.
- **The glow around tunnel lamps no longer flashes on and off as you drive past (#142).**
- **Starting `gt5.exe` by itself opens `tourline5.exe`,** which knows where your game is, instead of stopping with "The game files were not found" (#138). If an antivirus removed `tourline5.exe`, the message says so.
- **After a graphics error the next start writes down what the graphics card is drawing,** so that a second report shows where it stopped (#146). That start runs a little slower.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **15 FPS on the page before a race with Frame Generation, on an RX 570 (#120).** We could not reproduce it. If it happens to you, turn Frame Generation off, and please send a debug export.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo, and at true 4K. DLSS or FSR Quality helps most.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- On Linux we do not test the game ourselves.

## Going back

| Change | Switch |
| --- | --- |
| Finer steps in the race display | `GT5P_HUD_FINE=0` |
| Video and replay in a report | `GT5P_REPORT_VIDEO=0`, `GT5P_REPORT_REPLAY=0` |
| Ray tracing speedups | `RSX_RT_LIST_OWN=0`, `RSX_RT_MASK_FAST=0` |
| Less delay | `GT5P_SHOW_EARLY=0`, `PAD_READ_LATE=0` |
| Shaders made again after a changed setting | `RSX_PSO_VARIANTS=0` |
| The lake | `RSX_PART_TEX_NARROW=0` |
| Signs at night | `RSX_DEPTH_EXACT=0`, `RSX_POLY_OFFSET_SIZE=0` |
| Tunnel lamps | `RSX_BLOOM_STEADY=0` |
| `gt5.exe` opens the launcher | `PT5_HANDOVER=0` |
| Report after a graphics error | `PT5_LAUNCHER_DRED=0` |

## Download

`project-tourline-5-v0.9.1-windows-x64.zip`: 244,433,095 bytes, no game data.
SHA-256 `a61e3ecf1c899fab210ed5f9460db47091dfff70e268e86ed8e92768ba4a72ec`

**If your antivirus removes a file, such as `pt5_upscale_dlss.dll` or `tourline5.exe`:** this is most likely a false alarm. Restore the file in your antivirus, or extract the ZIP again. Your saves and settings are kept.

The Linux AppImage is built from this ZIP after the release and appears here a little later.

## Checks

- Built from `db8edd40` with fresh PGO profiles for both engines.
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.73 FPS on 01.04 and 59.93 FPS on 02.11.
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each, in turn with `0.8.8`:

| Race | 0.9.1 | 0.8.8 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.91 FPS | 59.75 FPS |
| Alone on the track, 01.04 | 60.02 FPS | 59.95 FPS |
| Full field at Monza, 02.11 | 59.62 FPS | 59.46 FPS |

- Not tested with this version: two-player races, and the ray tracing speedups on an AMD card.
- Windows Defender on our PC: no threats found.
- VirusTotal, 1 detection each on four files, which we believe to be false positives:
  - The ZIP, `gt5.exe` and `gt5_211.exe` (of 65, 68 and 68): `Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.9.0`.
  - `pt5_upscale_dlss.dll` (of 69): `Microsoft=Trojan:Win32/Wacatac.B!ml`, a guess by a machine-learning model. `tourline5.exe` had it in `0.9.0` and `pt5_upscale_xess.dll` in `0.8.12`; both have no detections now.
  - All other files: no detections.
