# Project Tourline 5 — v0.8.1 Release Notes (2026-12-23)

Hardware ray tracing did not start in 0.8.0. This release fixes that, makes ray tracing look better, and is faster on PCs with few CPU cores. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## Ray tracing (still experimental, off by default)

- **RT Shadows, RT Standard and RT Full now run.** In 0.8.0 the game quietly used the simpler screen-space effect instead. `F1` now shows which mode is running, or why it is not.
- **Everything in the scene is traced.** About half of it was missing from shadows and reflections before, and the work for the CPU is now far smaller.
- **Ray traced light replaces the game's own light instead of being laid over it.** A shadow takes away only the sunlight, so shaded areas keep their colour. Car paint, glass and chrome show the real road, kerbs and other cars.
- **Shadows reach into the distance:** they stopped at a hard line about 70 m ahead, and now fade out softly between 600 and 1,200 m.
- **See-through fences and foliage** no longer cast solid shadows, the rear-view mirror keeps its own picture, and the sun's shadows have realistic edges.
- The `RSX_RT_*` tuning switches work.
- Correction to the 0.8.0 notes: bounced light is part of RT Full only, not RT Standard.

Ray tracing needs a graphics card with DXR 1.1. The first start after turning it on prepares the game's shaders again for ray tracing: about 17 minutes on a 6-core CPU, against about 9 without it. Press Enter to skip, and the rest continues at the next start.

**Known limits:** things outside the picture are reflected without their textures, things outside the picture may not cast a shadow into it, and some surfaces can show light speckle.

## Performance

- **Faster on PCs with few CPU cores:** crowded Monza limited to 4 cores gained about 6% on 01.04 and 8% on 02.11. PCs that were already fast see no real change in frame rate.
- **A short stall about ten times a second is gone.** It was most visible with the frame rate uncapped.

## Going back

| Change | Switch |
| --- | --- |
| Ray tracing corrections | `RSX_RT_FIX=0` |
| Whole scene traced | `RSX_RT_MESH=0` |
| Shadow distance | `RSX_RT_SHADOW_DIST=0` |
| See-through fences and foliage | `RSX_RT_CUTOUT=0` |
| Replacing the game's own light | `RSX_RT_SPLIT=0` |
| Stall fix | `GT5P_CONTROLS_RANGE_CACHE=0` |

Players who leave ray tracing off keep the shaders they already built.

## Download

`project-tourline-5-v0.8.1-windows-x64.zip`: 177,112,987 bytes (0.8.0 was 232 MB), 142 files, no game data.
SHA-256 `b633ac9a3c8b663c173cb20b4a8640ea48db785c16873c14904888d469929684`

## Checks

- Built from the tag `v0.8.1` (`baa08813`) with fresh profiles for both engines, 0 stale functions.
- Release gate: passed. Replay pictures identical over 60 and 600 frames, 8,000 SPU memory operations with no mismatch.
- Races, three runs each, alternating with 0.8.0 on an i5-12400F and RTX 4060, ray tracing off:

| Scene | 0.8.1 | 0.8.0 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 59.6 FPS | 59.6 FPS |
| 01.04 solo time trial | 59.9 FPS | 59.9 FPS |
| 02.11 crowded Monza | 59.2 FPS | 55.8 FPS (one slow run; 57.8 without it) |

- Windows Defender: no threats found.
- VirusTotal:
  - The ZIP: 2 of 66 engines (`Webroot=W32.Malware.gen`, as in 0.8.0, and `VirIT=Win95.Marburg`, which is new). VirIT was in none of the detections on the programs scanned separately. We believe both are false positives.
  - `gt5.exe` and `gt5_211.exe`: 1 of 68 each (Webroot, as in 0.8.0).
  - `tourline5.exe`: 1 of 70 (`APEX=Malicious`, as in 0.8.0).
  - All other DLLs in the ZIP: no detections.
