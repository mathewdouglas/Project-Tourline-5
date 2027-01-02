# Project Tourline 5 — v0.9.2 Release Notes (2027-01-02)

Ray-traced shadows and sky light without the game's painted shading ("Rays only"), headlights for every car in view at night, wheel offset, further spray and dust, faster crowded races, and fixes for NVIDIA driver crashes, wrong car-list colours and rain-distorted lamps. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are. From 0.9.0 the launcher can install this version by itself: System > Updates > Update now.

## New

- **Ray tracing: shadows and light from the rays alone.** Gran Turismo 5 has shadows and shade painted on its tracks and cars, and ray tracing came on top of them. `F1` > Picture > Ray tracing > Shadows and light > **Rays only** leaves the painted ones out: every shadow, and how much of the sky each surface sees, is traced. On the track, for RT Shadows, Standard and Full; costs about 0.2 to 0.4 ms a picture on an RTX 4060. Off as before by default. The first race with it builds its shaders once.
- **At night every car in view lights the road (#142).** The game has room for four cars' headlights, so cars a little further ahead drove without. With **Shadows and light > Rays only**, up to ten more cars in view get theirs from the rays, with shadows.
- **Wheel offset (#147).** Moves the wheels of your car, or of every car, further out or in, front and rear on their own, from 40 mm in to 100 mm out (`F1` > Driving > Car). For looks only: the car drives the same. On the track and in replays, not in the menus.
- **Spray and dust further away (#142).** In the game, cars more than about 130 m ahead throw up almost no spray, dust or tyre smoke. `F1` > Detail > **Spray and dust distance** takes that up to four times as far. As the game by default.

## Faster

- **Smoother first moments of a race:** the graphics card slows itself down while a race loads and then needs up to half a second to wake, which made five pictures in a row late. It is woken a moment before the race is drawn now. Not on battery, and not for graphics built into the processor.
- **About 3% faster in crowded races on PCs with four processor threads (`01.04`):** dozens of the game's threads that only wait woke 500 times a second each to look for work. Now one is woken when there is some.
- **Less processor work in crowded races:** handing a picture to the graphics card takes about 8% less time with 16 cars, because what each car and track part needs is remembered from one picture to the next.

## Repaired

- **Street lamps and headlights in the rain no longer turn round, striped or cut in half above 1080p (#142):** once cars threw up spray or smoke, the enlarged smoke picture covered the lamps' glow table behind it in memory, so lamps read the smoke instead.
- **Cars in the wrong colour for a second in the car lists (#142):** going back to a car (such as the GT-R '07 or Cobra 427) could show it bright blue, or with blue stripes and wheels, because its paint was read from a picture the last car had left in memory.
- **A crash on the way from a race back to the menus (#148, new in 0.9.0):** while a new shader was being built, the game could be drawn with a picture that had just been thrown away, and the graphics driver crashed (`nvwgf2umx.dll` on NVIDIA). Rare, and more likely with reflections set to 2x or 4x.
- **With ray tracing, the top left corner of the picture was left out:** in an area of about 40% by 24% of the picture there were no traced shadows, reflections or corner shading, with a straight edge where it ended.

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
| Rays only (shadows and sky light) | `RSX_RT_OWN_LIGHT=0`, `RSX_RT_OWN_NIGHT=1` |
| Extra car headlights at night | `RSX_RT_ALL_LIGHTS=0` |
| Wheel offset | `GT5P_WHEEL_OFFSET=0` |
| Spray and dust distance | `GT5P_SPRAY_DISTANCE=100` |
| Wake graphics card before race | `RSX_GPU_WARM=0` |
| Waiting game threads sleep until needed | `PS3_LWCOND_PUMP_WAKE=0` |
| Remember pipeline across frames | `RSX_PSO_KEEP_MEMO=0` |
| Lamps in the rain above 1080p | `RSX_RT_GUEST_EXTENT=0` |
| Wrong colours in car lists | `RSX_RT_ALIAS_LAYOUT=0` |
| Stand-in shader texture lifetime (#148) | `RSX_SRV_SHADOW=0`, `RSX_SRV_UNITS_FRESH=0` |
| Ray tracing top-left corner | `RSX_RT_CORNER=0` |

## Download

`project-tourline-5-v0.9.2-windows-x64.zip`: 244,629,402 bytes, no game data.
SHA-256 `b31fce03f9651eeec4f1c4150730794fe0faef7d6035f4a1c860e1afe1a18ad5`

**If your antivirus removes a file, such as `pt5_upscale_fsr.dll` or `tourline5.exe`:** this is most likely a false alarm. Restore the file in your antivirus, or extract the ZIP again. Your saves and settings are kept.

The Linux AppImage is built from this ZIP after the release and appears here a little later.

## Checks

- Built from `33e5917c` with fresh PGO profiles for both engines (`0` stale functions).
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.96 FPS on 01.04 and 59.53 FPS on 02.11. Slow graphics driver (`RSX_RACE_PREDICT=1`): 60.00 FPS (32 files scanned).
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each, in turn with `0.9.1`:

| Race | 0.9.2 | 0.9.1 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.98 FPS | 59.80 FPS |
| Alone on the track, 01.04 | 60.02 FPS | 59.99 FPS |
| Full field at Monza, 02.11 | 59.90 FPS | 59.66 FPS |

- Not tested with this version: two-player races, and "Rays only" on an AMD card.
- Windows Defender on our PC: no threats found (on both the ZIP and `pt5_upscale_fsr.dll` individually).
- VirusTotal, 1 detection each on four files, which we believe to be false positives:
  - The ZIP, `gt5.exe` and `gt5_211.exe` (of 67, 68 and 67): `Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.9.1`.
  - `pt5_upscale_fsr.dll` (of 69): `Microsoft=Trojan:Win32/Wacatac.B!ml`, a guess by a machine-learning model. `pt5_upscale_dlss.dll` had it in `0.9.1`, `tourline5.exe` in `0.9.0`, and `pt5_upscale_xess.dll` in `0.8.12`; all three have no detections now.
  - All other files: no detections.
