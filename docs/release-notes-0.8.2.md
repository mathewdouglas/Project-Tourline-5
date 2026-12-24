# Project Tourline 5 — v0.8.2 Release Notes (2026-12-24)

Ray traced shadows no longer jump or cover the track, crowded races run faster, and `tourline5.exe` now backs up your save. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## Ray tracing (still experimental, off by default)

- **Shadows stay put.** In 0.8.1 they could flicker, jump or darken the whole track, depending on the camera view and on cars passing by. The sun's direction and the track's place were wrong in some pictures. This affected RT Shadows, RT Standard and RT Full.
- **The cockpit keeps the game's own light.**
- **The showroom has traced shadows, and reflections are sharp:** they are drawn at the full resolution, without regular bars.
- **Things that leave the picture keep casting their shadows.**

## Performance

- **Much faster on PCs with 4 to 8 CPU cores:** the game now shares all cores. Crowded Monza limited to 4 cores / 8 threads went from about 45 FPS in 0.8.1 to 63 on 01.04. On 02.11 a test build went from 29 to 46.
- **Automatic detail is on by default:** when a race cannot hold the frame rate, the least visible detail is lowered step by step, and comes back when there is room. Turn it off in `F1`.
- **Steadier frames:** work on the next frame no longer gets stuck behind the graphics thread, and new effects are prepared over several frames instead of one.
- **Faster when the graphics card is the limit:** crowded Monza on an RTX 4060 went from 46.7 to 56.0 FPS with RT Full at 1440p and DLSS Quality. Without ray tracing it gained about 20% at 4K (44 to 54 FPS) and 7% at 1440p (62 to 66). Used with ray tracing on or above 1080p. Not used while Frame Generation is on, or with four or fewer CPU threads.
- **On a display below 120 Hz, keep Frame Generation off:** it pauses itself there, but still keeps the change above from working.

## New

- **Save backups:** `tourline5.exe` copies your career save before the game starts, if it changed. **Restore a save.cmd** puts one back.
- **Update notice:** it tells you when a newer release is out. Nothing is downloaded for you.
- **AI driver:** press `F7` in a race and the game's own AI drives your car. Press it again to take over.
- **Short messages** for `F2` (game speed) and `F7`.
- **Shorter waits:** a race on 01.04 starts about 5 seconds sooner, and the start-up logos end as soon as the game is ready. Races on 02.11 load as before.
- Dealers, the page before a race and Photo Mode run at up to 60 FPS instead of 30.

## Known issues

- **A rare graphics error at a race start.** In testing, the graphics driver stopped responding in 2 of 47 race starts on 02.11 and the game closed. The cause is not known. It happened only with the change that prepares the next frame while the card draws. If it happens to you, set `RSX_FRAMES_IN_FLIGHT=1` and please send a debug report.
- **The sun glow fix for AMD and Intel cards has not been tried on such a card.** `RSX_SKY_TIE=0` turns it off.

## Going back

| Change | Switch |
| --- | --- |
| Sun, camera and cockpit of the ray traced shadows | `RSX_RT_SUN_VOTE=0`, `RSX_CAM_WORLD=0`, `RSX_RT_COCKPIT=0` |
| Showroom light, sharp reflections, things out of view, wheels | `RSX_RT_PROGRAM_LIGHT=0`, `RSX_RT_REFL_FULL=0`, `RSX_RT_KEEP=0`, `RSX_RT_WHEELS=0` |
| All CPU cores shared | `PS3_HOST_AVOID_PPU=1` |
| Automatic detail | `GT5P_AUTO_DETAIL=0`, or `F1` |
| Steadier frames | `SPURS_LANE_RACE_FREE=none`, `RSX_FP_BUILD_BUDGET_US=0`, `PS3_PPU_PRIO_LOW=lowest` |
| Next frame prepared while the card draws | `RSX_FRAMES_IN_FLIGHT=1` |
| Sun glow, hedges | `RSX_SKY_TIE=0`, `RSX_A2C_ALWAYS=0` |
| Shorter loading and logos | `GT5P_FAST_LOAD=1`, `GT5P_LOGOS=1` |
| 60 FPS screens | `GT5P_GAME_30FPS=1` |
| AI driver | `GT5P_AI_DRIVER=0` |
| Save backups, update notice | `PT5_SAVE_BACKUPS=0`, `PT5_UPDATE_CHECK=0` |

## Download

`project-tourline-5-v0.8.2-windows-x64.zip`: 177,359,160 bytes, no game data.
SHA-256 `88d43a7c64a3379ca22d81906ccedbb8c4581367f4856d2005f526801571f879`

## Checks

- Built from the tag `v0.8.2` (`a8dffa89`) with fresh profiles for both engines, 0 stale functions.
- Release gate: passed. Replay pictures identical over 60 and 600 frames, 8,000 SPU memory operations with no mismatch.
- Races, three runs each, alternating with 0.8.1 on an i5-12400F and RTX 4060, capped at 60, ray tracing off:

| Scene | 0.8.2 | 0.8.1 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 59.9 FPS | 58.3 FPS |
| 01.04 solo time trial | 59.9 FPS | 59.9 FPS |
| 02.11 crowded Monza | 59.4 FPS | 57.5 FPS |
| 01.04 crowded Monza, 4 cores / 8 threads, uncapped | 63.4 FPS | 44.8 FPS |

- Windows Defender: no threats found.
- VirusTotal:
  - The ZIP: 1 of 63 engines (`Webroot=W32.Malware.gen`, as in 0.8.1). `gt5.exe` and `gt5_211.exe`: 1 of 68 each, the same label.
  - `tourline5.exe`: 2 of 70 (`APEX=Malicious`, as in 0.8.1, and `Microsoft=Trojan:Win32/Wacatac.B!ml`).
  - `pt5_upscale_dlss.dll`: 1 of 70 (the same Microsoft label). Its source has not changed since 0.8.1, where it had none.
  - All other DLLs in the ZIP: no detections.
  - The Microsoft label comes from machine learning (`!ml`) and has been on our launcher before (0.1.15, 0.6.0, 0.6.1). Windows Defender on our PC finds nothing in the same files. We believe these are false positives.
