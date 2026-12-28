# Project Tourline 5 — v0.8.9 Release Notes (2026-12-28)

A launcher window, a new `F1` menu, cleaner and faster ray tracing, and Frame Generation that costs less. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are: this update does not prepare the shaders again.

## New

- **The launcher has a window**, made for a controller and just as good with a keyboard or a mouse. Settings, mods, saves, game files, storage, updates and problem reports are in one place, and setup tells you at once when something is wrong with a folder. "Skip this window next time" starts the game right away.
- **A new `F1` menu** in the same look: six pages instead of fourteen, every setting explained, and the game's picture stays in view. The old one is still there: System > Menus > Menu style > Original.
- **Controllers click lightly in the menus.** A DualSense over Bluetooth plays a real click. It can be made stronger or switched off.
- **Race adjustments (RA) with the right stick:** while the RA menu is open the right stick works it and the camera waits.
- **"Preparing shaders" can be skipped with a controller.**

## Ray tracing

- **One shadow for each car.** The game's own, coarser shadow no longer shows beside the traced one, and at quality Ultra a fast car's shadow is sharp and stays with it.
- **The car selection page** has a traced shadow and floor reflection: sharp, in the car's own shape.
- **Faster:** about a quarter less work for the graphics card in our test race at 3440x1440. In a full field at 720p on 01.04 that was 9% less graphics card time a frame, and hardly more FPS.
- **Cleaner:** thin lines on cars without an upscaler, shadows of distant fences and trees, reflections of door handles and mirrors, and menus without stripes. Dark cars no longer have pale patches in their paint.

## Frame Generation

- **It follows the game's speed.** On a monitor below about 120 Hz it used to stay paused. Now it comes on while the game is too slow to fill the monitor.
- **It costs much less when the graphics card is the limit:** on an RTX 4060 at 3440x1440 with ray tracing on Full, 43 shown FPS became 57.
- **New option: "More than the monitor shows"**, off by default. Extra frames are always made, so 70 FPS become 140 on a 100 Hz monitor too.

## Repaired

- **Two-player races are sharp** (#107): each half is drawn at your resolution.
- **Glass:** the hangar windows behind the main menu no longer flicker black, and headlamps no longer look empty.
- **HDR on 02.11:** the starting grid page no longer drops to a few FPS.
- **Messages, the speed sign and the FPS counter** are part of the picture now, for programs that stream only that. We have not tried Steam Link itself.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife race the game shows when it is left alone. DLSS or FSR Quality helps most: in our test on an RTX 4060 at 3440x1440, 56 FPS in place of 41 with DLAA.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- Not tested by us: 3x and 4x Frame Generation, two-player races on 02.11, Intel Arc, Steam Controllers, handhelds, processors with few cores, and the new shadows at night, in rain and in tunnels.

## Going back

| Change | Switch |
| --- | --- |
| Launcher window | `PT5_LAUNCHER_UI=0` |
| `F1` menu | `GT5P_MENU_STYLE=original` |
| Clicks in menus | `PAD_MENU_HAPTICS=0` |
| Race adjustments with the right stick | `GT5P_RA=0` |
| Messages in the picture | `GT5P_NOTES_IN_PICTURE=0` |
| One shadow for each car | `RSX_RT_ONE_SHADOW=0`, `RSX_RT_SUN_NATIVE=0` |
| Car selection page | `RSX_RT_FLOOR=0` |
| Faster ray tracing | `RSX_RT_HALF=0`, `RSX_RT_GLOW_DAY=1`, `RSX_RT_NEW_RAYS=6`, `RSX_RT_LEAF_RAYS=0` |
| Frame Generation follows the speed, costs less | `RSX_FG_ADAPT=0`, `RSX_FG_OVERLAP=0`, `RSX_FG_PACE=0` |
| Two-player races | `RSX_SPLIT_SCREEN=0` |
| Glass | `RSX_SELF_FRESH=0` |

## Download

`project-tourline-5-v0.8.9-windows-x64.zip`: 237,678,359 bytes, no game data.
SHA-256 `1fb8c9ef5fbe3c1787838a4deede4b1c3a823a3846b6f6498e5eb86ca56613c5`

## Checks

- Built from the tag `v0.8.9` (`7b4dca00`) with fresh profiles for both engines.
- Release gate: passed. Replay pictures identical over 60 and 600 frames. A race the way PCs with four threads or fewer draw passed on both versions.
- Races at 720p with the 60 FPS limit, ray tracing off, alternating with 0.8.8 on an i5-12400F and RTX 4060, three each (average):

| Race | 0.8.9 | 0.8.8 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.94 FPS | 59.74 FPS |
| Alone on the track, 01.04 | 59.95 FPS | 59.95 FPS |
| Full field at Monza, 02.11 | 59.80 FPS | 58.83 FPS |

- The first race of each version of the game is always the slowest, and it was one with 0.8.8 (59.35 and 56.92 FPS). Without those two the versions are level. We did not compare them without the frame limit this time.
- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 engine each, of 65 and 68 (`Webroot=W32.Malware.gen`, the same label as in 0.8.8).
  - `tourline5.exe`: 1 of 70 (`Microsoft=Trojan:Win32/Wacatac.B!ml`), the label it had in 0.8.2, 0.8.4 and 0.8.5. Windows may warn about the launcher.
  - All DLLs in the ZIP: no detections.
  - We believe these are false positives.
