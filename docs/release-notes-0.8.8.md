# Project Tourline 5 — v0.8.8 Release Notes (2026-12-27)

HDR, Intel XeSS, a driver's seat you can move, and many repairs for mouse, keyboard and controllers. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are: this update does not prepare the shaders again.

**If your processor has four threads or fewer, please update.** 0.8.7 could hang the graphics card on the way into a race on such PCs. That is repaired.

## New

- **HDR output**, off by default: `F1` > HDR. Lamps, the sun on paint and bright sky go above white instead of being cut off, on a monitor that Windows runs in HDR. Menus and the HUD keep their brightness.
- **Intel XeSS**, a third upscaler beside NVIDIA DLSS and AMD FSR: `F1` > Video > Upscaler. It is best on Intel Arc, where Automatic now chooses it. The download is about 60 MB larger because of Intel's file.
- **The driver's seat**: `F1` > Cockpit moves the eye up and down, forward and back and to the side, and tilts the view.
- **01.04 has the picture options of 02.11**: bloom and analogue dials in every view, and the chase view of "CAR5", in `F1` > Patches.

## Mouse, keyboard and controllers

- **The mouse works in the menus of a race and in replays.** Moving it brings up the replay's bar. After a race, a click ends the replay that plays by itself, so you no longer need a controller to leave it.
- **Menus move one step per key press**, and the mouse wheel works for lists that go sideways too (`Shift` with the wheel).
- **Started through Steam**, the game asks Steam for its controllers directly. This is meant to help with late, stuck or skipping input with a Steam Controller, Steam Link or Steam Input (#132). We have no Steam Controller to test with: if you have one, please tell us how it goes.
- `F1` > Controllers is three pages now, and long `F1` pages scroll.

## Repaired

- **Fast cars no longer tear with AMD's Frame Generation.** A car close to you could break into shifted copies at high speed.
- **Clean picture edges in replays**: no more bluish strip along the bottom or noise at the right edge.
- **The AI driver** (`F7`) switched on in the starting grid no longer drives off before the start, and your car is no longer stuck after switching it off again.
- **Closer to the PS3's arithmetic**: some calculations round as on the PS3. This may help ghosts and demos that leave the track; we have not seen that proven yet. A Monza replay saved with an older version plays the same in our test; other old replays and ghosts could differ.
- The right stick camera works with the rear mirror switched off. A muted sound channel no longer plays at full volume. Keys no longer stick after switching windows.

## Faster

- **Less processor work for cars** on PCs with more than 12 GB of memory: a car part that comes again is drawn from memory, with exactly the same shape. On our PC the frame rate in a full field stays that of 0.8.7.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **With ray tracing, white lines in a reflection can break into dashes.**
- The first race with HDR is slower while its shaders are made.
- **Started through Steam**, a real Xbox controller has no trigger vibration.
- Not tested by us: Intel Arc, Steam Controllers, 50 Hz monitors, handhelds and processors with few cores. The repair for four threads or fewer was tested on our PC in the same mode.

## Going back

| Change | Switch |
| --- | --- |
| Kept car parts | `GT5P_CAR_KEEP=0` |
| Mouse in race menus and replays, sideways wheel | `GT5P_MOUSE_RACE_MENUS=0`, `GT5P_MOUSE_SCROLL_V2=0` |
| One step per key press | `PAD_KBD_MENU_STICK=1` |
| Controllers through Steam | `PAD_STEAM=0` |
| XeSS chosen by Automatic | `RSX_UPSCALER_AUTO_XESS=0` |
| Real motion for Frame Generation | `RSX_MV_PAIR=0` |
| Picture edges in replays | `RSX_PART_TEX_LOW=0` |
| AI driver in the grid | `GT5P_AI_DRIVER_SAFE_START=0` |
| Driver's seat, scrolling `F1` pages | `GT5P_SEAT_ADJUST=0`, `GT5P_SETTINGS_SCROLL=0` |

## Download

`project-tourline-5-v0.8.8-windows-x64.zip`: 240,142,861 bytes, no game data.
SHA-256 `ba8bb14f9e25e0b19424a6923ce46fd9025da39c2ebe125ec7c427d7512ad5ea`

## Checks

- Built from the tag `v0.8.8` (`c9d78ea1`) with fresh profiles for both engines.
- Release gate: passed. Replay pictures identical over 60 and 600 frames. New in the gate: a race the way PCs with four threads or fewer draw, on both versions.
- Crowded Monza at 1080p without the frame cap, alternating with 0.8.7 on an i5-12400F and RTX 4060, ray tracing off (average):

| Version | 0.8.8 | 0.8.7 | Races each |
| --- | ---: | ---: | ---: |
| 01.04 | 89.2 FPS | 88.7 FPS | 4 |
| 02.11 | 84.5 FPS | 85.4 FPS | 7 |

- These differences are smaller than those between two races of the same version. For 02.11 the first race of each of two sets is left out: it was slow with whichever version came first (57.6 FPS with 0.8.8, 59.5 with 0.8.7).
- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 engine each, of 66 and 67 (`Webroot=W32.Malware.gen`, the same label as in 0.8.7).
  - `tourline5.exe`: 1 of 69 (`Microsoft=Trojan:Win32/Detplock`). The label is new; 0.8.2, 0.8.4 and 0.8.5 had another one from Microsoft. Windows may warn about the launcher.
  - All DLLs in the ZIP: no detections.
  - We believe these are false positives.
