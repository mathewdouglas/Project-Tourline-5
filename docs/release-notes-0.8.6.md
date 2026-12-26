# Project Tourline 5 — v0.8.6 Release Notes (2026-12-26)

Much faster ray tracing, less memory, and a mouse that no longer gets stuck in the menus. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are: this update does not prepare the shaders again.

## Ray tracing

- **Much faster on Full.** Surfaces that have been in the picture for a moment take fewer rays, and rays find their way through the scene quicker. On an RTX 4060 with 4K output, DLSS Quality and everything on Full, the first gave about 29% more frames in a crowded race and the second about 12%. Where ray tracing is a smaller part of the work, the gain is smaller.
- **Reflections on a car right next to you no longer break up into dots** at 4K.

## Mouse in the menus

- **The game no longer gets stuck after going back from a car.** With the arrow over an empty part of the page, My Home could stop taking input.
- **Lists stay where they are.** In the dealerships, the used cars and the game's Options, what you point at is selected and the wheel moves the list. In Options, a click on a section opens it.
- **A right click goes back wherever the arrow is.** The page behind a message no longer reacts to the mouse.

## Memory

- **The game takes less memory.** In a race it asks Windows for about 650 MB less and uses 100 to 250 MB less.
- **Softer landing when the PC runs out of memory.** The game stops preparing graphics work ahead of time, gives back what it can spare and tells you to close other programs. We could only test this with a pretended shortage, so please tell us how it goes.

## Faster

- **Less processor work in races:** car geometry at 1080p without DLSS or FSR, sound, and the PS3's extra processors. A few percent in all; you notice it most where the processor is the limit.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). We saw it once more while testing 0.8.6, on 01.04 without ray tracing. If it happens to you, please send a debug report.
- **With DLSS or FSR the picture can jump a little while the game is paused and in Photo Mode.** This is planned for the next version.

## Going back

| Change | Switch |
| --- | --- |
| Faster ray tracing | `RSX_RT_SETTLED=0`, `RSX_RT_TLAS_TRACE=0` |
| Reflections on near cars | `RSX_RT_NEAR_NORMALS=0` |
| The mouse in the menus | `GT5P_MOUSE_KEEP_FOCUS=0`, `GT5P_MOUSE_LIST_VIEW=0` |
| Memory | `PS3_VM_LAZY=0`, `RSX_VPVB_MB=64`, `PS3_FS_VOLMAP_INSTALL=2` |
| Low memory | `PS3_MEM_WATCH=0` |
| Processor work | `SPU_IRQ_LJ=0`, `GT5P_W4_CULL_P3=0` |

## Download

`project-tourline-5-v0.8.6-windows-x64.zip`: 178,014,905 bytes, no game data.
SHA-256 `3d857aa293cf3bb82355f7a95ad70b58f4ddc89d450bdc28a73132087ba37fdb`

## Checks

- Built from the tag `v0.8.6` (`24e5dcf7`) with fresh profiles for both engines.
- Release gate: passed. Replay pictures identical over 60 and 600 frames.
- Races, three runs each, alternating with 0.8.5 on an i5-12400F and RTX 4060, capped at 60, ray tracing off (average):

| Scene | 0.8.6 | 0.8.5 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 59.8 FPS | 59.0 FPS |
| 01.04 solo time trial | 59.9 FPS | 59.9 FPS |
| 02.11 crowded Monza | 58.1 FPS | 58.6 FPS |

- With the cap and without ray tracing there is little left to gain on this PC; these differences are within the spread from run to run. The ray tracing gains above were measured without the cap, on and off in turn within one race.
- Memory in a crowded 02.11 race, four runs each: 3,871 to 3,367 MB asked for, 2,036 to 1,801 MB in use, from taking memory when it is first used. The smaller buffer adds about 170 MB asked for.
- The reflections on near cars were seen right on 01.04. In the 02.11 test race no car came that close.
- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 engine each, of 64 to 68 (`Webroot=W32.Malware.gen`, the same label as in 0.8.5).
  - `tourline5.exe` and all DLLs in the ZIP: no detections.
  - We believe these are false positives.
