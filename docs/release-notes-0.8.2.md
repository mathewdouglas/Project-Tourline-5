# Project Tourline 5 — v0.8.2 Release Notes (DRAFT)

<!-- Draft. Open before the release: the lines marked CHECK, the download and the checks. -->

Ray traced shadows no longer jump or cover the track, crowded races run faster, and `tourline5.exe` now backs up your save. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## Ray tracing (still experimental, off by default)

- **Shadows stay put.** In 0.8.1 they could flicker, jump or darken the whole track, depending on the camera view and on cars passing by. The sun's direction and the track's place were wrong in some pictures. This affected RT Shadows, RT Standard and RT Full.
- **The cockpit keeps the game's own light.**
- **The showroom has traced shadows, and reflections are sharp:** they are drawn at the full resolution, without regular bars.
- **Things that leave the picture keep casting their shadows.**

## Performance

- **Faster when the graphics card is the limit:** crowded Monza with RT Full at 1440p and DLSS Quality went from 46.7 to 56.0 FPS on an RTX 4060. Used with ray tracing on or above 1080p. Not used while Frame Generation is on, or with four or fewer CPU threads.
- **On a display below 120 Hz, keep Frame Generation off:** it pauses itself there, but still keeps the change above from working.
- CHECK: the CPU changes of the other branch, measured again on the merged build.

## New

- **Save backups:** `tourline5.exe` copies your career save before the game starts, if it changed. **Restore a save.cmd** puts one back.
- **Update notice:** it tells you when a newer release is out. Nothing is downloaded for you.
- **AI driver:** press `F7` in a race and the game's own AI drives your car. Press it again to take over.
- **Short messages** for `F2` (game speed) and `F7`.
- **Shorter waits:** a race on 01.04 starts about 5 seconds sooner, and the start-up logos end as soon as the game is ready. Races on 02.11 load as before.
- Dealers, the page before a race and Photo Mode run at up to 60 FPS instead of 30. CHECK: animation speed.

## Going back

| Change | Switch |
| --- | --- |
| Sun, camera and cockpit of the ray traced shadows | `RSX_RT_SUN_VOTE=0`, `RSX_CAM_WORLD=0`, `RSX_RT_COCKPIT=0` |
| Showroom light, sharp reflections, things out of view, wheels | `RSX_RT_PROGRAM_LIGHT=0`, `RSX_RT_REFL_FULL=0`, `RSX_RT_KEEP=0`, `RSX_RT_WHEELS=0` |
| Next frame prepared while the card draws (known issue: a rare graphics device error at a race start) | `RSX_FRAMES_IN_FLIGHT=1` |
| Shorter loading and logos | `GT5P_FAST_LOAD=1`, `GT5P_LOGOS=1` |
| 60 FPS screens | `GT5P_GAME_30FPS=1` |
| AI driver | `GT5P_AI_DRIVER=0` |
| Save backups, update notice | `PT5_SAVE_BACKUPS=0`, `PT5_UPDATE_CHECK=0` |

## Download

CHECK

## Checks

CHECK
