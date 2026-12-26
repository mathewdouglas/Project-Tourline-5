# Project Tourline 5 — v0.8.7 Release Notes (2026-12-26)

Ray tracing that looks better, races that ask less of your processor, and a round of repairs. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are: this update does not prepare the shaders again.

## Ray tracing

- **Reflections show real textures.** Cars, walls and signs in a reflection have their own pictures instead of one flat colour, and car windows are reflected too.
- **Real headlights at night.** The cars' lamps come from the game's own data. Cars and walls throw shadows in their light.
- **Less noise.** Soft shading and bounced light are cleaner on roads and curved surfaces, and reach further outdoors. Tree shadows no longer break into dots on the paint of cars near you.
- **Trees in reflections up to 600 m away**, where there were flat dark patches.
- **Clearer reflections in motion** with DLSS and FSR, and a paused picture that gets cleaner by the moment.

Ray tracing is still experimental and off by default (`F1` > Ray Tracing).

## Faster

- **About 4% more frames in a full field** at Monza on 01.04, without a frame limit, on our i5-12400F and RTX 4060. You notice it most where the processor is the limit.
- A part of the PS3's system software that hands out work in races is native code now. Switched on and off within one race it gave 2.5% on 01.04 and 4.6% on 02.11.

## Changed

- **Automatic detail is off by default.** The game keeps the detail you set. If it is already saved as on in your settings, it stays on; switch it in `F1` > Detail.

## Repaired

- **A paused picture stands still with DLSS and FSR.** It shook slightly before, in Photo Mode too.
- **Xbox button pictures** have the right colours: B is red again and X is blue.
- **Mods install again** when the game's files are read from the disc and none of the files the mod replaces was copied to the PC.
- **Automatic detail on 50 Hz monitors** with V-Sync no longer lowers and raises the detail over and over.
- The garage repair writes the whole save before it replaces any part of it. Wheel effects of a DualSense come back in the next race after bad data. The clock is right around a change to or from summer time.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **With ray tracing, white lines in a reflection can break into dashes.**
- Not tested by us: 50 Hz monitors, handhelds and processors with few cores.

## Going back

| Change | Switch |
| --- | --- |
| Textures and windows in reflections | `RSX_RT_HIT_TEX=0`, `RSX_RT_GLASS=0` |
| Headlights | `RSX_RT_HEADLIGHTS=0` |
| Less noise, longer reach | `RSX_RT_DENOISE=0`, `RSX_RT_REACH=0`, `RSX_RT_SUN_CAR=0` |
| Trees in reflections | `RSX_RT_REFL_FAR=200`, `RSX_RT_PLAIN_HITS=0` |
| Reflections in motion, still pictures | `RSX_RT_REFL_MOVE=0`, `RSX_RT_STILL=0`, `RSX_STILL_STEADY=0` |
| Native code for handing out work | `GT5P_NATIVE_WWSJOB=0` |
| 50 Hz monitors | `GT5P_AUTO_DETAIL_MONITOR=0` |

The switches of the other speed changes are in `docs/progress-gt5.md`, 2026-12-26.

## Download

`project-tourline-5-v0.8.7-windows-x64.zip`: 179,577,845 bytes, no game data.
SHA-256 `511754fdf6125fac6b94839ec09a5d93d9f2e5084fc7ef4011b68cda05302bac`

## Checks

- Built from the tag `v0.8.7` (`8a85d39b`) with fresh profiles for both engines.
- Release gate: passed. Replay pictures identical over 60 and 600 frames.
- Races, three runs each, alternating with 0.8.6 on an i5-12400F and RTX 4060, capped at 60, ray tracing off (average):

| Scene | 0.8.7 | 0.8.6 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 59.9 FPS | 59.6 FPS |
| 01.04 solo time trial | 59.9 FPS | 59.9 FPS |
| 02.11 crowded Monza | 59.8 FPS | 58.5 FPS |

- With the cap there is little left to gain on this PC, and one slow run of 0.8.6 makes most of the 02.11 difference. The 4% above was measured without the cap: 86.7 against 83.6 FPS, four races each on 01.04, better in three of the four pairs.
- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 engine each, of 65 to 68 (`Webroot=W32.Malware.gen`, the same label as in 0.8.6).
  - `tourline5.exe`: 1 of 69 (`APEX=Malicious`, the same label as in 0.8.1 to 0.8.3; 0.8.6 had none).
  - All DLLs in the ZIP: no detections.
  - We believe these are false positives.
