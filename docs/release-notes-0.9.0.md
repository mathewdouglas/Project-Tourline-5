# Project Tourline 5 — v0.9.0 Release Notes (2027-01-01)

Your own race display, shorter pit stops, your disc as an ISO, a launcher that updates itself, and night, mirror and shadow repairs. Covers both **01.04** (`gt5.exe`) and **02.11** (`gt5_211.exe`).

Your settings, saves and prepared shaders stay as they are. A few parts of the picture are set up once more, the first time they are drawn.

## New

- **Your own race display.** Move, resize or hide the map, dials, tires, fuel, times, the list of drivers and more, in `F1` > Race display. It changes while you race.
- **A second map with the whole track,** next to the small one that turns with the car: `F1` > Race display > Part > Map of the whole track. Turn it on before a race.
- **Pit stops:**
  - "Don't Change" in the tire lists keeps the tires that are on the car.
  - Triangle lets you leave at once with the fuel that is in by then. Without new tires or another driver, that is about 2 seconds in the box instead of 11. `F1` > Controllers has the button.
- **Your disc as an ISO.** The launcher takes a decrypted `.iso` as well as a folder. The game reads from the image, so you need no second copy of 20 GB. Encrypted images are refused, and nothing here decrypts one.
- **The launcher can update itself.** "Update now" downloads the new version, checks it, puts it in place and starts again. Saves, settings and game data are not touched, and if it fails you keep the version you have. System > Updates can also do it without asking; that is off until you turn it on. **You still install 0.9.0 by hand:** the versions after it can come this way.
- **Linux AppImage (experimental)** with every release, on the download page.

## Repaired

- **Street lamps glow as they should (#142).** Their rays were missing, and on 02.11 the glow was a box with hard edges.
- **Door mirrors and other reflections are no longer black in the shade (#142).**
- **No yellow-green outlines on badges, chrome and mirrors any more (#142).**
- **Cars throw shadows on themselves again,** such as the mirror's on the door, and the sun no longer shines through a car's floor (#142).
- **No more stair-shaped stripes of shade on the paint (#142).**
- **Replays in 1080p and above:** no bright bands at the bottom and right edge, and the motion blur fades in instead of starting at a hard line (#142).
- **Scratches stay on the side of the car that was hit (#142).** They used to show on the other side too.
- **No black flash for each car when you take several gift cars at once (#142).**
- **Moza R9 and other direct drive wheels are found (#144).** Windows lists some of them as a joystick, and they were passed over. Moza, Fanatec, Simucube, Simagic, Cammus and Asetek bases now count as wheels. We have no R9 to try it with. If no wheel is found, `F1` > Wheel says what Windows lists instead.
- **Linux: mods can be installed and the launcher can update itself (#143).** Both needed a Windows tool that Wine does not have.
- **Linux: music no longer stops after about a second.** Not tried on Linux with this version yet.
- **While a shader is still being built,** its stand-in no longer reads graphics memory it must not read (from 0.8.10). On NVIDIA we saw no harm from it; other cards may have shown wrong pictures.
- **After a "graphics error" the log says more:** whether the card was reading memory that had already been freed, and which. We measured no cost in FPS.

## Known issues

- **A rare graphics error at a race start** (from 0.8.2, cause not known). If it happens to you, please send a debug report.
- **15 FPS on the page before a race with Frame Generation, on an RX 570 (#120).** We could not reproduce it. If it happens to you, turn Frame Generation off, and please send a debug export: the log now has the graphics card's own time.
- **Ray tracing on Full is heavy in dense forests**, such as the Nordschleife demo, and at true 4K. DLSS or FSR Quality helps most.
- **Still open from #142:** car reflections in the windows of buildings, and sound that starts late or drops out. We could not reproduce either.
- **With ray tracing, white lines in a reflection can break into dashes.**
- **At a low frame rate, text on signs can warp in generated frames.**
- Ray tracing and upscalers do not run in two-player races.
- On Linux we do not test the game ourselves. One player of `0.8.12` stays on a black screen after the title (#134); the cause is not known.

## Going back

| Change | Switch |
| --- | --- |
| Your own race display | `GT5P_HUD_EDIT=0` |
| Keep the tires at a pit stop | `GT5P_PIT_KEEP_TIRES=0` |
| Leave the pits early | `GT5P_PIT_GO=0` |
| Disc as an ISO | `PT5_DISC_ISO=0` |
| The launcher updates itself | `PT5_SELF_UPDATE=0` |
| Night lights | `RSX_TEX_ALL_FORMATS=0` |
| Reflections in the shade | `RSX_REMAP_ALL_ZERO=0` |
| Outlines | `RSX_ZS_LIVE=0` |
| Cars' own shadows | `RSX_DEPTH_PASS_KEEP=0` |
| Stripes of shade | `RSX_POLY_OFFSET=0` |
| Replays | `RSX_RT_TALL=0`, `RSX_BLUR_SOFT=0` |
| Scratches | `RSX_CLIP_UNTESTED=0` |
| Gift cars | `RSX_SPLIT_KEEP=0` |
| More makes of wheel | `PS3_WHEEL_MAKES=0` |
| Own ZIP reader | `PT5_UNZIP=0` |
| Linux: music | `PS3_FS_READ_FLUSH=1` |
| Stand-in shaders' memory | `RSX_SRV_SHADOW=0` |
| Report after a graphics error | `RSX_DRED=0` |

## Download

`project-tourline-5-v0.9.0-windows-x64.zip`: 244,161,716 bytes, no game data.
SHA-256 `d316019ed646c22d3201eb5e08ef75a0ef489b0ce13a4509c355ada8959c3da2`

**If your antivirus removes `tourline5.exe`:** this is most likely a false alarm. Restore the file in your antivirus, or extract the ZIP again. Your saves and settings are kept.

The Linux AppImage is built from this ZIP after the release and appears here a little later.

## Checks

- Built from `9e466e47` with fresh PGO profiles for both engines.
- Picture checks: the 60-frame and 600-frame replays are identical to earlier releases, and so is the 8,000-operation SPU test. One frame in flight, as with few CPUs: 59.93 FPS on both versions.
- Races at 720p with the 60 FPS limit, ray tracing off, on an i5-12400F and RTX 4060, three each, in turn with `0.8.8`:

| Race | 0.9.0 | 0.8.8 |
| --- | ---: | ---: |
| Full field at Monza, 01.04 | 59.93 FPS | 59.93 FPS |
| Alone on the track, 01.04 | 59.94 FPS | 59.94 FPS |
| Full field at Monza, 02.11 | 59.84 FPS | 59.09 FPS |

- Not tested with this version: two-player races.
- Windows Defender on our PC: no threats found.
- VirusTotal, 1 detection each on four files, which we believe to be false positives:
  - The ZIP, `gt5.exe` and `gt5_211.exe` (of 53, 68 and 67): `Webroot=W32.Malware.gen`, the same label as in `0.8.8` to `0.8.13`.
  - `tourline5.exe` (of 69): `Microsoft=Trojan:Win32/Wacatac.B!ml`, a guess by a machine-learning model. `0.8.10` and some earlier versions had it too, `0.8.13` did not.
  - All DLLs: no detections.
