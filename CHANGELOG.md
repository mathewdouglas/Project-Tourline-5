# Changelog

All notable changes to this port. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [SemVer](https://semver.org/).

## [Unreleased]

## [0.9.2] - 2027-01-02

### Added

- **Ray tracing: shadows and light from the rays alone.** Gran Turismo 5 has shadows and shade painted on its tracks and cars, and ray tracing came on top of them. `F1` > Picture > Ray tracing > Shadows and light > Rays only leaves the painted ones out: every shadow, and how much of the sky each surface sees, is traced. On the track, for RT Shadows, Standard and Full; it costs 0.2 to 0.4 ms a picture on an RTX 4060. Off as before by default. The first race with it builds its shaders once.
- **At night every car in view lights the road (#142):** the game has room for four cars' headlights, so cars a little further ahead drove without. With Shadows and light > Rays only, the rest get theirs from the rays, with shadows (`RSX_RT_ALL_LIGHTS=0` leaves them out).
- **Wheel offset (#147):** moves the wheels of your car, or of every car, further out or in, front and rear on their own, from 40 mm in to 100 mm out (`F1` > Driving > Car). For looks only: the car drives the same. On the track and in replays, not in the menus. (`GT5P_WHEEL_OFFSET=0` removes it)
- **Spray and dust further away (#142):** in the game cars more than about 130 m ahead throw up almost no spray, dust or tyre smoke. `F1` > Detail > Spray and dust distance takes that up to four times as far. As the game by default. (`GT5P_SPRAY_DISTANCE`)

### Changed

- **Smoother first moments of a race:** the graphics card slows itself down while a race loads and then needs up to half a second to wake, which made five pictures in a row late. It is woken a moment before the race is drawn now (`RSX_GPU_WARM=0` goes back). Not on battery, and not for graphics built into the processor.
- **About 3% faster in crowded races on PCs with four processor threads (`01.04`):** dozens of the game's threads that only wait woke 500 times a second each to look for work. Now one is woken when there is some (`PS3_LWCOND_PUMP_WAKE=0` goes back).
- **Less processor work in crowded races:** handing a picture to the graphics card takes about 8% less time with 16 cars, because what each car and track part needs is remembered from one picture to the next (`RSX_PSO_KEEP_MEMO=0` goes back).

### Fixed

- **Street lamps and headlights in the rain no longer turn round, striped or cut in half above 1080p (#142):** once cars threw up spray or smoke, the enlarged smoke picture covered the lamps' glow table behind it in memory, so lamps read the smoke instead (`RSX_RT_GUEST_EXTENT=0` goes back).
- **Cars in the wrong colour for a second in the car lists (#142):** going back to a car could show it bright blue, or with blue stripes and wheels, because its paint was read from a picture the last car had left in memory (`RSX_RT_ALIAS_LAYOUT=0` goes back).
- **A crash on the way from a race back to the menus (#148, new in 0.9.0):** while a new shader was being built, the game could be drawn with a picture that had just been thrown away, and the graphics driver crashed (`nvwgf2umx.dll` on NVIDIA). Rare, and more likely with reflections set to 2x or 4x.
- **With ray tracing the top left corner of the picture was left out:** in an area of about 40% by 24% of the picture there were no traced shadows, reflections or corner shading, with a straight edge where it ended (`RSX_RT_CORNER=0` goes back).

## [0.9.1] - 2027-01-01

### Added

- **Problem reports with video:** with `F1` > System > Help > Record for a report turned on, `F8` also saves the last 10 seconds as a video, and the game's own replay of the race, so we can see what you saw. Nothing is sent anywhere: the ZIP stays on your PC until you attach it. The replay holds your driver name. (`GT5P_REPORT_VIDEO=0` and `GT5P_REPORT_REPLAY=0` leave them out)

- **Each dial on its own (#145):** the round speedometer, the speed in numbers, the rev counter, the gear and warning lights, the pedals and the boost gauge can be moved, resized or hidden one by one, besides all together as before (`F1` > Race display > Part).
- **Round or digital dials in every view (#145):** the game picks them by the view. Now you can choose one kind for all, also in the hood and chase views (`F1` > On screen > Speedometer and rev counter).

### Changed

- **Race display, finer (#145):** parts move by single pixels and sizes change by 1% instead of 20 pixels and 10%. Hold the button to go faster; it stops by itself at the game's own place. (`GT5P_HUD_FINE=0` goes back)
- **Turning ray tracing or the upscaler on or off no longer costs a slow race:** the shaders the game knows from your races are made for the new setting while you are in the menus, about 20 seconds for a few races (`RSX_PSO_VARIANTS=0` goes back).
- **Faster crowded races with ray tracing:** the list of car and track parts that the rays can hit is made in half the time (`RSX_RT_LIST_OWN=0` goes back).
- **Fewer small stutters with ray tracing:** the holes in leaves, fences and grilles are worked out about 45 times as fast. Before, each new texture of that kind took 6 ms or more of one picture (`RSX_RT_MASK_FAST=0` goes back).
- **Less delay between the controller and the picture (`01.04`):** about 12 ms less at 60 FPS (101 instead of 113 ms from the button to the screen). A finished picture is shown at once instead of one refresh later, and the controller is read just before the game needs it. Not with ray tracing, Unlock FPS, the 30 FPS cap or four or fewer CPU threads, where only the second part applies, and it pauses by itself when pictures come unevenly. On `2.11` pictures are not shown early yet, because they came less evenly there; `GT5P_SHOW_EARLY=1` turns it on. (`GT5P_SHOW_EARLY=0` and `PAD_READ_LATE=0` go back)
- **After a graphics error the next start writes down what the graphics card is drawing,** so that a second report shows where it stopped (#146). That start runs a little slower (`PT5_LAUNCHER_DRED=0` goes back).

### Fixed

- **The lake at Autumn Ring reflects properly (reported in #146).** It showed blocks with hard upright edges: besides its own reflection it read old pictures that lay beside it in memory. Both game versions (`RSX_PART_TEX_NARROW=0` goes back).
- **Road signs and message boards no longer flicker at night (#142),** such as "Attention, junction ahead" and the green signs at Special Stage Route 5. (`RSX_DEPTH_EXACT=0` and `RSX_POLY_OFFSET_SIZE=0` go back)
- **The glow around tunnel lamps no longer flashes on and off as you drive past (#142).** (`RSX_BLOOM_STEADY=0` goes back)
- **Starting `gt5.exe` by itself opens `tourline5.exe`,** which knows where your game is, instead of stopping with "The game files were not found" (#138, `PT5_HANDOVER=0` goes back). If an antivirus removed `tourline5.exe`, the message says so.

## [0.9.0] - 2027-01-01

### Added

- **Your own race display (`01.04` and `2.11`):** move, resize or hide the map, dials, tires, fuel, times, the list of drivers and the rest, in `F1` > Race display. It changes while you race.
- **A second map with the whole track,** next to the small one that turns with the car (`F1` > Race display > Part > Map of the whole track; turn it on before a race).
- **Pit stops:** "Don't Change" in the tire lists keeps the tires that are on the car (`GT5P_PIT_KEEP_TIRES=0` goes back), and Triangle lets you leave at once with the fuel that is in by then. Without new tires or another driver it also ends the wait for the crew: about 2 seconds in the box instead of 11 (`GT5P_PIT_GO=0` goes back, `F1` > Controllers has the button).

- **Your disc as an ISO:** the launcher takes a decrypted `.iso` as well as a folder. Nothing is unpacked: the game reads from the image, so it needs no second copy of 20 GB. Encrypted images are refused, and nothing here decrypts one (`PT5_DISC_ISO=0` goes back).
- **The launcher can update itself:** "Update now" downloads the new version, checks it, puts it in place and starts again. Saves, settings and game data are not touched, and if anything goes wrong you keep the version you have. In the launcher under System > Updates it can also do so by itself; that is off until you turn it on (`PT5_SELF_UPDATE=0` goes back to the download page only). The first version that can be updated this way is this one.
- **Linux AppImage with every release:** it is built, tested and added to the download page by itself, and RecompLauncher on Linux can use it.

### Fixed

- **Street lamps glow as they should (#142).** Their rays were missing, and on 2.11 the glow was a box with hard edges. (`RSX_TEX_ALL_FORMATS=0` goes back)
- **Door mirrors and other reflections are no longer black in the shade (#142).** (`RSX_REMAP_ALL_ZERO=0` goes back)
- **No yellow-green outlines on badges, chrome and mirrors any more (#142).** (`RSX_ZS_LIVE=0` goes back)
- **Cars throw shadows on themselves again,** such as the mirror's on the door, and the sun no longer shines through a car's floor (#142). (`RSX_DEPTH_PASS_KEEP=0` goes back)
- **No more stair-shaped stripes of shade on the paint (#142).** (`RSX_POLY_OFFSET=0` goes back)
- **Replays in 1080p and above:** no bright bands at the bottom and right edge, and the motion blur fades in instead of starting at a hard line (#142). (`RSX_RT_TALL=0`, `RSX_BLUR_SOFT=0` goes back)
- **Scratches stay on the side of the car that was hit (#142).** They used to show on the other side too. (`RSX_CLIP_UNTESTED=0` goes back)
- **No black flash for each car when you take several gift cars at once (#142).** (`RSX_SPLIT_KEEP=0` goes back)
- **Moza R9 and other direct drive wheels are found (#144):** Windows lists some as a joystick without "wheel" in the name, and they were passed over. Now Moza, Fanatec, Simucube, Simagic, Cammus and Asetek bases count as wheels (`PS3_WHEEL_MAKES=0` goes back). Not tried with a real R9 yet.
  When no wheel is found, `F1` > Wheel says what Windows lists instead.
- **Linux (Wine): mods can be installed and the launcher can update itself (#143).** Both needed `tar.exe`, which Wine does not have; the launcher unpacks ZIPs itself there (`PT5_UNZIP=0` goes back, `1` always).
- Pictures drawn with the stand-in shader while the real one is still being built no longer read graphics memory that must not be read (new in 0.8.10). NVIDIA's driver put up with it; on other cards the result was up to the driver (`RSX_SRV_SHADOW=0` goes back).
- When the graphics card is lost ("graphics error"), the log now says whether it was reading memory that had already been freed, and which. No cost in FPS measured (`RSX_DRED=0` turns it off).
- Linux (Wine): music no longer stops after about a second (`PS3_FS_READ_FLUSH=1` goes back). Not tested on Linux with this version yet.

## [0.8.13] - 2026-12-31

### Performance

- Less CPU work in races: the code of 29 of the PS3's SPU programs, 16 in 01.04 and 13 in 02.11, is built in a new way that keeps values in the PC's registers.
  At a crowded Monza about 4% more FPS and 8% less CPU work in 01.04, about 5% and 9% in 02.11 (`GT5P_SPU_WHOLE=0` goes back).
- `2.11` races load about half a second sooner on PCs with four logical CPUs: the game's files are unpacked by native code (`GT5P_UNPACK=0` goes back). No difference on faster PCs.
- The game's sound work runs before its other work, so it keeps more in reserve when the PC is busy (`PS3_SOUND_FIRST=0` goes back).

### Added

- **Mouse and keyboard in Photo Travel and Photo Mode (`01.04` and `2.11`):** everything there can be clicked now: places, positions, the prompts, the camera menu.
  While framing, drag to look around, use the wheel to zoom and click the picture to shoot; right click goes back. W A S D walk (with Shift slower), Q and E tilt, Space shoots, F focuses, C opens the camera menu, V is AE lock.
  The prompts show these keys, or your controller's buttons. `GT5P_MOUSE_PHOTO_SPEED=50` makes the mouse half as fast, `GT5P_MOUSE_PHOTO=0` goes back.
- The log names what made a race stutter: once a minute a `[pace]` line has the FPS, the long pictures and what the three longest waited for. Please add the log to reports about stutter (`GT5P_PACE_LOG=0` turns it off).

- Debug export (`F1` > System) includes all your settings: the settings file, without your player name, and every switch that is set. Before, many were missing, such as Unlock FPS and automatic detail (`GT5P_DEBUG_SETTINGS=0` goes back).

### Fixed

- **More room for photos with Master Mod (`01.04` and `2.11`):** with more than 12 GB of memory the buffer for raw vertices is 64 MB, not 48; the photo we tested needs 45.6. And `RSX_VPIB_MB` works now: `0.8.12` named it but did not read it. Rollback: `RSX_VTXGPU_MB=48`, `RSX_VPIB_MB=16`.
- **Linux AppImage (experimental):** the game's window uses X11 or XWayland when there is one (`PT5_WINE_WAYLAND=1`: Wayland directly), and the first start no longer builds shaders for three to four hours under Wine (`GT5P_DISC_PAIRS=1` builds them all).

## [0.8.12] - 2026-12-30

- **Ray tracing in Ahrweiler - Winter (`01.04` and `2.11`):** the falling snow made this Photo Travel place very slow with ray tracing on. 0.8.10 was meant to fix that but did not. On an RTX 4060 at 1080p with DLSS Quality it now holds 60 FPS, where it fell to 16. The snow still falls as before; only the rays pass through it. True 4K without DLSS, FSR or XeSS remains heavy. Rollback: `RSX_RT_SPECK=0`.
- **Photo Mode shows the photo while it is taken and after (#106, `01.04` and `2.11`):** the picture flickered and looked far too bright while a photo was being taken, and the finished photo came up red, shifted and smeared for two seconds. Now the screen fades as on a PS3 and the photo appears as it is saved. The saved files were right before, too, except with Master Mod (next line). Rollback: `RSX_PHOTO_SCREEN=0`, `RSX_TEX_PITCH_CHECK=0`.
- **Photos with Master Mod are no longer black (`2.11`):** with ray tracing off, every photo came out black, on the screen and in the saved file. Photo Mode draws the most detailed models, and together with the mod they did not fit into our buffers; what came last was left out. The index buffer is twice as large now (32 MB more system and video memory). Correction: this entry also named a larger vertex buffer and the switch `RSX_VPIB_MB`; neither is in 0.8.12, and this change cannot be switched off there.
- **A crash after saving a photo (#108, `01.04` and `2.11`):** the game could delete the photo's camera while a picture was still being prepared from it. The two wait for each other now. Rollback: `GT5P_CAMERA_KEEP=0`.

## [0.8.11] - 2026-12-30

- **No more crash while a race loads (#135, #137, #139, #140; `01.04` and `2.11`):** on PCs whose graphics driver builds pipelines slowly, the game reads the race's cars and track ahead of time to prepare them. It read a file once more after giving its memory back, so a race with a car or track file over 8 MB could end the game with an access violation. Mods with detailed cars made this likely. In 0.8.7 to 0.8.10.
- **Automatic detail holds 60 better on weaker PCs (`01.04` and `2.11`, F1 > DETAIL, still off by default):** it now looks at how busy the processor is and simplifies distant cars before the frame rate drops, not after. Distant cars come first because they save the most and are the hardest to see; shadows, scenery and crowd stay much longer. The presets Balanced, Light and Handheld work the same way, and Handheld keeps the cars' shadows and reflections. Rollback: `GT5P_AUTO_DETAIL_LADDER=1`.
- **Automatic detail helps slow graphics cards too (`01.04` and `2.11`):** with DLSS, FSR or XeSS on, it draws the 3D picture one mode smaller at a time (Quality, Balanced, Performance) while the graphics card cannot keep up, and returns to your mode when there is room. Rollback: `GT5P_AUTO_DETAIL_SCALE=0`.
- **Changing the DLSS or FSR mode no longer pauses the game (`01.04` and `2.11`):** each change took 60 to 95 ms. Rollback: `RSX_UPSCALE_KEEP=0`.
- **A rare crash right after the start (`01.04` and `2.11`):** the search for steering wheels and the search for controllers could get in each other's way inside Windows. They take turns now, and the wheel search no longer repeats all the time. A wheel plugged in later is still found within seconds. Rollback: `PS3_DINPUT_LOCK=0`.
- **Linux AppImage (experimental):** newer Wine (11.23), with which setup and its error messages work; starting it twice during the first start no longer damages its Wine folder; and what Wine reports goes to `logs/appimage.log`, which problem reports include. Rollback: `PT5_APPIMAGE_LOG=0`, `PT5_PROGRESS_RETHROW_DIRECT=0`.

## [0.8.10] - 2026-12-29

- **Linux Wine / Proton support and experimental AppImage packaging (`01.04` and `2.11`):** detects Wine automatically (`PT5_WINE=0` rollback) to avoid `MEM_WRITE_WATCH` page-fault overhead, skip Windows core-parking/Event Log calls, add Linux folder shortcuts in setup, fall back to software Direct2D if needed, and keep the install directory strictly read-only (`RSX_UPSCALE_LOGS_IN_EXE=1` rollback; `PT5_APPIMAGE=0` rollback). Added reproducible AppImage packaging (`scripts/release/package_appimage.py` and `.github/workflows/appimage.yml`) bundling pinned 64-bit Wine, VKD3D-Proton, and DXVK.
- **Launcher startup without a recent Visual C++ Redistributable (`tourline5.exe`):** bundled `msvcp140_atomic_wait.dll` alongside the other Visual C++ runtime DLLs in the player ZIP (0.8.9 omitted it, preventing `tourline5.exe` from launching on PCs without an up-to-date VC++ 2015–2022 Redistributable), and added an automated PE import check during packaging so missing VC++ runtime DLLs are caught before release.
- **Faster renderer frame preparation and lower memory footprint (`01.04` and `2.11`):** skipped redundant volatile-texture snapshot scans, lazily cached per-unit texture constant-buffer metadata, added a persistent 2,048-table content-addressed static SRV pool with `GetDesc`-free descriptor writes, avoided allocating the unused interpreter mirror descriptor heap unless interpreter mirror mode is requested, and trimmed split-submit FP constant copies to the submitted range. About +4.8% uncapped FPS on crowded Monza (`GT5P_AB=8f`, 312 pairs) with less CPU work on `rsx-prep` and `present-tables`. Rollback: `RSX_TEX_SNAP_FAST=0`, `RSX_VP_CB_TEX_CACHE=0`, `RSX_SRV_TABLE_POOL=0`, `RSX_SRV_FAST_DESC=0`, `RSX_SRV_MIRROR_LAZY=0`, `RSX_SPLIT_FPCB_PARTIAL=0`.
- **More reliable `F1` race pause (`01.04` and `2.11`, including Master Mod):** opening `F1` during a race now checks live driving and menu-render state instead of relying only on the `RaceStart` file marker (`55/04`) and a heap scan for `mListBox`, and mouse-pointer tap cleanup can no longer clear `F1`'s `Start` pulse. Rollback: `GT5P_SETTINGS_PAUSE_LIVE=0`.
- **Crash on CPUs without AVX2 when RAM is above 12 GB (#136, `01.04` and `2.11`):** kept car parts (`GT5P_CAR_KEEP`) tagged its 128-bit AES hash with `avx2`, emitting `vpbroadcastq` and crashing with `0xC000001D` on Sandy/Ivy Bridge CPUs (e.g. Core i5-2500). It now targets `sse4.1,aes` with a runtime AES-NI check and a portable 64-bit fallback for CPUs without AES-NI. Switch: `GT5P_CAR_KEEP_AES=0` forces the fallback.
- **Ray tracing in heavy snow scenes (`01.04` and `2.11`):** scenes with falling snow particles (such as Ahrweiler - Winter) could flood the ray tracer's scene with ~1,800 moving snow draws, saturating the 2,048-instance cap and dropping FPS sharply. Small non-world draw swarms, tiny dummy/irradiance cubemaps on blended draws, and single-frame BLAS build bursts are now guarded, and a per-frame `[dxr]` log bug from `0.8.9` is fixed. Rollback: `RSX_RT_SWARM_CAP=0`, `RSX_RT_GLASS_CUBE=0`, `RSX_RT_NEW_MESHES=0`.
- **No more freezes while other programs are busy (`01.04` and `2.11`):** menus could stand still for seconds, and a page could load until the other program was done, for example during a virus scan or an update. The game's main thread and its helpers waited behind every other program. Rollback: `PS3_PPU_PRIO_REST=idle` and `RSX_SHADER_WORKER_PRIO_RACE=idle`.

## [0.8.9] - 2026-12-28

- **A launcher window (`01.04` and `2.11`):** `tourline5.exe` opens a window now, made for a controller and just as good with a keyboard or a mouse. Play is chosen already. It closes when the game opens and only comes back if the game crashed, froze or stopped with an error.
  - **Settings** with presets that suit your PC, **mods**, **saves**, the **game files**, storage, updates and problem reports are its pages. Your own `F12` pictures are the background.
  - **A new player** sees one page with only what is still missing. Set up with RecompLauncher there is nothing to do, and RecompLauncher never shows the window.
  - **Setup tells you at once when something is wrong:** a wrong or incomplete disc folder, a disc that needs the other game version, a folder that cannot hold the storage, or a missing engine is named when you choose it, not minutes later. Rollback: `PT5_SETUP_CHECKS=0`.
  - **One bar over the whole setup,** with "Step 2 of 5" and the time left. You can stop at any time. A failed download offers "Try again" and the download page. Rollback: `PT5_SETUP_STEPS=0`.
  - **After a crash:** start in safe mode (without mods, ray tracing, upscaling and Frame Generation, once), report it on GitHub, or save the report.
  - "Skip this window next time" starts the game right away. `Shift`, or Start on a controller, held at the start brings the window back. `--play` and `--launcher` do the same for shortcuts, and System makes both on your desktop.
  - Controllers click lightly at each step, as in the new `F1` menu: Settings > Controls > Menu vibration. A DualSense over Bluetooth plays a real click, as in PS5 menus. Rollback: `PAD_MENU_HAPTICS=0` (none), `PAD_MENU_CLICK=0` (plain vibration).
  - The `.cmd` files still work. They will be removed in a later version. Rollback: `PT5_LAUNCHER_UI=0`.

- **A new `F1` menu (`01.04` and `2.11`)** in the look of the launcher: six pages instead of fourteen, and the game's picture stays in view beside the settings.
  - Every setting is explained in a sentence, with all of its choices, whether the graphics card or the processor works for it, and whether it needs a restart. Numbers are sliders with a mark at the normal value.
  - Square (`X` on the keyboard) shows the whole picture with only the chosen setting, which can still be changed. The button symbols follow the controller or keyboard in use.
  - The question before quitting, messages and the shader badges have the same look.
  - "Preparing shaders" at the first start looks like the launcher: sharp at every size, with the step it is at and the minutes left. `Enter` now also works while the disc is still being read, and a controller can skip it too: the page shows its button. Rollback: `GT5P_PREP_PAGE_STYLE=0`, `GT5P_PREP_PAGE_PAD=0`.
  - Controllers click lightly at each step, in both styles: Controls > Feel > Menu vibration (Off, Light, Medium, Strong). Rollback: `PAD_MENU_HAPTICS=0`.
  - The old menu is still there: System > Menus > Menu style > Original. Rollback: `GT5P_MENU_STYLE=original`.

- **Two-player races are sharp (#107, `01.04` and `2.11`):** each half, and each car on the car page, is drawn at your resolution with multisampling. It used to stay at half of 720p. Ray tracing, DLSS, FSR and XeSS do not run in two-player races. Rollback: `RSX_SPLIT_SCREEN=0`.
- **Glass no longer shows an old picture (`01.04` and `2.11`):** the hangar windows behind the main menu flickered black, and some headlamps looked empty. Rollback: `RSX_SELF_FRESH=0`.
- **Ray tracing in menus (`01.04` and `2.11`):** no more stripes through shadows and floors behind the main menu and in the opening car show, no light that jumps, and no shade left behind on a turning car. Rollback: `RSX_RT_ROOM_CAR=0`, `RSX_RT_ROOM_MIRROR=0`, `RSX_RT_DEPTH_SNAP=0`, `RSX_RT_STILL_NEW=0`.
- **Ray tracing: clean thin lines on cars (`01.04` and `2.11`):** without an upscaler, door gaps, bonnet edges and lamp trims were rows of dots with ray tracing on. Your multisampling setting (MSAA) now works together with ray tracing. It costs some graphics card time; SMAA in `F1` is the faster choice. Rollback: `RSX_RT_MSAA=0`.
- **Ray tracing: even shadows from distant fences and trees (`01.04` and `2.11`)** instead of dark specks on the grass. Rollback: `RSX_RT_SOFT_HOLES=0`.
- **Ray tracing: smoother reflections of door handles and mirrors in a car's own paint (`01.04` and `2.11`).** Rollback: `RSX_RT_REFL_AA=0`.
- **Ray tracing: reflections on cars outdoors are no longer too bright (`01.04` and `2.11`):** dark cars had pale patches and washed-out trees in their paint. Rollback: `RSX_RT_REFL_LIGHT=1`.
- **Ray tracing: a car's shade on the road no longer trails behind it at speed (`01.04` and `2.11`).** Rollback: `RSX_RT_CAR_SHADE=0`.
- **Frame Generation follows the game's speed (`01.04` and `2.11`):** on a monitor below about 120 Hz it used to stay paused. Now it comes on while the game is too slow to fill the monitor (on 100 Hz: below about 50 FPS) and pauses again at the limit. Rollback: `RSX_FG_ADAPT=0`.
- **New: "More than the monitor shows"** under Frame Generation in `F1`, off by default: extra frames are always made, so 70 FPS become 140 on a 100 Hz monitor too. The monitor shows the newest one, and Vsync does not hold the game back. Switch: `RSX_FG_OVER`. Without Vsync the made-up frames are now spaced evenly instead of being replaced at once (`RSX_FG_PACE=0`: as before).
- **Car selection page with ray tracing (`01.04` and `2.11`):** the car's shadow and its reflection in the floor are traced, sharp and in the car's own shape, as bright as the game's. Rollback: `RSX_RT_FLOOR=0`.
- **One shadow a car with ray tracing (`01.04` and `2.11`):** the game's own, coarser shadow no longer shows beside the traced one. With ray tracing quality Ultra, a fast car's traced shadow is now sharp and stays with the car (`RSX_RT_SUN_NATIVE=0`: as before). Rollback: `RSX_RT_ONE_SHADOW=0`.
- **Ray tracing is faster where it was slowest (`01.04` and `2.11`):** in forests, in the shade and at high speed it takes about a quarter less of the graphics card's time, with the same picture. Rollback: `RSX_RT_HALF=0`, `RSX_RT_GLOW_DAY=1`, `RSX_RT_NEW_RAYS=6`, `RSX_RT_LEAF_RAYS=0`.
- **Frame Generation costs much less when the graphics card is the limit (`01.04` and `2.11`):** the processor prepares the next frame while the card draws, as it already did without it. RTX 4060 at 3440x1440 with RT Full: 43 shown FPS become 57. Rollback: `RSX_FG_OVERLAP=0`.
- **HDR: the starting grid page of `2.11` no longer drops to a few FPS** and no longer fills the graphics card's memory. Rollback: `RSX_HDR_KEEP=0`.
- **Race adjustments (RA) with the right stick (`01.04` and `2.11`):** while the RA menu is open the right stick works it and the camera waits. A button for the menu can be chosen in `F1` > Hotkeys. Rollback: `GT5P_RA=0`.
- **Messages, the speed sign and the FPS counter are part of the picture (`01.04` and `2.11`),** so that programs which stream only the game's picture can show them too. Rollback: `GT5P_NOTES_IN_PICTURE=0`.

## [0.8.8] - 2026-12-27

- **Crash on the way into a race on PCs with four or fewer logical CPUs (`01.04` and `2.11`), new in 0.8.7:** repaired. Rollback: `RSX_TEX_RELEASE_LATE=0`.
- **The mouse works in the menus of a race and in replays (`01.04` and `2.11`):** the pause bar takes the mouse now. In a replay opened from a menu, moving the mouse brings up the replay's bar. The replay the game plays by itself after a race has no bar: a click ends it, and a message says so. A click also moves on from the race results. Rollback: `GT5P_MOUSE_RACE_MENUS=0`.
- **Less processor work for cars (`01.04` and `2.11`):** a car part that comes again is drawn from memory instead of being worked out again, with exactly the same shape. Uses up to 256 MB, on PCs with more than 12 GB of memory. Rollback: `GT5P_CAR_KEEP=0`.
- **AI driver switched on in the starting grid (`01.04` and `2.11`):** it no longer drives off before the start, and your car is no longer stuck after switching it off again. Rollback: `GT5P_AI_DRIVER_SAFE_START=0`.
- **Keyboard: menus move one step per key press (`01.04` and `2.11`).** Rollback: `PAD_KBD_MENU_STICK=1`.
- **Mouse wheel in menus:** sideways wheel, and `Shift` with the wheel, for lists that go sideways. Rollback: `GT5P_MOUSE_SCROLL_V2=0`.
- **Closer to the PS3's arithmetic (`01.04` and `2.11`):** a combined multiply and add rounds once, as on the PS3. This may help ghosts and demos that leave the track. A Monza replay saved with an older version plays the same in our test; other old replays and ghosts could differ.
- **Right stick camera and the switched-off rear mirror work together (`01.04` and `2.11`).** Rollback: `GT5P_CAMERA_HOOK_CHAIN=0`.
- **Intel XeSS (`01.04` and `2.11`):** a third upscaler beside NVIDIA DLSS and AMD FSR, in `F1` > Video > Upscaler. It runs on most newer graphics cards and is best on Intel Arc, where Automatic now chooses it. It needs no new shaders and can be switched during a race. The download is about 60 MB larger because of Intel's file. Rollback: `RSX_UPSCALER=fsr`, or `RSX_UPSCALER_AUTO_XESS=0` for Automatic.
- **Frame Generation: fast cars no longer tear (`01.04` and `2.11`):** with AMD's generator a car close to you could break into shifted copies at high speed. Wheels and bodies now tell the generator and the upscalers their real motion. Rollback: `RSX_MV_PAIR=0`.
- **Clean picture edges in replays (`01.04` and `2.11`):** the motion blur left a bluish strip along the bottom and noise at the right edge. Rollback: `RSX_PART_TEX_LOW=0`.
- **HDR output (`01.04` and `2.11`), off by default:** `F1` > HDR. Lamps, the sun on paint and bright sky go above white instead of being cut off, on a monitor that Windows runs in HDR. Menus and the HUD keep their brightness. "Paper white" and "Peak brightness" change at once, switching HDR on or off needs a restart. Works with DLSS, FSR and XeSS, frame generation and ray tracing. The first race with it is slower while its shaders are made; after that it costs a few percent. Switch: `RSX_HDR`.
- **`F1` > CONTROLLERS is three pages now (`01.04` and `2.11`):** Controllers, Feedback (DualSense triggers, haptics and lights, vibration) and Hotkeys. Your settings stay as they are.
- **Controllers when the game is started through Steam (`01.04` and `2.11`), #132:** the game asks Steam for the state of its controllers directly now, instead of waiting for messages that can come late. This is meant to help with late, stuck or skipping input with a Steam Controller, Steam Link or Steam Input; it still needs testing by the players who reported it. Without Steam, the receiver of the older Steam Controller no longer adds controllers that are not there. A debug report says how each controller is read. Rollback: `PAD_STEAM=0`.
- **Long `F1` pages scroll (`01.04` and `2.11`):** the rows of Detail no longer overlap; use the arrow keys, the mouse wheel or the bar at the side. Rollback: `GT5P_SETTINGS_SCROLL=0`.
- **The driver's seat in the cockpit view (`01.04` and `2.11`):** `F1` > COCKPIT moves the eye up and down, forward and back and to the side, and tilts the view. The settings for the cockpit's field of view are on this page now too. One setting for all cars. Rollback: `GT5P_SEAT_ADJUST=0`.
- **`01.04` has the picture options of `2.11`:** bloom in every view, analogue dials in every view and the chase view of "CAR5", in `F1` > PATCHES (and, as switches only, no dithering and the game's own 2x edge smoothing at 720p). The text of a script error and exceptions inside the game are logged too, which makes a report useful.
- **Smaller repairs:** a muted sound channel no longer plays at full volume; waits in the PS3 system code end on time; threads, timers and files of the game are cleaned up properly; keys no longer stick after switching windows.

## [0.8.7] - 2026-12-26

- **More frames and a steadier picture (`01.04` and `2.11`):** about 4% more frames than 0.8.6 in a full field at Monza on `01.04`, the next line included; textures, sound, system calls, SPU work and drawing all cost the processor less. Rollback: the switches are in `docs/progress-gt5.md`, 2026-12-26.
- **Faster races with many cars (`01.04` and `2.11`):** the program that hands out the work for the PS3's extra processors is native code now. In a full field at Monza that is about 2.5% more FPS on `01.04` and 4.6% on `2.11`, with 6 to 7% less processor time a frame. Rollback: `GT5P_NATIVE_WWSJOB=0`.
- **Ray tracing: reflections with real textures (`01.04` and `2.11`):** cars, walls and signs in a reflection show their own pictures instead of one flat colour. Rollback: `RSX_RT_HIT_TEX=0`.
- **Ray tracing: less noise and more depth (`01.04` and `2.11`):** soft shading and bounced light are cleaner on roads and curved surfaces, and reach 24 m outdoors instead of 5 to 9 m. Rollback: `RSX_RT_DENOISE=0`, `RSX_RT_REACH=0`.
- **Ray tracing: clearer reflections in motion with DLSS and FSR (`01.04` and `2.11`).** Rollback: `RSX_RT_REFL_MOVE=0`.
- **Ray tracing: a still picture gets cleaner by the moment (`01.04` and `2.11`):** while nothing moves, frames add up. Rollback: `RSX_RT_STILL=0`.
- **Ray tracing: real headlights at night (`01.04` and `2.11`):** the cars' lamps come from the game's own data, not from a guess; cars and walls throw shadows in their light, and reflections show it. Rollback: `RSX_RT_HEADLIGHTS=0`.
- **Ray tracing: trees in reflections up to 600 m away (`01.04` and `2.11`):** flat dark patches between reflected leaves show the trees now. Rollback: `RSX_RT_REFL_FAR=200`, `RSX_RT_PLAIN_HITS=0`.
- **Ray tracing: smoother shadows racing over cars (`01.04` and `2.11`):** the shadows of trees and bridges no longer break into dots on the paint near you. Rollback: `RSX_RT_SUN_CAR=0`.
- **Ray tracing: car windows in reflections (`01.04` and `2.11`).** Rollback: `RSX_RT_GLASS=0`.
- **Mods install again when the game's files are read from the disc (`01.04` and `2.11`):** the launcher refused a mod if every file it replaces is one that is not copied to the PC. It now compares those files too, by size and checksum.
- **Automatic detail is off by default (`01.04` and `2.11`).** The game keeps the detail you set. An installation that already has it saved as on keeps it on; switch it in `F1` > Detail, or with `GT5P_AUTO_DETAIL`.
- **Automatic detail on 50 Hz monitors with V-Sync (`01.04` and `2.11`):** it took the 50 FPS the monitor allows for a slow PC, lowered the detail and gave it back, over and over. Rollback: `GT5P_AUTO_DETAIL_MONITOR=0`.
- **Xbox button pictures in the right colours (`01.04` and `2.11`):** red and blue were swapped, so B was blue and X red in the help bars and pause screens.
- **Smaller repairs:** the garage repair writes the whole save before it replaces any part of it; wheel effects of a DualSense come back in the next race after they were switched off for bad data; the clock is right in the hours around a change to or from summer time.
- **A paused picture stands still with DLSS and FSR (`01.04` and `2.11`):** the game shifts still pictures by half a pixel on every second frame to smooth edges, and with an upscaler that showed as a slight shake. Rollback: `RSX_STILL_STEADY=0`.

## [0.8.6] - 2026-12-26

- **Ray tracing on Full is much faster (`01.04` and `2.11`).** A surface that has been in the picture for a few frames takes fewer rays, because the frames before already hold its light: half of them from the fourth frame on, a third from the eighth, and one ray to the sun away from a shadow's edge. Measured on an RTX 4060 with 4K output, DLSS Quality and everything on Full, crowded Monza: ray tracing 33.1 to 20.8 ms a picture, about 29% more FPS. No more noise in the recorded light. The gain is smaller where ray tracing is a smaller part of the frame. Rollback: `RSX_RT_SETTLED=0`.
- **Ray tracing is faster again (`01.04` and `2.11`):** rays find their way through the scene quicker, about 28% less time for the tracing. On an RTX 4060 with 4K output, DLSS Quality and ray tracing on Full that is about 12% more FPS. Rollback: `RSX_RT_TLAS_TRACE=0`.
- **No more speckles on cars close to the camera (`01.04` and `2.11`):** at 4K with ray tracing, reflections on the side of a near car broke up into dots. Rollback: `RSX_RT_NEAR_NORMALS=0`.
- **The mouse in the menus, continued (`01.04` and `2.11`):**
  - **The game no longer gets stuck after going back from a car.** With the arrow over an empty part of the page nothing was selected any more, which cannot happen with a controller. Going back then closed the whole dealer instead of the page, and My Home took no input. The last item stays selected now, and clicks between two pages no longer land on the page that is closing. Rollback: `GT5P_MOUSE_KEEP_FOCUS=0`.
  - **Lists scroll under the mouse.** In the dealerships, the used car list, a maker's row of cars and the game's Options, what you point at is selected and the list stays where it is; the wheel moves the list. In Options, a click on a section opens it, and the wheel goes on to the next section at the end of a row. Rollback: `GT5P_MOUSE_LIST_VIEW=0`.
  - A right click goes back wherever the arrow is, and the page behind a message no longer reacts to the mouse.
- **The game takes less memory (`01.04` and `2.11`):** in a race it asks Windows for about 650 MB less and holds 100 to 250 MB less. Memory is taken when the game first uses it instead of all at the start, one buffer for the graphics card is as large as it needs to be, also on the card, and nothing read from the disc is kept once the game is installed. Rollback: `PS3_VM_LAZY=0`, `RSX_VPVB_MB=64`, `PS3_FS_VOLMAP_INSTALL=2`.
- **Softer landing when the PC runs out of memory (`01.04` and `2.11`):** when Windows has little left to hand out, the game stops preparing graphics work ahead of time, gives back what it can spare and tells you to close other programs. Rollback: `PS3_MEM_WATCH=0`.
- **A little less processor work in races (`01.04` and `2.11`):** the PS3 extra processors' work resumes faster after an interruption, about 2% less processor time per frame. Rollback: `SPU_IRQ_LJ=0`.
- **Cheaper sound (`01.04` and `2.11`):** the check for the PS3's very large numbers in the sound programs costs less, most of all on `2.11`. The sound is the same bit for bit.
- **Faster car geometry when the picture has the game's own size (`01.04` and `2.11`):** at 1080p without DLSS or FSR, sorting out the cars' hidden triangles still ran the slow way. About 4% less processor time per frame on `01.04` and 2% on `2.11` in a full race; the picture is the same. Rollback: `GT5P_W4_CULL_P3=0`.

## [0.8.5] - 2026-12-26

- **Smoke, dust and spray stay behind what is in front of them with DLSS and FSR (`01.04` and `2.11`):** with an upscaler at `Quality` to `Ultra Performance`, clouds were drawn over the cars and, in the cockpit view, over your own dashboard. Everything else in the game that reads the scene's depth gets the right one too. Rollback: `RSX_DEPTH_COPY_OWN=0`.
- **Look around with the right stick (`01.04` and `2.11`):** `F1 > CONTROLLERS > Look around (right stick)`. In the chase view the camera swings around your car; from the cockpit, bonnet and roof you turn your head. Let go and the view returns. `All around` takes the right stick from the game during races (by default it accelerates and brakes there); `Left and right` leaves it to the game as well. Off by default. After GT5 Recomp's "Free look" (MIT). Also `GT5P_FREE_LOOK`.
- **The mouse in the menus (`01.04` and `2.11`):**
  - The arrow moves as fast as your screen, not at the menus' frame rate. Rollback: `GT5P_MOUSE_HW_CURSOR=0`.
  - Sliders, such as Traction Control and downforce, take the mouse: hold the left button on the bar, or turn the wheel. A click beside the bar confirms, a right click cancels. Open lists of choices, such as tyres, follow the mouse too. Rollback: `GT5P_MOUSE_SLIDERS=0`.
  - The item you point at is the chosen one, also in the menu before a race. Rollback: `GT5P_MOUSE_HOVER_SELECT=0`.
  - Pages such as Driving Options no longer scroll away under the arrow; the wheel scrolls them. Rollback: `GT5P_MOUSE_PAGE_SCROLL=1`.
- **Sharp picture also with a smaller Screen Size (`01.04` and `2.11`, #130):** with the game's own Screen Size setting below 100%, races were still drawn from 1280 columns and looked soft at 1440p and 4K. Every column counts now, with DLSS, FSR and ray tracing too. Rollback: `RSX_SCENE_COPY=0`, `RSX_SCREEN_MARGIN=0`.
- **Steady picture with Unlock FPS (`01.04` and `2.11`):** the world shook behind the cockpit, because pictures were not shown as evenly as the car moved in them. Each picture now waits, at most a few milliseconds, until it is due. Rollback: `RSX_SCENE_PACE=0`.
- **Unlock FPS: scenery moves at the right speed (`01.04` and `2.11`):** clouds and other moving scenery ran slower the higher the frame rate was. Rollback: `GT5P_UNLOCK_OWN_DT=0`.
- **Wet roads reflect the whole scene (`01.04` and `2.11`):** in the rain the road now mirrors the lamps, towers, buildings and cars in front of you, as the game means it to. Before, only a few patches in the wrong place shone, cut off at a straight line, and coloured specks danced on the road in the rear mirror. No ray tracing needed. Rollback: `RSX_PART_TEX=0`.
- **Ray tracing: cleaner sun shadows (`01.04` and `2.11`):** no more grey rim around trees and under cars, and shade is evenly dark. Rollback: `RSX_RT_SUN_CRISP=0`.
- **Ray tracing: no blue glow around the driving line at night (`01.04` and `2.11`):** light from other surfaces no longer adds to things that shine by themselves, and night tracks get the light of the open sky instead of a showroom's. Rollback: `RSX_RT_GLOW_KEEP=0`, `RSX_RT_NIGHT_TRACK=0`.
- **Ray tracing leaves out work the picture does not need (`01.04` and `2.11`):** with traced sun shadows and reflections on, the game drew its own shadows and reflections in full underneath. In a race they are drawn in a simpler form now, which leaves the processor more time. Rollback: `GT5P_RT_SAVE=0`.
- **Less processor work in races (`01.04` and `2.11`):** the parts that hand work to the PS3's extra processors do it with fewer detours and less waiting for each other. In a crowded race with 8 processor threads that gives about 5% more frames. Rollback: `SPU_COH_ACK_STRIPES=0`, `GT5P_SPU_PM_CHAIN=0`, `GT5P_SPU_MERGE=0`, `SPU_SMC_RUNS=0`.
- **Dealerships with ray tracing (`01.04` and `2.11`):** the paint keeps its full colour (red looked pink), the shadow under a car in the large view no longer turns with the car, and the white backdrop has no dark patches or line. Rollback: `RSX_RT_ROOM_WALLS=1`, `RSX_RT_ROOM_AO=1` and `RSX_RT_SUN_VOTE=1`.
- **No rainbow stripes on cars in dealerships and menus (`2.11` seen, `01.04` has the same code):** a car's dirt and damage picture kept a line of old data after the port had set it aside, which showed as coloured stripes, for example under the number plate. Not a ray tracing fault. Rollback: `RSX_RT_EVICT_WW_EDGE=0`.
- **Car lists: the sharper reflections wait for the race (`01.04` and `2.11`):** with them the car list could end with a graphics error, also without ray tracing. Outside races cars reflect pictures of the game's own size again. Rollback: `RSX_REFLECTION_MENUS=1`.
- **Crowded races are faster on processors with 10 or more threads (`01.04` and `2.11`):** cars start being prepared as soon as it is safe, and textures are worked out on a thread of their own. At a crowded Monza on `01.04` that gives about 7% more frames on an i5-12400F. Rollback: `GT5P_CAR_GATE=0`, `GT5P_EARLY_GEOMETRY=0`, `RSX_PREDRAW_THREAD=0`, `RSX_PSO_FRAME_MEMO=0`.
- **The rear mirror costs less (`01.04` and `2.11`):** its small picture was drawn with the same detailed cars and scenery as the main one. It uses simpler models sooner now, which gives about 2% more frames on `01.04` and 4% on `2.11` in a crowded race seen from the bumper. Rollback: `GT5P_MIRROR_DETAIL=100`.
- **Graphics cards with a slow driver: smoother first laps (`01.04` and `2.11`, #120):** where the driver needs long to prepare something it has not drawn before, the game now does that for all cars and tracks once, before the first start. It can take ten minutes or more and about 2 GB of disk space; `Enter` stops it, and the next start goes on. The game measures the driver at its first start. Other cards are not affected. Rollback: `GT5P_DISC_PAIRS=0`, `RSX_PSO_PROBE=0`.
- **Changing the upscaler mode no longer prepares everything again (`01.04` and `2.11`):** `Quality` to `Ultra Performance` share what is prepared, and going back to settings you used before is quick. If you use one of these modes, the first start after the update prepares it once more. Rollback: `RSX_MODES_SHARE=0`, `GT5P_DISC_SETUPS=0`.
- **A break from playing no longer throws away what the game has learned (`01.04` and `2.11`):** after more than two weeks without playing, the first races stuttered like on a new installation. Rollback: `RSX_PSO_RECIPE_PLAY_DAYS=0`.
- **No crash at the start when ray tracing cannot run (`01.04` and `2.11`):** with `dxcompiler.dll` or `dxil.dll` missing beside the game, or `RSX_SHADER_COMPILER=fxc` set, ray tracing crashed the game. The simpler screen effects run instead now, and `F1` says why.

## [0.8.4] - 2026-12-25

- **Frame Generation on every graphics card (`01.04` and `2.11`):** AMD's FSR 3.1 Frame Generation now works next to NVIDIA's, on AMD, Intel and older NVIDIA cards, with FSR or DLSS as the upscaler. `F1 > VIDEO > Frame Generation type` chooses; automatic follows the upscaler, and takes AMD's where NVIDIA's cannot run. It needs a display of about 120 Hz. Rollback: `RSX_FG_AMD=0`.
- **Ray tracing sees more of the track (`01.04` and `2.11`):** the rays now remember the colours of the track and the cars from when they were last in the picture. Cars reflect what is behind the camera or hidden, in its own colours, instead of the game's blurry surroundings, and light bouncing off the track has the right colour there too. Rollback: `RSX_RT_MEMORY=0`.
- **Ray tracing: real shadows of leaves, fences and trees (`01.04` and `2.11`):** rays now go through the holes of the actual fence, leaf or tree picture. Before, fences and leaves let a fixed share of them through anywhere, and trees near the track cast no shadow. Rollback: `RSX_RT_ALPHA=0`, for trees alone `RSX_RT_TREES=0`.
- **Ray tracing: sharper shadow edges (`01.04` and `2.11`):** the edges of sun shadows are traced at the picture's full size, also with `Performance` quality. Rollback: `RSX_RT_SUN_FULL=0`.
- **Ray tracing: sunlight is not darkened by corners, and sky light is not counted twice (`01.04` and `2.11`):** the shading of recesses only takes from the light of the sky, and light from other surfaces now reaches the shade. Rollback: `RSX_RT_AO_SKY=0`, `RSX_RT_GI_SKY=1`.
- **A crash while saving no longer costs you the save (`01.04` and `2.11`):** the game used to write over your old save, so a crash or a power cut at that moment could leave neither. The new save is now written next to the old one, and takes its place only when it is complete. Stopped at any moment, you have the old save or the new one. Rollback: `PS3_SAVEDATA_ATOMIC=0`.
- **Races load faster with vsync on (`01.04`):** loading a race waited for the monitor between its steps. On a 100 Hz monitor the last part of it takes 3.9 seconds instead of 6.6; slower monitors should gain more. Rollback: `GT5P_LOAD_UNSYNCED=0`.
- **Menus change pages faster (`01.04` and `2.11`):** the old page fades out and the next one fades in twice as fast. Everything else in the menus keeps its speed. Rollback: `GT5P_PAGE_SPEED=1`.
- **The page before a race runs at 60 FPS (`01.04` and `2.11`):** it was held at 30. Rollback: `GT5P_30FPS_AT_SET=0`.
- **Fewer lost frames at race starts on graphics cards with a slow driver (`01.04` and `2.11`, #120):** the game notices when the driver takes long to prepare what a race draws. From the next start on, it prepares most of it while the race loads. Other cards are not affected. Rollback: `GT5P_RACE_PIPELINES=0`.
- **The car list no longer loses the graphics card with ray tracing (`2.11`):** at 1440p with ray tracing on, the game stopped with a graphics error a few seconds after the car list opened. 0.8.3 has this too. It came with the sharper car reflections, so with ray tracing on they are now drawn at the game's own size by default; rays make the cars' reflections there. `F1 > DETAIL > Reflection sharpness` still has 2x and 4x. Rollback: `RSX_REFLECTION_SCALE=2`.
- **A rare freeze in races is fixed (`01.04` and `2.11`):** the picture could stop for good when a part of the game's drawing commands was read before it was fully written. Rollback: `SPU_PUT_HEAD_LAST=0`, `GCM_STUCK_BAD_BRANCH=1`.

## [0.8.3] - 2026-12-24

- **Steadier input delay with vsync on (`01.04` and `2.11`):** the game ran on a clock of its own, next to the monitor's, and the two drifted apart. The clock now follows monitors of about 60, 120, 180 or 240 Hz. In a race on a 60 Hz monitor, frames wait a steady 18 ms or so for the screen, where that drifted between 11 and 43 ms before. A late frame can still be shown twice, about as often as before in that test. In simulation it also removes the two to three frames of delay that build up on a monitor a little slower than 59.94 Hz, and the uneven frames on 120 and 240 Hz. Rollback: `RSX_DISPLAY_LOCK=0`.
- **Save the picture (`01.04` and `2.11`):** `F12` saves what the game shows as a PNG in `Pictures\Tourline 5`, at the resolution the game is drawn at and without the port's own messages. It works in races, replays, Photo Mode and menus; the game's own photos are 1620x1080. Choose another key or controller buttons with `F1 > CONTROLLERS > Save picture`.
- **Hotkeys on the controller (`01.04` and `2.11`, #90):** the AI driver and ray tracing can be switched with controller buttons too, and all hotkeys (with game speed) take two buttons pressed together, such as L3 + R3. The key for ray tracing can be changed. `F1 > CONTROLLERS`. Off by default.
- **A sharper picture at every resolution (`01.04` and `2.11`, #129, #130):** races, replays and 3D menus had only 1280 columns of real detail across, even at 4K, and looked blurry, most of all at 21:9. Only DLSS and FSR avoided most of it. Now every column is shown, and DLSS and FSR pictures are sharper too. Rollback: `RSX_SCENE_COPY=0`.
- **No more black dots and dashes along car doors and bonnets (`01.04` and `2.11`):** the game leaves out triangles too small for a PS3 pixel, which left holes above 720p and with DLSS or FSR, easiest to see on a car in the menus. They are now drawn. Rollback: `GT5P_KEEP_SMALL_TRIS=0`.
- **DLSS and FSR changed in F1 stay sharp (`01.04` and `2.11`):** turning them on while playing left distant textures blurry, and fences almost invisible, until the next start. Rollback: `RSX_LIVE_MIP_BIAS=0`.
- **Sharper shadows (`01.04` and `2.11`):** the shadows of the cars and the track are drawn at twice the game's size on graphics cards with 6 GB or more. `F1 > DETAIL > Shadow sharpness` also has 4x. Rollback: `RSX_SHADOW_SCALE=1`.
- **Missing shadows on some materials (`01.04` and `2.11`):** a few surfaces that soften their shadows with four samples got no shadow test at all, and were tinted by a depth value instead. Rollback: `RSX_SHADOW_TEXEL=0`.
- **No clicks when the sound falls behind (`01.04` and `2.11`):** on a busy PC the sound can miss a moment. It now fades out and in again instead of cutting off. Rollback: `AUDIO_CONCEAL=0`.
- **Sharper car reflections (`01.04` and `2.11`):** the pictures the cars reflect are drawn at twice the game's size on graphics cards with 6 GB or more, so paint looks less blocky, most of all at 1440p and 4K. `F1 > DETAIL > Reflection sharpness` also has 4x. Rollback: `RSX_REFLECTION_SCALE=1`.
- **Sharper tyre smoke, dust and spray (`01.04` and `2.11`):** the game draws thick smoke into one of four small pictures and stretches it over the screen. Only the smallest was enlarged before; now all four are, up to about the height of the 3D picture. `F1 > DETAIL > Smoke and dust`. Rollback: `RSX_SMOKE_SCALE=1`.
- **DualSense: feel the car (`01.04` and `2.11`):** `F1 > CONTROLLERS > DualSense haptics` (Light, Medium, Strong) replaces plain vibration in races with a feeling for each wheel, over USB or Bluetooth. Left wheels are on the left and right wheels on the right; the front ones are a high buzz, the rear ones a low rumble. You feel kerbs and bumps, a tyre about to let go, locked and spinning wheels, grass, gear changes, landings, hits, and the engine on the grid. Choosing a strength plays a short sample.
- **DualSense triggers follow the car (`01.04` and `2.11`):** with `Responsive`, the brake firms up along its travel and pulses when ABS works or a wheel locks. The throttle flutters with wheelspin, kicks on a gear change and stutters on the limiter. If your triggers change gears, they click like paddles. Rollback: `PAD_DS_CAR=0`.
- **Vibration from the car on other controllers (`01.04` and `2.11`):** `F1 > CONTROLLERS > SDL controller vibration > From the car`. In races the small motor plays the front tyres and the large one the rear, with kerbs, gear changes and hits, on Xbox, DualShock 4, Switch and other pads.
- **DualSense lights as a rev counter (`01.04` and `2.11`):** `F1 > CONTROLLERS > DualSense lights`. Off by default.
- **Xbox trigger rumble follows the car (`01.04` and `2.11`):** left for locking brakes, right for wheelspin, gear changes and the limiter. Rollback: `PAD_DS_CAR=0`.
- **Data for dashboards, bass shakers and motion rigs (`01.04` and `2.11`):** `GT5P_TELEMETRY=dirt` or `outgauge` sends speed, revs, gear, pedals and wheels to programs such as SimHub. Off by default, and sent to your own PC only unless you give an address.
- **Black cars at Le Mans and other tracks with changing weather (`01.04` and `2.11`, #117):** the cars' reflections had no room next to the track's own light pictures and were left out. Rollback: `RSX_CUBE_RT_SLOTS=4`.
- **GT5 XL Edition (US disc `04.00`):** setup accepts this disc and makes `2.11` from it, with the official update packages you provide. It names the ones your disc still needs. Not tried on a real disc yet. Rollback: `PT5_DISC_0400=0`.
- **Frame Generation no longer costs speed while it is paused (`01.04` and `2.11`):** on a display that is too slow for generated frames, leaving the setting on kept the graphics card and the processor taking turns. Rollback: `RSX_FG_PAUSE_FREE=0`.
- **Wakes sleeping CPU cores (`01.04` and `2.11`):** Windows can put cores to sleep even while the game is slow. The game now notices this and puts its helper threads on them. Rollback: `GT5P_UNPARK=0`.
- **Fewer single slow frames while a race loads its first scenes (`01.04` and `2.11`):** helper threads no longer ask Windows whether memory is there. Rollback: `PS3_VM_PAGES=0`.

## [0.8.2] - 2026-12-24

### Added

- **Automatic save backups (`01.04` and `2.11`):** starting the game with `tourline5.exe` first copies your career save if it changed since the last backup. The newest 10 backups are kept, plus one a day for up to 7 days. **Restore a save.cmd** puts one back, and backs up the save it replaces first. `PT5_SAVE_BACKUPS=<n>` changes how many are kept; `0` turns backups off.
- **Update notice:** `tourline5.exe` looks for a newer release on GitHub at most once a day, in the background, and tells you before the game starts. You can open the download page, play now, skip that version or turn the check off. Nothing is downloaded or installed for you. **Check for updates.cmd** checks at once and turns the automatic check back on. Not used under RecompLauncher, which updates the port itself. `PT5_UPDATE_CHECK=0` turns it off.
- **AI driver (`01.04` and `2.11`):** press `F7` in a race and the game's own racing AI drives your car; press it again to take over. Choose another key or turn it off with `F1 > CONTROLLERS > AI driver (keyboard)` or `ai_driver_key` in `gt5p_settings.toml`. `GT5P_AI_DRIVER=0` removes it.
- **A short message when a hotkey changes something:** `F2` shows the new game speed, also when it returns to 1x, and `F7` shows whether the AI or you are driving. `GT5P_KEY_TOAST=0` turns the messages off.

### Changed

- **Much faster on PCs with 4 to 8 CPU cores (`01.04` and `2.11`):** two cores were kept free for the game's own threads, which left them mostly idle. All cores are shared now. Crowded Monza on 4 cores / 8 threads: about 43 to 60 FPS; on 6 cores / 12 threads: about 64 to 73 FPS; on 4 cores / 4 threads: about 43 to 49 FPS from faster drawing; `2.11` on 4 cores / 8 threads: 29 to 46 FPS. The picture is the same. Rollback: `PS3_HOST_AVOID_PPU=1`.
- **Steadier frame times in crowded races (`01.04` and `2.11`):** work on the next frame could get stuck behind the graphics thread, so slow and fast frames took turns. The slowest frames are about 10% shorter. Rollback: `SPURS_LANE_RACE_FREE=none`.
- **Not slowed down behind other windows (`01.04` and `2.11`):** the game asks Windows 11 not to save power on it while another window, such as a handheld's quick menu, is in front. Rollback: `GT5P_POWER_THROTTLE=1`.
- **Fewer single slow frames, most of all in the first races after an update (`01.04` and `2.11`):** preparing new graphics effects is spread over several frames, and the game's main thread no longer waits behind helper threads. Rollback: `RSX_FP_BUILD_BUDGET_US=0` and `PS3_PPU_PRIO_LOW=lowest`.
- **A little less work for the graphics card (`01.04` and `2.11`):** glass, haze and similar effects copy only the part of the picture they need, and built-in graphics no longer copy each frame's data twice. Rollback: `RSX_SELF_BOX=0` and `RSX_VRAM_FRAME=1`.
- **Automatic detail is on by default (`01.04` and `2.11`):** when a race cannot hold the frame rate, car detail, reflections and at last the mirror and car shadows are lowered step by step, and come back when there is room. A race starts at the level the last one settled at. Off: `F1` or `GT5P_AUTO_DETAIL=0`.
- **Shorter loading:** on `01.04` a race starts about 5 seconds sooner (Monza, 16 cars: 27 to 29 s instead of 32). On both versions the start-up logos end as soon as the game is ready. Rollback: `GT5P_FAST_LOAD=1`, `GT5P_LOGOS=1`.
- **Faster when the graphics card is the limit (`01.04` and `2.11`):** the processor now prepares the next frame while the card still draws the one before, instead of taking turns. Crowded Monza on an RTX 4060: 46.7 to 56.0 FPS with RT Full at 1440p and DLSS Quality; without ray tracing about 44 to 54 FPS at 4K and 62 to 66 at 1440p. Used with ray tracing on or a resolution above 1080p, where the card is the limit; not while Frame Generation is on, or with four or fewer CPU threads. Known issue: in testing, the graphics driver stopped responding twice at a race start with this on, and the cause is not confirmed. If the game closes with a graphics device error, set `RSX_FRAMES_IN_FLIGHT=1` to turn it off (`2` uses it everywhere).
- **Ray tracing looks better (`01.04` and `2.11`):** the showroom has traced shadows with the game's own light, reflections are drawn at the full resolution without the regular bars, and things that leave the picture keep casting their shadows. Turning wheels keep the game's own look. Rollback: `RSX_RT_PROGRAM_LIGHT=0`, `RSX_RT_REFL_FULL=0`, `RSX_RT_KEEP=0`, `RSX_RT_WHEELS=0`.
- **Screens the game holds at 30 FPS run at up to 60 (`01.04` and `2.11`):** dealers, the page before a race and Photo Mode. While automatic detail is on, a page or Photo Mode reached from inside a race keeps 30. Rollback: `GT5P_GAME_30FPS=1`.

### Fixed

- **Ray traced shadows jumped or covered the whole track (`01.04` and `2.11`):** depending on the camera view and on cars passing by, the traced sun could point another way and the track could be in the wrong place for the rays. Both now stay put, and the inside of your car keeps the game's own light in the cockpit view. Rollback: `RSX_RT_SUN_VOTE=0`, `RSX_CAM_WORLD=0`, `RSX_RT_COCKPIT=0`.
- **Driver names in the race list were a third too wide at 21:9 (`01.04` and `2.11`):** they have their normal width now. Rollback: `RSX_ULTRAWIDE_NAMES=0`.
- **Flickering pieces of the sun's glow on AMD and Intel graphics (`01.04` and `2.11`):** the glow is drawn a hair in front of the sky instead of at the same depth. Not tried on such a card. Rollback: `RSX_SKY_TIE=0`.
- **Grey corners on hedges, for example in Madrid (`01.04` and `2.11`):** their see-through parts are left out again. Rollback: `RSX_A2C_ALWAYS=0`.
- **"pure virtual method called" no longer ends the game (`01.04` and `2.11`):** a call on an object that is already half gone is left out and logged. Rollback: `GT5P_PURE_CALL=0`.

## [0.8.1] - 2026-12-23

### Fixed

- **Hardware ray tracing (RT Shadows, RT Standard, RT Full) did not start in 0.8.0:** the game quietly used the simpler screen-space effect instead. It works now, and `F1` shows which mode is running, or why it is not. Rollback for the corrections: `RSX_RT_FIX=0`.
- **Ray traced shadows and reflections missed about half of the scene:** all of it is traced now, and with far less work for the CPU. Rollback: `RSX_RT_MESH=0`.
- **See-through fences and foliage no longer cast solid shadows with ray tracing on** (rollback: `RSX_RT_CUTOUT=0`), the rear-view mirror keeps its own picture, and the sun's shadows have realistic edges.
- **Ray traced shadows stopped at a hard line about 70 m ahead:** they now reach 1,200 m and fade out softly from 600 m. Rollback: `RSX_RT_SHADOW_DIST=0`.
- **The `RSX_RT_*` tuning switches had no effect.**
- **A short stall about ten times a second**, most visible with the frame rate uncapped: the check for the game's Modern controls setting blocked the graphics thread for 3-8 ms each time. Rollback: `GT5P_CONTROLS_RANGE_CACHE=0`.

### Changed

- **Ray traced shadows and reflections now replace GT5's own lighting instead of being laid over it:** a shadow takes away only the sunlight, so shaded areas keep their colour, and car paint, glass and chrome show the real road, kerbs and other cars where the game used one general reflection. The first start after turning it on prepares the game's shaders again for ray tracing: about 17 minutes on a 6-core CPU, against about 9 without it. Press Enter to skip, and the rest continues at the next start. Rollback: `RSX_RT_SPLIT=0`.
- **Faster on PCs with few CPU cores:** the game's own code is rewritten into a faster form when it is built. Crowded Monza limited to 4 cores: 01.04 +6%, 02.11 +8%. PCs that were already fast see no real change in frame rate. Builders can go back with `-DGT5P_PPU_FAST=OFF`.
- **Correction to the 0.8.0 notes:** bounced light (one-bounce GI) is part of RT Full only, not RT Standard.

## [0.8.0] - 2026-12-22

Major rendering, input, and performance update for both `01.04` and `2.11`: experimental **Hardware DXR 1.1 Ray Tracing** (`RT Shadows`, `RT Standard`, `RT Full` + screen-space modes, live quality selector, `F4` live toggle), **live resolution switching** without restart (`F1 > VIDEO > Resolution`), **4× upscaled rain spray & tire smoke** (`256×144 -> 1024×576`) plus fixed rain white dotted lines (`TEXTURE_CONTROL1` offscreen-RT remap), **native mouse pointer polish** (wheel-only list scrolling, working Tires popups & Downforce sliders, seamless D-pad hand-back, Top Menu screensaver wake), **F8 anytime debug export** with top-right toast, **SPU W6 coherency & MFC transfer optimizations**, and a new `02.11` guest C++ exception catch site.

### Added

- **Experimental Hardware DXR 1.1 & Screen-Space Ray Tracing (`01.04` and `2.11`, `F1 > VIDEO > Ray tracing (Experimental)`, `RSX_RT=0..5`, `F4` live toggle):**
  - Six live-selectable tiers: `Off` (`0`), `Contact AO` (`1`, screen-space), `AO + Reflections` (`2`, screen-space), **`RT Shadows`** (`3`, hardware DXR soft sun shadows + contact AO replacing GT5's cascaded shadow maps), **`RT Standard`** (`4`, + 1-bounce RTGI + dual-lobe metallic car-paint clearcoat/chrome/glass reflections + smooth interpolated per-vertex BLAS normals + SVGF variance-guided 3-pass À-Trous denoiser), and **`RT Full`** (`5` / `"dxr"`, + 2-bounce RTGI, ReSTIR-style emissive light sampling, off-screen static streetlamps/tunnel lights, showroom studio softbox reflections, and 1/4-res DXR volumetric god-rays & headlight beams). Automatically falls back to screen-space RT on non-DXR GPUs.
  - **Live Ray Tracing Quality selector (`F1 > VIDEO > Ray tracing quality`, `video.rt_quality`, `RSX_RT_QUALITY=0|1|2`):** `Performance (0.5x)`, `Balanced (0.75x)`, and `Ultra (1.0x)` (`RSX_RT_SCALE` override).
  - **DXR performance & quality engineering:** 2-BLAS (cached static track + dynamic cars) / 2-instance TLAS with `InstanceMask` car self-reflection split, 4096-slot object-space decoded-mesh cache with `M == Identity` fast `memcpy`, `groupshared` 12-tap sky-dome probe, distance-adaptive ray budget (`RSX_RT_ADAPTIVE_RAYS=0` rollback), C1-smooth `45–75 m` primary-hit fade (no distance LOD seam), NaN-safe `pow()`/`isfinite` guards, and individual env rollback switches (`RSX_RT_REPLACE_SHADOWS`, `RSX_RT_SMOOTH_NORMALS`, `RSX_RT_EMISSIVE_GI`, `RSX_RT_DUAL_LOBE`, `RSX_RT_SVGF_VARIANCE`, `RSX_RT_VOLUMETRIC`, `RSX_RT_LAMPS`, `RSX_RT_STUDIO_REFL`, `RSX_RT_MULTI_BOUNCE`, `RSX_RT_BLAS_CACHE`, `RSX_RT_WET_ROAD`).
  - Exposed both `Ray Tracing` (all 6 tiers) and `Ray Tracing Quality` in `launcher/recomplauncher.json`.
- **Live resolution switching without restart (`01.04` and `2.11`, `F1 > VIDEO > Resolution`, rollback `RSX_LIVE_RES=0`):** switching between `720p`, `1080p`, `1440p`, and `4K` now drains the GPU cleanly at the frame boundary, resizes swapchain/offscreen targets, re-initializes DLSS/FSR/FG, resizes the game window (clamped to work area), and repaints the F1 overlay at native resolution.
- **F8 anytime debug export & top-right toast (`src/gt5p_debug_export.cpp`, `src/gt5p_shaderbusy.cpp`, rollbacks `GT5P_F8_ANYTIME=0`, `GT5P_DEBUG_TOAST=0`):** pressing `F8` exports a debug ZIP anytime the game window is focused (without requiring `F3` open), displays a brief top-right `"Debug report saved"` toast badge, and includes active `ray_tracing`, `rt_quality`, and `RSX_RT*` settings in `report.txt`.

### Changed

- **4× upscaled rain spray & tire smoke (`01.04` and `2.11`, `RSX_PARTICLE_SCALE=4` default -> `1024×576`, rollback `RSX_PARTICLE_SCALE=1`):** upscales GT5's `256×144` soft-particle spray/smoke buffer and its matching `256×144` packed-depth target by 4× (16× more pixels), eliminating the blocky stairstep silhouette around cars in rain and tire smoke at `1080p`/`1440p`/`4K`.
- **SPU W6 coherency & MFC blocking transfer optimizations (`runtime/spu/spu_coherency.c`, `spu_channels.c`, rollbacks `SPU_COH_SPAN_STRIPE=0`, `SPU_MFC_FAST_OPT=0`):** span-scoped locklines lock only the stripes touched by a reserved PUT in ascending order instead of all 64 stripes, and `spu_mfc_blocking_xfer_fast` caches static DMA env guards with AVX2 small-copy acceleration (cut crowded Monza max frame time from `71.0 ms` to `41.5 ms`).

### Fixed

- **White dotted lines & horizontal dashes in rain (`01.04` and `2.11`, rollback `RSX_OFFRT_REMAP=0`):** applied `TEXTURE_CONTROL1` component remap (`rsx_remap_to_d3d`) to RGBA8-class offscreen-RT SRVs so GT5's soft-particle rain-spray shader reads `(hi, mid, lo)` depth bytes in the right channels instead of treating the wrapping `mid` byte as high depth. Also restores GT5's real soft tire spray.
- **Native mouse pointer polish (`src/gt5p_mouse.cpp`, rollbacks `GT5P_MOUSE_HOVER_SCROLL=1`, `GT5P_MOUSE_IDLE_FOLLOW=0`, `GT5P_MOUSE_WAKE=0`):**
  - Stopped calling `setFocusIndex()` on bare cursor hover in `mListBox`/`mListBox3D`/`mIconBox` (eliminates runaway scrolling in Garage/Car lists); lists now scroll strictly with the mouse wheel and click-snap on left-click.
  - Automatically restores `follow_cursor_x/y = 1` on clicks and after `150 ms` of mouse stillness over a widget, plus an immediate UI-thread `g_pad_menu_buttons` check and `400 ms` pad-priority cooldown — fixing Pre-Race dropdowns (Tires), Tuning sliders (Downforce), and seamless mouse-to-D-pad switching without exiting menus.
  - Moving or clicking the mouse while the Top Menu idle screensaver has hidden the icons now wakes them automatically.
- **02.11 guest C++ EH catch site (`config/targets.json`, `scripts/guest_eh_patch.py`, rollback `GT5P_GUEST_EH=0`):** registered `0x00585F2C` (`func_00585F3C`, pad `0x00585F64`) to catch rethrown `7HObject` Adhoc script exceptions in `GTTopRoot.ad` on 02.11 + Master Mod 2.0.0.

## [0.7.2] - 2026-12-21

Rendering, stability, and polish update for both `01.04` and `2.11`: sample-aware LRU eviction & expanded offscreen render-target pool (#49), scissored offscreen colour clears (#107), live replay motion blur & depth-of-field toggles (#118), automatic DXGI VRAM budget on `<= 6 GB` GPUs (#120), native Steam Controller HIDAPI support (#78), RecompLauncher parity, and updated mode status documentation.

### Added

- **Live Replay Motion Blur & Depth of Field toggles (`01.04` and `2.11`, #118):** `F1 > GAME > Replay motion blur` (`game.motion_blur`, `GT5P_MOTION_BLUR=0|1`) and `F1 > GAME > Depth of field` (`game.depth_of_field`, `GT5P_DEPTH_OF_FIELD=0|1`) hook `PDIScene::SceneMotionBlurRenderer` and `PDIScene::DefocusEffectRenderer` live without restarting, removing replay smear/ghosting (especially with DLSS/FSR/Frame Generation) and out-of-focus blur. Both default to On.
- **RecompLauncher parity (`launcher/recomplauncher.json`):** added `Language` (#50), `DualSense Trigger Strength`, `Replay Motion Blur`, and `Depth of Field`, and updated live-setting help descriptions to match F1.
- **Mode status matrix & docs refresh:** added a full Mode Status table to `README.md`, updated `ROADMAP.md`, and refreshed `.recomp.json`.

### Fixed

- **In-game track map disappearing mid-session (`01.04` and `2.11`, #49):** raised `MAX_OFF_RTS` from `64` to `128`, raised default `RSX_RT_SLOTS` from `48` to `96` (rollback `RSX_RT_SLOTS=48`), tracked `OffRT.last_sample` on texture binds, and switched offscreen RT eviction from lowest-index unused to true LRU over `max(last_use, last_sample)` (rollback `RSX_RT_LRU=0`) so actively sampled RTs (such as the minimap rendered once at race start) are not evicted during B-Spec/HUD churn.
- **Scissored offscreen RT & MRT colour clears (`01.04` and `2.11`, #107):** partial RSX colour clears on offscreen render targets and MRTs (such as split-screen viewport clears) now pass the host-scaled scissor rectangle to `ClearRenderTargetView` instead of wiping the entire surface (full-target clears keep the `0, NULL` fast path; rollback `RSX_RT_CLEAR_SCISSOR=0`).
- **Auto DXGI VRAM budget on `<= 6 GB` GPUs (#120):** when `RSX_VRAM_BUDGET` is unset and dedicated GPU VRAM is `<= 6400 MiB`, DXGI VRAM trimming now auto-enables to reduce system-RAM paging hitches on 4–6 GB cards (`RSX_VRAM_BUDGET=0` disables; 8 GB+ GPUs unchanged).
- **Steam Controller HIDAPI hint (#78):** `pad_sdl_dyn_init()` now sets `SDL_JOYSTICK_HIDAPI_STEAM=1` so Valve Steam Controllers are discovered natively through SDL2 (rollback `PAD_SDL_STEAM_HIDAPI=0`).

## [0.7.1] - 2026-12-21

Quality-of-life and input update for both `01.04` and `2.11`: native hover-based menu mouse selection with mouse wheel scrolling, live-swappable F1 settings, dynamic DualSense hardware trigger effects with a Low/Medium/Strong strength selector, in-game language selection (#50), multi-mod overlay stacking (#125), and clearer launcher setup for disc dumps (#126) and storage folders (#116).

### Added

- **True native hover-based menu mouse selection & wheel scrolling (`01.04` and `2.11`):** piggybacks on `mRenderContextPS3::render` to hit-test and focus items across `mListBox`, `mListBox3D`, and `mIconBox` (Top Menu, Arcade Mode, Difficulty, Track List, Car List, Dealership, Garage) directly with zero D-pad presses (`GT5P_MOUSE_NATIVE=0` restores fast D-pad steering; `GT5P_MOUSE_LEGACY=1` restores original D-pad steering). Mouse wheel scrolling steps list focus directly (`GT5P_MOUSE_WHEEL=0` off).
- **PS3 system language selector (`01.04` and `2.11`, #50):** `F1 > GAME > Language` (`game.language`, `PS3_SYSTEM_LANG`; restart to apply) exposes `CELL_SYSUTIL_SYSTEMPARAM_ID_LANG` with `English`, `Japanese`, `French`, `Spanish`, `Portuguese`, and `Portuguese (BR)`.
- **DualSense trigger strength selector (`01.04` and `2.11`):** `F1 > CONTROLLERS > DualSense trigger strength` (`Low` 40%, `Medium` 70%, `Strong` 100%, default `Strong`; `input.adaptive_trigger_strength`, `PAD_ADAPTIVE_STRENGTH=1|2|3`; applies live to both `Fixed` and `Responsive`).
- **Multi-mod overlay stacking in launcher (`tourline5.exe`, #125):** supports up to 8 ordered mod layers in `mods.ini` (rollback `PT5_MOD_STACK=0`). Installing a new mod prepends it on top of already-active mods (e.g. Sound Mod 2.0 layered over Master Mod 2.01), and `Manage mods` supports toggling, reordering (`Change load order`), and removing individual layers.

### Changed

- **Dynamic DualSense `Responsive` triggers (`01.04` and `2.11`, rollback `PAD_ADAPTIVE_LEGACY=1`):** upgraded from flat continuous resistance to DualSense hardware vibration mode (`0x06`) plus realistic pedal slack/play zones — L2 brake has ~12% free slack (`0x20`), quadratic hydraulic resistance, and hardware ABS vibration (`16..28 Hz`) when braking over game rumble; R2 throttle has ~8% free play (`0x14`), progressive load, and hardware traction/surface vibration (`20..38 Hz`) under power + rumble. Added `PAD_FEEDBACK_TRACE=1` adaptive trigger logging.
- **9 more F1 settings now apply live without restart:** `Upscaler` (`RSX_UPSCALER`, rollback `RSX_UPSCALER_LIVE=0`), `Video memory budget` (`RSX_VRAM_BUDGET`), `Trigger deadzone`, `Trigger response`, `DualSense triggers`, `Xbox trigger rumble`, `SDL controller vibration`, `Pause forces in background` (`PS3_WHEEL_FFB_MUTE`), and `Frame rate cap` (`GT5P_FLIP_INTERVAL`).
- **Menu mouse bounds & responsiveness:** leaving the game window immediately stops steering menus and restores the cursor; fast D-pad fallback responsiveness improved.
- **Clearer launcher setup (#116, #126):**
  - Picking a non-empty storage folder now offers to create a `"Tourline 5"` subfolder inside it instead of failing immediately (`PT5_STRICT_STORAGE=1` rollback).
  - Disc folder validation now unwraps a single nested subfolder containing `PS3_GAME`/`PARAM.SFO`, detects unextracted `.iso`/`.7z`/`.zip`/`.rar` archives, and specifically explains `BCUS98114` `VERSION != 02.00` (e.g. `01.00` launch disc vs required `02.00` Spec 2.0 / XL Edition disc; `PT5_STRICT_GAME_FOLDER=1` rollback).

## [0.7.0] - 2026-12-20

Upscaling and anti-aliasing for all DirectX 12 GPUs (AMD FSR 3.1 and SMAA), lower CPU use at the 30 FPS cap, disc-pass and race-profile fixes for ultrawide/Frame Generation/track shadows, opt-in DualSense responsive racing triggers and DXGI VRAM budget, and better 2.11 exception logging.

### Added

- **AMD FSR 3.1 upscaler (`01.04` and `2.11`):** F1 > VIDEO > Upscaler is Automatic by default: NVIDIA DLSS on an NVIDIA RTX GPU, AMD FSR 3.1 on any other GPU or when DLSS cannot start. NVIDIA DLSS or AMD FSR 3.1 can be chosen instead (`video.upscaler = "auto"|"dlss"|"fsr"`, `RSX_UPSCALER`; restart). The existing Upscaling / AA row (formerly NVIDIA DLSS / DLAA) picks the mode for either. FSR runs on any DirectX 12 GPU through AMD's signed `amd_fidelityfx_dx12.dll` (FidelityFX SDK 1.1.4, MIT) and the new `pt5_upscale_fsr.dll` plug-in.
  - FSR takes the same motion vectors, depth, camera jitter, render scales and texture LOD bias as DLSS, so it needs no extra shader variants and the shader pass covers it. Measured on 2.11 Monza (720p, Quality): 50.7 FPS against 50.0 with DLSS, same p99, 3 race compiles on a warm cache.
  - Frame Generation still needs DLSS; with FSR selected it stays off.
  - Switches: `RSX_FSR_COLOR=ldr|srgb|hdr`, `RSX_FSR_SHARPNESS=<0..1>`, `RSX_FSR_DEBUG=1`.
- **SMAA anti-aliasing (`01.04` and `2.11`):** F1 > VIDEO > Upscaling / AA > SMAA (`video.dlss_mode = "smaa"`, `RSX_AA=smaa`; live). Subpixel Morphological Antialiasing (iryoku/smaa, MIT) on the race and menu 3D scene, before the HUD is drawn, for players without a temporal upscaler; any GPU. The scene is drawn single-sampled, as with DLSS/FSR, and no motion vectors or jitter are used, so it adds no shader variants. 2.11 Monza 720p: 50.4 FPS against 48.3 with the game's own MSAA, HUD unchanged. `RSX_SMAA_PRESET=low|medium|high|ultra` (default high). Shader and lookup tables ship in `smaa/` (`scripts/get_smaa.py`, pinned SHA-256).
- **Responsive DualSense racing triggers (opt-in):** adaptive trigger resistance driven by pedal travel and game vibration, configurable in F1 and RecompLauncher.
- **Video memory budget (opt-in, F1 > VIDEO > Video memory budget, `video.vram_budget`, `RSX_VRAM_BUDGET=1`; restart):** reads the GPU's DXGI video memory budget every 30 frames and, above `RSX_VRAM_BUDGET_PCT` (default 90) of it, frees cached textures unused for 2 seconds and empty texture heaps. Released texture heaps are now reused instead of growing the heap table. Off, the port only logs once a minute when it is over budget (`RSX_VRAM_REPORT=0` silent); F8 reports show use, budget and peak.
- **Opt-in per-race pipeline prediction (`GT5P_RACE_PIPELINES=1` / `RSX_RACE_PREDICT=1`, default `0` off):** persists `<shader cache>/disc-keys*-v1.bin` and watches opened `MDL3`/`PACB` race files during loading to prebuild likely D3D12 pipelines on low-priority background workers without polluting the recorded 4,096-entry race set. On 01.04 unseen races it matched 68-72% of distinct race pipelines and cut live demand builds by 37-41%, but building 6-8 states per pair (5,201-7,406 PSOs) overran `RaceStart` by 22-30 s and cost 3.9-8.0 FPS on NVIDIA; left opt-in pending AMD testing and tighter state pruning.
- **Project listing (`.recomp.json`, #124):** metadata for recomp.board.

### Changed

- **SPU lane decrementer wait (`01.04` and `2.11`, on by default):** `SPU_DEC_WAIT_US` (default `300`, `=0` off; `SPU_DEC_NAP_US` default `500`) sleeps via a high-resolution waitable timer once back-to-back `SPU_RdDec` reads have lasted 300 us, stopping SPU lanes from burning cores in the RSX output-ring poll loop (`0x04600`) at the 30 FPS cap. 01.04 Monza at 30 FPS cap (2-22 s, 3 alternating runs/side): process CPU 5.05 -> 4.16 cores (-0.89 cores), top-4 `spurs-lane` 39.5% -> 19.7%, p99 42.7 -> 37.4 ms, matching 30.0 FPS and race clock; neutral at 60 FPS and on 02.11.
- **Disc shader pass & race profile fixes (`01.04` and `2.11`):** `FPDYN_N` raised from 16,384 to 65,536 so all ~22,865 fragment programs keep per-draw shadow units; track programs name shadow unit 13 during the disc pass (`GT5P_DISC_TRACK_SHADOW=0` off); `shader1` marker tops up completed 0.6.3/0.6.4 caches from the 16,384th fragment program; saved race profiles now adapt to sample count, ultrawide, motion vectors and colour format (`src/gt5p_disc_variants.inc`). Cold 2.11 Monza/High Speed Ring race-compiled programs fell 36 -> 14 and 32 -> 12.
- **Guest exception log (2.11, #122):** a game exception that ends the game now says where it came from. Every throw is searched, armed catch site or not (`GT5P_GUEST_EH_LOG=0` old: only with one): the `[guest-eh]` line names the handler that would have taken it (or the frame that ends the search), a `chain` line lists the return addresses from the throw up, and a `std::` exception's `what()` message is printed. Rethrows (`throw;`) are searched too and delivered when their handler is an armed catch site.
- **Build tooling:** `scripts/build.cmd` checks the pinned runtime patch before building (`GT5P_RUNTIME_CHECK=0` skips).

### Measured, not kept

- `RSX_MV_KEEP_BLEND=1` (opt-in): motion-vector draws that keep the old vector blend (ZERO, ONE) instead of a zero write mask, as a hypothesis for the ~200 slow pipeline builds left with Frame Generation. It made things worse (938 builds over 5 ms, 86 s, against 166, 7.5 s on 2.11 Monza FG 2x): the changed description misses every pipeline the driver already cached.

## [0.6.4] - 2026-12-17

Hotfix for players with Frame Generation or DLSS on: 0.6.3's shader pass did not build the shader variants those features draw with, so races still compiled hundreds of shaders.

### Fixed

- **Shader pass with Frame Generation or DLSS (`01.04` and `2.11`):** with either on, scene draws use a motion-vector version of each pixel shader (one more output), which the 0.6.3 pass never built. The pass now also builds and prepares that version (`RSX_DISC_MV=0` turns it off), and the graphics driver is warmed up with the motion-vector target bound, as races use it (`RSX_PSO_SEED_OUTPUTS=0` old). Players without Frame Generation or DLSS keep their finished pass; with either on, the pass runs once more at the next start and takes about twice as long (about 13 minutes on a 6-core CPU). 2.11 Monza at 3440x1440, 4x MSAA, Frame Generation 2x: race shader compiles 377 -> 90, driver build time 58.4 -> 12.2 s, 28.7 -> 41.9 FPS.

### Known limits

- Measured on 2.11 only; 01.04 runs the same renderer code. Built without the release gate.
- With Frame Generation on, about 200 race pipelines still take over 5 ms to build (12 s in all on the test above, against under 1 s with it off).
- The saved race pipeline list was learned at 16:9 without Frame Generation; ultrawide and Frame Generation players build those pipelines during the race instead (quickly, without Frame Generation).
## [0.6.3] - 2026-12-17

Shader stutter update for both engines: the game's shaders are built from your own GT5 disc once, before the game starts, and the pipelines a race needs are saved, so first visits and race starts compile far less.

### Added

- **Precompile game shaders (`01.04` and `2.11`; `F1 > SHADERS > Precompile game shaders`, default When needed):** at the first start of a new version, after a graphics driver change, or after a renderer setting change, the port reads the shader programs of every car and track from your GT5 disc and builds them before the game starts, on a full-window preparation page with progress bars (about 9 minutes once on a 6-core CPU). Enter on the page stops it; the rest continues at the next start. Nothing is shipped: the programs are read from your disc at run time and built into your local shader cache. At Monza with a cold cache, 01.04 compiled 123 shaders instead of 1,343 and spent 17.5 s in the graphics driver instead of 46.9 s; 2.11 compiled 613 instead of 2,572. `At next start` runs it once more, `Off` never (`GT5P_DISC_SHADERS=1|2|0`, `video.disc_shaders`).
- **Race pipelines saved once (`01.04` and `2.11`):** right after the shader pass (or once on an install that already finished it), the port prepares the graphics pipelines races use and adds them to the race preparation list, so later race loads build them before the start instead of during the race. Later launches pay no extra startup time. Monza, later launches: 01.04 race-time driver builds about 1,000 -> 70, shader badge 27 -> 12 s, FPS +1 to +3; 2.11 888 -> 189, p99 frame time 52 -> 38 ms. `GT5P_DISC_PIPELINES=1|2` is a diagnostic mode that loads them at every start instead.

### Changed

- **Fewer shader variants (on by default):** shadow compare, border addressing, samplers, texel scale and sRGB decode/encode now come from per-draw constants instead of being baked into each shader text, so a cold Monza run built 1.05 pixel shaders per program instead of 1.54. The root signature changed, so the first start of 0.6.3 rebuilds every cached pipeline once (`RSX_FP_DYN_UNITS`, `RSX_FP_DYN_SAMPLERS`, `RSX_FP_DYN_SCALE`, `RSX_FP_DYN_SRGB` `=0` old).
- **Draws wait for their shader instead of disappearing (on by default):** draws whose pixel or vertex shader is still compiling keep their pipeline description and are drawn when it is ready; vertex shaders compile first, and queued shader sources survive a restart (`RSX_PSO_DEFER=0`, `RSX_PSO_DEFER_VS=0`, `RSX_SHADER_VS_FIRST=0`, `RSX_SHADER_JOURNAL=0` old).
- **Interpreter fallbacks almost gone on a first boot:** GT5 ships its interpreter pipeline classes (render-state numbers only), so a first boot fell from 2,122-8,450 interpreter fallbacks to 5 (`RSX_SHADER_INTERP_CLASSES_BUILTIN=0` old). Idle menus build missing race pipelines in the background (`RSX_PSO_BAKE=0` off).
- **Cheaper draws while shaders compile:** the interpreter's encode cache is hashed and pending draws are memoised (`RSX_SHADER_INTERP_ENC_HASH=0`, `RSX_PSO_PENDING_MEMO=0` old).
- **Opt-in experiments (default off):** driver seeding (`RSX_PSO_SEED`, `RSX_PSO_SEED_EARLY`, `RSX_PSO_SEED_GATE`), a two-tier compile (`RSX_SHADER_TIER`), an adaptive race compile cap (`RSX_SHADER_WORKERS_RACE=auto`) and a 2.11 scan of installed update files (`GT5P_UPDATE_SHADERS=1`). None measured a clear gain on its own.

## [0.6.2] - 2026-12-16

Mouse control in menus on both engines (Master Mod included), gear binding to any device (#82), the 2.11 "exited with code 1" fix (#119), a restyled FPS indicator, and smaller CPU-side changes.

### Added

- **Mouse in menus (`01.04` and `2.11`, Master Mod included; `F1 > CONTROLLERS > Mouse pointer in menus`, default on):** GT5's menu arrow follows the PC mouse and the focus moves to the item under it; left click is Cross, right click Circle, and any controller or keyboard button hands the arrow back to the focused item (`GT5P_MOUSE_POINTER=0` off).
- **Gears on any device (#82):** `F1 > WHEEL MAP` binds Gear 1-6 and Reverse to a button of the wheel or of a separate shifter, button box or USB adapter. A shifter adapter that Windows lists as a gamepad can be named in `[wheel] aux_devices` (`PS3_WHEEL_AUX`).

### Changed

- **FPS indicator restyled (`F1 > VIDEO > FPS indicator`):** the panel is now rounded, slightly see-through black with white text, like the PS3's own overlays (`GT5P_FPS_INDICATOR_ALPHA` sets its opacity, default 166). Frame Generation no longer reads Off when it is on but paused: on a display under 117 Hz the renderer pauses 2x so the game is not capped below 60 FPS, and the cell now says Paused with the display rate (or Standby).
- **CPU-side changes (`01.04` & `2.11`, on by default):** SPU lock lines are locked per 128-byte line instead of with one lock (`SPU_COH_STRIPE=0` old); shader compiles reuse one DXC compiler per thread and honour the requested optimisation level (`RSX_DXC_FAST=0` old); more of the car-geometry pass runs natively (W4 ops 0x00 publish, 0x18 skin weights, 0x2A FMA; `GT5P_W4_VM_PUB=0` turns the publish op off); SPU PUT coherence checks and integer/bit helpers are vectorised. Measured at Monza these are each within boot-to-boot noise (about 1-2% of CPU per frame); see `docs/progress-gt5.md`, 2026-12-15.
- **Opt-in experiments (default off):** `RSX_FP_SOURCE_MEMO`, `RSX_DRAW_SAMPLERS`, `RSX_VC_COOLDOWN`, `RSX_FP_CB_DEDUP`, `RSX_SMP_COMPACT`/`RSX_SRV_SUBSET` and `GCM_2D_DRAIN_EFFECTS`. None improved FPS in the screens run; the shader ones leaned negative on a cold cache. Diagnostics: `RSX_STAGE_DELAY`, `RSX_PREP_DRAINSTAT`.
- **Verified Release Gate (`c28349a`, shipping defaults, Gates 0–4 PASS):** `monza_104` `59.68 FPS` (`+21.07%` vs `49.30` ref, `QPC>25 = 5.0`), `solo_tt_104` `59.95 FPS` (`+0.13%`), `monza_211` `52.61 FPS` (`+9.64%` vs `47.99` ref; runs `51.51`/`51.40`/`54.92`, below 0.6.1's `55.15`, random 2.11 opponents), `0` PGO stale/mismatch functions on both engines, bit-exact 60-frame replay digest (`0x97FC2E5D8F8F2BC4`), `600/600` exact backbuffer hashes, and `0` B0 MFC golden mismatches.

### Fixed

- **Opening movie could stay on screen after skipping it (about 1 boot in 10 with vsync off):** the video decoder waited for room for pictures the game no longer took and never finished the sequence; with the end of the sequence queued it now drops the pictures still to come (`VDEC_END_UNBLOCK=0` old).
- **2.11 "exited with code 1" when the game throws a C++ exception from a function called through a pointer (#119):** lifted indirect calls now set the return address, so the game's own error handling catches it as on a console (`PPU_LIFT_ICALL_LR=0` at lift time: old code).

## [0.6.1] - 2026-12-14

Render-only `Unlock FPS` for both `01.04` and `02.11` (races unlocked while menus stay at native cadence and race clocks keep 1x real time), a GT5-styled in-game FPS & telemetry indicator, SPU SIMD / hot-loop V2 fusion and AVX2 index-decode performance gains, plus opt-in scene-pipeline / 2.11 event-wait experiments.

### Added

- **GT5-styled FPS & telemetry indicator (`F1 > VIDEO > FPS indicator`):** Translucent dark-glass top-left HUD bar styled after GT5's telemetry strip (`[video] fps_indicator = "off" | "fps" | "full"`, `GT5P_FPS_INDICATOR`, default `off`, applies live). `FPS only` shows game frame rate; `FPS + stats` adds frame time (ms), Frame Generation FPS (live `2x`/`3x`/`4x` readout when DLSS FG is active), and total process CPU usage (cores and % of logical CPUs). Runs on a lightweight click-through layered window at 4 Hz with zero per-frame work when off.
- **Render-only Unlock FPS (`01.04` & `02.11`, `F1 > PATCHES > Unlock FPS`):** Extended `Unlock FPS` to both `01.04` and `02.11` using render-only VBlank wait overrides and QPC scene-`dt` scaling (`01.04`: `0x009AE198` + `0x00185E44`; `02.11`: `0x0085D6C0` / `0x0085C964` + `0x001855CC`), gated to races only (`gt5p_patches_set_in_race`) so menus (Top Menu, GT Life, Arcade, Track Selection, Car Selection, Dealership, Showroom) stay at native 30/60 Hz with normal animation speeds and zero UI flicker while races unlock freely at 1.000x real time (`GT5_PATCH_UNLOCK_FPS=2` forces all screens for diagnostics). Default off, applies live.
- **Opt-in scene-pipeline & 2.11 completion-wait prototypes:** Added experimental default-off modes for direct dirty-state delta tracking (`RSX_PREP_DELTA=1..4`), upstream material resolution (`RSX_MATERIAL=1..4`), direct draw-prep scene list (`RSX_SCENE_LIST=1..4`), and event-based 2.11 completion waits (`PS3_USLEEP_SYNCWAIT=3/4`), together with `scripts/diag/scene_cpu.py`, `scripts/dev_bench.py`, and benchmark data in `docs/scene-pipeline.md` and `docs/scene-cpu-monza.csv`. All remain opt-in for 0.6.1.

### Changed

- **SPU SIMD helpers, AVX2 index decode & SPU hot-loop V2 fusion (`01.04` & `02.11`):** Added SIMD helper fast paths, AVX2 index decoding in the renderer (`rsx_ix_fast.h`), and V2 basic-block/self-loop fusion in `scripts/spu_w6_merge.py` and `scripts/spu_selfloop.py` (`scripts/test/spu_hotloop_v2.py`).
- **Verified Release Gate (`8641397`, shipping defaults, Gates 0–4 PASS):** `monza_104` `59.32 FPS` (`+20.33%` vs `49.30` ref; warm runs `59.94`/`59.97`, `QPC>25 = 6.3` down from `9.3`), `solo_tt_104` `59.95 FPS` (`+0.12%`, `0.0` `QPC>25`), `monza_211` `55.15 FPS` (`+14.94%` vs `47.99` ref, `QPC>25 = 29.7` down from `38.0`), `0` PGO stale/mismatch functions on both engines, bit-exact 60-frame replay digest (`0x97FC2E5D8F8F2BC4`), `600/600` exact backbuffer hashes, and `0` B0 MFC golden mismatches. Live FPS HUD smoke verified `gt5p_fpshud` (`395 x 30`, `GT5P_FPS_INDICATOR=2`) with clean rendering and `0` errors.

## [0.6.0] - 2026-12-14

Major CPU performance improvements across both `01.04` and `02.11` (native AVX2+FMA W4 car-geometry VM, asynchronous RSX draw preparation, packet/texture walker fast paths, and SPU W6 dispatch/block-merge codegen), plus fixes for track-selection preview flickering and the 2.11 Master Mod Options hint.

### Changed

- **Native AVX2+FMA car-geometry VM (`01.04` & `02.11`):** Replaced the hot W4 car-render bytecode VM (`b0196FF40` on 01.04 and byte-identical `b017BD780` on 02.11) with native AVX2+FMA vertex unpack, skinning, culling, dynamic transforms, and RSX vertex packing (`GT5P_NATIVE_W4_VM=1`, `GT5P_W4_VM_FMA=1`; `=0` rollback). Guarded at runtime via CPUID + XGETBV so CPUs without AVX2/FMA fall back safely to lifted SSE4.1.
- **Asynchronous RSX draw prep & walker fast paths:** Enabled `RSX_ASYNC_PREP=1` (16 MiB SPSC draw-prep worker with bulk NV308A inline-image writes and enqueued semaphore labels), `RSX_PACKET_STATE=1` (direct vertex/index setup + SIMD vertex-program/constant updates), and `RSX_TS_HASH=1` (indexed bound-texture list) by default on >4-CPU systems (`=0` rollback).
- **SPU W6 codegen & runtime fast paths (`01.04` & `02.11`):** Enabled in-TU indirect-branch dispatch tables (`spu_ib_direct.py`) and pure basic-block merging (`spu_w6_merge.py`) for W6 (`b0173BF00` / `b01599C80`), fast uncontended SPU lock-line acquisition/release, and an inline small-DMA fast path.
- **Topology-aware lane/affinity scaling:** `GT5P_W6_SPLIT=3`, dedicated walker CPU (`GT5P_WALKER_CPUS`), and elevated/dedicated async-prep CPU (`RSX_ASYNC_PREP_PRIO=above`, `RSX_ASYNC_PREP_CPUS`) engage at `>= 10` logical CPUs, leaving 4c/4t and 4c/8t layouts unpinned.
- **Verified Release Gate (`9aebbd8`, shipping defaults, Gates 0–4 PASS):** `monza_104` `59.30 FPS` (`+20.29%` vs `49.30` ref), `solo_tt_104` `59.95 FPS` (`+0.11%`), `monza_211` `54.55 FPS` (`+13.68%` vs `47.99` ref), `0` PGO stale/mismatch functions, bit-exact 60-frame replay digest (`0x97FC2E5D8F8F2BC4`), `600/600` exact backbuffer hashes, and `0` B0 MFC golden mismatches.

### Fixed

- Moving track photos could briefly flash or show part of the track map. The second blur pass now reads the image produced by the first pass.
- **"SELECT PC settings" hint stuck on with GT5 Master Mod (2.11):** With Master Mod, the hint that the game's Options screen shows for the PC settings page stayed on after leaving Options, in GT Mode and at the top menu, and Select there opened the PC settings page instead of the mod's debug menu. The page decided "Options is open" from the files each screen loads, and Master Mod replaces the files that mark GT Mode and the top menu. On 2.11 the page now follows the game's own UI projects instead: the hint shows while the game has its Options project (`OptionProject`) loaded, whatever files the screens read (`GT5P_PROJECT_VTABLE`, set for 2.11; `=0` uses the files as before). Vanilla 2.11 was not affected and 01.04 is unchanged. Tested on 2.11 with and without Master Mod: the hint shows in Options (also from the top menu and on its exit question) and is gone in GT Mode and at the top menu, where Select opens the mod's debug menu.

## [0.5.1] - 2026-12-12

Two runtime fixes on 0.5.0: the opening-movie freeze (#102) and blank driver names in race standings (a 0.5.0 regression).

### Fixed

- **Blank names in race standings:** Most rows of the race standings board had no driver name, the player's row included; only about three names showed, and which ones changed every boot. The game draws each name once into a small 256x48 image and the board shows those images. The renderer frees an image that has not been drawn for 120 frames, copying its pixels back to game memory first, but since 0.5.0 (the #110 fix) it refused that copy when the game had written to the image's memory at any point since the image was loaded, even before the name was drawn into it. Only writes after the image's last draw now block the copy (`RSX_RT_EVICT_WW_DRAW`, on; `=0` old). Tested on 01.04 at Monza: all 12 name images copied back and all rows named, against 5 of 12 refused in a run without it. Not run on 2.11, and #110's Photo Travel case was not re-run.
- **Opening movie freezing (#102):** The opening movie could stop after a few seconds while the game kept running, on both engines; it was most common on PCs with 5 to 8 CPUs. It was a deadlock in the runtime's SPURS task handling: GT5 converts each movie picture with four SPU tasks, and when one finished at the moment the game was creating the next, the runtime started the new task a second time from the finishing task's thread while holding its own task lock, then waited on that same lock for ever, as did the game's next task creation. Tasks are now marked running before they become visible, and tasks started by a finishing task are launched after the lock is released (`SPURS_TASK_START_FIX=0` restores the old behaviour). On the CPU layouts that froze 23 of 30 times before (`GT5P_CPU_MASK` 555, 155, 55F, 7F, 3F, 2.11), the movie played through in 10 of 10 runs.

## [0.5.0] - 2026-12-11

Setup hardening, stability and diagnostics: 2.11 is no longer experimental; easier 2.11 update import; disc dumps split for FAT32; an RPCS3 download fallback; richer problem reports (setup logs, faulting DLL, Windows and Defender records, a local crash dump); less memory on 8-16 GB PCs; the #110 My Home icon fix; and a soak lane in the release gate. The input-delay investigation (#72) moves to a later release.

### Changed

- **2.11 is no longer experimental:** it is now judged on par with 01.04. The launcher, F1 > Game > Game version, START-HERE.txt, README and the setup guide no longer call it experimental, and the package's `pt5-release.ini` drops `experimental=1` (nothing read it). 01.04 remains the default engine.

### Added

- **Setup and update logs in problem reports (0.5.0 roadmap):** Problem reports now also carry the launcher's other logs under `logs/` in the ZIP: setup errors, package installation, executable decryption, RPCS3 and mod unpacking, and the setup-owned RPCS3's own `RPCS3.log`. An index lists them newest first with size and time, so an old log can be told from the current run's. Each log keeps its start and end, the set is capped at 8 MB, and the same name and folder scrubbing applies. `PT5_REPORT_SETUP_LOGS=0` leaves them out.
- **Setup error reports:** When setup or the launcher stops with an error, the message box now offers "Report this on GitHub" or "Save a problem report", with the same contents as a crash report and the title "Setup error". Silent setups such as RecompLauncher preparation save the report without asking and print its path. `--check` never makes one. `PT5_SETUP_REPORT=0` restores the plain message; `PT5_CRASH_REPORT=0` still turns all reports off. Tests: `scripts/test/player_setup.py`.
- **Crash reports name the faulting DLL (0.5.0 roadmap):** The game's crash handler now logs the module the fault is in (`[GT5P]   faulting module: <name>+0x<offset>`). When that is a DLL, such as a graphics driver, an overlay or the C runtime, it also logs the first frame back in the game (`first exe frame`). `GT5P_CRASH_MODULE=0` turns this off. The launcher puts a DLL's name in the report title, for example "Crash: crashed (access violation, 0xC0000005) in nvwgf2umx.dll". Compile-checked only; no live game crash was run.
- **Easier 2.11 update import (0.5.0 roadmap, manual import of unpacked or user-supplied updates):**
  - **Packages by content:** the 2.11 update-packages input now recognises each of the 21 packages by size and SHA-1. Renamed downloads, and packages kept in subfolders up to three levels down, work. A missing package is named by version ("Missing: 02.03"), and a file with an official name but the wrong size is called out as an incomplete download (`PT5_UPDATE_SCAN=0`: the old exact-name rule).
  - **Installed or unpacked 2.11:** the same input also takes an installed or unpacked 2.11 game folder, such as an RPCS3 folder, its `dev_hdd0\game\BCUS98114` or a console copy, and imports it (`PT5_UPDATES_INSTALLED=0`: packages only).
  - **Decryption:** an imported installation of either version that has no decrypted ELF and no `rpcs3.exe` beside it is now decrypted by setup's own temporary RPCS3, instead of setup stopping to ask for one (`PT5_IMPORT_MANAGED_DECRYPT=0` old).
  - **Tested:** `scripts/test/player_setup.py`, with renamed and nested packages, a missing one, the old rule, and an installed 2.11 folder with and without the switches. Not run with the real packages.
- **Local crash dump (0.5.0 roadmap):** A game crash now also writes a small minidump (threads, their stacks and the loaded modules; no game memory) to `logs\crashdumps\crash-<date>-<time>-<pid>.dmp` in the version's storage folder, after the text report so a slow write cannot cost the log. It stays on the PC: the problem report and the GitHub issue name the file and its size ("**Crash dump:**"), but the ZIP never includes it, as a dump can hold anything the game had in memory. The newest five are kept (`GT5P_MINIDUMP_KEEP`); `GT5P_MINIDUMP=0` turns it off. Checked with `GT5P_CRASH_TEST` on a relinked 01.04 engine: a 754 KB dump with the exception record, 62 threads and 64 modules, and older dumps pruned. Test: `scripts/test/player_setup.py`.
- **Windows' own records in reports:** Problem reports now read Windows' event logs for the run, which needs no administrator rights:
  - **Crashes and hangs:** Application Error 1000 and Application Hang 1002 for the game, matched by process ID.
  - **Defender:** detections and quarantines (1006, 1015, 1116-1119), attack surface reduction blocks (1121/1122) and Controlled Folder Access blocks (1123/1124) that name our programs or the storage folder.

  The records go into `windows-events.txt`. A Defender action adds a **Windows Defender** line to the issue text. A crash the game's own handler never saw (fail-fast, abort), which otherwise reported only as an exit code, becomes a crash titled with Windows' faulting module. Setup error reports check the last 30 minutes. `PT5_REPORT_WINDOWS_EVENTS=0` turns this off.
- **RPCS3 download fallback (0.5.0 roadmap):** If setup cannot download its pinned RPCS3 build or the 7-Zip extractor, it first tries the mirror addresses a release lists (`rpcs3_mirror_urls` / `sevenzip_mirror_urls` in `config/pt5-player.json`). No mirror is hosted for now, so in practice it goes straight to the manual path. It then reports each address it tried and why it failed. The message says to download the official file in a browser, keep its name and size, and save it to `<storage>\downloads` or the Downloads folder; setup uses a saved copy there only if its SHA-256 matches. `PT5_RPCS3_MIRRORS`, `PT5_SEVENZIP_MIRRORS`, `PT5_DOWNLOADS_DIR`, and `PT5_MANUAL_DOWNLOADS=0` turns the manual path off. See docs/setup.md.
- **Disc dumps split for FAT32 (0.5.0 roadmap):** PS3 dump tools (multiMAN, webMAN, IRISMAN) store files of 4 GiB or more on FAT32 drives as `NAME.66600`, `NAME.66601`, and so on. GT5's 12 GB `GT.VOL` then appears as `GT.VOL.66600` and its following parts, with no `GT.VOL`.
  - **Join:** before the disc check, setup and Play join the parts into `<storage>\disc-join\GT.VOL` and tell the engine to read it from there (`GT5P_GT_VOL`, a single-file cellFs mapping).
  - **Checks:** the parts must add up to the retail size, and the storage drive must not be FAT and must have room.
  - **Reuse:** the join is reused while the parts are unchanged (`disc-join\join.ini`). The parts are only read, and the disc check then verifies the joined file.
  - **Rollback:** `PT5_SPLIT_VOL=0` restores the old behaviour, refusing the dump.
  - **Checked:** a High Speed Ring race on 01.04, from a disc folder with no `GT.VOL` and the engine pointed at a separate `GT.VOL`, ran at 59.9 FPS with 0 `PSO FAIL`. Tests: `player_setup.py` and `cellfs_paths.py`. A real multi-part dump has not been joined.
- **Soak lane in the release gate (0.5.0 roadmap):** `release_gate.py --soak` (or `--soak-only`) adds Gate 6, the check for the 1.0 stability bar. It holds the throttle for a long race at 1x speed on High Speed Ring (01.04 Time Trial), Monza (01.04) and Monza (2.11): 120 minutes each by default (`--soak-minutes`, `--soak-scenes`).
  - **Fails on:** a crash; a hang (a `[stall]` report or a present gap over 2 s); a race clock off 1x; or growth from the first five-minute window to the last. Growth is checked in median and p99 frame time, walker and replay work, the present queue (the input-lag proxy) and the working set.
  - **Host check:** a scene does not start below 8 GB of free commit or 15 GiB of free disk.
  - **01.04 root:** `--game-root` names it for checkouts without `input\`.
  - **Checked:** a 6-minute High Speed Ring soak on the 0.4.2 engine passed, at 59.9 FPS at both ends, a 0.999x clock, a longest gap of 93 ms, no queue growth and the working set flat after loading (+1 MB). The 2-hour High Speed Ring soak on a 0.5.0 engine passed: 59.93 FPS, 0.999x clock, p99 18.95 ms, longest gap 821 ms (2 minutes in), no crash or stall, early and late windows the same; the game then ran on idle to 6 h 41 min with the same figures. The working set was not sampled in that run (3.3 GB at the end). The Monza soaks were not run. A long soak no longer hangs the gate: gt5boot's frame statistics are linear (`-NoFrameStats` skips them) and a timeout kills the game too. Test: `scripts/test/release_gate_soak.py` (synthetic frame logs). See docs/release-gate.md.
- **Less memory on 8-16 GB PCs (0.5.0 roadmap, free after warm-up):** The renderer prepares known pipelines ahead of time, about 100 KB of memory each. It used to hold the menu set and the race set together, about 8,500 pipelines and 860 MB, the whole session. On PCs with less than 24 GB of memory it now holds one at a time.
  - **Startup:** prepares the menu set only, and finishes in about 1 s instead of 10 s.
  - **Race load:** drops the menu set; the loading screen builds the race set from the race pack, adding about 1.2 s.
  - **Back in the menus:** drops the race set and prepares the menu set again in the background (about 1 s).
  - **Saving on 01.04 at High Speed Ring:** about 330 MB at the menu, 400 MB in the race and 290 MB after it, with unchanged frame times.
  - **Where to see it:** the decision is logged (`[low-ram]`), shown in the F3 profiler's new memory line and recorded in F8 reports.
  - **Switches:** `RSX_PSO_SCOPE_SWAP=0` restores the old behaviour, `=1` forces it on, and `RSX_LOW_RAM_GB` moves the threshold. Test: `scripts/test/pso_scope_swap.py`.
- **Children start with Windows' default error mode:** An inherited `SEM_NOGPFAULTERRORBOX`, seen when the launcher is itself started by a script, stopped Windows recording the game's crashes at all, so the game and setup's RPCS3 now start with `CREATE_DEFAULT_ERROR_MODE`. `PT5_CHILD_ERROR_MODE=0` restores inheritance. Test: `scripts/test/crash_report_events.py` builds a real crash in a DLL and finds Windows' record of it by process ID.

### Fixed

- **Garbled My Home icons after Photo Travel (#110, 2.11):** After viewing photos in Photo Travel and going back to GT Home, some menu icons turned to purple/blue noise (for example the Collector's Dealership star) until a restart. Photo Travel draws its 800x452 preview into video memory that My Home's icons used. On the way back the game reloads the icons there, byte for byte the same as before the preview drew. About two seconds later the renderer retired the unused preview target and wrote its pixels back over the icons: its check for "the game has written here since" compared a hash of the bytes, which the identical reload could not change. Retired targets now skip the 4 KB pages the game has written since the target was filled from memory (Windows write-watch; `RSX_RT_EVICT_WW=0` rollback). Checked on 2.11 with GT5 Master Mod: the icons stay correct after Photo Travel and the Photo Album. The #93 Viper dealer page is unchanged on 2.11, and High Speed Ring (01.04) runs at 59.9 FPS with 0 `CMD_CHECK` and 0 `PSO FAIL`. Test: `scripts/test/issue_110_evict_ww.py` (source wiring).

## [0.4.2] - 2026-12-10

Dealer car reflections fixed (#93: mirror-like paint, rainbow noise, black paint until a pop-in), real sun-glare occlusion (#113), split-screen DLSS (#107), Unlock event rules (#104), and smaller debug reports (#110).

After updating, shaders that read vertex colour compile again on first use, so the first few races may stutter briefly; existing shader caches are otherwise reused and need no clearing.

### Added

- **Unlock event rules (#104):** F1 > PATCHES > Unlock event rules (`game.unlock_event_rules = "off" | "assists" | "all"`, `GT5_PATCH_UNLOCK_EVENT_RULES=0|1|2`, default off) lets you change driving options an event forces, such as ASM, which the NASCAR special events force on. Assists frees ABS, TCS, ASM, active steering, driving line and transmission; All also frees the tyre limits and requirements. Event scripts set and read these fields through the game's `Constraint` accessors. Hooks in each field's setter and getter (2.11 `func_000C5914`..`func_000C6484`, 01.04 `func_000C9AA4`..`func_000CA794`) and at the end of the native event reader (01.04 `0x000F2C94`, 2.11 `0x000F3FAC`) replace a forced value with the game's "player's choice" value (-1). It applies to events opened after it is switched on, and logs the first 32 freed values (`[event-rules]`). Checked on 2.11 with Jeff Gordon NASCAR School tier 3 ("Raceday: Exiting Pit-lane"). With the patch off, Driving Options shows ASM locked On and driving line and TCS locked Off. With Assists, all three are selectable. 01.04 is mapped by the same function shapes but has not been run.
- **Test input names:** `PAD_HOLD` scripts accept `L1`-`R3`, left-stick `SLEFT`/`SRIGHT`/`SUP`/`SDOWN` and right-stick `RLEFT`/`RRIGHT`/`RUP`/`RDOWN` (full deflection; `L2`/`R2` also drive the analog triggers). Nothing changes unless a script names them.
- **Cube reflection bias (diagnostic, #93):** `RSX_CUBE_LOD_BIAS=<levels>` (default 0, off) adds a mip bias to every cube-map sample. A large bias makes standard cars' dealer reflections look like the console reference, but it applies to all cube maps and is not a fix; it is a diagnostic only. The cause was the vertex colour clamp (Fixed, below).

### Fixed

- **Mirror-like reflections on dealer cars (#93):** The cube map behind the dealer cars' reflections was far too bright. Its beam band and floor clipped to white, which showed as hard white streaks that washed out the paint and hid the Viper's blue stripes. The studio draws that fill the cube pass a vertex colour of up to 30-40 as a brightness. The PS3's graphics chip clamps that colour to 0-1 before the fragment program reads it, as RPCS3 and our shader interpreter already did, but compiled shaders used it unclamped. Compiled fragment programs now clamp both vertex colours (`RSX_FP_COLOR_CLAMP=0` rollback). Found by comparing a RenderDoc capture of RPCS3 at the same dealer with ours: identical draws and blending, and the cube was 2-4 times brighter in ours. Checked on 2.11 with GT5 Master Mod: the Viper GTS '99 and Speedster Turbo '00 now look like RPCS3 and the reporter's references, with soft silver and deep green and the Viper's stripes visible. 01.04 races show no change: High Speed Ring and Eiger Nordwand in rain look the same as 0.4.1 at the same FPS (59.9 and 59.5 against 59.9 and 59.6), with 0 `CMD_CHECK` and 0 `PSO FAIL`. 01.04 dealers not yet run.
- **Harsh car reflections (#93):** Car reflections sample a cube map (on dealer pages, one the game renders and mips every frame). Our filtered texture samplers are 16x anisotropic (`RSX_ANISO`), with a negative mip bias under DLSS; GT5 asks for neither. On a curved body the reflection lookup's derivatives are very uneven, so anisotropic filtering picked much sharper mips than the console's trilinear: hard-edged reflection bands that wash out the paint, worst on Standard cars. Filtered cube maps now sample trilinear with no anisotropy or bias (`RSX_CUBE_ANISO=1` rollback). Checked on 2.11 at 4K on a used-car page (S2000): reflections match an `RSX_ANISO=1` run and are visibly softer than before. Not yet checked against the reporter's dealership reference (Speedster, Viper).
- **Standard cars at the dealer: rainbow noise, black paint until a pop-in (#93):** Two problems with render targets the dealer leaves behind when it shows the next car, both in the renderer.
  - **Rainbow noise.** Retiring an old car's damage map wrote its pixels back over the memory the current car's map now uses, so that map's own write-back was refused and the car sampled stale rows. Write-backs now skip bytes a more recently drawn target covers (`RSX_RT_WB_NEWER=0` rollback).
  - **Black car, then pop-in.** The next car's paint lookup table loads into memory an old map still occupied for up to 120 frames, and was read from that stale target: black until it retired. A texture over a target not drawn this frame now reads guest memory once the game has written there since the target was drawn (`RSX_RT_ALIAS_GUEST=0` rollback).
  - Checked on 2.11 with GT5 Master Mod standard cars: the Viper GTS '99 is silver with blue stripes from its first frame, and the Opel Speedster '00 and Speedster Turbo '00 match their thumbnails. Monza showed no renderer errors. 01.04 races unchanged (above); 01.04 dealers not yet run.
- **Split-screen DLSS exposure (#107):** In 2P Battle each player renders into a half-height scene target (`1280x360`), and DLSS built a feature for one player's viewport stretched to full output (6x vertical), so one half was exposed and upscaled differently. DLSS is now bypassed for half-width/half-height split targets or ratios over 3x (`RSX_DLSS_SPLIT_GUARD=0` rollback). Checked at 4K DLSS Quality: both halves match.
- **`cellVideoOutGetDeviceInfo` (#109):** Reports the device state as available (`0`, was `2` = preparing) and a 59.94 Hz refresh rate in each mode instead of `0` (`PS3_VIDEOOUT_DEVINFO_FIX=0` rollback).
- **Sun glare washing out the sky and car (#113):** GT5 sizes its sun glare from the GPU's zpass occlusion counts (`GET_REPORT` type 1), which the runtime answered with a fixed `0xFFFF`, so the glare ran at full strength whatever covered the sun. Draws inside a counting segment (`0x17CC`, cleared by `0x17C8`) now each get a D3D12 occlusion query. Each report's count since its clear, scaled to guest pixels, is written to guest memory when the next frame starts, unless the game has reused that report since. Course Maker Toscana (2.11): the sky is no longer blown out, with glare only near the sun; 01.04 High Speed Ring 59.9 FPS. `RSX_ZPASS_QUERY=0` rollback; `RSX_ZPASS_QUERY_DBG=1..3` logs. Car reflections were present in the same runs.
- **Debug ZIP size (#110, `9a12866`):** The F3 debug report's window screenshot is downscaled to fit 1280x720, keeping 4K reports under GitHub's 25 MB attachment limit (`GT5P_DEBUG_SHOT_FULL=1` keeps full size). The report now also records the new switches.

## [0.4.1] - 2026-12-09

Low-core simulation pacing fix (`GT5P_SIM_PRIO_BOOST`) and regression gate lanes, RecompLauncher frame-cap sync, updated v0.4.xâ€“1.0.0 documentation, and second-launch shader warmup / RAM measurements.

### Added

- **Catch-up simulation thread priority boost (`GT5P_SIM_PRIO_BOOST`, `61bdef4`):** Temporarily raises GT5's simulation thread (`9qstY`) to `THREAD_PRIORITY_HIGHEST` when a presented frame exceeds its vblank budget (`dvbl > flip_interval()`), restoring after 180 on-cadence vblanks (`=0` rollback). Preserves `GT5P_FEW_CPUS` cold-boot safety on `<= 4` logical CPUs while lifting 4c/4t crowded Monza real-time pace from `0.7245x` to `0.9898x` (`0.7243x -> 0.9927x` with 30 FPS cap).
- **Low-core release-gate lanes (`scripts/test/release_gate.py --low-core`, `61bdef4`, `2b7fda5`):** Adds `4c/8t` (`GT5P_CPU_MASK=FF`), `4c/4t` cold-boot-to-race (`GT5P_CPU_MASK=55`), and `4c/4t` + 30 FPS cap (`GT5P_FLIP_INTERVAL=2`, `RSX_PRESENT_SYNC=1`) lanes with `clk_ratio` and `> 33.4 ms` reporting.
- **Launcher frame-cap setting (`f376b90`):** Exposed `performance.frame_cap` (`60 fps` / `30 fps`) under **Video â†’ Frame Cap** in `launcher/recomplauncher.json`, reading and writing the same `gt5p_settings.toml` key as `F1 > SYSTEM > Frame cap`.
- **Cache warmup & RAM/paging measurements (`c0efce8`, `2b7fda5`):** Recorded second-launch warmup CPU share (`16.17%`), post-warmup resident RAM (`3.51 GiB`, `+785.7 MiB` from warmup), and kernel-bound Job Object 16 GB / 12 GB memory-cap checks in `notes/0.4.1-cache-ram.md` (triggering pull-forward of free-after-warmup / low-RAM sizing into `0.5.0`).

### Changed

- **Documentation (`3c4d976`):** Updated `README.md` to v0.4.0+ (requirements, setup, F1 settings including LOD/shadow, cockpit FOV, frame cap, and garage save repair) and rewrote `ROADMAP.md` for the `0.4.x` to `1.0.0` milestone plan.

## [0.4.0] - 2026-12-09

Major multi-core, command-walker, and shader-warmup performance improvements, live LOD/shadow and cockpit FOV settings for both `01.04` and `02.11`, and fixes for 2.11 installation (#103), garage save repair (#64/#73/#98/#105), raindrop HDR readbacks (#111), and rain/chrome car reflections (#112).

### Added

- **Live LOD & shadow/pass controls (`F1 > DETAIL`, `0026b2f`):** Runtime PPU-side RTTI/code-pattern hooks (`src/gt5p_lod.cpp`, persisted under `[detail]` in `gt5p_settings.toml`, zero overhead when at defaults) for both `01.04` and `02.11`: `Car detail` (`10â€“400%`), `Track detail` (`10â€“400%`), `Simplest models`, `Cars in shadows`, `Cars in reflections`, `Shadow distance` (`10â€“100%`), and `Shadow cascades` (`Auto / 0..4`).
- **Cockpit field of view setting (`F1 > GAME`, `fa03938`):** Live vertical cockpit FOV adjustment for both `01.04` and `02.11`, supporting **Absolute** (`35Â°â€“90Â°` vertical with 16:9 horizontal readout) and **Relative** (`-10Â°` to `+40Â°` offset from each car's native FOV) modes.
- **Garage save repair action (`F1 > System > Repair garage save`, #64, #73, #98, #105, `2d629ac`):** Repairs corrupted/incomplete `T_GARAGE` entries in `GT5.0` that triggered `ADHOC(nil object cannot be used as HObject.) global_status/Garage2.ad:75` crashes, with automatic timestamped backup before rewriting.
- **Automated PGO retrain & stale-profile guard (`751e62d`):** Added `scripts/pgo/retrain_pgo.py` and `release_gate.py` Gate 0 PGO stale-function check (`hash_mismatch` / hot-function guard).

### Changed

- **Main CPU walker 2D inline-transfer fast path (`GCM_WALK_2D_FAST`, `08186f8`):** Fast-paths NV3062/NV308A inline-transfer bursts (batched `memcpy` on coherent single-line writes, `GCM_WALK_2D_FAST=0` rollback), cutting `walker_active_ms` by `0.41â€“0.60 ms/frame` across 12/12 matched pairs (`+1.61%` Monza 01.04, `+2.18%` Eiger, `+4.29%` Monza 2.11).
- **W6 multi-core split with PPU CPU isolation (`GT5P_W6_SPLIT`, `18a7e2e`):** Bounded 2-lane `wid=6` execution with host-avoid PPU affinity (`GT5P_W6_SPLIT=0` rollback, `<=4`-CPU guard), improving FPS and race-clock ratio on 4/4 scenes (`+7.46%` Monza 01.04, `+2.84%` Rome, `+1.36%` Monza 2.11, `-33%` `>25 ms` frames on Monza 01.04).
- **Parallel background menu PSO warmup & SSE4.1 RT init (`RSX_WARMUP_BG_FAST`, `6ad358f`):** Cuts menu warmup from `~16â€“27 s` to `~1.5 s` (`6,359` recipes) and reduces Kyoto first-appearance cold-PSO `record_ms` max by `82%` (`54.07 -> 9.73 ms`, `>100 ms` frames `0.33 -> 0`).

### Fixed

- **2.11 update failure in GUI launcher (#103, `444431b`):** Accepts verified headless RPCS3 `0xC0000409` teardown when `installed=1` and fresh `RPCS3.log` confirms successful `BCUS98114` installation (`PT5_RPCS3_HEADLESS_TEARDOWN_FIX=0` rollback).
- **Blinding white HDR windshield raindrops in cockpit view (#111, `cc71cf6`):** Doubled `WB_SLOT` (`16384 -> 32768`) in `rsx_d3d12_backend.c` so `64x64` spherical environment map readbacks are no longer silently dropped under `RSX_HIGH_PRECISION=1`.
- **Washed-out dark maroon/chrome car reflections on wet tracks (#112, `75a4b74`):** Suppressed `SET_SHADER_PACKER` linear-to-sRGB write encode on float render targets (`F_W16Z16Y16X16`, `F_W32Z32Y32X32`, `F_X32`; `RSX_FLOAT_SRGB_WR=1` rollback).

## [0.3.8] - 2026-12-07

Recovers the `v0.3.7` RSX command-walker CPU regression (back to `v0.3.6` speed or better) and fixes Photo Mode display readback, capture scaling, and cold-cache tinting (#106).

### Fixed

- **RSX command-walker CPU regression (`d8c7e0b`):** Gated Step I (`g_s2b_stepi_on`) and replay-capture (`g_rsx_rcap_active`) hot-loop diagnostic hooks behind `#ifdef RSX_STEP_I_BUILD` / `#ifdef RSX_REPLAY_CAP_BUILD` (both default OFF in release builds) and rebuilt with fresh PGO profiles (`0` stale/hash-mismatch functions). Recovers the `v0.3.7` `rome_city` walker CPU regression (`+0.50 ms` shipped / `+1.15 ms` dev) back to `v0.3.6` speed or better while remaining bit-exact on Gates 1â€“3.
- **Photo Mode black and stretched captures (#106, `790c76b`):** Read back the rendered display buffer and preserve the photo viewport at lower render resolutions so saved photos (`1620x1080`) and thumbnails (`216x216`) are full-size and unstretched.
- **Photo Mode cold-shader-cache green/magenta tint (#106, `583f05b`):** Wait for the one-shot FP16 Photo Travel accumulation initializer draw via the bounded offscreen PSO wait even when the photo target exceeds the window, preventing stale VRAM NaNs in the red and blue channels on a cold shader cache.

### Known open items

- Photo camera shake matches native PS3 game behaviour.
- Reported capture streaks have not reproduced in testing (#106).

## [0.3.7] - 2026-12-07

RSX present/PSO/SRV fast-path improvements (Front A default ON), RecompLauncher save/disc/mod folder integration, and a one-command per-release acceptance gate.

### Known regression (accepted)

- **Rome (`rome_city`) walker CPU regression:** Clean `n=5` interleaved `v0.3.6` vs `0.3.7` re-test read `59.33 â†’ 57.64 FPS` (`-2.86%`, 95% CI `[-3.68%, -2.04%]`), caused by about `+1.15 ms/frame` walker CPU on `0.3.7` (also `~+1.0 ms` on `eiger_weather`, where FPS stayed flat at `59.58 â†’ 59.35`, `-0.37%`). Not thermal drift; root cause not yet bisected; accepted by Mathew for `0.3.7` and deferred to the next release. The single `333.6 ms` Eiger hitch (`walker_wait_main 322.85 ms` on frame `5610`) did not reproduce in the `n=5` re-test (`0` frames `>100 ms` on either arm).

### Added

- **RecompLauncher saves, disc identity, and mod folders** (`1523d7b`, `launcher/launcher.cpp`, `launcher/recomplauncher.json`, `launcher/storage.h`, `launcher/storage_link.h`, `launcher/mods.h`, `docs/recomplauncher.md`).
- **Per-release acceptance & regression gate** (`scripts/test/release_gate.py`, `docs/release-gate.md`, `config/release-gate-baseline.json`): enforces 60-frame offline replay digest (`0x97FC2E5D8F8F2BC4`), 600-frame per-frame backbuffer hash (`0x883481B649F0CC9D`), B0 8,000-op mid-race golden test at shipping defaults, and a 3-scene live performance suite (`monza_104`, `solo_tt_104`, `monza_211`).
- **Experimental W6-only host MFC fast path (`SPU_MFC_FAST`, default OFF):** committed behind opt-in flag `SPU_MFC_FAST=1` with per-op kill switches (`SPU_MFC_FAST_GET=0`, `_PUT=0`, `_TAG=0`) and 8,000-op mid-race golden test (`scripts/test/b0_mfc_golden.cpp`). Parked for re-test at 0.8.0 after failing the flip-ON CI and `walker_active p99.9` gates.

### Changed

- **Front A (`A1â€“A4`) enabled by default** (`fa0fe1e`): prepass PSO key fix (`RSX_PREPASS_KEYFIX=0` rollback), skip redundant prepass PSO creation (`RSX_PREPASS_NOPSO=0`), fast last-PSO lookup (`RSX_PSO_LAST_FAST=0`), content-based `fplk` env filtering (`RSX_FPLK_CONTENT=0`), and fast SRV binding (`RSX_SRV_FAST=0`). Verified bit-exact on offline replay digest and per-frame backbuffer hashes.

### Fixed

- **Offline replay benchmark 64-bit file loading** (`scripts/bench/rsx_replay_bench.cpp`): replaced 32-bit `fseek`/`ftell` with `_fseeki64`/`_ftelli64` and chunked reads so captures with `>2 GiB` `fifo.bin` (including the 600-frame Monza capture) load cleanly.

## [0.3.6] - 2026-12-05

Major 2.11 full-field race performance gains (audio/weather native parity, balanced `wid=4` render lanes, and frame-poll parking) plus RecompLauncher achievements support.

### Added

- **RecompLauncher achievements** (`src/gt5p_achievements.cpp`, `project-tourline-5.json`, `scripts/export_achievements_list.py`) and overlay hooks in `src/gt5p_present.cpp`.
- **2.11 frame-buffer poll park/wake** (`src/gt5p_syncwait.cpp`, `PS3_USLEEP_SYNCWAIT=0` rollback): parks GT5 2.11's `gFKsE` `usleep(100)` sync loop on a high-resolution timer and wakes on SPU row completion instead of busy-spinning a core.

### Changed

- **2.11 native audio and weather kernels** (`gt5p_native_mixer.c`, `gt5p_native_eq.c`, `gt5p_native_eiger.c`, `gt5p_rain_a220`) ported to `BCUS98114-v211`, cutting `spurs-jc` audio CPU load in full-field races.
- **Targeted SPURS lane pruning (`SPURS_LANE_PRUNE=2` default; `=1` old, `=0` off for all):** skips idle-streak pruning on the workload-flag receiver (`wid=4`), preventing 2.11's pre-append and `SPURS_FLAG_KICK_KEEP=2` follow-up kicks from locking lanes 1â€“3 out for 63 dispatches while keeping single-lane workloads (`wid=6`) pruned.
- **Monza 2.11 (Mercedes SLS AMG, `-Car 10`, 2â€“32 s):** `42.5 â†’ 52.2 FPS` (+22.8%), `p99 61.1 â†’ 30.5 ms` (-50%, `0` frames >50 ms), `wid=4` rebalanced from `61.0 / 15.8 / 16.8 / 15.1%` to `38.5 / 38.4 / 38.5 / 38.6%`, `gFKsE` CPU halved (`19.2 â†’ 9.2 ms/frame`).

## [0.3.5] - 2026-12-05

Faster full-field races on 2.11, lower CPU cost for indexed draws, and an optional variable-refresh presentation mode.

### Added

- **F1 > VIDEO > Variable refresh / allow tearing** enables the variable-refresh present path on a compatible display. It defaults off and requires a restart.

### Changed

- **2.11** now uses profile-guided optimization trained on High Speed Ring, Rome, Monza and the car list. It remains experimental.
- Indexed draw preparation decodes indices with SIMD and records vertex constants directly into the upload buffer. Both paths default on with more than four logical CPUs available to the process. Their older paths remain available through `RSX_IX_FAST=0` and `RSX_VCB_WB=0`.
- The opt-in `PS3_HOST_AVOID_PPU=1` placement now survives SPURS lane repinning.

### Monza benchmark

Packaged 0.3.4 versus 0.3.5 RC `775e252`, at 720p with stock settings, car-list index 37, and the first 30 wall seconds after the race clock started. Each target used four warm-ups and two measured runs per build in Aâ€“Bâ€“Bâ€“A order. Opponent fields varied between starts.

| Engine | FPS | Process CPU ms/frame | Race clock / wall |
| --- | ---: | ---: | ---: |
| 2.11 | 31.31 â†’ 36.62 (+17.0%) | 222.57 â†’ 189.33 (âˆ’14.9%) | 0.9988Ã— â†’ 0.9969Ã— |
| 01.04 | 56.91 â†’ 57.23 (+0.6%) | 109.09 â†’ 107.99 (âˆ’1.0%) | 0.9990Ã— â†’ 0.9990Ã— |

## [0.3.4] - 2026-11-30

Full-field race throughput and CPU efficiency (both 01.04 and 02.11), 30 fps frame cap, Low-end PC preset, and 4-thread CPU boot fix.

### Added
- **F1 > SYSTEM > Frame rate cap:** 60 or 30 fps (`performance.frame_cap`, `GT5P_FLIP_INTERVAL=2`), for an even 30 on PCs that cannot hold 60; races keep real time.
- **F1 > SYSTEM > Low-end PC** (`performance.low_end`, `GT5P_LOW_END=1`): fewer shader helper threads and the plain shadow filter; turning it on also lowers the picture settings once.
- **Diagnostics:** replay-stage profile (`RSX_REPLAYPROF=1`), a Monza full-field benchmark (`scripts/test/gt5boot.ps1 -Monza`) and PGO route, and `GT5P_CPU_MASK=<hex>` to run on fewer CPUs.

### Fixed
- **PCs with four CPU threads stopped at the opening movie:** guest thread priorities are no longer mapped there (`GT5P_FEW_CPUS=0` old). Such PCs also take a cheaper path for the SPU code's computed branches (`SPU_IB_DIRECT`; about +10% in a full-field race on four threads). Races there still run below real speed.

### Changed
- **Full-field races (both 01.04 and 02.11):**
  - The GPU starts copying a frame's geometry and constants while its draws are still being recorded (`RSX_FRAME_COPY_EARLY=0` old), and starts drawing the first half of the frame while the second is recorded (`RSX_REPLAY_SPLIT=0` old); Monza about +1.5 FPS, the wait for the GPU down from about 4 ms to 0.6 ms a frame.
  - SPU DMA setup writes are inlined (`SPU_WRCH_INLINE=0` old) and the scene command producer's hot blocking DMA helper and sparse 16-byte gather run natively (`GT5P_NATIVE_SCENE_DMA=0`, `GT5P_NATIVE_SCENE_GATHER=0` old; 01.04 `b0173BF00 0x23340`/`0x1105C` and 02.11 `b01599C80 0x238F0`/`0x11114`). On 01.04 fresh-PGO Monza (within-exe A/B): `48.90 -> 52.26 FPS` (+6.9%), late frames `39.4% -> 26.0%`, process CPU/frame `-3.6%`, scene SPU `-15.5%`.
- **Experimental, opt-in (off by default):** copy only the vertex constants a program reads (`RSX_VCB_RANGE=1`); car geometry batch (`GT5P_CAR_BATCH=1`), integer bulk fill (`GT5P_NATIVE_FILL=1`), car skinning (`GT5P_NATIVE_SKIN=1`), PPU native memmove (`GT5P_PPU_MEMMOVE=1`), and car-kernel IRQ service/defer (`GT5P_NATIVE_IRQ_SERVICE=1`, `GT5P_NATIVE_IRQ_DEFER=1`).
- **Thread placement** keeps to the CPUs the process may use (`PS3_CORES_PROCESS_MASK=0` old); no change when the whole PC is allowed.

## [0.3.3] - 2026-11-28

Full-field race smoothness, smarter race shader packs, 2.11 save and menu fixes, and display scaling.

### Added
- **F1 > GAME > Player name:** type the PS3 user name shown on GT Life (`game.player_name`, 1-16 characters).
- **Race sessions and the race set:** each race records the pipelines it actually draws (`RSX_RACE_SESSIONS=0` off); the loading screen prepares and packs a race set built from those sessions instead of the whole learned index (`RSX_RACE_SET=0` old), with room reserved for it (`RSX_RACE_SET_RESERVE=0` old).
- **Heap usage in debug reports** (`GT5P_HEAP_REPORT=0` leaves it out; `GT5P_HEAP_LOG` logs it).

### Fixed
- **2.11 saves over 2 MiB would not load (#94, #95, #99):** 2.11 splits a large save into `GT5.0`, `GT5.1`, ...; the runtime now gives the game its save file list where 2.11 looks for the later parts (`PS3_SAVEDATA_LIST_IN_BUF=0` old), so the whole save loads instead of stopping with "read error" / "cannot convert Bool to STType". A save also removes old parts it did not write, only after it succeeds (`PS3_SAVEDATA_RECREATE=0` old).
- **2.11 "PC Settings" hint stayed up after leaving Options (#79):** it now clears on return to GT Mode, as on 01.04.
- **Blurry or wrongly sized picture with Windows display scaling (#97):** `gt5.exe` is per-monitor DPI aware and renders real pixels at any scale (`GT5P_DPI_AWARE=0` old).
- **Full-field race slowdowns:** the FIFO walker no longer waits for the replay on guest copies (`RSX_COPY_SNAP_REPLAY=0` old; Monza 41.9 -> 46.6 FPS), headlamp-glass scene snapshots are shared per texture-cache invalidate (`RSX_SELF_EPOCH=0`, `RSX_SELF_READ_ONLY=0`, `RSX_SELF_RESOLVE=0` old), and frame generation pauses when the display cannot show it at 60 FPS (`RSX_FG_REFRESH_GUARD=0` old; DLAA + FG 2x 46.2 -> 58.7-59.3 FPS in the reported scene).

### Changed
- **Race pack:** matched member by member, so a few new pipelines no longer rebuild the whole pack (`RSX_RACE_PACK_REFRESH_PCT`, default 10); recipes for other settings are kept (`RSX_RACE_PACK_DESC_STALE=1` old); written to disk as it is built (`RSX_RACE_PACK_STREAM=0` old); unfinished pack files are cleaned up (`RSX_RACE_PACK_TMP_CLEAN=0` keeps them).

## [0.3.2] - 2026-11-26

### Added
- **Right stick as D-Pad (#90)** for in-race RA functions (`[input] right_stick_dpad` / `PAD_RS_DPAD`: Off / In race / Always, default Off), and a **speed toggle** button and key to cycle 1x/2x/3x game speed (`speed_hotkey_pad` / `GT5P_SPEED_PAD`, `speed_hotkey_key` / `GT5P_SPEED_KEY`, default F2), all in **F1 > CONTROLLERS**.

### Fixed
- **Ford GT40 Mk.IV inverted in the main view on 0.3.1 (#92):** the mirror-only cull bit is set only for explicit clockwise mirror passes, keeping #86 fixed.
- **Harsh/banded reflections on Standard and dealership cars (#93):** static cube maps upload their full mip chain (`RSX_TEX_CUBE_MIPS=0` old), with the correct DXT3/DXT5 face stride.
- **Stale textures under write-watch tracking (#89):** a held texture whose pages were written is verified in full before it is kept (`RSX_TEX_WW_DENSE_DIRTY=0` old).
- **2.11 package install "Log file open failed" (#91):** the headless RPCS3 log folder is created first, and install failures are logged.

## [0.3.1] - 2026-11-25

### Changed
- **Shader interpreter overhaul:** a dynamic 16-sampler table (`RSX_SHADER_INTERP_DYN_SAMP=0` old) and parallel background variant compiles and pipeline builds (`RSX_SHADER_INTERP_BG_WORKERS`, `RSX_SHADER_INTERP_PSO_WORKERS`, default 2): cold variant compiles 3x faster and cold-cache pop-in down 97%. Border-addressed textures in the interpreter (`RSX_SHADER_INTERP_BORDER=0` old) and faster vertex interpretation and replay.
- **DLSS Frame Generation:** hudless colour and the real camera projection are passed to DLSS-G (`RSX_FG_HUDLESS=0`, `RSX_FG_REAL_PROJ=0` old); per-object motion vectors are un-jittered (`RSX_MV_OBJ_UNJIT=0` old).

### Fixed
- **11 s freeze after changing F1 settings (#85):** unmapped jumps in SPU display lists are retried for up to 50 ms before resyncing (`GCM_BAD_BRANCH_RETRY_MS=0` old).
- **Rear-view mirror white/chrome streaks on two-sided cars (#86)** (`RSX_CULL_FRONT_FACE_ALWAYS=0` old).
- **2.11 boot crash `read error at 2044938` in GlobalStatus.ad (#87):** a missing guest catch site is registered.
- **Missing body panels in car thumbnails (#88):** offscreen pipeline waits have a per-draw and a per-frame budget (`RSX_PSO_WAIT_OFFSCREEN_MS`, `RSX_PSO_WAIT_OFFSCREEN_FRAME_MS`).
- **Stutter with DLSS Quality in the car select and 3D menus:** DLSS-scaled scene targets no longer take the small-offscreen pipeline wait.
- **Post-race replay cars drawn over walls:** depth survives depth-less full-screen passes (`RSX_DEPTH_KEEP_ZETA=0` old).
- **01.04 "PC settings" hint stuck after leaving Options to GT Life.**

## [0.3.0] - 2026-11-25

NVIDIA DLSS / DLAA & Frame Generation release, plus a cleaner compact F1 settings UI, a dedicated **PATCHES** tab with Accurate Throttle Linearity, Arcade menu text fix (#83), and upstream `ps3recomp` v0.19/v0.20 runtime ports.

### Added
- **NVIDIA DLSS Super Resolution & DLAA (`F1 > VIDEO`):** Optional dynamic plug-in (`pt5_upscale_dlss.dll` + NVIDIA `nvngx_dlss.dll`, Preset K) supporting **DLAA (native)**, **DLSS Quality**, **Balanced**, **Performance**, and **Ultra Perf** on NVIDIA RTX GPUs, with live F1 switching, native-resolution HUD/UI compositing, pre-tonemap linear HDR/AutoExposure, and clean fallback to MSAA when absent (`RSX_AA`).
- **NVIDIA DLSS Frame Generation (`F1 > VIDEO`):** Direct-NGX Frame Generation (**Off / 2x / 3x / 4x**) on NVIDIA RTX 40/50 GPUs with HAGS (`nvngx_dlssg.dll`), live F1 toggle (`RSX_FG`), triple-buffered swapchain, real clip-space camera motion matrices + jitter, and effective FG FPS readout in the **F3** profiler (`e.g. 60.0 fps (120.0 FG 2x)`).
- **Dedicated `F1 > PATCHES` tab & Accurate Throttle Linearity:** Moved RPCS3 game patches (**Looser chase camera**, **Chase cam damper**, **Chase cam max angle**, **Unlock FPS**) into a new **PATCHES** tab and added **Accurate throttle linearity** (1:1 throttle response for both **01.04** and **02.11**, off by default, applies live; `GT5_PATCH_ACCURATE_THROTTLE_LINEARITY`).
- **DLSS release packaging:** `scripts/release/clean_build.py` and `scripts/release/package_player.py` bundle `pt5_upscale_dlss.dll`, verified `rel/` `nvngx_dlss.dll` / `nvngx_dlssg.dll`, and NVIDIA license/notice files when the DLSS SDK is present (`--no-dlss` opts out).

### Fixed
- **Arcade menu / 2D vector font garbled text (#83):** Disabled D3D12 `DepthClipEnable` for draws with `depth_test_enable == 0` so 2D UI / vector font stencil passes render cleanly while keeping `DepthClipEnable = TRUE` for all 3D depth-tested geometry (#76).
- **F1 in-race pause reliability:** Extended the injected Start pulse from `150 ms` to `250 ms` so opening F1 during a race reliably triggers GT5's pause menu.

### Changed
- **Compact F1 PC Settings UI:** Slightly reduced UI scale and widened the settings panel so all tabs and busy pages fit comfortably without crowding or overlapping rows, while preserving GT5's native styling.
- **Upstream `ps3recomp` v0.19.0/v0.20.0 runtime ports:** Fair FIFO `lwmutex` handoff, slotted-VS FP PSOs surviving `vp_gen` bumps, `rsx_gpu_wait_alive()` GPU wait handling, SSSE3 `SPU_LS_VEC` quadword LS load/store (`-DSPU_LS_VEC=0` rollback), Windows host-boot QPC timebase, and positional Nintendo face buttons.

## [0.2.1] - 2026-11-24

Bug-fix, wheel-compatibility, game-patch, and RSX/SPU performance release.

### Added
- **RPCS3 game-patch support & live Looser Chase Camera (#77):**
  - Added `ppu_lifter.py --insn-patches` runtime-guarded instruction patching (zero overhead when off; default vanilla) and `scripts/rpcs3_patches.py` `patch.yml` converter.
  - Added live **Looser chase camera**, **Chase cam damper** (`30..300`, default `90`), and **Chase cam max angle** (`15..80`, default `35`) controls in **F1 > GAME** (and `[game]` in `gt5p_settings.toml` / `GT5_PATCH_LOOSER_CHASE_CAMERA`) for both **01.04** and **02.11**.
- **Live Unlock FPS toggle for GT5 2.11 (#53):** Exposed the `BCUS98114-v211` RPCS3 `Unlock FPS` patch in **F1 > GAME** (`unlock_fps` / `GT5_PATCH_UNLOCK_FPS`, off by default).

### Fixed
- **Cockpit / close-camera near-plane clipping (#76):** Enabled D3D12 `DepthClipEnable` for guest pipelines (honoring RSX `NV4097_SET_ZMIN_MAX_CONTROL` `0x1D78`, default near/far clipping ON; `RSX_DEPTH_CLIP=0` restores the old clamped behaviour). Previously `DepthClipEnable` was zero-initialized to `FALSE`, causing geometry behind the cockpit camera to depth-clamp to `z = 0.0` and draw over the interior.
- **Long-session PPU TLS exhaustion (#74):** Recycled exited threads' TLS blocks via a free list (`ppu_tls_free_block`, rollback `PS3_TLS_REUSE=0`) so long sessions with thread churn no longer fill the 248-slot TLS window and fall back to sharing the main thread's TLS block.
- **Long-session pipeline cache overflow (#70):** Raised the resident guest pipeline cache from `8192` to `32768` entries (`FPI_N` `65536`, orphan buffer `2048`) so long dealership/garage sessions no longer flush the entire pipeline cache mid-session.
- **Moza R3 wheel & USB sequential shifter support (#80):** Expanded wheel capture/mapping from 32 to **256 buttons** (`1..128` primary wheel, `129..256` up to 4 auxiliary USB DirectInput shifters/handbrakes/button boxes), gated POV hat decoding on `s_has_hat` so button-based wheel D-pads work, and added **D-Pad Up / Down / Left / Right** rows to **F1 > WHEEL MAP**.
- **GT5 2.11 "PC Settings" hint stuck after leaving Options (#79):** Added `options_word` (`GT5P_OPTIONS_WORD=0x017E0D1C=1`) so the Options hint clears when returning to GT Mode as well as the Top Menu (without affecting F1 race pause).

### Changed / Performance
- **Windows `GetWriteWatch` 256 KB sub-block texture tracking (`RSX_TEX_WRITE_WATCH=0` rollback):** Skips per-frame checksums on static textures â€” Rome texture checksums `-90%`, `present-replay` CPU `50.3% -> 44.0%` core (`-12.6%`); Car List checksums `-78%`, p99 `23.5 -> 22.5 ms`.
- **FIFO multi-header state burst (`GCM_FIFO_BURST=0` rollback) & 4-lane `tex_dense_sum`:** Cuts Rome `present` FIFO walker CPU `55.3% -> 52.0%` core (`-0.50 ms/frame`).
- **Additional runtime fast paths:** SSE2 `spu_shlqbii`/`spu_rotqbii` (`-DSPU_QBI_SCALAR` rollback), O(1) SPU stack-reset hint, row-gathered NV3089 blit (`GCM_FAST_BLIT=0` rollback), and `PSO_WARM_MAX` `8192 -> 16384` with `RSX_PSO_RESERVE=4096` for live draws.

## [0.2.0] - 2026-11-24

Two headline additions: **steering wheel support with force feedback** and a major **near-locked 60 FPS & cold-cache performance overhaul**.

### Added
- **Steering wheels with force feedback (verified on Logitech G29).** GT5
  has its own Logitech wheel driver; the port now shows it a Logitech G27
  whatever wheel is plugged in (Logitech, Thrustmaster, Fanatec and others
  through DirectInput), with the game's own force feedback. **F1 > WHEEL**
  sets wheel presets (`Auto`, `G29/G923 PS`, `G920/G923 Xbox`, `G25/G27/DFGT`,
  `Thrustmaster`, `Custom`), rotation, force strength and direction, centring
  and damping, minimum force, and pausing forces while F1 is open or the game
  is in the background. **F1 > WHEEL MAP** binds axes, pedals (with inversion),
  and wheel buttons interactively with live telemetry and G HUB / PS4-mode
  diagnostics. `PS3_WHEEL=off` turns it off. Adapted from gt5-recomp (MIT).
  See docs/wheels.md.

### Changed / Performance
- **Native SPU geometry & weather stages (`b0196FF40` / 2.11 `b017BD780`, `b016B5B00`, `b01697100`):**
  - 8-wide AVX2 vertex transforms (`0xAD30`, `GT5P_NATIVE_VTX=0`; `0xF970`, `GT5P_NATIVE_F970=0`), SSSE3 big-endian triangle-strip index decompressor (`0xA3C0` / `0xA408`, `GT5P_NATIVE_A3C0=0`), and single-pass SSE4.1/FMA RSX `CMP` normal/tangent packer (`0xC440` / `0xC5E0`, `GT5P_NATIVE_C440=0`) â€” all active on both 01.04 and 2.11 across every track, Car List, Garage, and Replay.
  - Native weather volume culling (`b016B5B00` `0xA220`, `GT5P_NATIVE_RAIN_VOL=0`) and tightened scalar-LUT Eiger rain grid pass (`b01697100` `0x8298`).
- **RSX replay fast paths & D3D12 state-diffing:** 4-way O(1) texture cache hit (`RSX_TEX_FAST_HIT=0`), D3D12 draw-loop state-diffing (`RSX_D3D_STATE_DIFF=0`), range-guarded offscreen RT lookup, and unset-unit `s_srvc` fast path cut `present-replay` CPU by ~16% on dense city tracks like Rome.
- **Cold-cache shader/pipeline stutter reduction:** `RSX_SHADER_WORKER_AFFINITY` now defaults on (`=0` off), `RSX_PSO_WAIT_CV` (`=0` old `Sleep(1)`) wakes offscreen PSO waits immediately, and `RSX_SHADER_WORKERS_RACE=2` (`=0` unlimited) caps concurrent DXC compiles during live races. Cold HSR `>100 ms` hitches dropped `19 -> 7` (-63%) and max hitch dropped `282.6 -> 171.3 ms` (-39%).
- **Measured results (01.04, 4-route PGO):** High Speed Ring **59.8 FPS** (`0.5%` late), Car List **59.4 FPS** (`1.8%` late), Eiger heavy rain **58.8 FPS** (`4.3%` late), Rome **58.4 FPS** (`5.1%` late).

## [0.1.15] - 2026-11-21

Fixes cars whose paint and lighting depend on which side of a surface is drawn,
such as the Ford Mark IV Race Car '67 (#30).

### Fixed
- The Ford Mark IV Race Car '67 showed white in the dealership list and a dull
  maroon close up instead of its bright red, with odd lighting on its body and
  glass (#30). The renderer gave shaders 0 for "is this the front or back of
  the surface", and that car's paint shader multiplies its surface direction
  by it, which wiped out its lighting, paint colour and reflections. Any other
  car or object that uses the same input is fixed too, on 01.04 and 2.11.
  `RSX_FP_FACING=0` restores the old behaviour.

## [0.1.14] - 2026-11-21

Fixes the garage car pictures and adds a setting for your name in the game.

### Added
- Your name in the game: set `player_name` under `[game]` in
  gt5p_settings.toml (up to 16 letters, digits, spaces or . - _ '); empty
  keeps "User" (#60). `PS3_USER_NAME` does the same.
- A game script error now logs where in the game's scripts it happened (the
  script files and lines), so a report of an "exited with code 1" quit names
  the script that failed (#55-#58, #64).

### Fixed
- Car pictures in the garage ("Create Thumbnail" and "Create Thumbnails for
  All Cars") came out as the same noise for every car (#62). Three renderer
  faults: copies of the rendered picture into memory were only read back from
  the GPU up to 64x64 pixels, they arrived a frame after the game read them,
  and a render surface that grew threw away what was drawn in it. Pictures
  made by earlier versions stay noisy until made again. Switches:
  `RSX_BLIT_READBACK_LARGE=0`, `RSX_BLIT_READBACK_SYNC=0`, `RSX_RT_GROW_KEEP=0`,
  `RSX_SUBVP_RT_FIRST=0` restore the old behaviour.
- 2.11: a game script error that the game's own scripts catch no longer ends
  the game; the error now reaches the game's handler as on a console
  (`GT5P_GUEST_EH=0` restores the old exit). Errors no script catches still
  end the game, as they would on a console.

### Known issues
- #64: a save whose garage holds a car the game cannot load (shown with a
  yellow "!") quits on any action on that car, as on a console. Remove that
  car; a new one from the dealership works.

## [0.1.13] - 2026-11-20

Names the game script error behind the sudden "exited with code 1" quits
(#55-#58), so the next report says which script failed.

### Added
- When a game script error makes the game quit (exit code 1 with no other
  message; #55, #56, #57), the log and the crash report now name the error,
  for example `[script-error] FatalError m_adhoc.cpp:864: nil object cannot
  be used as ...`, and the report's title says it stopped on a script error.
  `GT5P_SCRIPT_ERROR_LOG=0` turns the log line off.

### Fixed
- Two problem reports made within the same second no longer overwrite each
  other.

## [0.1.12] - 2026-11-20

Fixes the 2.11 picture freezes on car screens, crackling 2.11 race sound and
the streaks that car damage drew over whole panels.

### Fixed
- Textures that changed in place could keep showing their old picture: the
  renderer only sampled a texture's bytes to notice changes. In a race this
  caught the car damage map and the cars' small lighting maps. Each frame now
  re-checks part of the held textures in full and re-uploads any that changed,
  at no measurable cost (High Speed Ring 59.6-59.9 FPS against 59.7-59.8).
  `RSX_TEX_CSUM_ROLL=0` restores the old check.
- Frames that use more than 1024 textures, seen around race starts and in
  B-Spec, left thousands of texture binds empty. The likely cause of the
  track map disappearing for the rest of a race until a restart (#49, #52);
  not yet confirmed in game. The table now has 2048 slots, filled past 1024
  only when a frame needs them. `RSX_TEX_SLOTS=1024` restores the old size.
- Car damage drawn as long streaks over whole panels after any contact
  (#42, #47; the striped paint seen on dark cars). Each impact scratches the
  car's damage map with a scratch texture that should end at its edges; the
  renderer stretched its edge pixels across the panel instead, and every hit
  added more. The marks now stay where the car was hit, as on RPCS3.
  `RSX_TEX_BORDER_ADDR=0` restores the old behaviour.
- 2.11: the picture stopping while the game keeps running, on screens that
  show a car (dealership, garage, tuning shop, settings, B-Spec; #28, #36,
  #38, #39, #47, #51). A restart signal the game sends its car-rendering jobs
  was dropped when it arrived while the previous batch was finishing; the
  new jobs then never ran and the game waited for them for ever. Reproduced
  on the Arcade car list (both test runs froze, after 8 minutes and 3 minutes
  of browsing); no freeze in 34 minutes with the fix.
  `SPURS_FLAG_KICK_KEEP=0` restores the old behaviour.
- 2.11: crackling, cutting-out sound in races. A check that keeps 2.11's
  audio EQ from producing invalid samples ran in all five audio stages instead
  of only the EQ, doubling the sound work: 480-510 underruns and 40-50%
  silent blocks in a race, now 1 underrun and none silent.
- Freeze reports now record the last 256 job-system events for the car
  rendering work (`SPURS_KEVLOG=-1` turns this off).

## [0.1.11] - 2026-11-18

Fixes the crashes and hangs that came after playing for a while (buying a
car, B-Spec races, loading), adds a game speed key for long races, and clears
the antivirus false positive.

### Added
- **Game speed: F2 cycles 1x, 2x and 3x** (issue #13), for long B-Spec
  races. It raises the vblank rate the game paces itself by, like RPCS3's
  vblank setting; a "Speed 2x"/"3x" badge shows at the top right while it is
  above 1x. The real gain depends on how fast your PC renders: a 2.11 race at
  about 42 FPS ran 1.67x at 2x. `GT5P_GAME_SPEED=0` turns the key off.

### Fixed
- Crashes and hangs after playing for a while, on 01.04 and 2.11: aborts and
  stack overflows after buying a car (#41, #43), a menu that stopped
  responding after a B-Spec race (#45), a B-Spec race that never finished
  (#44), and the earlier loading hangs (#34, #37). After a few menu and race
  loads, the runtime ran out of room to track the game's wait objects, and
  waits began returning before the work they waited for was done. The tables
  now free entries the game no longer uses.
- Slow launcher starts after the game added files to its installed data:
  the check that links installed files to your disc now considers only files
  written since its last pass, instead of opening all ~16,700 again (67 s on a
  cold disk). A new file that is not on the disc still makes it read
  GT.VOL once. `PT5_VOLMAP_ALL=1` restores the old behaviour.
- Problem reports from GT5 2.11 included 01.04's setup.ini (#28).
- Antivirus false positive: Bitdefender and engines that use it (ALYac,
  Arcabit, Emsisoft, GData, VIPRE, eScan) flagged `gt5.exe` as
  `Gen:Variant.Lazy` in every release since 0.1.4. The profile-guided build
  had moved the start of the program's code; it now keeps the same layout as
  0.1.3, which scanned clean. Same speed. Releases are now scanned on
  VirusTotal before they are published.

### Known issues
- 2.11: the picture can stop while the game keeps running (#28, #36, #38,
  #47). The 0.1.10 debug data narrowed it down to a render job that is never
  restarted; not fixed yet.
- 2.11: some cars show a corrupted, noisy body texture in the car lists
  (#42, #47).
- 2.11 is still experimental. Use 01.04 for the most reliable experience.

## [0.1.10] - 2026-11-17

A game copy check, a startup status window, and fixes for a 2.11 main-menu
hang and a long-session slowdown.

**Your first start of 0.1.10 reads your game disc once** (about 20 GB) to
check it: seconds on an SSD, a few minutes on a hard drive. A progress window
shows it and can be cancelled; later starts skip it.

### Added
- **Startup status window.** If the game window has not appeared 1.5 s after
  you press Play, a small window shows what the launcher is doing (checking
  files, starting the game, waiting for its window) with a moving bar and
  the time so far, and closes as soon as the game window opens. The first
  start after an update was reported to show nothing for about a minute; the
  cause was not reproduced here (antivirus checks of the new files are
  suspected). Every start now writes each step's time to
  `logs/launcher-start.txt`, which problem reports include, so a slow start
  shows where the time went. `PT5_START_STATUS=0` hides the window.
- **Game copy check.** Setup now compares your disc folder with the retail
  GT5 disc (BCUS98114, disc version 02.00): every file the game reads
  (GT.VOL and the MOVIE videos) must be present, the right size and
  byte-identical. Each file is read once (about 20 GB, measured at about 20 s
  here; a hard drive takes a few minutes) and only checked again if it
  changes. A damaged or incomplete copy stops setup with the list of bad files.
  Files extracted from an encrypted disc image (the right sizes, the wrong
  contents: issues #15 and #35, a black screen then exit) are found within a
  second from samples of each file, with advice to use a decrypted image.
  Existing installs are checked once at the next start; a copy with problems
  shows a warning with Play anyway or Quit. "Verify game files.cmd" (or
  `tourline5.exe --verify-disc`) reads every file again. RecompLauncher's
  preparation runs the same check, and its Quit exit code shows a message
  there. Problem reports and the F8 debug export now say whether the copy was
  verified and which mods are active. `PT5_DISC_CHECK=0` turns the check off.

### Fixed
- **GT5 2.11: stuck on the GT logo while loading the main menu** (issue #37).
  A loader thread waited forever on a lock in a request that had already
  finished. Lock ownership is now kept by the port itself
  (`PS3_LWM_HOST_STATE=0` restores the old behaviour).
- **Slowdown in long sessions** (issue #37). After about half an hour a debug
  log reopened and wrote every SPU transfer to the log (14.8 GB in one
  player's session). Log limits now stop counting at their cap.

### Known issues
- GT5 2.11: the picture can stop while the game keeps running, seen on the
  garage reward screen and in a B-Spec race (issues #36 and #38). Not fixed
  yet. The F8 debug export now records what the game was waiting for; if it
  happens to you, please attach one.
- GT5 2.11 may still have other issues, including race audio stutter. Use
  01.04 for the most reliable experience.

## [0.1.9] - 2026-11-16

### Added
- **Carry your 01.04 progress into GT5 2.11.** The first time 2.11 starts
  without a save of its own, the launcher offers to copy your 01.04 save into
  it. Your 01.04 save is only read, and from then on the two versions
  progress separately. To copy it later, run "Copy 01.04 save to 2.11.cmd"
  (or `tourline5.exe --copy-104-save`); 2.11's current save is moved to the
  backups folder first. `PT5_SAVE_COPY=0` never offers it. Do not copy a
  2.11 save back to 01.04.
- **Surround sound** (issue #21). GT5 mixes 5.1, which the port used to fold
  down to stereo. F1 > AUDIO > Sound output (or RecompLauncher's Sound
  Output, `audio.output`) now offers Stereo (the default), 5.1, 7.1 and Auto
  (follows the Windows speaker setup). 7.1 adds silent side speakers: GT5
  writes none. A device that cannot play the layout falls back to stereo.
  Restart to apply. `AUDIO_OUTPUT_CHANNELS=2|6|8|auto`.
- **GT5 2.11: 21:9 ultrawide.** Aspect ratio 21:9 now works on 2.11 as on
  01.04: a wider view in races, menus centred. Checked at 1080p
  (2560x1080), 1440p (3440x1440) and 4K (5120x2160), and 1440p at 16:9, in
  the car list, a race and GT Life.
- **GT5 2.11: the remaining 01.04 PC features.** F1 in a race pauses it,
  Skip opening movie works, and Options shows the "PC settings" tag (Select
  opens the page). Controller-style button prompts already worked on 2.11
  (the game's button art is unchanged); now checked.
- **Mods, starting with GT5 Master Mod (2.11).** F1 > Game > Mods (or
  `tourline5.exe --mods`) installs a mod from its ZIP file and removes
  installed ones; F1 > Game > Mod picks which loads (Off, a mod, or a mod
  with one of its add-ons, such as Master Mod's debug camera), then Restart.
  Mods are read over your installed game data, which is never changed, so
  Off is always the unmodded game. Only the mod's game data is kept from the
  ZIP. A mod made for another version or region is refused. Turning a mod
  on copies your save to the backups folder first. Each game version has its
  own mods. Checked with Master Mod 2.0.0a (US): its menu banner, the Select
  debug menu and an Arcade race. `PT5_MODS=0` turns mod support off.

### Changed
- **F1 settings: every page is named on the bar under the title** (Video,
  Shaders, Input, Controls, Feedback, Keyboard, Game, Audio, Performance,
  Debug), the current one highlighted, so you can see where L1/R1 go. Click a
  name to jump to that page. `GT5P_SETTINGS_TABS=0` shows only the current
  page's name, as before.

### Fixed
- **Starting the game sometimes showed nothing for 20 s or more.** Before
  each start the launcher checks whether the game has installed new data (to
  shrink it, as the virtual install does), and it opened all ~16,700 installed
  files to do so: 67 s when Windows had not read them recently, 1.3 s when it
  had. It now reads only the folder listing (0.05 s). It also checked the
  same engine files several times per start (about 1.4 GB read); each is now
  read once. `PT5_VOLMAP_SIG=1` and `PT5_HASH_MEMO=0` restore the old checks.
- **Crash while finishing an early startup exit** (issue #23). The engine
  keeps guest memory mapped until process termination, so background rendering
  cannot read it after it has been released. This fixes the shutdown crash;
  the reason the affected startup exits early is still under investigation.
- **Black headlights on the Ferrari California and other cars.** Glass
  materials now read a current copy of the scene and use the game's pixel
  coordinate origin, so the bulbs remain visible through their covers.
- **21:9: GT Mode's "Information" messages are no longer cut off mid-line**
  (the first My Home and Dealerships messages, and other text boxes that
  clip their text). GT5 placed the text's clip edge for a 16:9 screen, a
  quarter of the screen too far left. `GT5P_UI_MASK_FIX=0` restores it.
  Applies to both 01.04 and 2.11.

### Known issues
- GT5 2.11 may still have issues, including race audio stutter. A packaged
  High Speed Ring sample had hundreds of audio underruns and silent
  stretches; the 01.04 sample had 2 underruns and none silent. Use 01.04
  for the most reliable experience.

## [0.1.8] - 2026-11-16

Fixes for the Windows 10 graphics error, 01.04 race sound and a shutdown
hang. GT5 2.11 is still experimental (may have issues; GT5 master mod support
is still to come).

### Fixed
- **Windows 10: the game no longer stops with a graphics error when a race
  loads or in the dealership** (issues #16, #18, #19; "frame command list
  Close hr=0x80070057"). A 1x1 cube texture's faces were staged 256 bytes
  apart, but texture copies must start on 512-byte boundaries. Windows 11's
  graphics runtime accepted the copy; Windows 10's rejected the frame. Each
  face now starts on a 512-byte boundary (`RSX_TEX_CUBE_ALIGN=0`: as before).
- **Race sound no longer stutters** (01.04, since 0.1.6). The arithmetic
  added for 2.11's race audio made 01.04's audio jobs about 75% slower, so
  the sound fell behind in races: about 17 dropouts a second and a third of
  the audio blocks silent. 01.04 builds without it again (0.1.5's audio
  speed); 2.11 keeps it (`audio_extended_range` in `config/targets.json`).
- **A hang when the game shuts a worker down** (issues #12, #15). Destroying
  an event queue now wakes the threads waiting on it, as on the console, so
  the game's join of that worker returns. Why the game was shutting down at
  that point in those reports is still unknown.

### Added
- `RSX_CMD_CHECK=1` (diagnostic): logs graphics commands that an older
  Windows graphics runtime rejects (copy alignment and bounds, viewports,
  barriers, root bindings). See `docs/renderer-errors.md`.

### Known issues
- GT5 2.11: race sound still stutters. 2.11 keeps the arithmetic that stops
  its race audio going silent, and that makes its sound fall behind in
  races. 01.04 is not affected.
- The Windows 10 fix was confirmed against a reporter's log, not yet on a
  Windows 10 PC.

## [0.1.7] - 2026-11-16

Fixes a crash in the F1 settings page. Otherwise the same as 0.1.6,
including the experimental GT5 2.11 engine (may have issues; GT5 master mod
support is still to come).

### Fixed
- **The game no longer crashes when you open the DEBUG page of the F1
  settings** (issue #17). Pages wrap round, so pressing L1 (Q, Page Up) on
  the first page, or R1 (W, Page Down) to the last one, reached DEBUG and
  closed the game with an access violation. This was a 0.1.6 regression.

## [0.1.6] - 2026-11-16

**Experimental GT5 2.11 support**, a much smaller first-boot install, and
clearer handling of graphics failures. The player ZIP contains no game files;
you need your own extracted BCUS98114 disc (the folder containing
`PS3_GAME`).

### Highlights
- **GT5 2.11 (experimental, may have issues).** The ZIP now carries a second
  engine for the 2.11 update next to 01.04. It is optional: 01.04 stays the
  default and the recommended version. See "GT5 2.11" below.
- **The first-boot install takes about 240 MB instead of 6.5 GB**, and is
  faster. Existing installs are shrunk the same way, once.
- **Graphics failures now stop cleanly** with a message, and the launcher
  can save a problem report and restart the game.

### GT5 2.11 (experimental)
- **This is an early, experimental engine and may have issues.** It boots,
  reaches the menus and runs Arcade races at 60 FPS at High Speed Ring, but
  it has had far less testing than 01.04. Please report problems.
- **Not on 2.11 yet:** F1 race pause, ultrawide, controller-style button
  prompts, Skip opening movie and the Options "PC settings" tag. These need
  measurements for the 2.11 executable and will follow.
- **Master mod support is coming.** 2.11 is the base the GT5 master mod
  builds on; mod support is planned for a later release and is not included
  yet.
- **Setup:** in RecompLauncher add a folder with all 21 official update
  packages (01.05 through 02.11), or import an existing complete 2.11
  installation. Nothing is downloaded. In game, F1 > Game > Set up 2.11
  starts setup, and Game version + Restart switches between 01.04 and 2.11.
  Each version keeps its own game data, saves and shaders; PC settings are
  shared. Other updates (including 2.17) are refused. See
  `docs/setup-v211.md`.
- Fixed during bring-up: silent race audio (non-finite samples), a race
  freeze after about 90 s (guest threads shared one TLS block), a menu
  stall, and a slow Arcade car list (15 -> 32-35 FPS).

### Added
- **The first-boot install takes about 240 MB instead of 6.5 GB.** Files the
  game copies unchanged from the disc's `GT.VOL` are stored as small links
  to the disc, written while the game's own install runs. All installed files
  read back byte for byte as before. The install is also faster: 295-342 s
  instead of 427 s in tests. `PS3_FS_VOLMAP_INSTALL=0` stores full copies.
- **No install prompt.** A first boot answers the game's "Data Installation
  Recommendation" with its default, Yes, and closes "Installation complete".
  `GT5P_AUTO_INSTALL=0` leaves both to the player.
- **Existing installs shrink too.** Before play, the launcher converts an
  install's verified copies of `GT.VOL` into links, once. This applies to
  installs imported from RPCS3 and installs made by earlier versions.
  `PT5_VOLMAP=0` turns it off.
- **Graphics failure handling.** A failed frame submission, failed Present
  or lost graphics device now stops the game with a clear message instead of
  a frozen picture, and logs what failed. From the launcher you can save a
  problem report, open a pre-filled GitHub issue, or save the report and
  restart. Nothing is sent automatically.
- Modern control options connect to GT5's own button assignments.

### Changed
- Created guest threads get their own thread-local storage from the game's
  template (`PS3_TLS_FROM_CRT=0` restores the shared block). This was the
  2.11 race freeze; 01.04 uses the same runtime and was re-checked (High
  Speed Ring, rainy Eiger, car list, boots).
- SPU lanes can rejoin a running render pass (`SPURS_LANE_JOIN=0` off).

### Known issues
- GT5 2.11: see above. A rare startup stall after the install check (the
  boot movie never finishing) was seen 4 times in 76 early boots and not in
  95 boots of this build; its cause is unknown.
- Small white specks on some car edges, faint on 01.04 and stronger on 2.11.
- The launcher's conversion of an existing install has not yet been run on
  real player storage. The same method, run by `scripts/volmap.py`, has
  been run on real data, and a race played on the converted data.
- To undo the links, use `scripts/volmap.py restore`. The launcher has no
  option for this yet.
- Course Maker at 21:9: the map is misplaced and right-hand labels are
  clipped.

## [0.1.5] - 2026-11-14

Smoother first visits, fewer hitches when other programs are busy, and
faster SPU work. Built with the same clean, profile-guided release pipeline.
The player ZIP contains no game files; you need your own extracted BCUS98114
disc (the folder containing `PS3_GAME`).

### Highlights
- **Faster:** about +4% FPS at High Speed Ring and +6% at rainy Eiger from
  faster SPU integer helpers.
- **Fewer hitches:** new places build their pipelines on several threads,
  shader building gives way to the game in races, and the game's frame
  thread no longer drops to idle priority.
- **Shorter pauses on first loads**, and no frame-rate dip in the Arcade car
  list when a car appears.
- **Course Maker's map panel no longer flickers.**

### Known issues
- Course Maker at 21:9: the map is misplaced and right-hand labels are
  clipped.

### Changed
- **Faster integer SPU helpers.** SIMD forms of integer bitwise operations,
  control masks and shifts reduced CPU work in matched short-route tests:
  median FPS +3.7% at High Speed Ring and +5.6% at rainy Eiger. Eiger's p99
  frame time did not improve. CMake `GT5P_SPU_CODEGEN_HELPERS=OFF` rolls back;
  larger register-local/calling-convention experiments remain off.
- **Pipelines for a new place are built on several threads.** Draws waiting
  for a pipeline were served by one thread; up to three helper threads now
  share the work (kept off the game's own CPUs), the pipelines the most draws
  wait on go first, and the queue holds 1024 instead of 256. In cold-cache
  tests the interpreter stands in for far fewer draws. Switches:
  `RSX_PSO_DEMAND_THREADS=0`, `RSX_PSO_PRIORITY_USES=0`,
  `RSX_PSO_DEMAND_AFFINITY=0`.
- **Shader compiling gives way to the game during races.** While racing
  (and while the interpreter draws for new shaders), shader and pipeline
  building runs at idle priority, so it uses only CPU time the game leaves
  free: shorter worst frames on a first visit to a track. Menus and loading
  keep the normal priority. `RSX_SHADER_WORKER_PRIO_RACE=same` turns it off.

### Fixed
- **Course Maker's flickering map panel.** A partial display clear now clears
  its rectangle in order instead of presenting half a frame. Checked at
  720p/16:9; ultrawide map placement and clipped labels remain open.
  `RSX_SCISSORED_CLEAR=0` restores the old path.
- **Arcade car list: the frame-rate dip when a car appears.** The page's
  render work ran on one of its four SPU lanes for the first 8-14 frames
  with a car (the others had been parked while the list was empty), at
  55-68 ms a frame. Parked lanes now return as soon as the work needs them:
  one slow frame instead of up to 14. `SPURS_LANE_RECALL_US=0` restores the
  old behaviour.
- **Pauses while a menu or race loads for the first time.** Frames that
  draw one image at several growing sizes rebuilt it at every size, copying
  its contents each time: 10-59 rebuilds and up to a quarter of a second
  in one frame. Each image is now made once at its final size. Cold-boot
  loading: worst frame setup 105-286 ms -> 52-54 ms. `RSX_RT_FRAME_MAX=0`
  restores the old behaviour.
- **21:9: the opening WARNING, copyright and Polyphony screens are no
  longer stretched.** They are 1920x1080 pictures; at 720p the ultrawide
  pillarbox only recognised pictures exactly the display's size. Any 16:9
  picture at least display-sized now counts. `RSX_ULTRAWIDE_PILLAR=1`
  restores the exact-size rule.
- Crash and debug reports name the release by its version and commit
  (0.1.4's said `v0.1.3-66-...`: the build preceded its tag).
- **Hitches when other programs are busy.** The game's frame thread ran at
  Windows' lowest priority (idle), so a browser, a virus scan or the game's
  own shader compiling could take its CPU for hundreds of milliseconds. It
  and three threads of equal or higher PS3 priority now run at "lowest"
  instead, still below every other game thread. Under background load: race
  stalls 2-15 -> 0, worst frame 54-116 -> 44-47 ms; unchanged on an idle PC.
  `PS3_PPU_PRIO_LOW=idle` restores the old priority.
- Learned pipelines are no longer dropped on a busy first visit, so the next
  visit prepares all of them (`RSX_PSO_LEARN_BATCH=1` restores the old pace).

## [0.1.4] - 2026-11-14

Sound is back, setup needs only your game folder, and the first visit to a
menu or track stutters far less. Built with the same clean release pipeline,
now profile-guided. The player ZIP contains no game files; you need your own
extracted BCUS98114 disc (the folder containing `PS3_GAME`).

### Highlights
- **Menu music and race sound play again.** Players heard silence outside
  the opening movie.
- **Setup takes only your disc folder.** No RPCS3 install, no update
  download, no clicks: the launcher does the rest.
- **Far fewer missing details and hitches on first visits**, with a new
  "Draw while compiling" option, on by default.
- **Faster:** about +6% FPS from profile-guided builds, faster race starts
  and about 10% more frames in the Arcade car list.

### Added
- **Disc-only setup.** Select the extracted disc folder and nothing else.
  The disc's own `INSDIR/DATA000.PKG` already holds the required 01.04
  update. Setup downloads one pinned official RPCS3 build (37 MB, SHA-256
  checked), uses it only to install that package and decrypt its
  executable, then deletes it. It presses RPCS3's Install button itself; an
  RPCS3 window opens and closes on its own within seconds. Your own
  `rpcs3.exe`, or an existing 01.04 installation, can still be used instead.
  No keys are included. `PT5_RPCS3_DOWNLOAD=0` turns the download off; see
  [docs/setup.md](docs/setup.md) for the other switches.
- **RecompLauncher Easy Setup needs only the disc folder.** The RPCS3 and
  installed-data inputs are now optional.
- **Draw while compiling** (F1 > Shaders, and in RecompLauncher; on by
  default; `video.shader_interp`). While a new shader compiles, a general
  shader-interpreter draws in its place instead of the detail being left
  out. On a cold shader cache, about 90% fewer draws are left out and the
  worst frame is about 25% shorter. Off restores the old behaviour.
- **Problem reports.** After a crash, a freeze of 10 s or more, or an error
  exit, the launcher offers a ZIP of the logs, settings and basic PC details
  (user name, profile folder and PC name removed) and a pre-filled GitHub
  issue. Nothing is sent automatically. `PT5_CRASH_REPORT=0` turns it off.
- `[io-unmapped]` log lines name textures the game binds from memory with
  no IO mapping (diagnostic only; none at High Speed Ring).

### Changed
- **Profile-guided builds.** The player `gt5.exe` is optimised with a
  profile recorded from a High Speed Ring race: about +6% FPS there, and
  late frames 24% -> 13% in the measurement.
- **Race starts and texture streaming** (Prologue renderer ports): a fast
  pipeline lookup, textures placed in 64 MB heaps, a 64 MB upload ring and
  LRU texture eviction. Race start 182 -> about 85 ms, starting grid
  246 -> 125-148 ms; same FPS and memory. Switches: `RSX_PSO_FAST_LOOKUP=0`,
  `RSX_TEX_PLACED=0`, `RSX_TEX_RING_MB=0`, `RSX_TEX_LRU=0`.
- **Cold-cache stutter.** Large textures decode in parallel row bands
  (grid frame decode 21 -> 11 ms), the button-prompt replacer hashes only
  the texture sizes it can replace (42 -> 0 ms on the first grid frame), and
  fewer descriptors are rebuilt per draw. Switches:
  `RSX_TEX_DECODE_THREADS=0`, `RSX_TEX_REPL_SIZES=0`.
- **Arcade car list about 10% faster.** Outside races, the render lanes the
  car list waits on are pinned to their own cores; races are unchanged.
  `SPURS_LANE_PIN_SCOPE=0` restores the fixed set.
- **SPU DMA fast paths**: about +2% at High Speed Ring and up to +5% at Eiger
  Nordwand in rain (single runs). `SPU_DMA_FAST=0` restores the old path.
- Unused SPU function names are no longer stored in `gt5.exe` (they matched
  a public antivirus rule).

### Fixed
- **No menu music or race sound.** Two arithmetic differences between the
  PS3's SPU and x86 corrupted the audio DSP's output: `0 x` an extended-range
  estimate gave NaN instead of 0, and rounding made one 1 Hz filter
  unstable. Both now follow the SPU. Corrupt audio blocks are also contained
  so one bad source cannot silence the whole mix (`AUDIO_NONFINITE_SCRUB=0`,
  `GT5P_AUDIO_ROUND_ZERO=0` for diagnosis).

### Upgrading
- Existing setups are kept: replace the player folder and launch
  `tourline5.exe`. Storage, saves, settings and the shader cache stay where
  they are, and no new setup is needed.

## [0.1.3] - 2026-11-12

Antivirus hotfix for 0.1.2: no gameplay changes. Built from the 0.1.2 tag
plus one change, with the same clean release pipeline.

### Fixed
- Bitdefender and engines using it (ALYac, Arcabit, Emsisoft, GData, VIPRE)
  flagged `gt5.exe` as `Gen:Variant.Lazy`. Byte bisection on VirusTotal traced
  the static score to a run of about 25 `getenv`/`_putenv_s` default-setting
  pairs at the top of `main`; they are now one table and loop with the same
  variables, values and precedence. The fixed package scanned clean.

## [0.1.2] - 2026-11-12

Fixes the intermittent race freeze and Eiger Nordwand weather-change crash,
and adds RecompLauncher Easy Setup. Built from main with the same clean
release pipeline as 0.1.1. The player ZIP contains no game files; you need
your own BCUS98114 disc and matching 01.04 installed data/executable.

### Added
- RecompLauncher Easy Setup: named disc/update inputs and an optional decrypted
  executable or RPCS3 input, with verified import through the native launcher.
  Missing or invalid inputs fail without opening another setup dialog. Direct
  launches retain the built-in setup dialogs.
- A RecompLauncher manifest (`launcher/recomplauncher.json`, 16 GT5 settings,
  storage and log buttons) and relocated-storage following; see
  [docs/recomplauncher.md](docs/recomplauncher.md). RecompLauncher's own UI is
  not yet checked.
- Preload known shaders > **Before start** (GT5 Phase 44; F1, launcher,
  `shader_warmup_before_start`, `RSX_SHADER_WARMUP_STARTUP=1`): the learned
  menu and race pipelines are prepared before the game starts, on every CPU
  core but one (`RSX_SHADER_WARMUP_THREADS`), with a "Preparing shaders
  N / M" badge. In background stays the default.
- GPU driver stamp (GT5 Phase 44): `gpu-stamp.txt` in the shader cache
  records the GPU and driver. After a driver update, saved driver pipelines
  and the race pack from the old driver are rebuilt without being read, and
  the learned sets are prepared before start once
  (`RSX_PSO_GPU_STAMP=0`, `RSX_PSO_GPU_STAMP_PRELOAD=0` turn these off).

### Changed
- GT5's SPU job lanes start together (GT5 Phase 44): the Arcade car list draws
  about 9% more frames; races are unchanged. `SPURS_LANE_STAGGER_MS=1` restores
  the 1 ms per lane stagger.
- `GT5P_SPU_FMA` (opt-in) now covers four job bodies: `1` selects all of them,
  or name bodies (`GT5P_SPU_FMA=b0196FF40` is the previous `1`). No gain
  measured at Eiger Nordwand (GT5 Phase 45).
- Eiger Nordwand in rain runs about 8% faster (GT5 Phase 45): its frame waits
  on one SPU loop, now compiled as a single function with the SPU registers
  in host vector registers. New required post-SPU-lift step
  `scripts/spu_region.py`; `GT5P_SPU_REGION=0` restores the old code.

### Fixed
- Crash after loading Eiger Nordwand with weather change (GT5 Phase 43): job-body
  functions reached only through run-time tables are now lifted, instead of
  falling to the SPU interpreter until a lane's stack overflowed. Requires
  a re-lift (`scripts/lift_spu_jobs.py`; `SPU_GAP_SEEDS=0` without).
- The intermittent 1-4 s race freeze (GT5 Phases 32 and 42): SPU lock-line
  waiters starved an idle-priority game thread holding the lock. Waiters now
  sleep after 1 ms (`SPU_LOCKLINE_SLEEP_US=0` restores the old spin).

## [0.1.1] - 2026-11-11

Adds the native setup launcher, 21:9 ultrawide and GT5-specific CPU work to
0.1.0. The player ZIP, `project-tourline-5-v0.1.1-windows-x64.zip`, still
contains no game files: `tourline5.exe` asks for your own GT5 disc dump,
01.04 installed data and decrypted update executable. Pre-alpha. The full
record is [docs/progress-gt5.md](docs/progress-gt5.md), Phases 37 to 41.

### Added
- Native `tourline5.exe` setup: Prologue-style storage selection, GT5 disc and
  01.04 installed-data pickers, verified executable import and temporary-copy
  RPCS3 decryption. Saves/settings/cache use remembered default or custom storage.
- Change storage/game files and Open storage shortcuts, verified migration with
  the source retained, managed F1 restarts, and launcher-aware player packaging.
  [Setup instructions](docs/setup.md).
- Ultrawide 21:9 for GT5 (F1 VIDEO > Aspect ratio, `video.aspect`): the race
  and scene cameras widen with the same vertical view, and menus and the HUD
  stay centred at 16:9. The aspect constants are measured for v104 (GT5 Phase 41).
- GT5 screens for the settings page: skip opening movie, F1 pauses a race,
  the Options "PC settings" tag and controller-style button prompts (GT5 Phase 38).

### Changed
- GT5 audio now uses its own CPU-dispatched FMA mixer/decoder/output images
  on supported CPUs, with portable fallback (`GT5P_AUDIO_NATIVE=0`).
- Verified SPU-progress wait loops can yield, and native table clears use
  bulk writes. A fingerprint-checked FMA render-body copy is available for
  testing with `GT5P_SPU_FMA=1`, off by default. See GT5 Phase 40 for coverage.

### Fixed
- Disc assets in setups with separate writable storage: absolute disc mappings
  now bypass the save-data root, allowing GT5 to open `GT.VOL` and read artwork
  not present in the installed update.

## [0.1.0] - 2026-11-11

The first tagged release of **Project Tourline 5**, the Gran Turismo 5
(BCUS98114, 01.04 update executable `BCUS98114-v104`) target of this port.
A game-file-free player ZIP, `project-tourline-5-v0.1.0-windows-x64.zip`,
is attached to the release: the engine, its runtime DLLs, glyph art and
licences, with setup notes (`START-HERE.txt`). It contains no game files;
you supply your own disc and the decrypted 01.04 executable. Or build it
with [Building from source](README.md#building-from-source). Pre-alpha: GT5 boots to the main menu,
plays its movies and sound, and Arcade races load and drive; known faults,
including the intermittent race freeze (GT5 Phase 32), are open. The full
record is [docs/progress-gt5.md](docs/progress-gt5.md).

### Added
- Ports from Tourline Prologue v0.2.5, adapted to GT5 (GT5 Phase 33; review in
  [docs/prologue-sync-review.md](docs/prologue-sync-review.md)): analog
  trigger pressure past the digital threshold, a PPU join-lifetime fix,
  trigger dead zone and response curves, optional SDL vibration and trigger
  feedback (off by default), the 128-byte pad capability fix, cheaper shader
  text, a source-keyed shader bundle, separate demand and preload shader
  badges, above-normal process priority, an optional texture LRU (off) and
  bounded hitch tracing. Each has an environment switch that restores the
  old behaviour.
- DXC (Shader Model 6) guest shader compiler with its own cache directory
  (GT5 Phase 34; [docs/dxc.md](docs/dxc.md)), and **the default**. FXC is
  F1 > Shaders > Shader compiler, or `RSX_SHADER_COMPILER=fxc`.
  `scripts/get_dxc.py` fetches the pinned DLL pair.
- Release tooling: `scripts/release/clean_build.py` builds the player ZIP
  from a fresh clone of the tag with only explicit private inputs (the
  decrypted executable and captured SPU images) and pinned third-party
  downloads; `scripts/release/package_player.py` packages an allowlist and
  refuses game-format files. `get_sdl2.ps1` now checks a SHA-256 pin.
- Race preparation on helper threads and a one-file race pipeline pack,
  `shadercache/warmup-v1/race-pack-v1.bin` (GT5 Phase 35). Switches:
  `RSX_RACE_PREWARM_THREADS=1`, `RSX_RACE_PREWARM_PACK=0`.
- GT5 race scope (GT5 Phase 36). The renderer now recognises GT5's race
  loads from measured screen files (`screen_files`, `scope_labels` in
  `config/targets.json`), so it learns the race pipeline set and prepares it
  while a race loads. Measured live on High Speed Ring: 781 pipelines ready
  in 93 ms from the pack. `GT5P_RACE_SCOPE=0` turns it off. Measured for
  Arcade races only.
- The PT5 logo as the executable and window icon, with version information
  in the executable.
- Isolated runtime setup: `scripts/setup_runtime.py` prepares
  `../ps3recomp-tourline5` (ps3recomp `5244db9` plus
  `patches/ps3recomp-5244db9-local.patch`).

### Changed
- Preload known shaders is on by default for new settings files. An
  existing explicit `shader_warmup = false` stays false.
- Pipelines learned in a race leave the menu preparation set
  (`RSX_PSO_MENU_EXCLUDE_RACE=0` keeps them in both).

### Known limits
- No installer or launcher: the game files are placed by hand
  (START-HERE.txt).
- DXC became the default with synthetic output differences against FXC
  still open (see docs/dxc.md); FXC is the rollback.
- The first launch with DXC compiles every shader afresh: DXC uses its own
  cache folder, and FXC caches are kept but not used.
- GT Life, licence tests, special events and online modes were not measured
  for race scope.
- Native control-assignment and opening-movie options from Prologue need
  GT5 measurements and are not included.

## Earlier work (untagged)

### Disc build (BCUS98158), October 2026: Phases 17 to 72

Summarised here; the evidence is in [docs/progress.md](docs/progress.md).

- A second target, the US disc release. Its per-build constants are in
  `config/targets.json`, and its ps3recomp changes are in `patches/`.
- It boots to the main menu, with the 3D scene, menu music and pads (SDL2,
  XInput, keyboard). The opening movie plays through FFmpeg.
- Dealerships draw, with car materials, shadows and cube maps; the page
  freezes are fixed. Daytona's Race Mode page draws with an animated crew,
  and a race loads and drives. Frame rates run from about 22 to 30 fps.
- A settings file and an in-game settings page (F1), a profiler (F3), and a
  "Compiling shaders" badge. Shaders compile on a worker pool and are
  cached on disk.
- Lifter fixes found on the way, which apply to any title:
  - PPU: `stvlx`, `stvrx`, `lswi`, `stswi` and `vsum4sbs` were lifted as
    no-ops; jump tables behind seeded case starts were dropped.
  - SPU: `bisl $r0,$r0` wrote the link before reading the target;
    indirect branch targets kept their low bits; loop entries reached only
    through an address table were never lifted.
- Test drivers in `scripts/test/` and diagnostics in `scripts/diag/`.

### Changed
- Build against current ps3recomp `master` (`795ac34`) instead of the August
  snapshot branch `wip/gt5p-session-diagnostics`. Every toolkit PR this port
  opened (#97â€“#112) has since merged. Boot went from a random 7â€“108 PDIPFS assets
  to **116 in 8 of 8 runs**, and main no longer spins on the 264-byte allocation.
  A/B: the August lift on the new runtime gives 107 in 6 of 6 runs, so the
  runtime removed the nondeterminism and the re-lift (42,316 functions, up from
  40,320) accounts for 107 â†’ 116. Toolkit changes from sibling ports that plausibly
  apply here, none yet shown to be the specific cause: per-thread TLS blocks
  (`cbeae9b`, found by Guitar Hero III), one callee-save snapshot per register in
  the lifter (`135b95a`, GH3), dropped NULL-page stores (`7228188`, GH3).
- `src/gen/ppu_hle_nids.cpp` regenerated from the toolkit under build (`--all`,
  1,094 handlers).
- README restructured to the house order; the phase-by-phase investigation moved
  to `docs/progress.md`.

### Added
- `PS3_HEADLESS=1`: no window, but the vblank/flip clock and FIFO drain still run.
  For RDP and unattended runs.
- `scripts/soak.sh`: N headless boots, unique PDIPFS assets per run.
- `ROADMAP.md`, `CHANGELOG.md`.

### Earlier
Phases 1â€“15 predate this file; see [docs/progress.md](docs/progress.md). Highlights:
NPDRM SELF decryption from a RAP, the `--hle-stubs` import path, SPU job capture
and lift, jump-table recovery (`scripts/jumptables.py`), and the `longjmp`
fix (`scripts/setjmp_patch.py`).
