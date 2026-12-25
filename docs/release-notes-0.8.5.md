# Project Tourline 5 — v0.8.5 Release Notes (2026-12-26)

Look around with the right stick, a mouse that works in every menu, smoke that stays behind the cars, wet roads that mirror the scene, and faster crowded races. It covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

## New

- **Look around with the right stick.** Turn it on in `F1 > CONTROLLERS > Look around (right stick)`. In the chase view the camera swings around your car; from the cockpit, bonnet and roof you turn your head. Let go and the view returns. `All around` takes the right stick from the game during races, where it accelerates and brakes by default. `Left and right` leaves it to the game as well.

## Mouse in the menus

- **The arrow moves as fast as your screen.** It used to follow the menus' frame rate.
- **Sliders and open lists of choices take the mouse,** such as Traction Control, downforce and tyres. Hold the left button on the bar, or turn the wheel. A click beside it confirms, a right click cancels.
- **The item you point at is the chosen one,** also in the menu before a race.
- **Pages such as Driving Options no longer scroll away under the arrow.** The wheel scrolls them.

## Picture

- **Smoke, dust and spray stay behind cars and out of the cockpit** with DLSS and FSR.
- **Wet roads mirror the lamps, buildings and cars in front of you,** as the game means them to. No ray tracing needed.
- **Sharp also with a smaller Screen Size** in the game's own display settings (#130).
- **Steady picture with Unlock FPS.** The world no longer shakes behind the cockpit, and clouds move at the right speed.
- **Ray tracing:**
  - Dealerships: full paint colour, a shadow that stays with the light, and no dark patches on the backdrop.
  - Cleaner sun shadows, without the grey rim around trees and under cars.
  - No blue glow around the driving line at night.
- **No rainbow stripes on cars** in dealerships and menus.

## Faster

- **Crowded races,** most of all on processors with 10 or more threads. The checks below have the numbers.
- **The rear mirror costs less.** It uses simpler models sooner.
- **Ray tracing leaves out work the picture does not need,** which gives the processor more time.
- **Graphics cards with a slow driver: smoother first laps** (#120). The game prepares what the cars and tracks need once, before the first start. This can take ten minutes or more and about 2 GB of disk space; `Enter` stops it, and the next start goes on. We could only test this with a simulated slow driver, so please tell us how it goes.
- **Changing the upscaler mode** no longer prepares everything again, and a break from playing no longer costs you what the game has learned.

## Known issues

- **With DLSS or FSR at `Quality` to `Ultra Performance`, the first start after the update prepares shaders once more.** Later changes between these modes are quick.
- **The 02.11 car list could end with a graphics error,** also without ray tracing. It came with the sharper car reflections, but we do not know why. Outside races they are now drawn at the game's own size. If it still happens to you, please send a debug report.
- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, set `RSX_FRAMES_IN_FLIGHT=1` and please send a debug report.

## Going back

| Change | Switch |
| --- | --- |
| The mouse in the menus | `GT5P_MOUSE_HW_CURSOR=0`, `GT5P_MOUSE_SLIDERS=0`, `GT5P_MOUSE_HOVER_SELECT=0`, `GT5P_MOUSE_PAGE_SCROLL=1` |
| Smoke and dust | `RSX_DEPTH_COPY_OWN=0` |
| Wet roads | `RSX_PART_TEX=0` |
| Smaller Screen Size | `RSX_SCENE_COPY=0`, `RSX_SCREEN_MARGIN=0` |
| Unlock FPS | `RSX_SCENE_PACE=0`, `GT5P_UNLOCK_OWN_DT=0` |
| Dealerships with ray tracing | `RSX_RT_ROOM_WALLS=1`, `RSX_RT_ROOM_AO=1`, `RSX_RT_SUN_VOTE=1` |
| Sun shadows, glow at night | `RSX_RT_SUN_CRISP=0`, `RSX_RT_GLOW_KEEP=0`, `RSX_RT_NIGHT_TRACK=0` |
| Rainbow stripes | `RSX_RT_EVICT_WW_EDGE=0` |
| Reflections outside races | `RSX_REFLECTION_MENUS=1` |
| Work left out with ray tracing | `GT5P_RT_SAVE=0` |
| Crowded races, 10 or more threads | `GT5P_CAR_GATE=0`, `GT5P_EARLY_GEOMETRY=0`, `RSX_PREDRAW_THREAD=0` |
| Crowded races, all processors | `SPU_COH_ACK_STRIPES=0`, `GT5P_SPU_PM_CHAIN=0`, `GT5P_SPU_MERGE=0`, `SPU_SMC_RUNS=0` |
| Rear mirror | `GT5P_MIRROR_DETAIL=100` |
| Slow drivers | `GT5P_DISC_PAIRS=0`, `RSX_PSO_PROBE=0` |
| Upscaler modes, learned pipelines | `RSX_MODES_SHARE=0`, `GT5P_DISC_SETUPS=0`, `RSX_PSO_RECIPE_PLAY_DAYS=0` |

## Download

`project-tourline-5-v0.8.5-windows-x64.zip`: 178,256,367 bytes, no game data.
SHA-256 `cdc0465c4170a900fe0e18e0c2b27dca02e4351574c3ed552e53ed8fbd96410e`

## Checks

- Built from the tag `v0.8.5` (`a6b53b6e`) with fresh profiles for both engines.
- Release gate: passed. Replay pictures identical over 60 and 600 frames.
- Races, three runs each, alternating with 0.8.4 on an i5-12400F and RTX 4060, capped at 60, ray tracing off (average):

| Scene | 0.8.5 | 0.8.4 |
| --- | ---: | ---: |
| 01.04 crowded Monza | 59.6 FPS | 59.6 FPS |
| 01.04 solo time trial | 60.0 FPS | 59.9 FPS |
| 02.11 crowded Monza | 58.9 FPS | 56.1 FPS |

- With the cap there is little left to gain on this PC, and one slow run of 0.8.4 makes up most of the difference on 02.11. The gain shows where the processor is the limit. Test builds of 01.04 at crowded Monza without the cap: 71.3 to 76.6 FPS with all 12 threads, and about 5% more with 8 threads from another set of changes.
- The 02.11 car list on the later test builds: opened 15 times, no graphics error. An earlier one had it once.
- Look around was tried with a simulated stick, not with a real controller.
- Windows Defender on our PC: no threats found.
- VirusTotal:
  - The ZIP, `gt5.exe` and `gt5_211.exe`: 1 engine each, of 65 to 68 (`Webroot=W32.Malware.gen`, the same label as in 0.8.4).
  - `tourline5.exe`: 1 of 69 (`Microsoft=Trojan:Win32/Wacatac.B!ml`, as in 0.8.4). Windows may warn about the launcher.
  - All DLLs in the ZIP: no detections.
  - We believe these are false positives.
