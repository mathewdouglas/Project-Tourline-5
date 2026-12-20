# Gran Turismo 5 (BCUS98114) bring-up

**2026-12-21, 0.7.2: Replay motion blur & depth-of-field live toggles (#118), offscreen clear scissor fix (#107), RecompLauncher parity, and Steam Controller HIDAPI (#78).**

- **Live Replay Motion Blur & Depth of Field toggles (issue #118, `01.04` and `02.11`, rollbacks `GT5P_MOTION_BLUR=1`, `GT5P_DEPTH_OF_FIELD=1`):**
  - Located `PDIScene::SceneMotionBlurRenderer::fn0` (`0x00A02D54` on 01.04, `0x008A9408` on 02.11) and `PDIScene::DefocusEffectRenderer::fn0` (`0x00A02C54` on 01.04, `0x008A931C` on 02.11) via RTTI in both ELFs. Both have identical bodies across versions, return `void`, and have clean early-out paths.
  - Added `motion_blur_fn` / `defocus_fn` to `config/targets.json` (scoped to `src/gt5p_patches.cpp` in `CMakeLists.txt`), installed lightweight `ppu_register_function()` wrappers in `gt5p_patches_install_postfx()`, and exposed live `F1 > GAME > Replay motion blur` and `F1 > GAME > Depth of field` toggles (plus `gt5p_settings.toml` `game.motion_blur` / `game.depth_of_field` and `launcher/recomplauncher.json`).
- **Auto-enable DXGI VRAM budget on `<= 6 GB` GPUs (issue #120, `libs/video/rsx_d3d12_backend.c`, rollback `RSX_VRAM_BUDGET=0`):**
  - `vram_budget_on()` now auto-enables DXGI VRAM trimming when `RSX_VRAM_BUDGET` is unset and `s_debug_vram <= 6400 MiB`, protecting 4–6 GB GPUs (e.g. RX 570 4 GB) from system-RAM texture paging while leaving 8 GB+ GPUs unchanged.
- **Docs & listing refresh:** added Mode Status Matrix and updated DualSense/Known Issues in `README.md`, updated `ROADMAP.md` (`v0.7.1` shipped, `0.7.2` in progress), and refreshed `.recomp.json`.
- **Offscreen RT pool expansion & true LRU eviction (issue #49, `libs/video/rsx_d3d12_backend.c`, rollbacks `RSX_RT_SLOTS=48`, `RSX_RT_LRU=0`):**
  - `#49`'s B-Spec debug ZIP (`gt5p-debug-20261120-070221-469-37332-2.zip`) shows the track minimap ribbon missing while car arrows and grid lines remain, alongside heavy `[RT] evict slot 0..24` churn during 256x48 driver-name-plate / 32x32 mip allocation. `off_rt_get_impl()` previously evicted the lowest-index slot with `!used` (ignoring `last_use` and whether the RT was still actively sampled as a texture every frame).
  - Raised `MAX_OFF_RTS` from `64` to `128`, raised default `RSX_RT_SLOTS` from `48` to `96`, added `OffRT.last_sample` updated in `off_rt_find()` / `off_rt_find_in()`, and switched eviction in `off_rt_get_impl()` to true LRU over `max(last_use, last_sample)`.
- **Additional issue triage:**
  - **#117 (Le Mans dynamic weather on black cars, 2.11):** `game-window.bmp` shows pitch-black matte car bodies lacking environment cubemap reflections while sky/track render normally (likely weather-dependent dynamic environment cubemap update/sampling).
  - **#108 (Photo Mode save crash on 2.11 + Master Mod):** `TypeError h_object.cpp:882: '<garbage>' cannot evaluate as UInt` when pressing X to Save after 3 photos (likely corrupted string/buffer passed to Adhoc script during photo save).
- **Offscreen render-target clear scissor fix (issue #107, `libs/video/rsx_d3d12_backend.c`, rollback `RSX_RT_CLEAR_SCISSOR=0`):**
  - Previously, colour clears only recorded and applied the RSX scissor rectangle on the backbuffer (`cur_rt < 0`), unconditionally clearing the entire surface (`0, NULL`) on offscreen render targets and MRTs (unlike depth clears, which already scaled `dr->sc_x/sc_y/sc_w/sc_h` to host RT dimensions). Now partial colour clears on offscreen RTs and MRTs pass the host-scaled scissor rectangle to `ClearRenderTargetView` (full-target clears still take the `0, NULL` fast path).
- **Issue #50 live verification:** booted `gt5-play-104.exe` with `PS3_SYSTEM_LANG=3` (Spanish) and captured `scratch/pv/lang_es_104.png`, confirming GT5 switches its UI text directly to Spanish (`"El juego online está sujeto a los Términos de uso de Gran Turismo 5..."`).
- **RecompLauncher parity (`launcher/recomplauncher.json`):** added `Language` (`game/language`, #50) and `DualSense Trigger Strength` (`input/adaptive_trigger_strength`), and updated live-setting descriptions to match F1.
- **Steam Controller HIDAPI (`libs/input/cellPad.c`, #78, rollback `PAD_SDL_STEAM_HIDAPI=0`):** `pad_sdl_dyn_init()` now sets `SDL_JOYSTICK_HIDAPI_STEAM=1` so Valve Steam Controllers are discovered natively by SDL2.
- **Open issue triage:**
  - **#120 (RX 570 4 GB + Ryzen 5700X, 2026-12-20 0.7.0 debug ZIP):** confirms FSR 3.1 (`RSX_UPSCALER=fsr`) runs on real AMD hardware and shader compilation is resolved (`compiled=24`, `interp fallback=8`), while frame times (`replay 10–12 ms`, `GPU wait 13–14 ms`) are GPU-bound from `1080p` + `RSX_AA=dlaa` (FSR Native AA) + `RSX_MSAA=8` on a 4 GB RX 570 (recommending FSR Quality or 720p + `RSX_VRAM_BUDGET=1`).
  - **#118 (replay out-of-focus / smear, 2.11, 4K DLSS Q + FG 4x):** `game-window.bmp` shows multi-tap horizontal ghosting/accumulation smear (GT5's native replay motion blur interacting with DLSS + 4x Frame Generation).
  - **#121 (GT Auto paint spray, 2.11, 4K DLSS Q + FG 4x):** `game-window.bmp` shows GT Auto scene rendering cleanly without paint-particle spray; needs local repro/RenderDoc capture to inspect the particle shader/blend state.

**2026-12-21, Language selector (#50), storage folder UX (#116), mouse wheel menu scrolling, DualSense Responsive trigger tuning, and #122 triage.**

- **Language selector (issue #50, rollback `PS3_SYSTEM_LANG=1` / unset):**
  - `cellSysutilGetSystemParamInt()` (`libs/system/cellSysutil.c`) now reads `PS3_SYSTEM_LANG` (integer `0..19` matching `CELL_SYSUTIL_LANG_*`, or short code `en`/`ja`/`fr`/`es`/`pt`/`pt-br`; defaults to `1` = English US).
  - Wired `game.language` into `gt5p_settings.h` / `gt5p_settings.cpp` and added `F1 > GAME > Language` (`English`, `Japanese`, `French`, `Spanish`, `Portuguese`, `Portuguese (BR)`; restart to apply).
- **Storage folder UX (issue #116, rollback `PT5_STRICT_STORAGE=1`):**
  - `relocate()` in `launcher/storage.h` now offers to create a `"Tourline 5"` subfolder when the user picks a non-empty folder (instead of failing immediately with `Choose an empty storage folder. Existing files will not be overwritten.`), cancelling cleanly if declined and only failing if `"Tourline 5"` inside that folder is already in use.
- **Mouse wheel menu scrolling (rollback `GT5P_MOUSE_WHEEL=0`):**
  - `d3d12_wndproc` (`libs/video/rsx_d3d12_backend.c`) accumulates `WM_MOUSEWHEEL` deltas while the F1 overlay is closed (`rsx_d3d12_take_mouse_wheel()`).
  - `src/gt5p_mouse.cpp` converts notches into direct `setFocusIndex` steps inside `rc_render_hook` for `mListBox`, `mListBox3D`, and `mIconBox` (zero D-pad presses) and drains pending wheel deltas while in race, unfocused, or in F1.
- **DualSense `Responsive` adaptive triggers (`PAD_ADAPTIVE_TRIGGERS=2`, `PAD_ADAPTIVE_STRENGTH=1|2|3`, rollback `PAD_ADAPTIVE_LEGACY=1`):**
  - Live `PAD_FEEDBACK_TRACE=1` run on a DualSense Wireless Controller confirmed `GameControllerSendEffect` succeeded (`rc=0`, `in_race=1`), but flat continuous resistance (`0x01` from `start_pos=0`) felt static even with higher force.
  - Upgraded `pad_pedal_effect()` in `libs/input/cellPad.c` to use DualSense hardware vibration mode `0x06` (`[freq_hz, amp 0..63, start_pos]`) plus realistic initial bite/play zones: L2 has ~12% free slack (`start_pos=0x20`), quadratic hydraulic resistance (`0x01`, `28..200`), and switches to hardware ABS vibration (`0x06`, `16..28 Hz`) when braking over game rumble (`brake >= 45 && road >= 18`); R2 has ~8% free play (`start_pos=0x14`), progressive resistance (`0x01`, `20..135`), and switches to hardware traction/surface vibration (`0x06`, `20..38 Hz`) under power + rumble (`gas >= 35 && road >= 20`). Mode transitions send immediately without waiting for the 50 Hz rate limit.
  - Added live-swappable `F1 > CONTROLLERS > DualSense trigger strength` (`Low` 40% / `Medium` 70% / `Strong` 100%, default `Strong`; TOML `input.adaptive_trigger_strength`, env `PAD_ADAPTIVE_STRENGTH=1|2|3`, setter `pad_set_adaptive_strength()`).
- **Issue #122 triage (`Error exit: exited with code 1 (0x00000001)` on 02.11 + Master Mod 2.0.0, Arcade Time Trial Nürburgring):**
  - `play.err` shows `[guest-eh] St12length_error caught by 0x009DA95C at pad 0x009DAC9C (selector 2, 13 frame(s) up, 7 cleanup(s) skipped)` followed by `[tty] suspicious len=5187380 (buf=0x00000000)` and null-read at `0x00ECBC60`. This is a guest C++ exception / cleanup-skipping issue on 02.11 + Master Mod (not a quick 0.7.1 fix; defer to 0.7.2/0.8.0).

**2026-12-20, Clearer disc-folder validation and unwrapping in launcher setup (issue #126).**

- `game_folder()` in `launcher/launcher.cpp` (rollback: `PT5_STRICT_GAME_FOLDER=1`) now unwraps a single nested subfolder containing `PS3_GAME`/`PARAM.SFO`, detects unextracted `.iso`/`.7z`/`.zip`/`.rar` files in the chosen folder with a direct prompt to extract first, replaces the raw `Missing or invalid PARAM.SFO:` message when no `PS3_GAME` is present, and specifically explains when a `BCUS98114` disc has `VERSION != 02.00` (e.g. `01.00` launch disc vs required `02.00` XL Edition / Spec 2.0 disc).

**2026-12-20, Multi-mod overlay stacking in the launcher (issue #125).**

- **Root cause of issue #125:** Installing GT5 Sound Mod 2.0 (`sound-mod-pdipfs`) after GT5 Master Mod 2.01 deactivated Master Mod because `launcher/mods.h` only allowed one standalone mod to be active at a time. Sound Mod 2.0 replaces `PDIPFS/K/4D` and `PDIPFS/9/BG/1X` (volume header/TOC) and expects Master Mod's files (such as `PDIPFS/9/W7/PN`) underneath it; without Master Mod mounted, bootstrap aborted into `scripts/gt5/shutdown.ad:23` (`undefined module variable 'SQLITE'`).
- **Fix (`launcher/mods.h`, rollback `PT5_MOD_STACK=0`):**
  - Added ordered multi-mod layer stacking (up to 8 layers, matching `cellFs.c`'s `PS3_FS_OVERLAY` `dirs[8]`), persisted in `mods.ini` as semicolon-separated `<id>` / `<id>/<addon>` entries while remaining backwards-compatible with single-mod `active=` + `addon=` files.
  - Installing a new mod now prepends it on top (`#1`) of any already-active mods instead of deactivating them (so installing Sound Mod after Master Mod automatically layers `sound-mod;master-mod`).
  - `mods::manage()` now supports toggling each installed mod/add-on on or off in the stack, reordering layers (`Change load order`, top wins), and removing a mod without deactivating the remaining active mods.
  - `choices()` appends the current multi-mod stack as a choice for `F1 > Game > Mod` (e.g. `Sound Mod + Master Mod`).
  - Verified `launcher/launcher.cpp` compiles cleanly (`/std:c++20`, 0 warnings) and offline `mod_stack_test` passes all 5 cases (single mod, legacy bundled add-on, multi-mod stack, `PT5_MOD_STACK=0` rollback, and partial removal).

**2026-12-20, True native hover-based menu mouse selection across all GT5 menus (zero D-pad presses) on 01.04 and 02.11.**

- Solved Blocker 2 without re-lifting generated code by piggybacking on `mRenderContextPS3::render` via `ppu_register_function()` (`gt5p_mouse_install()` in `src/gt5p_mouse.cpp`, called after `ppu_recomp_register()` in `src/main.cpp`), configured per executable via `mouse_lb_hooks` in `config/targets.json` (`GT5P_MOUSE_LB_HOOKS`):
  - Format: `rc_render,widget_rect,rc_set_hovered,parent_off;vt,count,slot,setidx,idx_off;...` covering all three virtualized/indexed container classes (`mListBox`, `mListBox3D`, `mIconBox`, all sharing `slot + 0x0C` as the instantiated child `MWidget*` and `MWidget + 0x48` as `parent` on both versions):
  - **01.04 (`BCUS98114-v104`):** header `0067E764,005C0498,00640A50,48`; `mListBox` `01870B78,0069FCA0,0069FDC4,006A290C,248`; `mListBox3D` `018705D0,00694C34,00694D8C,006965DC,23C`; `mIconBox` `01872908,006C6338,006C62FC,006C7924,22C`.
  - **02.11 (`BCUS98114-v211`):** header `005A4B74,004FFB88,0056CAD4,48`; `mListBox` `016F4198,005C4448,005C456C,005C6E18,1E8`; `mListBox3D` `016F3BE8,005BB100,005BB258,005BD1B4,1DC`; `mIconBox` `016F6208,005C4410,005EA99C,005ED984,1E4`.
- After GT5's per-frame render pass runs, `rc_render_hook` walks `rc + 0x1A8` and its parent chain (`+0x48`, up to 6 hops) to handle both containers hit directly (Top Menu `mListBox`, where `setHoveredWidget` also updates `rc + 0x1A8` to the hovered child or `0` over gaps) and child cards hit directly inside a container (Difficulty / Track List / Car List `mIconBox`, where updating the ancestor's `focus_index` updates the 3D car/track preview and tooltip). `setFocusIndex` is gated on actual cursor movement (`s_nat_move_gen`) or container change so auto-centering strips stop cleanly on the hovered item without runaway treadmill scrolling. Clearing `+0x2F8` (wait cursor) when `+0x2F4` (normal arrow) is non-null keeps the normal arrow over empty space on both versions.
- **Defaults & rollback:** `GT5P_MOUSE_NATIVE` defaults to `1` whenever `GT5P_MOUSE_LB_HOOKS` is installed (`GT5P_MOUSE_NATIVE=0` restores fast D-pad steering; `GT5P_MOUSE_LEGACY=1` restores original D-pad steering).
- **Live end-to-end verification (Top Menu → Arcade Mode → Difficulty → Track List → Car List, zero D-pad presses):**
  - **01.04 (`all_menus_104h`):** `Arcade +12.6, TrackList +15.3, CarList +22.8`; hovered `mListBox` (`0 -> 1`), Difficulty `mIconBox` (`0 -> 2`), Track List `mIconBox` (`0 -> 3 -> 2 -> 3`), Car List `mIconBox` (`0 -> 3 -> 4`, Suzuki Swift Sport '07 centered in 3D preview with zero runaway scroll).
  - **02.11 (`all_menus_211b`):** `Arcade +6.3, TrackList +15.1, CarList +22.6`; hovered `mListBox` (`0 -> 1`), Difficulty `mIconBox` (`0 -> 1`), Track List `mIconBox` (`0 -> 3 -> 2 -> 3`), Car List `mIconBox` (`0 -> 3 -> 4`, Calsonic Impul GT-R '08 centered in 3D preview with zero runaway scroll).

**2026-12-20, F1 live-swappable settings, menu mouse bounds & responsiveness fixes, and cold-cache race-start audio check.**

1. **F1 live-swappable settings (9 settings converted from restart-only to live):**
   - `RSX_UPSCALER` (`Upscaler`: Automatic / NVIDIA DLSS / AMD FSR 3.1) via `rsx_d3d12_set_upscaler()` in `libs/video/rsx_d3d12_backend.c`. On the replay thread inside `dlss_ensure_init()`, drains the GPU (`wait_for_gpu()`), tears down the active upscaler plug-in and FG resources (without releasing `s_mv_depth` mid-frame), resets init state, and loads the newly requested plug-in DLL (`pt5_upscale_dlss.dll` or `pt5_upscale_fsr.dll`). Rollback: `RSX_UPSCALER_LIVE=0` ignores live switches.
   - `RSX_VRAM_BUDGET` (`Video memory budget`) via `rsx_d3d12_set_vram_budget()`.
   - `PAD_TRIGGER_DEADZONE`, `PAD_TRIGGER_CURVE`, `PAD_ADAPTIVE_TRIGGERS`, `PAD_TRIGGER_RUMBLE`, `PAD_SDL_RUMBLE` via atomic setters in `libs/input/cellPad.c` (`pad_set_trigger_deadzone`, `pad_set_trigger_curve`, `pad_set_adaptive_triggers`, `pad_set_trigger_rumble`, `pad_set_sdl_rumble`); turning off vibration or trigger rumble immediately sends a zero-rumble stop packet, and turning off DualSense adaptive triggers immediately sends the clear effect packet.
   - `PS3_WHEEL_FFB_MUTE` (`Pause forces in background`) via `wheel_host_set_ffb_mute()` in `libs/hardware/wheel_host_win.c`.
   - `GT5P_FLIP_INTERVAL` (`Frame rate cap`: 60 fps / 30 fps) via `gt5p_set_flip_interval()` in `src/gt5p_present.cpp`, with the vblank thread polling `flip_interval()` each tick.
   - `GT5P_MOUSE_POINTER` (`Mouse pointer in menus`) was already live via `gt5p_mouse_set_enabled()`; updated its F1 help text to state "Applies live." and made `s_on` atomic.

2. **Menu mouse bounds & responsiveness (`src/gt5p_mouse.cpp`, rollback `GT5P_MOUSE_LEGACY=1`):**
   - **Window bounds bug:** Previously `inside` only gated initial mouse takeover; once `s_p.mouse` was true, moving the cursor outside the client rect kept writing out-of-bounds `ux`/`uy` and steering menus. Now `!inside` or `WindowFromPoint` outside the game window immediately calls `give_back(false)`, restores the Windows cursor, releases any in-flight tap, and returns.
   - **Responsiveness / lag-behind:** Reduced D-pad tap hold from 50 ms to 24 ms, added early settle detection (finishes a D-pad tap on the first poll after release where `rc_rect(s_p.rc)` has changed instead of waiting the full 80 ms settle, and falls through to launch the next step in the same poll), suppressed `returning` step-backs while the cursor is actively moving (`now - last_move < 60 ms`), and added a 40 ms fast-sweep hold (`move_ui > 32 px/poll`, bypassed immediately on click) so fast sweeps glide the arrow without queuing D-pad steps through intermediate items. Verified live on 01.04 (`fast_mouse_test`): 78 ms tap-to-click from GT Mode to Arcade Mode (`Arcade +8.2`).
   - **Tried and left off (`GT5P_MOUSE_NATIVE=1`, default `0`):** Tested GT5's built-in free-cursor mode (`follow_cursor_x/y = 0`, `func_00640240` / `func_00640B18` / `func_00641AB0`). Blocker 1 (loading spinner cursor on empty space) was solved by clearing `+0x2F8` (wait cursor) when `+0x2F4` (normal arrow) is non-null. Blocker 2 is structural in GT5: top-menu bars, car/track lists, and pause bars are `mListBox` (`vt=0x01870B78`) / `mIconBox` containers whose individual items are not hit-tested by `func_00640240`, and no `mListBox`/`mIconBox` code calls `getMousePosition` (`func_0063BEA8`). Fixing Blocker 2 would require per-widget-class PPU-thread hooks across both 01.04 and 02.11, so `GT5P_MOUSE_NATIVE` stays off by default.
   - Verified both `BCUS98114-v104` and `BCUS98114-v211` compile and link cleanly against the 0.7.0 release objects.

3. **Cold-cache race-start audio shriek reproduction check (01.04, Monza, RTX 4060 / 16-thread CPU):**
   - Captured 159.56 s of raw 48 kHz stereo f32le output (`AUDIO_WAV`, `AUDIO_PEAK=1`, `AUDIO_GAPDBG=1`, `RSX_PSO_TIMING=1`, empty `RSX_SHADER_CACHE`, `GT5P_DISC_SHADERS=0`). Six `shader-compile` threads ran at 15-28% CPU each during race start (7.57 total cores, max frame interval 236.5 ms).
   - **Not reproduced locally:** 0 NaN/Inf samples (`input_nan=0`, `input_inf=0`), 0 `[audio-gap]` events during race load or race start (only one 37 ms gap at 27.3 s during initial menu boot), 0 repeating 256-sample ring loops, and FFT spectral scans over `t=100..159.5 s` showed no high-frequency tonal shriek (only normal race-start audio and low-frequency collision/rumble peaks). Hypothesis for user reports: likely occurs on lower-core CPUs or AMD/Intel GPUs where shader compiles stall CPU/GPU threads much longer; needs a user capture (`AUDIO_WAV` / `AUDIO_PEAK=1` / `AUDIO_GAPDBG=1` or F8 debug report) to diagnose further.

**2026-12-20, SPU lane decrementer wait adopted (on by default); per-race pipeline prediction built and left opt-in (01.04 and 02.11).**

Implemented both changes for 01.04 (`gt5.exe`) and 02.11 (`gt5_211.exe`),
tested on relinked 0.6.4 release objects with DXC and isolated bench roots
(RTX 4060 8 GB, 720p, 4x MSAA, no DLSS/FG).

**1. SPU lane decrementer wait (`SPU_DEC_WAIT_US`, default `300`, `=0` off; `SPU_DEC_NAP_US`, default `500`, clamped 50-5000).**

- Production wait in `runtime/spu/spu_channels.c` (`spu_dec_wait`, called on
  `SPU_RdDec`, reusing the same `spu_host_ns()` timestamp and with no
  statistics in the hot path). Once back-to-back decrementer reads (<3 us
  apart) have lasted `SPU_DEC_WAIT_US`, the thread sleeps `SPU_DEC_NAP_US`
  via a high-resolution waitable timer (falling back to `Sleep(1)`), then
  grants a grace window (`min(after_ns, 60 us)`) before napping again.
- Checked all lifted SPU images on both 01.04 and 02.11: only `b0196FF40`
  (01.04) and `b017BD780` (02.11) contain the 2,400-iteration delay loop at
  LS `0x04600`; all other `SPU_RdDec` sites are single-shot entry/exit
  timestamps or `wwsjob` deadline checks.
- Monza crowded start (`Tab 1 Track 2 Car 37`), 20 s from 2 s after
  `RaceStart`, 3 alternating runs per side, profilers off, means:

| Target & cap | Switch | FPS | p99 (ms) | Walk CPU (ms/f) | Process (cores) | All `spurs-lane` (%) | Top-4 lanes (%) | Race clock (run 2) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 01.04, 30 FPS | `SPU_DEC_WAIT_US=0` | 29.90 | 42.7 | 5.11 | 5.05 | 255.5 | 39.5 | 0:14.766 |
| 01.04, 30 FPS | default (`300`) | 30.00 | 37.4 | 4.95 | 4.16 | 170.4 | 19.7 | 0:14.783 |
| 01.04, 60 FPS | `SPU_DEC_WAIT_US=0` | 55.03 | 34.9 | 5.60 | 6.85 | 314.6 | 34.4 | 0:14.816 |
| 01.04, 60 FPS | default (`300`) | 54.37 | 35.0 | 5.46 | 6.91 | 323.2 | 35.5 | 0:14.583 |
| 02.11, 30 FPS | `SPU_DEC_WAIT_US=0` | 28.80 | 70.0 | 3.69 | 4.35 | 146.9 | 16.1 | 0:09.400 |
| 02.11, 30 FPS | default (`300`) | 29.27 | 51.3 | 3.67 | 4.00 | 153.7 | 16.4 | 0:09.383 |
| 02.11, 60 FPS | `SPU_DEC_WAIT_US=0` | 45.23 | 46.0 | 4.93 | 5.73 | 246.5 | 28.8 | 0:09.500 |
| 02.11, 60 FPS | default (`300`) | 45.23 | 45.8 | 4.50 | 5.73 | 245.7 | 27.8 | 0:09.433 |

- On 01.04 at the 30 FPS cap, the wait saves **0.89 cores** (range 4.98-5.10
  against 4.08-4.22) and halves the four busiest lanes (39.5% to 19.7%) with
  tighter p99 pacing and matching race clock. On 02.11 Monza, the lanes did
  not hit the spin regime (runs 2-3: 3.89-3.91 against 3.92-3.97 cores;
  run 1 off compiled random-opponent shaders), and both 30 FPS and 60 FPS
  showed no regression. Kept **on by default**.

**2. Per-race pipeline lists (`GT5P_RACE_PIPELINES=1` / `RSX_RACE_PREDICT=1`, opt-in, default `0` off).**

- `src/gt5p_disc_shaders.cpp` persists `<shader cache>/disc-keys*-v1.bin`
  (`5,012` VP + `22,863` FP keys on 01.04; `5,011` VP + `22,865` FP on 02.11,
  built in 6.6 s once from `disc-programs*-v1.bin` via key-only decompile
  with no DXC compile or seeding). During race load, a `cellFsOpen` hook
  (`cellfs_set_open_hook` in `cellFs.c`) queues opened `PDIPFS` volmap and
  loose/overlay files to a low-priority scanner thread that decodes `MDL3`
  and `PACB` headers, extracts SHDS `(VP, FP)` pairs through the parameter
  table (+0x2C), and submits matched shader keys to `rsx_d3d12_backend.c`.
- Backend prediction workers (`pso_pred_worker`, up to 4 threads at
  `THREAD_PRIORITY_BELOW_NORMAL`) wait for the recorded race-set prewarm to
  finish, yield whenever live shader/PSO work (`g_rsx_shaders_pending`) is
  pending, build Tier 0 (top 2 opaque back-cull states, both windings) before
  Tier 1 (track 1x/no-cull/shadow or car/wheel blend states), honour
  `rsx_d3d12_backend_disc_settings()` (sample count, MV/DLSS/FSR/FG, RGBA8,
  ultrawide via `disc_tag`), retain hits in `s_pso_warm`, and never call
  `pso_race_learn` so unused predictions cannot evict recorded entries from
  the 4,096-entry race set.
- Tested on two unseen races (each starting from a fresh copy of a
  precompiled disc shader cache that had never seen those tracks or cars),
  60 FPS, 30 s window from 2 s after `RaceStart`:

| Race (`GT5P_RACE_PIPELINES`) | Load (`RaceLoad`->`RaceStart`) | Predicted (built) | Hit / race used | Live `[pso-queue]` built | FPS | p99 (ms) | Late (>20 ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 01.04 `1/5/12` off | 29.4 s | — | — | 1,097 | 58.5 | 31.7 | 4.5% |
| 01.04 `1/5/12` on | 29.4 s | 5,316 (5,201) | 540 / 746 (72.4%) | 696 | 54.6 | 38.1 | 19.2% |
| 01.04 `2/0/60` off | 29.5 s | — | — | 1,686 | 52.9 | 43.4 | 13.8% |
| 01.04 `2/0/60` on | 29.4 s | 7,546 (7,406) | 792 / 1,170 (67.7%) | 996 | 44.9 | 66.3 | 40.6% |

- **Confirmed early opens:** on 01.04, `MDL3` car/wheel/track files opened at
  15.5-19.2 s after `RaceLoad` (~10-14 s before `RaceStart`), 100% of pairs
  matched `disc-keys-v1.bin` (`missing_shc=0`), load time did not increase,
  and live demand PSO builds dropped by 37-41% (peak queue in `2/0/60` fell
  from 307 to 75).
- **Why left off by default:** building 6-8 states per pair produced
  5,201-7,406 speculative PSOs (5-7x what the race used) and overran
  `RaceStart` by 22-30 s (`drained` at 51.9 s and 59.1 s), costing
  3.9-8.0 FPS and +15-27% late frames on this NVIDIA RTX 4060 where uncached
  live builds already average ~1 ms. On 02.11's isolated bench root,
  `RaceLoad`/`RaceAssets` milestones did not fire (`s_pso_race_active`
  stayed 0, `learned=0`), so 02.11 prediction did not trigger there (`52.7`
  vs `54.0` FPS on `1/5/12`, `49.6` vs `50.0` FPS on `2/0/60`). Left opt-in
  (`GT5P_RACE_PIPELINES=1`) pending AMD measurement and tighter state
  pruning / stopping prediction at `RaceStart`.

**2026-12-20, race pipelines can be listed from the disc; the 30 FPS lane theory is confirmed (01.04).**

Two questions from #120: can the pipelines a race needs be known without
driving every track, and do workload 4's lanes spin at the 30 FPS cap?
Nothing here is in the game. The diagnostic is
`patches/experiments/race-pipelines-dec-wait`.

**Program pairs: yes.** A shader definition's second index names a record of
the SHDS parameter table (+0x2C, 0x48 each), whose first word is the metadata
offset of the fragment program. The readings of 24% (2026-11-13) and 26-34%
(2026-12-17) took it for a fragment program index and are wrong.
`pair_coverage.py` and `disc_shader_catalog.py` are fixed.

| Race (Arcade, tab/track/car) | Pairs used | Defined on the disc | Distinct pipelines |
| --- | ---: | ---: | ---: |
| Monza 1/2/37 | 620 | 618 | 1,023 |
| 1/5/12 | 355 | 355 | 601 |
| 2/0/60 | 646 | 645 | 959 |
| 0/6/25 | 628 | 624 | 963 |

- No pair is in all four races, and only 24-45 of a race's pairs are in any
  other. A profile recorded at Monza cannot help another grid much.
- The car, track and wheel files alone hold 2,208 of the 2,249. The rest are
  in the executable, characters and other files.
- MDL3 +0x88 is the material table (0x28 each: name, index, pass list, pass
  count). Each pass (0x20) points at its vertex record and parameter record.
  Material pairs and definitions give the same counts per file.
- Size: a race car has 58 pairs (median, 152 at most), a track up to 421, a
  wheel 13. Distinct on the disc: 11,568 for cars, 6,144 tracks, 3,012 wheels.
- A car used up to 70% of its own pairs; which of the rest appear is not known.
- One pixel shader per fragment program is nearly right: 523 for 521,
  292 for 281, 545 for 545 and 543 for 535.

**Render state: a good guess, not exact.** Without the front-face winding
(the mirrored pass), 2,052 of 2,180 pairs use one state. Each figure below
was predicted from the three other races.

- The eight commonest states cover 92-98% of what a race used.
- Choosing states by the parameter record's word 2 finds 81-93% of the
  pipelines and asks for 2.0-2.5 times as many as that race used.
- The exact source was not found. The model's draw list (bytecode: `3B mesh
  material`, `3E` + 16-bit index) probably sets it; that is a hypothesis.

**What it would take (not built):** when a race loads, read the definitions of
the track and cars the game opens, and build them in the pipeline workers.
Estimate: 2,000-3,500 pipelines a race, 16-28 s on four workers at #120's
32 ms each. To settle first: that the car files are opened early enough, that
real time, and which state to build first. NVIDIA already gets cheap builds
from the per-stage seeds, so the gain is expected on AMD, on which nothing
was measured.

**Lanes at the cap: confirmed in crowded scenes.** Monza 1/2/37, 20 s from
2 s after the start, three alternating runs a side, one exe, means (the
wait is the prototype, `SPU_DEC_WAIT_US=300`):

| | 30 FPS cap | Cap + wait | 60 FPS | 60 FPS + wait |
| --- | ---: | ---: | ---: | ---: |
| FPS | 29.9 | 30.0 | 55.4 | 54.9 |
| Process, cores | 4.96 | 4.07 | 6.70 | 6.75 |
| All `spurs-lane`, % of a core | 282 | 196 | 342 | 344 |
| Four busiest lanes, mean % | 40 | 19 | 35 | 34 |

- The loop is the one suspected. `SPU_DEC_HIST=1` puts most decrementer reads
  at image 1, LS 0x04600 (up to 13.1 million in 5 s; the next spinner,
  0x0637C, 0.37 million). That histogram slows the game (12.8 FPS), so only
  the attribution counts.
- `SPU_DEC_POLL=1`: at the cap, delay loops took 77-274% of a core in the
  heaviest 5 s windows (race load and the crowded start), under 6% later.
- **An earlier sample misled.** 30 s from 15 s after the start, the cap had
  less lane work than 60 FPS (148% against 239%) and no spinning: the field
  had gone. The check needs the crowded part.
- The wait saves 0.9 cores at the cap (ranges 4.91-5.02 against 3.99-4.13)
  with the same FPS. At 60 FPS nothing clear: 54.8-55.4 FPS against 55.1-55.6.
- #120's four lanes were at 96.6% in one 1.08 s sample; here they averaged
  40% over 20 s. The same loop is the likely cause, not shown on that PC. It
  does not explain the reporter's lost frames.
- Not adopted yet. Owed: 2.11, race clock, an off switch in a normal build.

**2026-12-20, issue #120: the 0.6.4 debug export (01.04, RX 570, log only).**

Ryzen 7 5700X (16 logical CPUs), RX 570 8 GB, 720p, 4x MSAA, 30 FPS cap, no
DLSS or Frame Generation. Nothing was run here. 790 s of 5 s windows, three
races; 151 frames is a full window.

- Lost frames follow new pipelines. In races 2 and 3 (new content), 42 of 44
  lost frames are in the 15 windows with 10 or more new pipelines. The 42
  windows with none lost 0. Those windows are also the first minute of each
  race, so loading and the full grid are not separated from the builds.
- They are combinations this install had never seen. Race 2 built 507 from
  its load gate and 392 were new to the race index; race 3 built 497, 491
  new. The set was full (`4096 from 6 recorded races, 0 from the race
  index`, 5,689 listed), but a larger cap could only have helped the other
  115 and 6. The shipped profile comes from Monza races.
- Driver cost, whole session: 24,972 calls, 22,537 with a cached blob, 84.8 s,
  longest 240 ms. With the prepared calls (7.1 s) taken off, about 32 ms per
  uncached build (estimate). `[pso-hitch]` stops after 64 lines a process, so
  its absence from this capture proves nothing.
- Not every loss is a pipeline: one race 1 window lost 6 frames with 1 new
  pipeline and the walker waiting 11.3 ms a frame for the GPU.
- Four `spurs-lane` threads used 96.6% of a core each over a 1.08 s sample,
  while the walker idled 25-28 ms a frame; process 6.7 cores at 30 FPS.
  Workload 4 ran on four lanes. Hypothesis, not tested: the cap's
  `flip_gate` stops the FIFO walk, so workload 4 waits for ring space by
  polling a label (LS 0x4540-0x4600) at full speed until the next flip. The
  snapshot's lane PCs were not in that loop. It would explain the reported
  95 C. Check: the same race with `GT5P_FLIP_INTERVAL` 1 and 2, lane CPU and
  poll counts; then a short wait in that poll, behind a switch.

**2026-12-19, `build.cmd` checks its runtime; README build recipe.**

- `scripts/build.cmd` runs `setup_runtime.py --check` on the runtime it is
  about to use, and stops on a mismatch. `GT5P_RUNTIME_CHECK=0` old. Before,
  the default `../ps3recomp-tourline5` could be behind the patch and still
  build without a word; on the development PC it was. That shared runtime was
  left as it is. `pgo.py gen` and `use` call CMake directly, with the runtime
  recorded in `build/`, so they are not checked.
- Checked with an argument CMake rejects, so nothing was built: stale and
  missing runtimes stop, a matching one and `GT5P_RUNTIME_CHECK=0` reach CMake.
- README: the recipe now has every post-lift step and `--insn-patches`, in the
  order of `clean_build.py` (compared by script; the recipe was not run). The
  crowded Monza figure in Known issues was 0.5.1's 51 FPS; it now matches the
  0.6.2 and 0.6.3 gates (01.04 59.7-59.9, 2.11 52.6-55.1).

**2026-12-18, issues #121 and #122 (2.11; one partial run).**

The user asked for both, with no test runs before asking.

- #122 (0.6.4, 2.11 + Master Mod 2.0.0, Arcade time trial, Nürburgring,
  Nissan GT-R; exit code 1, the same scenario as #119). Log:
  `[guest-eh] St12length_error caught by 0x009DA95C at pad 0x009DAC9C
  (selector 2, 13 frame(s) up, 7 cleanup(s) skipped)`, then a TTY write of
  a NULL buffer, strlen of NULL in `0x00ECBC60` (the game's own terminate
  message) and `sys_process_exit(1)` from `std::terminate` (`func_00BBF3BC`,
  return 0x00BBF3F0) called at 0x00BE9C7C, which is in `__cxa_rethrow`
  (`func_00BE9BFC`).
- So delivery worked. The wrapper's selector-2 handler (`catch (std::exception&)`,
  0x009DAE3C) calls `what()`, formats it (format at 0x014A3200), hands it
  to `func_009D50DC` (the script engine's error raise) and, when that returns
  non-zero (no script handler took it), rethrows (0x009DAF50). The rethrow
  goes `__cxa_rethrow` -> `_Unwind_Resume_or_Rethrow` (0x00BE4584; private_1
  is 0 because our delivery skips the unwinder's phase 2) ->
  `_Unwind_RaiseException` (0x00BE414C, the hook), but `gt5p_eh_raise`
  returned at once with no armed site, so it never said where it would go.
- Change (`src/gt5p_guest_eh.cpp`): every throw is searched
  (`GT5P_GUEST_EH_LOG=0` old). Not delivered: the line names the handler
  function and pad that would take it (`... is not a catch site`) or the
  frame that ends the search, plus `[guest-eh]   chain` (up to 24 return
  addresses from the throw: `__cxa_throw`'s caller, the libstdc++ thrower,
  the game's caller...) and `what():` (std:: types: the message pointer at
  object +4). Delivered throws print the chain too. Rethrows (header handler
  count < 0) are named and delivered to an armed site like a throw; the
  first catch's `__cxa_end_catch` is skipped with the other cleanups, so
  the object stays on the caught list (small leak, a stray later `throw;`
  would find it). No behaviour change without an armed site: such a throw
  ended the game before and still does.
- Open: why `length_error` is thrown (mod data, or a port fault such as a
  bad string length). The next report's chain and `what()` name it; then
  either fix the cause or arm the outer handler (`guest_eh.catch_sites`).
  Callers of the wrapper: 0x009DB208, 0x009DB374, 0x00A4E794, 0x00A4EC6C.
  Syntax-checked only (clang-cl `-fsyntax-only`); not built or run.
- Run (`D:\pt5-070\gt5_211-eh.exe`, 0.6.4 rc-211 objects relinked with the
  new `gt5p_guest_eh.cpp`; Master Mod as a read-only `PS3_FS_OVERLAY`,
  isolated root, 720p, no wheel): Arcade > Time Trial > Nürburgring GP/D,
  Calsonic IMPUL GT-R '08, Driving Options popup (Transmission marker),
  race loaded, Driving Options opened again from the pre-race menu. No
  `[guest-eh]` line, no exit. The process then ended with no log line, no
  minidump and no exit chain, about 8 min in; most likely ended from
  outside (the test shell was reset), not established. Not reproduced
  yet; the reporter changed Driving Options with `[wheel] enabled` (the
  emulated G27 adds wheel transmission choices), not yet tried.
- #121 (0.6.3, 2.11 + Master Mod, 4K, DLSS Quality, FG 4x, MSAA 1x):
  "the spraying of the colour in GT Auto is not rendered properly". The
  report's screenshot shows only the GT Auto menu page and the log has
  nothing unusual (0 PSO failures, 0 interpreter failures). No change: needs
  a description or picture of the wrong spray, and a run with DLSS/FG off
  to separate an upscaler/MV fault (spray effects are often transparent
  particles drawn without vectors) from a rendering one.

**2026-12-18, SMAA, Frame Generation pipeline builds, VRAM budget (0.7.0).**

The user asked for SMAA, then the shader stutter follow-up and the VRAM
budget, with testing at the end. All runs: 2.11 Monza, 720p, RTX 4060
(8 GB), relinked 0.6.4 release objects, `scratch/rom.ps1`, 30 s race window.

- SMAA (`RSX_AA=smaa`, F1 Upscaling / AA > SMAA, live): iryoku/smaa commit
  `71c806a8` (MIT), `scripts/get_smaa.py` fetches `SMAA.hlsl` and converts
  the area/search tables to `AreaTex.bin`/`SearchTex.bin` (pinned SHA-256;
  `third_party/smaa`, copied to `<exe>/smaa`, packaged with
  `licenses/SMAA-LICENSE.txt`). The backend compiles the three passes at
  start (FXC 5.0, 172 ms) and runs them where DLSS would upscale: on the
  scene target (`FR->aa`, same scene scan), before the HUD; later reads of
  the scene target are substituted with the result. The scene target is
  single-sampled, as for DLSS. No motion vectors, jitter or new game shader
  variants. Cold 28.7 FPS (compiling), warm 50.4 FPS, p99 35.3 ms; MSAA
  (`RSX_AA=off`) on the same cache 48.3 FPS, p99 42.0 ms. 0 PSO FAIL,
  0 CMD_CHECK. Shots: HUD, mirror and scene intact.
- FG slow builds, hypothesis `RSX_MV_KEEP_BLEND=1` (non-writing MV draws
  keep the target by blend instead of mask 0, so writer, keeper and seed
  share one compiled shader): refuted. Same cache copies, FG 2x Quality:
  keep=1 2,052 driver builds, 938 over 5 ms (86.3 s), 30.8 FPS; keep=0
  2,276, 166 (7.5 s), 38.5 FPS. keep=1 ran first, so the NVIDIA driver
  cache favoured keep=0, but any description change loses every player's
  driver cache too. Kept as an opt-in switch, default off.
- VRAM budget (`RSX_VRAM_BUDGET=1`, opt-in, F1 VIDEO): `IDXGIAdapter3`
  budget read every 30 frames; above `RSX_VRAM_BUDGET_PCT` (default 90,
  10-100) it drops texture pools, releases textures unused for 120 frames
  (oldest first, up to 256 a pass) and empty 64 MB texture heaps; heap
  slots are reused. A race used 541-876 MB of a 7,189 MB budget at 720p, so
  50% never triggered. At 10%: 34 `[vram]` lines, up to 785 textures and 6
  heaps released, 50.1 FPS, textures intact. Under such a low threshold a
  released heap is soon allocated again; at real thresholds this needs a
  4K/ultrawide run on an 8 GB card to judge whether it is worth defaulting.
- Not done: the race profile refresh (`disc_pipeline_profile.py` from
  default-settings cold races on both targets, bump `finish_race_profile`)
  needs dedicated cold races; left for the next step.

**2026-12-18, FSR 3.1 upscaler (0.7.0 start).**

The user asked to start FSR for 0.7.0, with the same motion vector data as
DLSS so no shader variants are added.

- Plug-in `src/pt5_upscale_fsr.cpp` (`pt5_upscale_fsr.dll`, CMake target
  built when `third_party/fidelityfx` exists) implements the existing
  upscaler ABI v1 on FidelityFX API 3.1.4 (`amd_fidelityfx_dx12.dll`,
  Authenticode-signed by AMD, SDK v1.1.4, MIT). `scripts/get_fidelityfx.py`
  fetches the DLL, headers and licence by pinned SHA-256; packaging checks
  them and adds `licenses/FidelityFX-SDK-LICENSE.txt` and an AMD notice.
- Backend: `RSX_UPSCALER=fsr` picks the DLL; everything else is the DLSS
  path (`mv_on()` is 2 for any upscaler mode, so the motion-vector shader
  variants are shared). Scales stay the DLSS ones (Balanced 0.58, not
  FSR's 1/1.7) because the LOD bias is baked into the root signature and
  every pipeline key. `Pt5UpscaleEval` gained `has_camera`, `cam_near`,
  `cam_far`, `cam_fov_v` at the end (older plug-ins check `struct_size`).
- Format gaps: FFX has no `R16G16B16A16_UNORM` surface and reads R24G8
  depth as `R32_UINT`, so the plug-in copies colour to RGBA16F and depth to
  R32F in compute and copies the float output back into the backend's UAV.
  Conventions match ours: jitter in render pixels, motion vectors
  prev-minus-current in pixels, scale (1,1), standard Z, LDR, exposure 1.
- Results, 2.11 Monza bench (`scratch/rom.ps1`), 720p, Quality (852x480 to
  1280x720), private relink of the 0.6.4 objects:

  | Run | Cache | FPS | late | p99 | Compiles (race) |
  |---|---|---:|---:|---:|---:|
  | DLSS | cold | 24.6 | | | 2,894 (578) |
  | FSR | warm | 49.8 | 22.1% | 42.5 ms | 359 (19) |
  | DLSS | warm | 50.0 | 22.7% | 35.2 ms | 159 (0) |
  | FSR | warm again | 50.7 | 19.8% | 35.2 ms | 8 (3) |

  The first FSR run's compiles were the cold run's leftovers; the second
  shows the same steady state as DLSS (the 3 race compiles are 2.11's
  random opponents). 0 PSO FAIL, 0 CMD_CHECK, 0 FFX errors. Picture matches
  DLSS in colour and brightness, HUD intact.
- Automatic choice (user request, same day): `RSX_UPSCALER` unset or `auto`
  (the new default, F1 "Automatic") picks DLSS when the adapter's DXGI
  vendor is NVIDIA (or unknown) and falls back to FSR if the DLSS plug-in is
  missing or its init fails (non-RTX: NGX reports SuperSampling not
  available); other vendors go straight to FSR. `dlss`/`fsr` override with
  no fallback. RTX 4060 boot: DLSS chosen; same boot with
  `pt5_upscale_dlss.dll` hidden: "DLSS unavailable ... uses AMD FSR", FSR
  context ready. A non-NVIDIA adapter and a GTX card are not tested here.
- Open: jitter-sign check by image error, `RSX_FSR_COLOR` ldr against srgb,
  ultrawide and 1440p, 01.04, reactive mask, FSR Frame Generation (FG stays
  DLSS-only for now), packaged release check.

**2026-12-17, the race's own shader compiles after a cold disc pass (after 0.6.4).**

The user asked for the 54 uncovered slow driver builds from the final
smoke to be investigated on a fully cold cache with two tracks. Private
2.11 relinks (`scratch/variant/gt5_211-var.exe`), 3440x1440 (1440p
ultrawide), 4x MSAA, FG 2x with `RSX_FG_REFRESH_GUARD=0` (100 Hz display),
car 37, a new empty shader cache and save per run, then the full disc
pass and an Arcade race (`scratch/variant/cold.ps1`).

- Origin of the old slow builds. 16 of the 18 slow pixel shaders in the
  0.6.4 hotfix run were compiled in the race, not seeded with the wrong
  state: the driver builds were the cost of new shaders.
- Cause 1, table size. `RSX_FP_DYN_UNITS` keeps per-program shadow-unit
  candidates in a table of `FPDYN_N` entries, frozen at a program's first
  lookup. It held 16,384; a full 2.11 pass looks up 22,865 fragment
  programs, so programs past the 16,384th (rare car parts, all track
  programs, which come last) got no candidates and were built without the
  per-draw snippet. Races then compiled the same program with it (texts
  1,213-1,239 characters longer, `RSX_FP_HLSL_IDS` dumps). `FPDYN_N` is
  65,536; a completed 0.6.3/0.6.4 install's top-up now starts at the
  16,384th fragment program (`kOldFpDynPrograms`) instead of the first
  track program.
- Cause 2, learned units. Track programs sample the shadow map on unit
  13 without projection, so the unit was learned only when the race drew
  shadows, and the race compiled those programs again. In every measured
  cache (both targets) all 27 learned unit-13 programs are track programs
  (1,050 track programs sample unit 13 unprojected, 106 projected). The
  pass now names unit 13 for track programs (`vol` bits 16-31 of
  `rsx_d3d12_backend_disc_fp`, `GT5P_DISC_TRACK_SHADOW=0` off); the backend
  records it as learned before the program's first lookup. The learned
  file is created if missing (it was not, on a cold cache: the first run
  of this fix learned in memory only) and read before the first learn.
- Race pixel shader compiles after the loading gate
  (`scripts/diag/race_compiles.py`, programs (compiles)):

| run | Monza | High Speed Ring |
|---|---:|---:|
| before (`coldmonza`, `coldhsr`) | 36 (41) | 32 (36) |
| table 65,536 (`coldmonza2`, `coldhsr2`) | 28 (30) | 25 (26) |
| and track unit 13 (`coldmonza3`, `coldhsr3`) | 14 (16) | 12 (13) |

- What is left, the same on both tracks: 9 programs from car 37's own
  files (refs 1) drawn single-sample with stencil state or into a 4x
  R16G16B16A16 target, states the pass's one profile per program (4x,
  RGBA8, no stencil) does not predict; 4 programs not in GT.VOL (made at
  runtime); one common program whose unit 2 is learned in the race; on
  Monza one track program (2 states). Adding the car states would add 2-3
  profiles to every car program; not done.
- Second boots on the `coldhsr3` cache: after a pass rerun
  (`GT5P_DISC_SHADERS=2`, 28 s with everything cached, 1,156 unit-13 rows
  saved) Monza compiled 3; a further Monza boot without a pass compiled 1.
- Full cold 2.11 pass 707-778 s (757-1,064 s in the earlier runs).
  0 pipeline failures and 0 command reports in all runs. Race FPS (33-35)
  is the forced FG on a 100 Hz display, not a comparison.
- Driver build times are not comparable between these runs: the NVIDIA
  driver's own cache (`%LOCALAPPDATA%\NVIDIA\DXCache`, about 84 GB, left
  alone) keeps pipelines between runs. The first cold run had 23 builds
  over 5 ms (1.1 s), the later ones 2-6 (under 0.1 s).
- Open: the 02.11 race profile names the old texts of 20 Monza track
  programs (`loaded 1077 missing 89`, was 1,097/69). Regenerate
  `gt5p_disc_pipelines.inc` and `_v104.inc` with
  `scripts/diag/disc_pipeline_profile.py` from default-settings races and
  bump `finish_race_profile`. 01.04 was relinked but not run cold.

**2026-12-17, shader compatibility, track data and race settings (after 0.6.4).**

- PACB course packs split MDL3 metadata from the fragment program bytes.
  Use the model's data slot and relative offset. In the 02.11 upgrade
  check the reader processed 36,450 entries with zero unreadable and found
  5,011 vertex and 22,865 fragment programs. A simulated completed 0.6.4
  marker with a matching renderer hash selected just the 2,989 track
  programs. The scan and preparation took 91.2 s with motion vectors on,
  5,976 pixel seeds and zero rejects. This was a private cache.
- The shader1 revision replaces the release number. Keep renderer, driver
  and compiler checks. A different 1080-layout DLSS resolve path also
  changes the shader tag. Change the profile revision separately for new
  recipe sets. A settings change selects scene samples, colour format,
  wide vertex shaders and motion-vector pixel shaders. Single-sample post
  effects retain their sample count. DLSS and DLAA use one scene sample.
  The profile stores numeric keys and digests only. Validate the local
  bytecode before building alternate recipes and record their actual
  hashes. Missing data falls back to live creation.
- Regenerate src/gt5p_disc_variants.inc with scripts/diag/disc_variants.py
  from a local DXC cache and RSX_DISC_KEYS=1 disc pass logs with motion
  vectors on, both normal and wide layouts. Use both targets for coverage.
  scripts/test/disc_track_catalog.py exercises the split reader and
  scripts/test/disc_pipeline_scope.py checks selection and marker handling.
- Both targets reached Monza RaceStart at 3440x1440 with the 1440p
  ultrawide preset for DLSS Quality, DLAA, 2x FG, and each AA mode with
  2x FG. scripts/test/disc_graphics_matrix.py checked actual evaluations,
  including generated frames and 2292x960 DLSS input. This was a
  functional check with private builds and a reduced shader fixture before
  the final track table update. The 100 Hz display required a process-only
  RSX_FG_REFRESH_GUARD=0 override. Normal refresh policy is unchanged.
  Use GT5P_RESOLUTION=1440p and GT5P_ULTRAWIDE=1 together for menu checks.
  The earlier custom output override left the guest on its 720p layout.
- Final 02.11 wide 4x MSAA and FG profile with local compiled stages and
  a fresh race index loaded 1,097 of 1,166 entries, zero mismatches or
  failures. One lacked a persistable cache file. Before the race,
  scripts/diag/disc_driver_coverage.py matched 834 of 935 older Monza
  driver calls by diagnostic hashes, including 155 of 209 over 5 ms
  (5,783 of 11,550 ms summed across workers). The remaining 54 slow calls
  are unresolved. Different guest layout, cache contents and refresh
  policy preclude an elapsed-time or FPS comparison.
  In that final smoke all 1,096 indexed recipes were ready at loading,
  0 rejected. RaceStart reached with active generation, no command
  reports or pipeline failures. There were 104 logged driver builds after
  the loading gate, four over 5 ms. The cache already contained shader
  stages from earlier tests, so this does not measure cold-start coverage.

**2026-12-17, release 0.6.4 (hotfix).** Tag `v0.6.4` = `14b8e64`: the motion-vector disc pass fix below. Built by `clean_build.py` from fresh clones with 0.6.3's training profiles (`51bbb99`; 0 functions lost their counts on either engine, 1,296 without a record). No release gate, no new measurements beyond the entry below, at the user's request. ZIP `project-tourline-5-v0.6.4-windows-x64.zip`, 134 files, 229,315,861 bytes, SHA-256 `8c91c569bf09688340472e57b1a38c9fa7dea052d7ab08aa223435c4ddc2c8c3`; Defender 0 threats; VirusTotal not run.

**2026-12-17, disc pass with frame generation: motion-vector variants (after 0.6.3).**

The user's 0.6.3 install (2.11, 1440p ultrawide, 4x MSAA, frame generation
2x, anisotropy 16) compiled over 1,000 shaders and pipelines loading Spa.
Its log: disc pass done (`race=1`), race profile `loaded 0 missing 1166`,
race prewarm `ready=0 rejected=4096` (its 0.6.2 race recipes, stale after
the 0.6.3 root signature change: once).

2.11 Monza, release exe, one boot each (`scratch/pv/<tag>`):

| run | race driver builds | driver ms | race compiles | FPS | late |
|---|---:|---:|---:|---:|---:|
| defaults, empty cache, full pass (`fresh211`) | 194 | 257 | 84 | 49.7 | 22.8% |
| user's settings, FG off (`uw211b`) | 900 | 688 | 84 | 46.8 | 31.6% |
| user's settings, FG 2x (`uw211a`) | 884 | 58,427 | 377 | 28.7 | 89.9% |
| user's settings, FG 2x, this fix (`uwmv1`, relink) | 935 | 12,183 | 90 | 41.9 | 45.2% |

- A new player at default settings gets what the release notes say: the
  empty-cache pass makes the race profile load (997) and the race is cheap.
- Ultrawide changes vertex shader text (edge stretch, `rsx_vp_decompiler.c`
  `RSX_ULTRAWIDE`), so the profile (learned at 16:9) names shaders an
  ultrawide cache never has: `missing` on the user's install, and with a
  default cache the loaded pipelines are not the ones drawn (900 builds).
  The pass compiles at the player's settings, so the builds stay seeded
  (0.7 s in all). Not changed.
- Frame generation (and DLSS) turn on motion vectors: scene draws use the
  `MV_CMASK_RT` pixel shader variant (one more output, `mv_wrap_hlsl`) with an
  R16G16_FLOAT target. The pass built only the plain variant. Now, with
  motion vectors on, it also compiles and seeds the motion-vector variant
  (`RSX_DISC_MV=0` old), the disc tag includes motion vectors only when on
  (players without FG/DLSS keep their tag; turning FG on runs one top-up
  pass), and a seed of a pixel shader with a two-channel output past target 0
  binds its targets (`RSX_PSO_SEED_OUTPUTS=0` one RGBA8 target).
- Cost: the pass seeds 39,941 pixel shaders instead of 19,978 (12.8 min
  instead of 6.6 on this PC, on a cache that had the plain variants).
- Left: 209 race builds over 5 ms (11.6 s). 119 of them use a pixel shader
  that built fast elsewhere and 198 a state that did: a shader-state pair the
  seed does not cover. Hypothesis, not tested: draws that do not write the
  motion-vector target (`MV_CMASK_WR` off, write mask 0) make the driver
  compile the variant again.
- `GT5BOOT_MENU_LIMIT=<s>` (gt5boot.ps1) waits longer for the menu, for a
  first-start pass in a harness run.

**2026-12-17, race pipeline step: missing cache files no longer block the marker.**

On the 0.6.3 release candidate both engines loaded their lists with 0
mismatches (01.04 999, 2.11 998), but 1-2 loaded pipelines had no recipe
or driver blob of their own: they were already resident from another
source in that boot, so nothing was written for them. Registration then
returned failure, the marker stayed without `race=1` and the step would
have run again (4-7 s) at every start. Every pipeline with files was
indexed (checked against the cache). Now such entries are skipped and
built on demand as before; only a failed index write asks for a retry.
Relinked 01.04 check on a copy of sc-disc1 (fix104): 999 loaded, 997
indexed, 2 skipped, marker `race=1`, Monza 57.3 FPS.

**2026-12-17, 01.04 race pipelines saved once (same feature as 02.11).**

01.04 now has its own numeric profile, `src/gt5p_disc_pipelines_v104.inc`
(1,500 pipelines, 40 states, 1,162 used in races; hashes and fixed-function
state only). The code picks the profile by executable (`target_profile`);
any other executable has none. It was learned from one cold Monza race on
a copy of the finished 01.04 disc cache (learn104a, 555 menu and 1,205
race recipes), with
`scripts/diag/disc_pipeline_profile.py <cache>/dxc-1.8.2502-sm60-v1 src/gt5p_disc_pipelines_v104.inc`.

One-time step on a copy of sc-disc1 (once104a, marker done, no race
flag): 999 loaded, 163 missing, 0 mismatches or failures in 7.3 s, 999
added to the race index. Later launches from copies of that cache against
the disc cache without a profile (`GT5P_DISC_SHADERS=0`), 01.04 replay
Monza route (fixed field), 40 s from RaceStart, private relink, ABBA order:

| Run | Profile | Race driver builds | Driver s | Race queued | Badge s | FPS | p99 ms | >20 ms % |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| base104a | none | 999 | 4.743 | 91 | 27.3 | 54.4 | 39.3 | 12.0 |
| once104b | saved | 67 | 2.484 | 19 | 11.9 | 57.3 | 34.3 | 6.0 |
| once104c | saved | 71 | 0.891 | 20 | 11.9 | 57.5 | 34.1 | 4.8 |
| base104b | none | 1000 | 2.299 | 92 | 26.5 | 56.7 | 34.6 | 7.7 |

Both pairs improved on driver builds, badge time, FPS and late frames;
p99 improved clearly in pair A and slightly in pair B. Zero command reports
or PSO failures. Monza only on 01.04, one machine, shared driver cache.
`scripts/test/disc_pipeline_scope.py` covers both profiles.

**2026-12-17, 02.11 race pipelines saved by the one-time disc pass.**

After the disc shader pass finishes, 02.11 now runs the race-only
pipeline selection once (`finish_race_profile`, `src/gt5p_disc_shaders.cpp`).
It also runs once on an install whose shader marker is already done.
Each verified pipeline whose recipe and driver blob are both on disk is
appended to the renderer's race index (`warmup-v1/race-v1.txt`,
`rsx_d3d12_backend_disc_register`). From then on the normal loading gate
prepares them during race loading, so later launches add no startup time.
The marker gets `race=1` only when every selected entry was tried, none
failed and the index write succeeded. Otherwise the step runs again at
the next start. A stopped pass (Enter) never records it. A new version,
driver or renderer resets the marker, so the profile is built again with
the shaders. Learned entries are kept and duplicates skipped. Setting
`GT5P_DISC_PIPELINES` keeps the old diagnostic behaviour (resident load
every boot, nothing saved). 01.04 has no profile yet and is unchanged. The
page shows "Race pipelines" while it runs.

One-time cost, resumed near the end of the 02.11 pass on a copy of
sc-disc211 (once-a): 998 loaded, 168 missing, 0 mismatches or failures in
6.75 s, 998 added to the race index, 0 missing cache files. Second
launches from copies of that cache, same save, car 37, release-object
relink, logging as in the entry below:

| Run | Track | Disc mode | Startup ms | Driver builds | Driver s | FPS | CPU ms/frame | p99 ms | >25 ms % |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| once-d | Monza | 1 (default) | 0 | 189 | 0.268 | 49.9 | 126.40 | 37.7 | 17.47 |
| once-c | Monza | 0 | 0 | 191 | 2.324 | 49.6 | 125.88 | 35.7 | 18.03 |
| once-h | HSR | 1 (default) | 0 | 226 | 8.100 | 48.5 | 112.75 | 39.7 | 20.80 |

Against that batch's baselines below (m0b: 888 builds, 48.1 FPS, 133.87
ms CPU/frame, p99 52.4; h0: 887 builds, 48.2 FPS, p99 44.3) this matches
the per-boot preload (m2/m2b, h2) without its 3.8-4.8 s at each start.
Driver seconds on HSR stayed higher than its baseline, as with h2. One
further Monza run (once-b, default mode) is excluded but kept: its test
wrapper was killed by the agent session about 50 s in, while the game kept
running. From then on it queued 2,272 shaders instead of about 700, built
781 pipelines and ran 37.6 FPS. The repeat (once-d) was normal. The cause
was not established. Single runs, opponents can vary, shared driver cache.
`scripts/test/disc_pipeline_scope.py` now also covers the one-time step
(runs once after a finished pass, retries on a failed write, skipped with
a diagnostic mode or another target).

**2026-12-17, 02.11 race-only pipeline preparation (opt-in).**

`GT5P_DISC_PIPELINES=2` includes any recipe seen in a race (also shared
menu/race recipes). Mode 1 remains the full profile and unset stays off.
The 1,166 selected entries of 3,884 produced 998 verified loads per boot,
168 missing pairs, zero hash mismatches or failures. A missing pair uses
normal demand compilation. Enter stops preparation. The cost applies on
each launch with the switch enabled. No update scan was required.

One private 02.11 relink with release objects, fresh copies of sc-disc211
and the same save seed, Arcade car index 37. Monza off/on then on/off,
High Speed Ring on/off between them. Tags prefixed ro211. Process CPU
sums all threads divided by actual frames sampled for 30 s from 2 s after
RaceStart. Driver counts and summed worker seconds start at race-prewarm
(including race load). Shader queue and driver logging and command checks
enabled. No command reports or PSO failures observed.

| Run | Track | Mode | Startup ms | Driver builds | Driver s | FPS | CPU ms/frame | p99 ms | >25 ms % |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| m0 | Monza | 0 | 0 | 902 | 72.480 | 41.3 | 185.22 | 57.1 | 33.44 |
| m2 | Monza | 2 | 4750 | 188 | 0.256 | 49.8 | 125.51 | 35.4 | 18.42 |
| h2 | HSR | 2 | 4704 | 231 | 10.513 | 48.0 | 113.90 | 37.7 | 22.07 |
| h0 | HSR | 0 | 0 | 887 | 1.761 | 48.2 | 114.80 | 44.3 | 21.27 |
| m2b | Monza | 2 | 3813 | 187 | 0.179 | 49.8 | 127.68 | 36.1 | 17.14 |
| m0b | Monza | 0 | 0 | 888 | 1.032 | 48.1 | 133.87 | 52.4 | 17.68 |

Monza CPU/frame and p99 improved both ways. The initial baseline had
exceptionally high driver time. The reverse pair saved 4.6% CPU/frame.
HSR p99 improved but FPS was flat, >25 ms slightly worse and total driver
time higher. Arcade opponents can vary. The replay harness only supports
01.04. Driver cache is shared, background interpreter preparation varied
(716 to 1,432 pipelines), and results are from one machine. Keep opt-in.

Offline comparison on the same recorded work: run
`scripts/diag/disc_pipeline_coverage.py <pre-race compiler cache> <session files...>`
on warmup-v1/race-sessions/*.txt. The full profile had 3,051 local
candidate pairs. Restricting to 998 lost two potential matches in m2
(984 to 982) and none in the other five recordings. Counts cover the
saved session snapshots and file presence only. Live hash verification
still applies. `scripts/test/disc_pipeline_scope.py` compiles the selector
with a recording backend and checks both modes, defaults and target guard.

**2026-12-17, 0.6.3, 02.11 first-visit shader experiments (both opt-in).**

The original 613 compiles covered the entire boot. 537 were already in the
last report before RaceStart. On a new Monza run with queue logging, 556
of 638 requests were outside the race scope, including all 37 vertex
shaders. Structural fragment IDs matched the disc catalogue for 294 of
601 requests. Installed update files covered 243 of 248 missing outside
race scope and just 4 of 59 missing in race scope.

- `GT5P_UPDATE_SHADERS=1` includes the installed 02.11 PDIPFS/9 tree in
  the normal disc pass. Both the local catalogue and its resume marker
  use a separate suffix for 02.11 (-211) and the expanded scan (-211-update).
  The lookup tests encrypted file prefixes for 16-bit entry indices with
  the executable's existing volume parameters. Only bounded model and
  track packs go through the normal SHDS parser. The lookup is heuristic,
  does not cover other directories, and cannot detect an in-place mod
  change after cataloguing. Missing programs still compile on demand.
  Test `scripts/test/disc_update.py` uses synthetic data.
- 21,146 candidate files, 4,987 models or packs. Catalogue grew from
  5,011 vertex and 30,641 fragment programs to 5,686 and 39,690.
  Scan 13.7 s, whole pass 344 s over a copy of the completed disc cache,
  8 rejected, zero reported seed failures. This includes reseeding the
  disc shaders and is not a clean-install timing.
- `GT5P_DISC_PIPELINES=1` independently prepares a 02.11 Monza profile
  before guest startup on each launch. Enter stops it. Up to eight
  workers. The profile from left211a has 71 fixed-function states and
  3,884 pipeline IDs with shader lookup hashes. No guest programs, shader
  bytecode or driver blobs. Only GPU-fetch pipelines with both local
  shaders and an exact current native hash can load. Mismatches and
  missing shaders fall back to the usual demand path. To regenerate,
  run `scripts/diag/disc_pipeline_profile.py <compiler-cache-dir> <output.inc>`
  against a private cache with learned menu and race recipes.

02.11 Monza, 40 s sample, isolated copies of sc-disc211 or up211a,
private relinks with release objects, RSX_CMD_CHECK, shader queue and
driver logging. Each row is a different boot. Counts below use shc-q
and pso-drv lines, split at the first race-prewarm message for driver
work, excluding explicit profile startup. Driver seconds sum worker
durations and can overlap. The GPU driver's own cache was shared.

| Run | Cache + profile | Preload s | Queued before / race | Driver builds before / race | Race driver s | FPS | p99 ms |
|---|---|---:|---:|---:|---:|---:|---:|
| left211a | disc | 0 | 556 / 82 | 2662 / 939 | 1.20 | 46.8 | 45.6 |
| left211b | expanded | 0 | 319 / 79 | 2645 / 933 | 20.98 | 44.0 | 55.6 |
| left211c | expanded + serial | 95.5 | 383 / 82 | 1009 / 196 | 16.82 | 46.8 | 48.7 |
| left211d | disc + parallel | 23.0 | 639 / 83 | 944 / 207 | 14.60 | 48.0 | 39.2 |

Serial loaded 3,413 and skipped 471 missing pairs. Parallel loaded
3,051 and skipped 833. Zero hash mismatches, load failures, command
reports or PSO failures observed. Cache naming and update opt-in were
finalized after the expanded scan. The race tests disabled the scan and
used copies of prepared caches. No clean install or 01.04 live retest.

Keep both optional. The update mostly covers loading. The profile moves
many driver builds out of the race but increases startup time and the
remaining builds can still cost more in total. One run per configuration,
variable cars, a shared driver cache and profiling on the baseline route
limit the comparisons. No reliable FPS or CPU gain established. Next
is a counterbalanced test of just race-scope recipes with a fixed field
and a second track, measuring driver time as well as counts.

**2026-12-17, 0.6.3 shader work: the game's shaders built from the player's disc before start (`src/gt5p_disc_shaders.cpp`, runtime backend).**

Request: a precompile option in F1 and a first-boot pass, also on the first
boot after updating to 0.6.3.

**Reading GT.VOL in the engine.** The format was derived from the player's
own files (not from GTToolsSharp's code: its sources say AI use is
prohibited, so its clone was deleted on seeing that notice) and checked by
decoding random entries in Python (`scripts/diag/gt_vol.py`, 20/20 and
10/10 with the 2.11 executable):
- every entry is XORed with a keystream of four rotating registers of 17,
  19, 23 and 29 bits. Their start values come from the entry's index, the
  CRC-32 of a name string and four polynomials. The string and the
  polynomials are read from the player's executable, in guest memory, at
  the addresses in `targets.json` `volume_key` (01.04 `0x015973C8`,
  `0x01921240`; 2.11 `0x013DEF28`, `0x0176D240`). No key is in the
  repository;
- the table of contents is the entry at 0x800 (seed 11: searched, not
  assumed), raw deflate behind little-endian `0xFFF7EEC5` and minus the
  size; its fourth tree (offset at +0xC) holds the stored entries in leaf
  pages (12-bit header 0x800 | count, 12-bit entry offsets), each entry
  `flags, index, [compressed size,] size, segment` in a prefix-length
  integer code; data starts at the first 0x800 boundary after the table.
36,450 entries, 22.5 GB decoded. Only MDL3 and PACB files hold SHDS tables
(measured over the whole volume, 15.7 GB of them); the pass reads the first
4 KB of every entry and decodes only those.

**The pass** runs on the present thread before the game starts, behind the
startup barrier (now also taken without Preload known shaders):
1. read the disc on cores - 1 threads (1 GB in flight at most), keep the
   distinct programs in `<cache>/disc-programs-v1.bin` (keyed by volume
   size and table hash; local, never shipped);
2. vertex programs first, then fragment programs by reference count:
   compile in the state rule 3 predicts (`rsx_d3d12_backend_disc_fp`/`_vp`)
   and seed each new stage on 10 seed threads (`pso_seed_ready`, throttled
   at 64 pending compiles and 512 queued seeds);
3. drain, then write `<cache>/disc-shaders-v1.txt`: `tag` (version and
   renderer setup: compiler, root signature, ultrawide, render height, high
   precision, sRGB mode, GPU and driver), `next`, `total`, `done`.
`GT5P_DISC_SHADERS` / `video.disc_shaders` (F1 > SHADERS > Precompile game
shaders): `1` when needed (default: no marker, another tag or unfinished),
`2` at the next start (then back to 1), `0` off. A player updating to 0.6.3
has no marker, so the pass runs at the first start; a later version, a
driver change or a renderer setting in the tag runs it again (cached
bytecode makes that mostly seeding). The marker is written every 256
programs, 1,024 behind, so a stopped pass resumes. Enter in the game window
stops it; the game then starts. The page shows two bars (disc, shaders),
total, elapsed, estimate and the driver stage count. Test harnesses set
`GT5P_DISC_SHADERS=0` (`gt5boot.ps1`).

**Measured** (01.04, i5-12400F + RTX 4060, empty cache on D:, NVIDIA
DXCache not cleared):

| | |
| --- | ---: |
| catalog | 5,012 vertex, 30,639 fragment programs (same as `disc_shader_catalog.py`) |
| disc read | 13.2 s (OS file cache partly warm) |
| build | 534 s: 19,977 pixel and 10,008 vertex seeds, 4 programs rejected |
| total | 9 min 7 s; cache 785 MB |
| resume from `next=34000` | 1.1 s |
| second start | skipped (no work, no log line) |

Cold Monza race afterwards (same exe, `p0run`), against the cold run
without disc shaders (`ds2-m`):

| | no disc pass | disc pass |
| --- | ---: | ---: |
| DXC compiles in the run | 1,343 | 123 |
| driver pipeline time, uncached | 46.9 s (912, mean 51.5 ms) | 17.5 s (1,682, mean 10.4 ms) |
| shader badge, whole run | 67.5 s | 40.0 s |
| badge at race start | 33.8 s | 11.8 + 5.9 s |
| FPS (40 s) | 53.4 | 53.8 |

The remaining cost is real pipelines per draw state (about 10 ms each once
their stages are seeded). One pass per machine is about 9 minutes here;
slower CPUs take longer. The NVIDIA shader cache keeps the seeded stages; a
player whose driver cache limit is small may lose some of them (not
measured). Not checked live: Enter to stop with a real key press.

**2.11** (relinked 0.6.2 2.11 objects, `volume_key` `0x013DEF28,0x0176D240`):
the pass reads the disc with 2.11's own parameters, 5,011 vertex and 30,641
fragment programs (the executables' own SHDS tables differ), 19,978 pixel
and 10,008 vertex seeds, 4 rejected, 8 min 59 s. Cold Monza (car 37,
random opponents) with and without it, same exe:

| | no disc pass | disc pass |
| --- | ---: | ---: |
| DXC compiles in the run | 2,572 | 613 |
| shader badge, whole run | 88.9 s | 64.2 s |
| longest badge | 39.1 s | 16.5 s |
| FPS (40 s after the start) | 34.3 | 47.2 |

No `PSO FAIL` or command-check lines in either. The driver times of this
pair do not compare: the no-pass run came after the 2.11 pass, whose seeded
stages were already in the NVIDIA cache (mean 7.7 ms against 51.5 ms on a
truly cold 01.04 run). The FPS window still contains the race start's
compiling in the run without the pass.

**2026-12-17, 0.6.3 shader work: sRGB per draw, unit types from the disc, preparation page (runtime backend, `src/gt5p_shaderbusy.cpp`).**

Question: close the sRGB gap left by rule mode (units 0-3 sRGB or linear
was most of its misses), then show the preparation before start properly.

**sRGB is per draw now** (`RSX_FP_DYN_SRGB`, default on; `=0` baked as
before). Every sampled unit, except depth copies and baked shadow units,
decodes when the draw's bit in b6 word 20 is set (`rsx_sd<u>()`), and the
output encode for an sRGB target is word 21. b6 grew from 20 to 24 dwords,
so the root signature changed: one full pipeline rebuild per player. The
car files explain why sRGB could not be predicted: a material binds the same
sampler slot to a colour texture or a data texture (the shader's parameter
table names `alphaMap`, `ambientMap`, `diffuseMap`, `specularMap` on one
unit), and the texture records (`TXS3`) hold format and size only.

**Unit dimension comes from the disc.** Each program's parameter table
(SHDS +0x2C, 0x48-byte records keyed by the program's metadata offset;
sampler lists at +0x14 and +0x38, entries name offset and type << 24 | unit)
gives the sampler type: 6 and 8 2D, 7 volume, 9 cube. Against Monza's live
states: every unit matched except one cube that was bound 2D (2,686 unit
uses). `scripts/diag/disc_shader_catalog.py` now writes `units.txt`
(structure, cube units, volume units) beside the programs; rule mode 3
(`RSX_SHADER_LIBRARY_RULE=3`, `RSX_SHADER_LIBRARY_UNITS=<units.txt>`) takes
dimensions from it and texel addressing from the code (rule 2); programs
not on the disc fall back to rule 2.

**Measured, cold runs of each track with this build** (live texts the
library pass reproduces; "reachable" is the pass with the run's own learned
states):

| | reachable | rule 2 | rule 3 | texts per program (rule 3) |
| --- | ---: | ---: | ---: | ---: |
| Monza (729 programs) | 583 | 512 (88%) | 567 (97%) | 1.00 |
| High Speed Ring (197) | 170 | 147 (86%) | 155 (91%) | 1.03 |

Before this change rule 2 reached 76% and 59%. Live programs needing more
than one pixel shader fell from 8 to 1 at Monza (learned states 178 to
129). Monza ran at 53.4 FPS cold (52.9-53.4 in two boots). 52 of Monza's
programs and 85 of HSR's are not in the disc catalog (built at run time).

**Preparation page.** The guest waits during the preparation before start
(Preload known shaders > Before start, or after a driver change) and nothing
has been presented, so the window was blank white with a small corner badge.
It is now a full-window page in the F1 page's style: a dark background, a
popup card with a bar for the menu set, one for the race set, the total,
elapsed time and an estimate (`g_rsx_startup_prep_menu` gives the split).
The three corner badges take the same look (black edge, grey panel, header
gradient, red marks; magenta colour key so black edges survive).
`GT5P_SHADER_BADGE_STYLE=0` paints the old pills; `GT5P_PREP_PAGE_TEST=<s>`
shows the page with simulated progress (checked live with a window capture).

Next: the precompile option in F1 and on first boot. The disc programs have
to come from the player's own GT.VOL; Prologue did this with a numeric
volume map and decryption parameters read from the player's executable
(Phase 178), which is the route to follow here.

**2026-12-17, 0.6.3 shader work: pixel-shader variants from the program (measurement; runtime library pass, diagnostic switches only).**

Question: the disc library pass made 3.4 pixel shaders per program where a
live run uses about 1. Are the extra ones weather or time-of-day states, or
can they be cut?

**They are the renderer's own states, not the game's.** A pixel shader's
text depends on per-texture-unit state the backend bakes in (cube, volume,
sRGB decode, texel addressing), plus output sRGB. The library pass tried
every learned profile (`fp-profiles-v2`) whose texture mask matched. Weather,
night or a different track use different programs, which the disc pass
covers anyway; they do not add variants of one program. The MSAA count is
in the profile but does not change the text (same bytecode with 4 and 0).

**Live use** (`RSX_SHADER_LIBRARY_LOG=<file>`, new diagnostic: one line per
attempt with the profile and the shader hash; compared with the live run's
bytecode names by `scripts/diag/disc_shader_variants.py`): of Monza's 698
reproduced programs 690 need one text and 8 need two; High Speed Ring 176
one, 7 two, 1 three.

**Units 4-15 are fixed by unit number** on both tracks: 11 cube, 14 sRGB
cube, 5/6/8/10 sRGB, 13 plain, 15 texel-addressed (the dither unit), 4 sRGB
or not. Units 0-3 vary, and the program shows most of it:

| Lookup in the program (units 0-3) | Live state |
| --- | --- |
| from the window position (input 0), or TXP/TXL | texel-addressed (65 of 65 from input 0) |
| from a texture coordinate, expanded (`_bx2`, normal maps) | linear (2 sRGB in about 250) |
| from a texture coordinate, not expanded | mostly sRGB (unit 0: 418 of 512; unit 1: 45 of 91) |
| from computed xyz, on two or more units | volume (the wheel blur pair) |
| from computed xyz, on one unit | mostly cube |

**Rule mode** (`RSX_SHADER_LIBRARY_RULE=2`, diagnostic): one state per
program from the unit table and those signals, no learned profiles.
`RSX_SHADER_LIBRARY_RULE_BOTH=<hex units>` also tries linear on the listed
low units; `RSX_SHADER_LIBRARY_RULE_U<n>` overrides a unit's states (`=1`
uses the table alone); `RSX_SHADER_LIBRARY_DRY=1` lists states without
compiling. Same programs, cold caches:

| States per program | Monza live texts reproduced | High Speed Ring | Per program (Monza / HSR) | Whole disc |
| --- | ---: | ---: | ---: | ---: |
| Learned, same run's profiles (upper bound) | 706 | 192 | 4.8 / 5.8 | 103,894 |
| Learned, the other track's profiles | 478 of 793 (60%, earlier entry) | | about 3 | |
| Rule, one state | 537 (76%) | 114 (59%) | 1.09 / 1.05 | 33,397 |
| Rule, units 0-2 also linear | 615 (87%) | 150 (78%) | 2.04 / 2.90 | 69,949 |

One rule state per program beats another route's learned profiles at a
third of the cost, and needs nothing learned (and so no profile from a
different MSAA setting). Whole disc with one state: about 33,000 pixel plus
10,000 vertex seeds, about 9 min on 4 seed threads instead of about 25, plus
about 6 min of DXC instead of 17 (extrapolated from the 50 ms seed and the
earlier pass).

**What is left** (Monza, one state): 72 sRGB guessed where the texture is
linear (unit 0: 51, unit 1: 21; specular and mask maps look like colour
maps to the program), about 30 single computed lookups guessed as cube that
are 2D or volume, 8 base-state programs, a few output-gamma-off and
texel-addressed cases. The sRGB answer is in the texture, not the program:
the car files carry each material's textures, so reading the texture
formats from the same files is the next step if 76% is not enough.

Tools: `scripts/diag/disc_shader_variants.py`. Test exe
`D:\pt5-063\gt5-063y.exe` (local). Runtime patch section refreshed;
fresh-apply check 139 files, 0 differences.

**2026-12-17, 0.6.3 shader work: shaders from the disc, coverage and cost (measurement; runtime library pass, diagnostic switches only).**

Question: with per-stage driver seeding, can the player's own disc supply
the shaders ahead of the first race? Measured on 01.04, cold Monza (full
field) and High Speed Ring, unpacked `GT.VOL` (GTToolsSharp 5.3.5, local only).

**Vertex programs are on the disc** (found 2026-11-13, re-checked): SHDS's
second table (+0x18 count, +0x20 table, 0x28-byte records; microcode at the
record's +0x10 offset, ending in the VP END bit). `GT.VOL` plus the
executable: 16,848 tables, 5,012 vertex programs, 30,639 fragment
structures (constants ignored), 88,596 defined pairs.

**Program level** (`scripts/diag/disc_shader_catalog.py`, `disc_shader_coverage.py`;
live side `RSX_FP_CATALOG`):

| Run | Live vertex programs on disc | Live fragment structures on disc | Live pairs, both on disc | Defined together |
| --- | ---: | ---: | ---: | ---: |
| Monza, boot to race | 270 / 270 | 702 / 749 (93.7%) | 803 / 873 (92.0%) | 299 (34.2%) |
| High Speed Ring | 128 / 128 | 137 / 197 (69.5%) | 158 / 259 (61.0%) | 67 (25.9%) |

248 of Monza's 270 vertex entries are the GPU-fetch variant. The fragment
programs not on disc are built or changed at run time (as in November).
Per-stage seeding needs each program on disc, not the pair, so the old 24%
pair ceiling does not apply.

**Compiled-shader level.** The renderer's offline library pass
(`RSX_SHADER_LIBRARY`, `GT5P_SHADER_PRECOMPILE_ONLY=1`) now also compiles
vertex programs (`RSX_SHADER_LIBRARY_VP=<dir>` of `vp_<hash>.bin`,
`RSX_SHADER_LIBRARY_VP_MODES` 0 plain / 1 GPU fetch, default both) and,
with `RSX_PSO_SEED_EARLY=1`, waits for every seed and prints
`[shader-library] seeds done` (diagnostic; the seed queue is throttled to
512). Compared by bytecode file with `scripts/diag/dxbc_coverage.py`:

| Library pass | Live Monza pixel shaders reproduced | Vertex shaders reproduced |
| --- | ---: | ---: |
| All 30,635 disc fragment programs, Monza's 178 learned state profiles | 722 / 793 (91.0%) | |
| Monza's programs, base states only (no profiles) | 24 / 793 (3.0%) | |
| Monza's programs, High Speed Ring's 90 profiles | 478 / 793 (60.3%) | |
| All 5,012 disc vertex programs, both variants | | 292 / 292 (100%) |

Pixel shader text depends on learned render-state profiles
(`fp-profiles-v2`); the 91% used profiles from the same run, so it is an
upper bound, and another route's profiles reached 60%. Vertex shader text
depends only on the microcode and the fetch variant.

**Cost** (12 logical CPUs, 6 DXC workers, 4 seed threads, RTX 4060):

- Full fragment pass: 103,894 pixel shaders (3.4 per program; Monza used
  1.06 per structure), 1,002 s, 1.2 GB of bytecode.
- Vertex pass: 10,024 shaders (both variants), 121 s while seeding.
- Seeds: 13,249 (3,241 pixel, 10,008 vertex) in 664 s of driver time summed,
  50 ms each; 0 failures. The new exe's NVIDIA cache files grew by at most
  512 MB.
- Whole disc, extrapolated: about 114,000 seeds, about 95 min of driver time
  (about 25 min on 4 threads), plus the 17 min DXC pass; driver cache
  roughly 4-5 GB (unmeasured; NVIDIA's size limit not checked).

**Effect on a cold Monza load** (`dseed`: a never-run exe name whose driver
cache holds only the library seeds of Monza's 729 fragment programs and all
5,012 vertex programs, shader cache holding the library bytecode only)
against `seedoff` (same build family, cold):

| Run | FPS | Late | Menu badge | Race badge | Shader compiles | Driver builds |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| seedoff | 55.1 | 13.8% | 21.1 s | 40.1 s | 1,243 | 787, 47.8 s, mean 60.7 ms |
| dseed | 54.3 | 16.1% | 10.7 s | 24.2 s | 156 | 1,399, 12.5 s, mean 9.0 ms |

No PSO FAIL, no CMD_CHECK. One run each; FPS and late frames are within the
boot-to-boot spread. The race badge is still 24 s: more draws reach real
pipelines (1,399 builds), and new content keeps arriving after the start.

**Which programs belong to which car or track: from the files.** Each
SHDS table lives in a model file, and the file names the content
(`scripts/diag/disc_shader_map.py`). Of Monza's live fragment programs, 600
are in car files only (`car/race/<car id>`, `car/hq/<car id>`; 1,088 cars,
about 52 fragment programs per file), 52 in wheels, 26 in characters, 3 in
the track. Track vertex programs are in the track's files (`crs/c<id>`, 48
of Monza's); track fragment programs are mostly not on the disc as SHDS
(built at run time). Car and track lists are linear (about 1,088 cars and
357 track ids), not car x track combinations, because stages seed
independently.

Kept local, game-derived: `D:\pt5-063\vol` (unpacked volume), `disc-cat`,
`disc-map.json`, live catalogs. Nothing is enabled by default.

**2026-12-17, 0.6.3 shader work: seeding when the DXBC is ready, vertex seeds (runtime D3D12 backend, off).**

Vertex shaders seed too. `RSX_PSO_SEED=4` (diagnostic, with
`RSX_PSO_SEED_AB=1`) builds each new vertex shader into a throwaway pipeline
with a generic pixel shader (reads only `SV_Position`), the fixed state and
a guessed input layout: the guest's 16 `ATTR` elements when the bytecode
names `ATTR`, none for vertex shaders that fetch their own vertices. Cold
Monza (`seedvs`), real builds of a new vertex shader:

| | pixel shader known | pixel shader new |
| --- | --- | --- |
| Unseeded, median | 109.1 ms, n=21 | 120.6 ms, n=70 |
| Seeded, median | 0.8 ms, n=19 | 49.6 ms, n=92 |

A few seeded ones still cost 50-85 ms (p90 84.7): probably a guessed layout
that differs from the real one. 0 failures.

Seeding at the moment the DXBC is ready (`RSX_PSO_SEED_EARLY=1`): the compile
worker queues the bytecode for two low-priority `pso-seed` threads, vertex
shaders first. Gate (`RSX_PSO_SEED_GATE=1`): an uncached build whose new
shader another thread is building waits for it (up to
`RSX_PSO_SEED_WAIT_MS`, 400; never on the frame thread; no wait while
holding a claim). `[pso-seed]` reports both. Cold Monza, one build, each run
on its own exe copy:

| Run | FPS | Late | Interpreted draws | Race badge | Real driver builds |
| --- | ---: | ---: | ---: | --- | --- |
| off (`seedoff`) | 55.1 | 13.8% | 599k | 40.1 s | 787, 47.8 s |
| seeds and gate (`seedon`) | 53.9 | 18.1% | 755k | 43.8 s | 1,018, 23.3 s (14 s of it waits) + 76 s of seeds |
| gate only (`gateon`) | 55.0 | 13.4% | 603k | 39.8 s | 832, 53.7 s (9.7 s waits) |

0 PSO FAIL, 0 CMD_CHECK in all. Both stay off. Why seeding did not help:
the draws queue their real pipelines the moment the DXBC is ready
(`pso_defer_kick`), so a seed then is not ahead of the need; it only runs the
same driver work on two more threads, and the race start is CPU-bound (more
builders did not help either, step 5). The race badge is paced by new
content: new pipeline keys arrive for about 30 s of the race (180, 700, 636,
118, 226, 195 misses per 5 s) and the queue drains as fast as they come.
Seeds only pay when they are built before the content is drawn: at loading
(RaceLoad to RaceStart is about 32 s here), in idle menus, or from the disc
once.


**2026-12-16, 0.6.3 shader work: seeding the driver with a pixel shader (runtime D3D12 backend, diagnostic).**

Question: does the driver keep a pixel shader's native compile across vertex
shaders and render state, so one throwaway pipeline per new pixel shader
(built with a generic vertex shader and a fixed state) makes its real
pipelines cheap? `RSX_PSO_SEED` (default off) builds that pipeline before the
first uncached build of each new pixel shader and logs `[pso-seed] seed_ms=
real_ms= vsnew=`. Modes: `1` generic vertex shader with the real state, `2`
generic vertex shader and a fixed state (one R8G8B8A8 target, no depth, no
blend, one sample), `3` real vertex shader and the fixed state. The generic
vertex shader has no inputs and no resources and writes the full guest
output signature (`SV_Position`, `COLOR0/1`, `FOG`, `TEXCOORD0-9`), so it
links with any guest pixel shader under the guest root signature.
`RSX_PSO_SEED_AB=1` seeds only half of the new pixel shaders (a hash bit) and
logs the other half unseeded, as a same-run control.

One cold Monza run, mode 2 with the control (`seed2`), real builds of a new
pixel shader:

| | vertex shader known | vertex shader new |
| --- | --- | --- |
| Unseeded, median (mean) | 60.9 ms (82.4), n=114 | 114.9 ms (124.5), n=97 |
| Seeded, median (mean) | 0.6 ms (2.7), n=120 | 60.7 ms (66.1), n=95 |
| The seed itself, median | 55.7 ms | 50.6 ms |

0 seed and 0 real failures, 0 PSO FAIL. The driver compiles and keeps each
shader stage by itself; linkage and render state cost almost nothing. A
pixel shader can be prepared without knowing its vertex shader or state, and
the vertex shader's half of a new pair (about 55-60 ms) is separate, so it
can presumably be seeded the same way with a generic pixel shader (not
measured). Seeding inside the build call only moves the cost; the gain comes
from doing it earlier (when a pixel shader's DXBC is ready, at loading, or
for the whole disc once). Persistence of the seeded compile across boots in
the driver's disk cache is not measured.

**2026-12-16, 0.6.3 shader work, step 5: repeat loads, driver pipeline cost, cheaper pending draws (runtime D3D12 backend).**

01.04 Monza route (menus, car list, race), private caches. A cold driver
cache is made by copying the exe under a new name: the NVIDIA cache is keyed
per exe. The NVIDIA cache on this machine (`%LOCALAPPDATA%\NVIDIA\DXCache`)
is about 66 GB, mostly from these runs; it belongs to the driver and is left
alone.

Repeat loads on step 4's cache:

| Load | FPS | Late | Pixel shaders queued | Race shaders | Race badge | PSO FAIL |
| --- | ---: | ---: | ---: | ---: | --- | ---: |
| 1 (cold) | 53.4 | 17.2% | 1036 | 516 | - | 0 |
| 2 | 57.6 | 4.7% | 176 (155 new programs) | 30 | 5.5 s, 88 items | 0 |
| 3 | 56.8 | 6.0% | 103 (98 new programs) | 5 | 0.9 s, 14 items | 0 |

- What loads 2 and 3 still compile is new content (menus differ per boot),
  not repeats.
- Driver pipelines with a stored blob are cheap: load 3 made 742 for about
  141 ms in all.

Driver build cost (diagnostics, off by default):

- `RSX_PSO_TIMING=1` now prints `[pso-driver]`: the count, time and
  concurrency of driver builds without a stored blob.
- `RSX_PSO_DRVLOG=1` logs one line per such build: PS, VS and state hashes,
  and ms.

A cold load spends 50-87 s of builder-thread time in the driver (about
900-1,200 builds, mean 50-90 ms). Most of it is the first build of each new
pixel or vertex shader:

| Build kind (cold, step 4 on) | Builds | Median ms | Total ms |
| --- | ---: | ---: | ---: |
| New PS and new VS | 162 | 112 | 21,340 |
| New PS, known VS | 238 | 58 | 18,304 |
| Known PS and VS, new state | 374 | 0.1 | 12,273 |
| Known PS, new VS | 47 | 105 | 5,510 |

- The driver reuses a compiled shader across render state (median 0.1 ms),
  but some state changes still recompile it.
- The shader-text modes barely change the total. Per cold load:
  - steps 3+4 on: 60 s;
  - old texts: 63.5 s;
  - per-draw samplers off (`RSX_FP_DYN_SAMPLERS=1`): 62 s;
  - dynamic units off: 53.5 s.
  The boot-to-boot content spread is larger than these differences.

Things that did not help (Monza cold, `RSX_PSO_LOOKUP_PROF=1`):

| Setting | Driver builds, mean | Concurrency | FPS | Late |
| --- | ---: | ---: | ---: | ---: |
| Baseline (4 builders, idle priority in races) | 61 ms | 2.58 | 54.8 | 14.8% |
| `RSX_PSO_DEMAND_THREADS=7` | 92 ms | 3.75 | 54.1 | 16.9% |
| `RSX_SHADER_WORKERS_RACE=0` (no compile cap) | 73 ms | 2.79 | 51.6 | 24.4% |
| `RSX_SHADER_WORKER_PRIO_RACE=same` | 47 ms | 2.75 | 53.0 | 18.0% |

The race-start queue (300-370 pending) drained over about 25-30 s in every
case. More builder throughput does not shorten it; it appears to follow new
content entering view. Defaults are unchanged.

What does cost frames: the replay thread's per-draw work for draws whose
pipeline is pending, 4-7 ms a frame at the race start against about 1.2 ms
warm. `RSX_PSO_LOOKUP_PROF=1` (diagnostic) splits it per frame. Two fixes,
both on by default:

- Interpreter encode cache (`rsx_fp_interp_backend.inc`).
  - 4,096 slots, chosen by a mixed hash (`RSX_SHADER_INTERP_ENC_HASH=0`:
    the old 512 slots by address bits, where programs 8 KB apart evicted
    each other).
  - The compare skips constant payloads, which the encoded image leaves out
    and GT5 patches every frame (`RSX_SHADER_INTERP_ENC_CODE_ONLY=0`: every
    byte).
  - Misses 30% to under 1%. Interpreter prepare per draw 3.0 to 1.2 us.
- Pending memo (`RSX_PSO_PENDING_MEMO=<frames>`, default 2, `0` off).
  - A draw found pending is answered pending again for 2 frames from a hash
    of its raw inputs, skipping the key build and two locked queue lookups.
  - About 75% of pending lookups hit it.
  - Not used while a frame waits on a draw (that wait promotes the job).

Cold Monza, peak race-start pipeline block per frame 6.8 to 5.3 ms. Run
totals: FPS 54.2 to 54.8, late 16.8% to 14.8%, frames with more than 8 ms
of pipeline work 71 to 53. One run each: within the boot-to-boot spread
for FPS. 0 PSO FAIL, 0 CMD_CHECK, race renders normally.

**2026-12-16, 0.6.3 shader work, step 4: texel scale and samplers per draw (runtime D3D12 backend).**

Measured like step 3 (01.04 Monza, cold load 1, private empty cache).

- Texel scale (`RSX_FP_DYN_SCALE`, =0 old). Every sampled 2D unit 4-15
  multiplies its coordinate by `rsx_texscale_hi`. That value is already
  uploaded per draw: 1/size for a texel-addressed texture, 1.0 otherwise.
  The text then no longer depends on which units are texel-addressed.
  - The dither and host-pixel tests for units 4-15 also require a scale
    below 1.0, so normal units are left alone.
  - Excluded units, keyed as before: cube, volume, baked shadow, and
    per-draw shadow/border units.
- Samplers (`RSX_FP_DYN_SAMPLERS`, default 2; =1 step 3: per-draw units
  only; =0 static bank). Every sampled unit reads its bank index from `b6`
  and samples through the 16-entry sampler table. The sampler bank leaves
  the pipeline key.
  - A text that still names a per-draw unit's old register (buffer full)
    is refused, since it would take bank entry 0.

| cold load 1 | pixel texts | programs | texts per program | extra texts | FPS | GPU median |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| step 2 | 1,490 | 969 | 1.54 | 521 | 52.2 | |
| step 3 | 1,280 | 977 | 1.31 | 303 | 52.6 | 4.03 ms |
| scale only | 1,162 | 882 | 1.32 | 280 | 53.3 | 4.18 ms |
| step 4 | 1,036 | 990 | 1.05 | 46 | 53.4 | 4.05 ms |

- The scale alone moved the split to unit 15's sampler: texel-addressed
  noise uses another bank entry. Per-draw samplers removed it.
- No compile or pipeline failures, and the race and close-up shots look as
  in step 3.
- Left: 46 extra texts, from shadow/border units learned during this session
  (per-draw from the next one), sRGB and dither, and 22 other.
- Variant prediction is now mostly moot: a program has one text. The cost
  that remains is driver pipelines, one per program and output state (659
  built after the loading gate). Programs per load vary with content
  (882-990), so total compiles are not comparable between runs; texts per
  program are.

**2026-12-16, 0.6.3 shader work, step 3: shadow compare, border and sampler per draw (runtime D3D12 backend).**

Measured like steps 1 and 2 (01.04 Monza, cold load 1, private empty cache,
harness mouse off, relinked exe with `RSX_SHADER_INTERP_CLASSES_BUILTIN=1`
by hand).

What changed (`RSX_FP_DYN_UNITS`, default 2; `=0` old baked texts):

- A program's texture units that may need a shadow compare or border
  addressing are now decided per draw, not baked into the pixel text. Their
  samples go through small wrappers that read 20 root constants (`b6`,
  last root parameter): shadow-unit bits and compare function, border bits,
  the sampler bank index of each unit, border colours. The shadow wrapper
  branches to the 2x2 (or soft) compare only when the unit is a depth
  texture for this draw.
- Which units: those the program samples with projective `TXP` (shadow
  maps; `rsx_fp_texture_proj_mask`), plus units learned in play
  (`warmup-v1/fp-dyn-units-v1.txt`, one line per program and unit mask,
  used from the next session; `=1` learned only). Cube, sRGB-high and
  texel-addressed units stay baked.
- Those units' samplers come from a 16-entry sampler table (space 2, the
  interpreter's sampler heap, same order as the static bank) indexed per
  draw (`RSX_FP_DYN_SAMPLERS`, =0 off). Static samplers cannot be indexed
  dynamically: the driver refused those pipelines (E_INVALIDARG, "sampler
  range not fully bound").
- The root signature changes, so every pipeline is rebuilt once after the
  update. `RSX_SHADOW_SHOW` forces the old texts.

| cold load 1 | pixel texts | programs | texts per program | race pixel compiles | race badge | FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| step 2 | 1,490 | 969 | 1.54 | 797 | 45.3 s | 52.2 |
| step 3 | 1,280 | 977 | 1.31 | 548 | 39.7 s | 52.6 |

Extra texts of an already compiled program 521 -> 303 (-42%); 0 compile
and 0 pipeline failures. Race-start shots: car shadows on the road as
before. Of the 303 left, 230 differ by texel-address scaling of a high
unit (mostly unit 15, the dither noise), 48 by a baked unit 13 sampler
(sampled with `TEX`, learned this session), 23 by learned shadow/border
units; the rest are sRGB/dither and other bits.

**2026-12-16, 0.6.3 shader work, step 2: interpreter classes, pending vertex shaders, menu baker; tier and adaptive cap rejected (runtime D3D12 backend).**

Measured like step 1 (01.04 Monza, gate settings, private empty cache per
set, loads in a row, harness mouse off; exe relinked from the 0.6.2
release objects with only the backend recompiled, so GT5 defaults set in
`src/main.cpp` were passed by hand).

Kept (default on unless stated):

- Shipped interpreter classes (`RSX_SHADER_INTERP_CLASSES_BUILTIN=1`, set
  for GT5 by `src/main.cpp`; runtime default off). 396 rows of native output
  state (format, blend, mask, cull, stencil, sample bits; no program or game
  bytes), the union of the classes learned in earlier play
  (`warmup-v1/interp-classes-v1.txt`), in `rsx_interp_classes_builtin.inc`.
  A first start prepares them in the background like learned ones (716
  pipelines at 4x MSAA, 2.75 s, lowest priority). Cold load 1: interpreter
  fallbacks 2,122-8,450 (three earlier cold loads) -> 5, draws waiting for an
  interpreter pipeline 2,945-8,652 -> 142. `INTERP_PREP_MAX` 2048 -> 4096.
- Pending vertex shaders (`RSX_PSO_DEFER_VS`, =0 old): a draw whose vertex
  shader is compiling is drawn by the vertex interpreter as before and its
  pipeline description is kept once (deferred record v2, keyed by the
  vertex source key); completed when both shaders exist. Cold load 1: 190
  such records, all completed.
- Menu baker (`RSX_PSO_BAKE`, =0 off): while the menus are idle (no compile
  pending, no race, no startup pass) the pipeline worker builds driver blobs
  for race-set members that have none, up to 4 ms a turn. Load 2: 367 made
  during boot, before the race; the loading gate then took 0.6 s.
  `[pso-bake]` lines.
- `RSX_SHADER_QLOG=1` (log each queued source) or `=<dir>` (also dump it):
  diagnostic. `[gfkse-block]`: a game `gFKsE` syscall over 100 ms (frame CSV
  on only).

Measured, not kept on:

- Two-tier compile (`RSX_SHADER_TIER=1`, default off): fast `-Od` first,
  optimised copy in the background. Menu compiles 680 -> 1,322, race badge
  45.3 -> 47.5 s, no FPS gain. Offline on 120 dumped sources (SDK dxc.exe,
  41 ms of which is process start): `-O1` median 40 ms, `-Od` 46 ms, DXIL
  7.8 -> 25.3 KB. DXC is cheap; the cost is the driver's pipeline build
  (`[pso-hitch]` 50-400 ms each), which `-Od` does not shorten.
- Adaptive in-race compile cap (`RSX_SHADER_WORKERS_RACE=auto`, opt-in;
  default stays 2). With a floor of 1 it sat at 1-2 in the race start and
  slowed the drain; with a floor of 2: race badge 41.2 s against 42.3 s
  fixed, cold-race FPS 51.5 against 54.3 (spread several FPS). Race-start
  late frames are not the compile threads: GPU median 4.6 ms in every run,
  walker about 17 ms.

Point 1 (menus compile on every load): confirmed new content. With every
queued source dumped, loads 2 and 3 compiled 233 and 115 menu pixel
programs never queued before (15 and 11 re-texts of known programs).

Variant fan-out (for later, not changed): 647 of 1,896 pixel texts (34%)
are another text of a program already compiled. 557 of the 647 differ
only by the shadow-compare and border wrappers of one unit (`s_pso_shd`,
`s_pso_border`), 337 also by texel-address scaling. Making those runtime
per-unit flags would remove about 30% of cold pixel compiles; it changes
every text (one full recompile for every player), so it needs its own
release step.

315 ms frame of step 1: the walker waited 310 ms on the main thread, and
`gFKsE` sat in syscall 107 (`sys_cond_wait`) for 272 ms. Other loads show
100-250 ms `sys_cond_wait` blocks of `gFKsE`, mostly during loading: game
side, not the renderer.

| Cold set | load 1 interp fallbacks / waits | load 1 race badge | load 1 FPS | load 2 race badge | load 2 FPS |
| --- | --- | --- | --- | --- | --- |
| step 1 | 4,829 / 5,541 | 42.3 s | 54.3 | 13.7 s | 56.3 |
| + VS records, cap floor 1 | 8,450 / 8,652 | 45.3 s | 52.2 | 15.3 s | 56.8 |
| + tier | 2,122 / 2,945 | 47.5 s | 52.5 | 13.1 s | 57.4 |
| + VS records, shipped classes, cap floor 2 | 5 / 142 | 41.2 s | 51.5 | 15.6 s | 55.7 |

Interpreter fallbacks and waits vary a lot between cold loads (2,122-8,450);
with the shipped classes they are near zero. 2.11 and the normal exit path
not run.

**2026-12-16, 0.6.3 shader work, step 1: record what was drawn while its shader compiled (runtime D3D12 backend).**

Measured on 01.04 Monza (`gt5boot -Monza -Settle 40`, gate settings, a
private empty shader cache, three boots in a row, harness mouse pointer
off). Before: a cold race draws about 1,320 pipelines, but load 1
recorded only about 740. A draw whose pixel shader was still compiling
returned before its pipeline description existed, so it got no recipe,
no race/menu membership and no session entry. Load 2's loading gate then
prepared about 750 and built the rest in the race again.

Changes, each with a switch (all default on):

- `RSX_PSO_DEFER` (=0 old): the pending draw fills its description with
  an empty pixel-shader slot and keeps it. When the shader finishes, the
  pipeline worker completes it, writes the recipe and learns it in the
  scope it was drawn in (race index, menu index, the race's session).
  Records still waiting are saved every 10 s and at exit to
  `<cache>/pending-v1/pipelines.bin` and completed by the next run
  (dropped after three runs). `[pso-defer]` lines count them.
- `RSX_SHADER_VS_FIRST` (=0 old): vertex shaders go to the head of the
  compile queue and past the in-race compile cap. A draw whose vertex
  shader is pending is skipped before any description forms
  (`vs_pending_skips` in `[pso-defer]`).
- `RSX_SHADER_JOURNAL` (=0 off, `RSX_SHADER_JOURNAL_MS` 1000): sources
  queued over 1 s are written to `<cache>/pending-v1/<hash>.job`; the
  next run queues the ones still missing (`[shader-journal]`).
- `RSX_PSO_RECIPE_EARLY` (=0 old): a queued pipeline's recipe is written
  when it is queued, not when its driver build finishes.

| Boots (fresh cache each set) | load 1 session | load 2: race new driver pipelines / compiles / race badge | load 3: race badge | FPS 1/2/3 |
| --- | ---: | --- | --- | --- |
| 0.6.2 release exe | 742 | 577 / 23 / 15.1 s | 6.5 s (44 items) | 55.1 / 56.3 / 57.4 |
| deferred records only | 657 | 676 / 18 / 17.6 s | not run | 53.7 / 52.7 / - |
| deferred + vertex first + periodic save | 826 | 376 / 24 / 13.7 s | 2.9 s (37 items) | 54.3 / 56.3 / 57.4 |

The race set prepared by load 2's gate grew from 748 to 1,051, all with
stable hashes (26 of the previous set unused). The gate now also builds
driver blobs for recipes that never had one: 0.4 s became 4.8-6.4 s of
loading once; load 3 reads blobs. Boot-to-boot spread is several FPS, so
the FPS column shows no change.

Still open, measured: about 370 race pipelines of load 1 remain
unrecorded; menus compile 150-650 shaders on every boot, also on load 3
(cause unknown: the source keys differ from load 1's, or the menus show
different content each boot); load 2 had one 315 ms frame (not looked
at). The harness kills the game, so the exit path did not run in these
tests; the periodic save carried 31 records into load 2. 2.11 not run.
Plan: `docs/plan-0.6.3-shaders.md`.

**2026-12-16, opening movie stuck after a skip (0.6.2 release gate, runtime cellVdec).**

The 0.6.2 release gate's second `solo_tt_104` run stayed on the opening
movie screen: the game kept flipping (80 draws a frame), but its loader
never went on (`CreateTask` count stuck at 676). It appeared only with
the gate's settings (vsync off, `RSX_PRESENT_SYNC=0`).

- Soak, gate settings, movie skip by `PAD_SKIP_MOVIE`: unfixed 0.6.2
  about 7 hangs in 77 boots (1 in 20, 2 in 6 with `SPU_COH_STRIPE=0`,
  1 in 9 with `GT5P_MOUSE_POINTER=0`, others while tracing); 0.6.1 0 in
  40. Default settings: 0 in 20. The user had seen occasional stuck boots
  on older builds too, so 0.6.2 made a rare race likelier rather than
  creating it.
- Stall stacks (`GT5P_THREADS=2 GT5P_STALL_STACKS=1`): the movie
  teardown is a join chain (thread 32 joins PDI 42, 42 joins 45, 45 joins
  41), and PDI 41 waits on lwcond `0x4FBF40D8` for a decoded picture that
  never comes. `PS3_LWCOND_TRACE=1`: 45 signals, 41 wakes and waits again.
- `VDEC_TRACE`/`DMUX_TRACE` on a hang: the skip resets the demuxer, the
  game drains with `GetPicture` and calls `EndSeq`, but the decoder still
  had access units queued ahead of the end command. 185 pictures pushed,
  177 taken: all 8 picture slots full, the decoder thread blocked in
  `push_picture`, so it never reached `EndSeq` and never sent SEQDONE.
  Audio's sequence did end (`[cellAdec] sequence done: 149 AUs`).
- Fix (runtime `libs/codec/cellVdec.c`, `VDEC_END_UNBLOCK=0` old): when
  the picture queue has been full for 200 ms and an `EndSeq` is queued,
  pictures still to come are dropped so the sequence ends. A playing movie
  is never affected: the drop needs an end command already queued.
- Experimental relink of the 0.6.2 release objects with the fix: 40 of
  40 boots clean with gate settings. In a 12-boot run with logs kept,
  `EndSeq` normally arrived with 1-4 pictures queued; once it arrived with
  8, the unblock fired, and the sequence ended (189 AUs, 185 pictures).
- Seen while reading, not changed: `spurs_taskset_add_task` updates task
  bitsets without `ts_lock`, which `spu_taskset_task_exited` takes. No
  duplicate task start was observed.
- Release inputs, for the record: the training checkout needs FFmpeg,
  DXC and SDL2 copied in (`third_party`), and 2.11 saves at boot, so the
  release script reseeds the save before each PGO route.

**2026-12-16, #119 (2.11 "exited with code 1") and #82 (gears on any device).**

#119. The report (2.11, Master Mod plus an engine sound mod, GT-R time
trial at the Nürburgring, 0.6.1) ends with `[guest-eh] throw of type
0x016BBAC0 not delivered: frame 4 (0x00A3A98C in 0x00A3A984) ends the
search`, then terminate. The type is `std::length_error` (typeinfo name
`St12length_error`).

- The port's guest exception search (`src/gt5p_guest_eh.cpp`) reads each
  frame's saved LR. `func_00A3A984` was reached through `bctrl`, and the
  lifter emitted `bctrl` (and `blrl`, `b<cond>ctrl`, `b<cond>lrl`) as a bare
  `ps3_indirect_call` without setting LR, which `bl` and the hardware do.
  The callee saved the stale LR `0x00A3A98C`, left by its own prologue's
  call to the register-save helper. That address is in no call-site range
  of the function's LSDA (dumped from `.eh_frame`), so the search stopped.
- The real return address `0x00A3A9C0` is in call site `0xA3A9BC-0xA3A9E4`,
  which has no landing pad, so the search goes on to the caller and on to
  the script native-call wrapper `0x009DA95C`, the armed catch site. On a
  console that is where it lands.
- Fix, in the runtime's `tools/ppu_lifter.py`: those forms store
  `ctx->lr = <insn + 4>` before dispatching. `PPU_LIFT_ICALL_LR=0` at lift
  time gives the old code. **Re-lift both targets after pulling** (PPU lift
  plus its post-lift steps). Test `scripts/test/ppu_icall_lr.py` lifts a
  synthetic ELF both ways.
- Re-lift checks: 2.11 80,566 functions and 01.04 84,813, unchanged. Every
  diff line against the previous lift is an LR store, apart from two
  `extern` lines the header already declares (and a CRLF-only difference in
  one 01.04 chunk's old copy).
- 01.04 Monza race (scripted route, unlock FPS): reached the race, 68.1 FPS
  over 20 s, picture normal, no `[guest-eh]`, recursion-cap or missing-entry
  lines.
- Not checked: the reporter's route (the Master Mod is not on this
  machine). Delivery only means the game handles the `length_error` as a
  console would; why it was thrown (possibly the mods' data) is not known.
  The PGO profiles are stale for the re-lifted chunks.

#82. A G27 H-shifter on its own USB adapter, beside a G923. The runtime
already reads up to four extra DirectInput devices as buttons 129..256 and
has gear1..gear6/gearr bindings; F1 did not offer them, and an adapter that
Windows lists as a gamepad was skipped.

- F1 > WHEEL MAP has Gear 1-6 and Reverse rows (27 slots, 14 to a column),
  captured from any device's button like the others.
- `wheel.aux_devices` / `PS3_WHEEL_AUX=<name>;<name>` opens devices whose
  name contains one, gamepads included (runtime `wheel_host_win.c`).
- The WHEEL / WHEEL MAP telemetry line shows the first opened extra device
  and the number of a held button 129+.
- Not checked with hardware. See docs/wheels.md.

**2026-12-16, mouse pointer on 2.11 and the Master Mod.**

- The 2.11 `mRenderContextPS3` vtable is `0x016F34B0` (typeinfo
  `0x016F3904`, found from the class name; the same search gives 01.04's
  `0x0186FE80`).
- Its layout differs from 01.04's. The property accessor stubs (01.04
  `0x00FC64D4`, 2.11 `0x00DF8BE8`) read follow_cursor at +0x32C/+0x32D
  instead of +0x328/+0x329, and +0x32D becomes +0x331; +0x1D1/+0x1D2 do not
  move. A raw dump of the shown context on the 2.11 top menu
  (`GT5P_MOUSE_PTR_DUMP=1`) put the focus rect at +0x304 (339,910-479,1045),
  the ratios at +0x314, the target at +0x320 (409,987.5) and the drawn
  position still at +0x1DC/+0x1E8 (409.3,987.5).
- `gt5p_mouse.cpp` takes every field through one shift
  (`render_context_shift` in config/targets.json, `GT5P_RC_SHIFT`, 2.11
  "4,0", 01.04 none).
- Scripted 2.11 runs (window shots each second):
  - top menu: icons every 186 px from x 339; the highlight walked to the
    cursor and back; a left click on the third icon opened Course Maker;
  - Course Maker (the same context, about 12 s to load): the highlight moved
    card to card and the list scrolled down a row to reach the cursor; right
    click moved the focus to Exit, as Circle does;
  - Master Mod 2.0.0 (`PS3_FS_OVERLAY` on the installed mod): its top menu
    starts at x 153 and navigates the same way; a click opened Online Race's
    popup, whose five rows the highlight walked down; right click closed it.
- 01.04 rebuilt with the shift code: the same taps and click as before.
- Not checked: a real mouse on 2.11, other 2.11 screens.

**2026-12-16, PC mouse drives the menus' arrow (01.04, default on, F1
setting).**

The day before (entry below) GT5 was shown to poll a USB mouse, but
nothing in the menus moved. Two measurements settled why and gave a way
round it.

- Nothing in the menus reads the mouse. A runtime read guard
  (`PPU_GUARD_READ=1` with `PPU_GUARD_EA`, new: the guarded page also
  faults on reads, and reports say READ or WRITE) on the seven
  `PDISTD::Mouse` records (`0x01A902B0 + 0x6C*i`), with synthetic mouse
  input, caught only the poller `func_00C4CE78`, the init `func_00C196B4`
  and `func_00FC6B20`. The native mouse path is a dead end. Forcing
  `DefaultFreeCursorMode` (`0x019B25A0`, never set by the game, copied
  into each root window by `func_00630DAC`) to 1 changed nothing.
- The arrow belongs to the menu render context, class `mRenderContextPS3`,
  vtable `0x0186FE80` (`render_context_vtable`, 01.04 only). The objects
  are on the heap; the top menu's was `0x4FEA9800` in these runs. A logger
  (`GT5P_MOUSE_PTR_LOG=<ms>`) and a memory snapshot diff measured these
  fields:
  - `+0x31C/+0x320`: target x/y in UI pixels (1920x1080). Native
    `setMousePosition`, `func_0063BDC8`, writes it.
  - `+0x1DC/+0x1E8`: drawn position, springing toward the target.
    `func_0063CB80` steps it while `+0x32A` is set.
  - `+0x328/+0x329`: `follow_cursor_x/y`. The focus snap `func_0063BF08`
    moves the target to the focused item only while these are 1.
  - `+0x32B/+0x32C`: both set on the context whose arrow is shown.
  - `+0x300..+0x30C`: the focused item's rect x0, y0, x1, y1. The target
    is the point at ratios `+0x310/+0x314` inside it. Top-menu icons are
    140x135 at y 910-1045, every 188 px from x 399.
  - The stick on these menus is focus navigation too: one item per tap.
- In 21:9 the UI coordinates stay 1920 wide and are drawn centred. UI
  x = 0 landed at the left edge of the centred 16:9 area.

`src/gt5p_mouse.cpp`, polled by the settings page's UI thread (about every
16 ms):

- It finds the shown context. A worker thread scans
  `menu_listbox_range` for the vtable; `GT5P_RC_RANGE` overrides it.
- Moving the mouse writes the cursor's UI position to the target and
  drawn position. The cursor maps by height, centred.
- When the cursor is outside the focused rect by more than 24 UI px,
  D-pad taps go in through `g_pad_inject_buttons`: 50 ms down, then the
  rect is checked 80 ms later.
  - A tap that changes nothing shuts that direction, and the other axis
    is tried.
  - A tap that carries the focus past the cursor on its axis stops. It
    steps back once if the previous item was nearer.
  - Navigation stops 1.5 s after the mouse stops, and after 24 taps.
- Left click presses Cross once the focus has reached the cursor (within
  1 s). Right click presses Circle. After a click nothing navigates until
  the mouse moves 24 px: on Arcade, Circle moves the focus to Exit first,
  and navigating would undo that.
- Any physical controller or keyboard button (`g_pad_menu_buttons`) hands
  the arrow back: the target goes to the focused item.
- The Windows cursor is hidden over the game while the mouse owns the
  arrow (blank class cursor; `GT5P_MOUSE_HIDE_CURSOR=0` keeps it).
- Off while the F1 page or quit question is up, a race is loaded, or the
  window is in the background.
- Switches: `GT5P_MOUSE_POINTER=0` off. F1 > CONTROLLERS > Mouse pointer
  in menus and `input.mouse_pointer` change it live.
  `GT5P_MOUSE_POINTER_DBG=1` logs taps and hand-overs.
  `GT5P_MOUSE_TEST="<ms>:<x>,<y>[,L|R];..."` scripts the cursor in UI
  pixels, starting when an arrow is first shown.
- 2.11 has no measured vtable, so the feature stays off there (since
  measured: see the entry above).

Turning follow off was tried first, to keep the game from moving the
arrow. With follow off the D-pad no longer moves the focus (taps changed
nothing; `GT5P_MOUSE_PTR_NOWRITE` runs, removed). So follow stays on: after
each focus change the game springs the target to the item, and the next
poll puts it back under the cursor.

Checked with scripted runs (`m-mp1..10`, window shots, 1280x720 and
1707x720):

- Top menu: the cursor at x 1033 took the focus from icon 1 to icon 4 in
  three taps, and back again. A cursor in the gap between two icons
  (x 750) took no tap. The arrow was drawn under the cursor.
- A left click on icon 2 opened Arcade.
- Arcade's cards (224 px wide at y 813-939) and its Exit icon
  (60,980-120,1040) navigate the same way. Before the step-back fix, a
  cursor in empty space ping-ponged between a card and Exit.
- A pad LEFT handed the arrow back (target to 657,987.6, the focused icon).
- A right click moved Arcade's focus to Exit. A second one stayed there,
  as Circle does.
- The 21:9 run gave the same rects and the arrow at the expected place.

Not checked: the real Windows cursor in play (all runs were scripted),
the wheel (not read), lists that scroll, and screens other than the top
menu and Arcade. The runtime's cellMouse feeder (`PS3_MOUSE_HOST`) stays
default off and is not used.

**2026-12-15, mouse cursor in menus: GT5 reads a USB mouse, the menus
do not move their pointer from it (01.04, investigation).**

User request: drive GT5's menu pointer with a PC mouse instead of
stepping item by item with the controller, while a controller press
still snaps the pointer to the next item.

The executable has a pointer system: `PDISTD::Mouse`, `MouseManager`,
script names `IS_FREE_CURSOR_MODE`, `DefaultFreeCursorMode`,
`cursor_move_mode`, `cursor_spring_ratio`, `setMousePosition`,
`setMousePositionOnFocus` and `image/cursor/cursor_chrome.png`. It
imports `cellMouseInit`, `cellMouseGetInfo` and `cellMouseGetDataList`.

Two runtime faults hid any mouse from it:

- `cellMouseInit(7)` was refused: the runtime only accepted up to 2
  (the SDK allows 127). Now accepted, with state for 2 ports and the rest
  reported empty. `PS3_MOUSE_INIT_STRICT=1` restores the refusal.
- Nothing fed host mouse input to `cellMouse`. `PS3_MOUSE_HOST=1`
  (default off) now reads the PC pointer at every poll. Movement over the
  game window's client area becomes relative motion on port 0, and
  left/right/middle buttons become buttons 1-3. Input is read only with
  our window in front and no host overlay up. The port reports connected
  only after the pointer first moves over the game. `PS3_MOUSE_SCALE`
  sets counts per pixel. `PS3_MOUSE_LOG=1` counts calls.
  `PS3_MOUSE_TEST=<s>` drives synthetic sweeps and clicks without
  touching the real pointer.

Measured on the main menu (window shots each second, `m-mouse1..3`):

- With the mouse on, GT5 calls `cellMouseGetInfo` every frame. Once a
  mouse is reported it calls `cellMouseGetDataList` on port 0 every
  frame and receives every event. Its driver, `func_00C4CE78`, copies
  each one into a per-mouse record: update flag, buttons, x, y, wheel.
- The top-menu arrow did not move. Clicks did nothing, and the menu bar
  still hid after about 10 s idle. Something reads the records, but not
  this screen's pointer.
- A diagnostic left-stick sweep did not move the arrow or change the
  selected icon either. Whether that injection reached the game's pad
  port was not proven, and the hook was removed.

Next: find the pointer widget's position (the native behind the
`setMousePosition` script call) and write it from the PC pointer, with
clicks sent as Cross/Circle through `g_pad_inject_buttons`. Leave the
game's own snap on controller focus (`setMousePositionOnFocus`) alone.
The feeder stays default off: with it on, nothing visible changes.

**2026-12-15, 0.6.2 follow-up performance screens (01.04 Monza, no gain
kept).**

Setup: the 0.6.2 bench exe (`dev_bench.py --target 104 --runtime
<patched runtime>`), `gt5boot.ps1 -Cpu -Monza`, unlocked FPS. FPS is the
2-12 s race-clock window of the frame CSV. Boot-to-boot spread on one
exe is about 65-73 FPS, so a single pair decides nothing. The process
runs 8.0-8.4 cores, 1.2-1.3 of them in the kernel, and about 114 ms of
CPU per frame.

- **Which stage limits the frame:** 3 ms of busy CPU per frame was
  injected into one stage at a time (`RSX_STAGE_DELAY=<stage>:<us>`, new
  diagnostic). Control 71.31 FPS. Replay: 63.68 (+1.68 ms per frame).
  PPU user-command delivery: 65.71 (+1.20 ms). Walker: 69.59
  (+0.35 ms). The walker has slack. Replay only waits on the walker
  0.2-0.45 ms per frame (`[present-thread]`), so replay is near the
  limit but not the limiter. The game's own chain (PPU frame build, SPU
  work) sets the pace.
- **2D-method drains:** with async prep on, `gcm_2d_method` drained the
  prep worker about 7,900 times per second, waiting about 2 ms of walker
  wall time per frame (`RSX_PREP_DRAINSTAT=1`, new diagnostic, prints
  drain callers). `GCM_2D_DRAIN_EFFECTS=1` now drains only before
  guest-memory effects. NV308A colour words go through the worker's
  memwrite. M2MF copies and NV3089 blits are queued on the worker
  (`rsx_d3d12_prep_call`). The wait moved to the next zpass drain and FPS
  did not change, as the stage test predicts. It is opt-in.
- **Fragment-program identity compare** (about 12% of replay busy time
  in the sampler): an SSE compare over a packed list of instruction
  slots. Two pairs, -1.5 and +0.7 FPS, with no measurable change in
  replay CPU. Dropped.
- **Texture write watch off** (`RSX_TEX_WRITE_WATCH=0`, which also drops
  the tracked reservation): FPS -1.7 and -6.0 in two pairs, because
  replay goes back to checksums. Keep it on. Write watch costs about
  55 ms per second inside `GetWriteWatch` (`RSX_TEX_WW_STATS=1`).
  Replay's kernel share flips between about 14% and 33% from boot to
  boot whether write watch is on or off; the cause is unknown.
- **Context switches** (`\Thread(gt5*)` counters at Monza): about
  42,500 per second, spread over many threads. Idle helpers each switch
  450-700 times per second on 1 ms timeouts. That is too few to explain
  the 1.3 kernel cores. Kernel time sits in the lanes (about 0.58 cores)
  and replay (about 0.23 cores).

`gt5boot.ps1 -Cpu` now prints process and per-thread kernel time.
Conclusion: renderer-side savings of about 1 ms do not show above noise.
The next gains have to come from the game chain (W4 lanes, about
70 ms of CPU per frame; `gFKsE`) or from the lanes' kernel time.

**2026-12-15, Kart Space boxed at 21:9 (2.11, Master Mod 2.0.0): not reproduced from Arcade.**

User report (0.6.1 debug export, 3440x1440, ultrawide, DLAA, FG 2x,
VRR, borderless, about 28 min of play): the race scene was a 693x624
surface at `0x1980000` (second target `0x2EC0000` 693x1245). It showed
1:1 at guest (573,228) in the 1280x1080 frame with black around it.
The game ran that race at 30 FPS: `[present-thread]` reports 151 frames
per 5 s. An earlier screen in the same session made an 832x702 target,
which is 0.65 of 1280x1080. The target sizing (`RSX_RT_CAP_VP`) cannot
produce 693x624 from a 1280x1080 surface with an offset viewport, so the
game itself chose that clip.

Live, 0.6.1 `gt5_211.exe`, mod overlay, isolated root with a copy of the
2.11 save: the stock Cross-through Arcade route lands on Kart Space
(`RaceStart` `55/04` never fires there; use `RaceAssets`). In five runs
the scene stayed 1280x1080 and full width at 60 FPS:
- cockpit, bumper and chase cameras (Select);
- the pause bar (Start);
- the user's exact AA/FG/VRR/window settings.

The trigger is in how that race was entered: it ran at 30 FPS against
60 here. Candidates are another mode (GT Mode kart event, two-player,
a mod debug option) or session state. Nothing was changed.
The user confirms Arcade single race with no mod options changed. Two
more layouts were tested (one Right on the track list: another Kart Space
layout; two Rights: a road circuit). Both stayed full width. The user's
minimap matches neither Kart Space layout tested, so the exact layout is
still unknown. Next: the layout's name from the grid screen, whether it
recurs, then `RSX_CAP` of that frame.

**2026-12-15, why the 0.6.2 follow-ups gained little: the process runs at a fixed CPU total (01.04/02.11, analysis of saved runs).**

No new runs. The benchmark stage `D:\pt5-release\bench-775e252-monza`
was removed during a file cleanup, so a planned current-build
`GT5P_FRAMEREC` critical-path record failed before boot. Inputs: all 41
saved `s62*` Monza runs in `D:\pt5-release\061-perf\spu-062` (0.6.1,
0.6.2, b and c builds, warm and cold, both targets). Per-thread CPU comes
from each run's 23 s `.cpu.txt` window. FPS comes from race seconds 2-10,
so ms/frame is approximate. The script is not tracked.

- **Process CPU is nearly constant.** Every run used 8.0-8.9 of the
  i5-12400F's 12 logical CPUs (6 cores). That includes warm, cold,
  `RSX_CMD_CHECK` and every switch tested. Warm 01.04 runs used
  8.03-8.42 cores at 71.0-74.2 FPS (111-119 ms/frame). Warm 02.11 runs
  used 8.19-8.48 cores at 65.9-68.0 FPS. FPS is roughly 8.3 cores
  divided by CPU per frame. With about 2.3 SMT siblings also busy, the
  six physical cores leave little headroom. A saving on one thread lets
  other threads run more. It does not add frames unless total CPU per
  frame falls.
- **Where the 8.3 cores go (warm 01.04, 0.6.2c `stripe1`).**
  - SPU lanes: 4.26 cores, about half the process.
  - `present-replay`: 0.69.
  - `gFKsE`: 0.66.
  - Unnamed thread: 0.56.
  - `9qstY`: 0.46.
  - `spurs-jc`: 0.45.
  - Walker `present`: 0.42.

  `9qstY` and `spurs-jc` stay within 0.42-0.50 cores at every FPS. They
  look tied to the simulation and audio rates, not the frame rate.
- **Sizes of the follow-ups.**
  - Vertex-shader lookup saved 0.22 ms/frame.
  - The draw-record ceiling was 1.65 ms.
  - `RSX_SMP_COMPACT` saved 0.1-0.25 cores.
  - Lock-line striping left CPU per frame flat or higher (FPS +1.1, inside
    the 71.0-73.6 control spread).

  Against roughly 114 ms/frame, each is at most about 1-2%. That matches
  what was measured. The walker was 83% of the frame in the 2026-12-12
  critical path (about 50 FPS). It is now 0.42 cores, about 5.7 ms/frame,
  so walker-side work had little left to save. Those profiles predate
  the 0.6.0/0.6.1 scene and draw-state changes.
- **Noise.** Identical warm configurations varied by 1.1-3.7 FPS
  (`off1-3` 72.47-73.61, `061-u1/u2` 70.42/74.16). Cold runs with
  `RSX_DXC_FAST=1` and the feature off measured 46.30-51.30 FPS. Feature-on
  cold runs measured 44.32-47.90. These are single boots with no ordering
  control, so the `RSX_FP_SOURCE_MEMO` and `RSX_DRAW_SAMPLERS` results lean
  negative but are not established. Cold race FPS measures how much compile
  work landed in the window. It does not measure first-visit smoothness.

Next measurements before more single-stage work:
1. Rebuild the benchmark stage.
2. Take a current-build `critpath.py` record.
3. Split SPU-lane CPU into useful work and polling or lock-line waiting:
   `lanecomp.py`, plus `patches/experiments/lockline-prof`.
4. Judge changes by total process CPU per frame over at least three ABBA
   pairs.
5. For cold shaders, measure compile-queue drain time and interpreted or
   held draws, not race FPS.

**2026-12-13, moving TrackList photos and car selection (01.04, local 0.6.0).**

The two menu faults had separate causes. The private boot command omitted
`GT5P_GAME_DIR`. Installed PDIPFS data can get all the way to RaceStart
after an explicit GT.VOL open failure, with the selected car missing.
Pointing the runner at the complete disc restored the car. Discard the
missing-volume performance results, including the earlier accelerated
vblank run. `gt5boot.ps1` now checks the boot log before measuring these
routes. It allows a successful retry and quiet logs. Run
`scripts/test/gt5_disc_open.ps1` to exercise the guard without a game.

The flicker persisted with a working disc. High Speed Ring draw readbacks
(`track-stages`, frame 2730) showed the photo on the left of surface
`0x03780000`, followed by two blur passes, left to right then right to
left. Both had the same viewport, scissor and texture invalidate count
(95909). Reusing the first snapshot fed the second pass an old map image.
Frame 2695 had separate counts and a correct return pass. The D3D12
backend now takes fresh snapshots for unblended self-reads with no depth
surface and invalidates their reusable copy. The rule covers primary and
additional targets. Glass layers can still share. `RSX_SELF_EPOCH=0`
disables sharing globally for diagnosis.

The 720p test held the selection still while both photos moved. In
`scripts/diag/track_preview.py`, the largest regional mean absolute
luma change exceeded 5 levels on 37/95 adjacent pairs before the fix,
0/299 with sharing disabled and 0/359 with the targeted fix (peak 0.84).
The captures cover different animation phases. This is a flash detector,
not pixel parity. The fixed private hybrid14 run had no command check
or PSO failure reports. The shipped runtime patch applies at 5244db9 and
`scripts/test/self_read_share.py` covers the two-pass dependency and glass
reuse. The live check used the same change in the experimental runtime.
02.11 and the packaged build remain untested.

**Monza pacing after the preview fix (private hybrid14, 01.04).**

Use `scripts/diag/front_a_report.py --label hybrid14 --voff <csv> --von <csv>`.
Keep the complete disc mounted, frame generation off and guest vblank at
60 Hz. The clock window is race seconds 2-12. The estimate takes the
per-row maximum of replay work, GPU time and walker active time plus
SPU, replay and GPU waits, then inverts the mean. It assumes ideal overlap
and omits main-thread waits and work outside these stages. A frame over
12.5 ms misses the 80 FPS budget even in that model. Averages cannot
establish a vblank lock.

The private binary includes the inherited experimental W4 VM/FMA and
W6 code, CPU 11 walker, packet state, texture hash and async prep (mask
3FF, above normal). Each configuration has only one sample per cache
state. `vol-h14-w63` with three W6 lanes and VSync off began with an
empty fast lookup table. It had 289 full-path pipeline additions over
the window, including four bursts costing 19-26 ms each. It averaged
58.57 FPS. The two-lane run `vol-h14-w62` loaded 1960 entries and
averaged 57.92 FPS. The warmed three-lane run `vol-h14-w63warm`
loaded 2116 entries, had 10 full-path additions and averaged 60.01 FPS
at 1.0001x. Five of 600 present intervals exceeded 25 ms (max 28.83).
At 8-10 s the ideal-overlap estimate was 12.481 ms (80.12 FPS), with
54/121 rows over 12.5 ms. These runs do not isolate a causal lane gain.

With default VSync (`vol-h14-w63sync`, three lanes, 2231 entries loaded)
the same window averaged 59.69 FPS at 0.9998x, with 6/597 intervals
over 25 ms. The 47.00 ms interval at 2.483 s included 36.73 ms of
walker main-command wait, 1.26 ms SPU wait and 0.30 ms in Present.
The CSV cannot tell why the main producer was late. At 8-10 s the
estimate was 14.443 ms. Neither a stable 60 lock nor sustained 80 FPS
capacity is established. Keep the two-lane default. Capture main-thread
and replay scheduling alongside lane events for future late-frame work.

**2026-12-13, walker vertex-cache & constant follow-ups (private Monza 01.04, all dropped).**

Profile (`vdp-r1x-on`, `RSX_DRAWPROF=1` + `RSX_TS_HASH=1`): in the crowded
5 s window (~2,480 draws/frame), `draw_indexed` costs 7.43 ms/frame
(vertex upload 3.07 ms, of which raw copy/compare is 2.12 ms: ~1.0 ms
byte-comparing ~1,000 stable cached streams + ~0.45 ms ring copies;
constants 1.23 ms; texture snapshots 0.96 ms; shader lookup 0.66 ms;
surface 0.52 ms; record 0.41 ms), leaving ~7 ms for flat command
interpretation. Three opt-in experiments were tested on top of
`RSX_TS_HASH=1` (same-exe OFF/ON/ON/OFF Monza 01.04 with packet state,
CPU 11 walker, unpack and vec; `RSX_CMD_CHECK=1`, 0 issues):

- **`RSX_VC_COMPACT` (live-only rebuild of the 8192-entry vertex cache
  table, dropped):** offline equivalence test passed (300 rebuilds,
  ~937k entries, identical slots), but clean Monza pairs saved only
  ~0.1 ms/frame walker CPU with opposite-direction FPS across the two
  pairs (54.41/53.86/54.03/53.06).
- **`RSX_VCB_RANGE` (copy only vertex constants read by the active
  program, dropped):** clean Monza pairs lost ~1.2 FPS in both pairs
  (54.12/52.74/53.46/54.59) with no consistent walker saving.
- **`RSX_VC_WW` (Windows page write-watch skip of stable vertex-cache
  `memcmp`, dropped):** verify mode (`=2`, `vwwdp5-r1x-on`) passed with
  0 mismatches across ~1M+ skipped compares (~1.45-1.69 GB/5 s) after
  sorting and 256 KB-gap-merging vertex page runs down to ~70-88
  harvests/frame (~2,686 pages/frame). Clean OFF/ON/ON/OFF A/B
  (`vcww1a`/`1b`/`2a`/`2b`, `D:/pt5-geom104/vcww/gt5.exe`):

| run | VC_WW | FPS | walker CPU 2-12 s ms/f | >25 ms | >33.4 ms | p99 ms | walker busy 0-8 s (CPU / off-CPU) | walker busy 5-7 s (CPU / off-CPU) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| vcww1a | 0 | 53.76 | 12.41 | 34 | 1.30% | 36.35 | 12.48 (12.23 / 0.25) | 13.72 (13.53 / 0.19) |
| vcww1b | 1 | 53.77 | 12.06 | 38 | 0.93% | 32.07 | 12.62 (11.94 / 0.68) | 14.60 (13.87 / 0.73) |
| vcww2a | 1 | 53.86 | 11.98 | 29 | 0.93% | 31.34 | 12.44 (11.88 / 0.56) | 14.48 (13.76 / 0.72) |
| vcww2b | 0 | 53.46 | 12.48 | 38 | 1.87% | 38.46 | 12.80 (12.38 / 0.42) | 14.63 (14.21 / 0.41) |

  Although walker user CPU fell by 0.42 ms/frame (12.44 -> 12.02 ms/f)
  and 2-12 s p99 improved (37.41 -> 31.70 ms), `GetWriteWatch` kernel
  contention added +0.28 ms/f off-CPU wait in 0-8 s (0.34 -> 0.62 ms)
  and +0.42 ms/f in crowded 5-7 s (0.30 -> 0.73 ms), leaving 0-8 s
  walker wall time nearly flat (12.64 -> 12.53 ms, split 1/2) and
  crowded 5-7 s wall time worse (14.17 -> 14.54 ms). Reverted from
  `rt-perf` (kept at `4a3b4377`).

**2026-12-13, walker distinct-texture index `RSX_TS_HASH` (private Monza 01.04 build).**

Start: the vec-r1x enabled baseline (packet state, `GT5P_WALKER_CPUS=800`,
`GT5P_W4_UNPACK=1`, `GT5P_W4_VEC=1`). There the walker was busy 16.06 of
22.13 ms per cycle in recorder seconds 5-7, of which about 0.2 ms was
preemption (walker alone on CPU 11): the walker's time is its own CPU.

Profile (`wkprof-r1x-on`, `GT5P_SAMPLE=12`, rounds 14-15 in the race,
walker host thread from `[hostthread] present`, 8,143 samples; the
sampler perturbs, FPS 48.6). A third of the walker's samples are in
`cellGcm_fifo_kick_wait` (waiting for the guest's next PUT). Of the rest:
command interpretation (`cellGcm_rsx_process_fifo`,
`rsx_process_method_impl/_run`, `gcm_2d_method`) about a third, flat (no
bucket above 1.5%); copies and compares under `ix_end`/`vc_place`
(memcpy/memcmp of the vertex ring and the cross-frame cache) about 13%;
**`ts_extend` about 9%**; draw recording (draw_indexed_body, tex_snap,
vp_record_cb, vs mode, surface, constants) about a quarter, spread;
`vc_frame_end`'s whole-table copy and clear about 2%; waits on the
replay (`render_frame`, `rt_wait_idle`) about 5%.

`ts_extend` builds the frame's list of distinct bound textures for
`rsx_d3d12_before_guest_copy` (NV0039 copies into guest memory must not
change bytes a recorded draw will read). It scanned the list linearly for
every bound unit of every draw: quadratic in the frame's distinct
textures (hundreds to the 2048 cap at Monza). It was not part of the
earlier negative results (vertex program reuse, texture-snapshot memo,
raw upload batching), which touched other stages.

Change (runtime `4a3b4377`, `libs/video/rsx_d3d12_backend.c`):
`RSX_TS_HASH=1` (default off) finds offsets through a 4096-slot index of
the list (entry + 1, linear probing), written only by the walker and
rebuilt whenever its entry count differs from the list's (list resets).
The list, its order, the byte sizes and the 2048 cap are unchanged; the
replay thread reads only the list, as before. Test
`scripts/test/rsx_ts_hash.py` compiles the production code and compares
hashed with linear extension: 3,547 incremental extensions over 150
random frames (unset units, zero offsets, cubes, clears, non-vp draws,
repeats, resets, 103 frames at the cap, 47 below), identical.

Live, one exe (`D:/pt5-geom104/tshash`, same W4 object as vecrun),
OFF/ON/ON/OFF, all with packet state, CPU 11 walker, unpack and vec;
`RSX_CMD_CHECK=1`, 0 PSO FAIL/CMD_CHECK/script errors:

| run | FPS | clock | walker CPU 2-12 s ms/f | >25 ms | p99 ms | cycle 5-7 | walker busy 5-7 | W4 CPU 5-7 | walker busy 0-2 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1off | 53.14 | 0.999 | 13.20 | 35 | 33.8 | 22.35 | 15.00 | 67.09 | 12.25 |
| 1on | 53.86 | 0.997 | 12.42 | 30 | 37.1 | 22.08 | 14.41 | 67.08 | 10.93 |
| 2on | 53.98 | 1.000 | 12.55 | 29 | 31.9 | 22.04 | 14.45 | 66.84 | 11.34 |
| 2off | 53.83 | 0.999 | 13.36 | 29 | 33.4 | 22.54 | 15.01 | 66.66 | 12.38 |

Both pairs: walker CPU -0.8 ms/frame, crowded walker busy -0.6 ms,
cycle -0.3 to -0.5 ms, FPS +0.72 and +0.15, W4 unchanged, race clock
kept; pacing mixed (p99 worse in pair 1, better in pair 2). A real,
small saving: keep opt-in. The walker is still busy about 14.4 of 22 ms
in the crowded window; command interpretation and the vertex copies are
the larger remaining shares.

**2026-12-13, exact AVX2 helpers in W4 vertex processing and packing (private Monza 01.04 build).**

Target: b0196FF40 LS 0xB800-0xD400, 18.5% of non-wait W4 samples in the
CPU 11 walker profile (`ga-r1x-prof`), spread over about 18 functions;
no single block dominates (C318 2.9%, CD30 2.7%, CF38 1.9%, BAE0 1.8%).
The control flow is four packing loops (variants at B9C0-BB18,
BC40-BD98, BEC0-C1C0, C228-C35C, then the C440 native packer) and the
skin family (C790-D318); every back edge is a computed branch, so with
`SPU_IB_DIRECT` off each loop iteration is one trampoline hop.

**Region merge, measured slower, not used.** `scripts/diag/w4_region.py`
compiles a set of member functions into one native function: registers
as locals, member-to-member transfers as jumps, and computed transfers
staying native only under the conditions of `spu_ib_direct_ok` (the
runtime's own direct path, so a pending interrupt still leaves through a
hop). `scripts/test/w4_region.py` runs it against the lifted functions
under a copy of SPU_DRAIN. It was exact on 96 C318 states in four modes:
normal, interrupt pending, switch off, and code slot too small. But it
was slower: 0.55x with u128 locals, then 0.79-0.84x with `__m128i` locals
and only written registers promoted (ticks include entry and write-back).
The loop body is about 60 helper calls. In the non-FMA build `spu_fma`
and its relatives are per-lane scalar double loops, and the merged
function spills about 790 stack slots. The hop it saves (about 10-30
cycles) is small against that.

**Helper copies.** `scripts/diag/w4_vec.py` copies each lifted function
in the range that uses `spu_fma`, `spu_fms`, `spu_fnms`, `spu_shlqby` or
`spu_rotqmby`, compiles the copy for AVX2 without FMA, and replaces those
helpers with the exact versions in `src/gt5p_w4_vec.h`:
- the multiply and add in four double lanes, one rounding to float;
- the byte shifts as one PSHUFB.

Everything else is the lifted code. The statements, order, LS accesses,
exits, hops and interrupt checks are unchanged, and tail calls go to the
original functions. The original entry calls the copy after its regpromo
and skin hooks, only with `GT5P_W4_VEC=1` and AVX2/OS YMM. C440 keeps
its native packer, and BC40/BCA8/BD98 are left as lifted (0.97-0.98x
offline). Its prelude refuses an FMA or probe build. 18 copies.

Precision notes:
- `cfltu` is not replaced. The C conversion of a NaN to unsigned is
  undefined, and the lifted code gives 0 or 0x80000000 depending on how
  each use compiled (found by the helper test).
- clang compiles the original `fms` (a*b + -c) and `fnms` (a*-b + c) as
  the subtractions a*b - c and c - a*b. The copies use the same
  subtractions, so NaN signs follow the lifted code.
- When two operands are NaN, which payload survives depends on the
  operand order clang picks at each use, and that also differs between
  builds of the original. The helper test requires only NaN-ness there,
  and bit equality everywhere else.

**Differential test.**
`python scripts/test/w4_vec.py <spu_recomp.c> <runtime root> <captures>`:
- Helpers: 2,000,000 random and special-value vector sets plus all shift
  counts.
- Functions: every 0xB800-0xD400 function, original against patched,
  under the SPU_DRAIN copy until the first transfer outside the range.
  Compared: 128 registers, 256 KiB LS, pc, steps, the recent-pc ring, the
  pending transfer and the exit. Repeated with an interrupt pending and
  with the switch off.

The original is compiled with the image's game-build flags, without its
PGO profile. The capture build `veccap` sampled every 97th entry at
RaceStart +14.8-17.5 s, at 15 more entries; the states are in
`D:\pt5-geom104\vecstates` with the earlier C318/CD30 ones. Results:
- All 960 states were exact, and every copy was reached by some chain.
- Offline chain speed, entry to exit, summed medians including hops:
  variant A 1.01-1.02x, variant C 1.07-1.16x, variant D 1.14-1.15x,
  C4C0/C5E0 1.21-1.22x, skin chains (C790, CAB0, CD30, D318) 1.22-1.25x.

**Live screen.** Same private exe `66d86741290d4389...`
(`D:\pt5-geom104\vecrun`). It is the CPU 11 walker build with the SPU
object replaced by unpack-patched plus vec-patched code (stale-profile
warnings on changed functions).

Both arms ran with:
- `RSX_PACKET_STATE=1`, `GT5P_WALKER_CPUS=800`, `GT5P_W4_UNPACK=1`;
- `RSX_CMD_CHECK=1`, geometry batch and W4 IX off;
- the same save seed and separate copies of one warm shader cache.

Only `GT5P_W4_VEC` differed. Local drivers: `scratch/vec_build.py`,
`vec_cap.py`, `vec_run.py`, `vec_results.py`. Columns are as in the
unpack entry below. "W4 run" is the critical-path time spent waiting on
a running W4 lane, in ms per cycle.

| Tag | FPS | Clock | p99 | >25 ms % | Cycles | Cycle | W4 CPU | Off CPU | Busy | W4 run |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1off | 52.27 | 0.9994 | 41.14 | 8.21 | 88 | 22.74 | 69.63 | 2.90 | 14.88 | 3.81 |
| 1on | 54.22 | 0.9986 | 35.41 | 4.96 | 91 | 21.91 | 68.01 | 2.34 | 16.07 | 2.21 |
| 2on | 53.06 | 0.9993 | 35.67 | 7.52 | 89 | 22.35 | 67.31 | 2.78 | 16.06 | 2.69 |
| 2off | 52.75 | 0.9994 | 34.30 | 7.01 | 89 | 22.66 | 69.71 | 2.41 | 14.85 | 4.02 |

Both pairs improved on three measures:
- Mean FPS 52.51 to 53.64.
- Crowded W4 lane CPU 69.67 to 67.66 ms per cycle (-2.0 ms).
- Crowded cycle time 22.70 to 22.13 ms.

Time waiting on a running W4 lane fell from 3.92 to 2.45 ms per cycle.
Walker busy rose by 1.2 ms per cycle as the walker took over more of the
critical path. All four boots had race clock 0.999, zero command-check
reports, PSO failures, dropped or disjoint presents, and zero excluded
recorder cycles.

Pacing was mixed:
- Intervals over 25 ms went from 8.21%/7.01% to 4.96%/7.52%.
- p99 improved in pair one only.

Status: promising, private and default off. W4 lane CPU remains above
66.67 ms at 60 Hz, and the walker is now the larger share of the crowded
cycle. One build and one route. Two pairs are few. The live object kept
its PGO profile on the unchanged functions. Not checked: rendered
parity beyond command checks, 02.11, low-core masks, the FMA image.

**2026-12-13, AVX2 W4 unpacking in a private Monza 01.04 build.**

`scripts/diag/w4_unpack.py` specializes the direct loops at 96A0 and
9E10 in the b0196FF40 lift. These accounted for 2.8% and 2.7% of W4
samples in the earlier opening profile. They use variable vector shifts,
rotates, byte shuffles and four double-precision lanes for multiply and
add. The float result is rounded at the original point. No single-precision
FMA substitution. The loop keeps registers local, writes back all changed
registers, retains LS helper order, and rejoins the original tail. No
changes to publication, DMA, dispatch, RSX fetch or the guest.

This experiment has no production build hook. Run
`python scripts/diag/w4_unpack.py <original-spu_recomp.c> <new-private-copy.c>`
after the normal lift steps. Compile just that baseline body using the
original include paths including its source directory. It requires the
no-probe double-intermediate configuration. Leave the separate FMA
image unchanged and unselected. Set `GT5P_W4_UNPACK=1` in this private
build to opt in on AVX2 with OS YMM support. Otherwise it runs the
original loops. The normal image and 02.11 are untouched.

**Differential replay.** Private capture build `unpack-r1x-cap` sampled
every 379th entry per thread at RaceStart +14.8 to +17.5 s, up to 96
states per entry. Capture timing is excluded. Local snapshots are in
`D:\pt5-geom104\unpackcap`. To use other private SPUCAP1 captures from
`scripts/diag/spu_capture_patch.py`, supply one file containing all four
addresses or a directory of separate records. Run
`python scripts/test/w4_unpack.py <original-spu_recomp.c> <runtime-root> <captures>`.

All 384 states matched on 128 registers and the full 256 KiB local
store. For 9500 and CD30 only the straight-line block before the
computed branch was timed. Those two stay off the live path. The test
also checks each byte selector and variable shift count, and rejects
unexpected instructions and repeated patching. Initial testing caught
adjacent control bytes affecting shuffle indices. Masking the shifted
selector to bit 7 fixed it. No claim for all floating-point inputs,
concurrent execution, or full rendered parity.

Summed per-state median TSC ticks, 31 alternating repetitions with
state reset outside the timer. Three measurements gave 1.65-1.72x at
96A0 and 1.75-1.79x at 9E10. 9500 stayed near 1.02-1.03x and CD30 varied
from 0.98 to 1.06x. These measurements include timer and call costs
and exclude the rest of the job.

**Live screen.** Same private exe `c7fdd9cf23d6183e...`, replacing one
SPU object in the CPU 11 walker build. Stale and missing PGO profile
warnings on the changed functions. Packet state on, CPU mask 800 for
the walker, geometry batch, W4 IX and car FMA off, command checks on.
Same save seed and separate copies of one warmed shader cache. Tags
`simd-r1x-*` in `D:\pt5-geom104\unpackrun`, local scripts
`scratch/unpack_build.py`, `unpack_run.py`, `unpack_results.py`.
FPS, clock ratio, p99 ms and intervals over 25 ms cover race seconds
2-12. Other columns cover recorder seconds 5-7 (`critpath.py --window
5 7 --w4`), ms per walker cycle. W4 CPU sums all lanes. Off CPU is per
lane inside runs. Busy is walker wall time excluding recorded waits.

| Tag | FPS | Clock | p99 | >25 ms % | Cycles | Cycle | W4 CPU | Off CPU | Busy |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1off | 49.99 | 0.9978 | 40.20 | 11.18 | 82 | 24.54 | 72.72 | 3.64 | 15.73 |
| 1on | 52.72 | 0.9967 | 35.83 | 7.56 | 88 | 22.93 | 68.86 | 2.58 | 15.23 |
| 2on | 51.99 | 0.9982 | 36.53 | 8.85 | 85 | 23.47 | 68.96 | 3.33 | 15.03 |
| 2off | 50.51 | 0.9986 | 36.61 | 12.08 | 82 | 24.49 | 71.65 | 3.35 | 16.32 |

Mean FPS rose 50.25 to 52.36, with both pairs improving. Intervals over
25 ms fell from 11.63% to 8.20%. Both pairs reduced crowded cycle time
(24.52 to 23.20 ms overall) and W4 lane CPU (72.19 to 68.91 ms).
All four boots had zero command-check reports, PSO failures, dropped
or disjoint presents and zero excluded recorder cycles. The generator
reproduced the tested C source exactly.

Treat as promising. The four-lane CPU total still exceeds 66.67 ms at
60 Hz. Walker busy also fell by 0.89 ms, and in pair one the off-CPU
component fell by 1.06 ms per lane. The change in W4 compute alone
cannot be credited with the entire FPS improvement. The earlier CPU 11
control boots on another binary averaged 53.02 FPS. Compare against a
clean release build with fresh profiles before adopting this. No low-core,
02.11, close-car visual or combined car-FMA result.

**2026-12-13, W4 with the walker on CPU 11, Monza 01.04.**

The older car-only FMA image is worth keeping for diagnosis. It cut
crowded W4 thread CPU by about 11% across two boots. The native geometry
batch did not reproduce its offline gain here. No default change. FMA
changes rounding and needs visual and numerical validation before release.

One private affinity-screen executable `d3a8346620ac3946...` (pre-VRAW
batching), packet processing and command checks on, walker mask 800,
W4 index substitution off. Each row changes one option from that control.
Geometry is `GT5P_NATIVE_GEOMETRY=1`, IB is `SPU_IB_DIRECT=1` (global),
FMA is `GT5P_SPU_FMA=b0196FF40` (503 functions registered for image 51).
The recorder environment confirms the geometry switch, with batch
counters disabled. IB activation logged, hop counts not measured here.
Separate copies of the same warmed shader cache and save seed. Opponents
vary. Local drivers `scratch/w4aff.py`, `scratch/ga_extra.py` and
`scratch/ga_results.py`. Files under `D:\pt5-geom104\walkercpu`, tags
prefixed `ga-r1x-`. Tests serialized. No drops, disjoints, command-check
reports or PSO failures.

FPS, clock ratio and p99 interval use guest race seconds 2-12. Remaining
columns use complete cycles starting in recorder seconds [5,7), with the
field visible. W4 CPU sums the four lanes. Off CPU and outside runs are
per lane. Busy is walker wall time excluding recorded waits. All times
are ms per cycle except p99 in ms per presentation interval.

| Tag | Option | FPS | Clock | p99 | Cycles | Cycle | W4 CPU | Off CPU | Outside runs | Busy |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1off | Control | 51.44 | 0.9991 | 33.60 | 84 | 23.62 | 70.93 | 3.27 | 2.62 | 15.07 |
| 1on | Geometry | 50.14 | 0.9988 | 34.78 | 82 | 24.48 | 72.00 | 3.58 | 2.90 | 16.21 |
| 2on | Geometry | 51.38 | 0.9996 | 40.15 | 85 | 23.54 | 71.72 | 2.55 | 3.06 | 16.54 |
| 2off | Control | 51.63 | 0.9990 | 35.95 | 84 | 23.71 | 71.21 | 2.76 | 3.15 | 14.56 |
| ib | IB | 51.33 | 0.9987 | 39.08 | 83 | 23.83 | 69.37 | 3.12 | 3.37 | 16.13 |
| fma | FMA | 50.99 | 0.9998 | 36.10 | 86 | 23.41 | 64.32 | 3.14 | 4.19 | 16.46 |
| fma2 | FMA | 53.93 | 0.9988 | 33.34 | 92 | 21.74 | 63.14 | 2.59 | 3.36 | 16.28 |
| 3off | Control | 51.47 | 0.9993 | 39.06 | 86 | 23.24 | 73.10 | 2.65 | 2.32 | 16.08 |

Unweighted boot means. Three controls had 36.63 ms W4 CPU in recorder
seconds [0,2), rising to 71.75 ms in [5,7). The three earlier CPU 11
captures `wc-r1x-1/2/3` had 71.15-71.89 ms in the crowded window.
Four lanes have 66.67 ms at 60 Hz with perfect utilization. Even the
single IB boot missed that. Geometry averaged 71.86 ms. FMA reached
63.73 ms, but this leaves only 0.73 ms per lane for everything else.

The crowded cycle splits into W4 CPU divided by four, time off CPU
within W4 runs per lane, and time outside W4 runs per lane. The control
was 17.94 + 2.89 + 2.70 = 23.53 ms. FMA was 15.93 + 2.87 + 3.78 =
22.58 ms. The extra time outside runs mostly coincided with all four
slots being empty (2.52 to 3.54 ms). This does not prove spare work
was ready or identify a particular upstream producer. W4 CPU includes
in-lane polling. Off CPU includes blocking and preemption.

The walker overlaps the lanes. Its own busy time rose from 15.24 to
16.37 ms. Critical-path attribution to a running W4 lane dropped from
4.22 to 2.60 ms. An additional 1.69 and 1.43 ms respectively lacked
a matching covering write. Separately, matched W4 waits split at the
PUT marker into 3.29/1.00 ms before/after for controls and 1.92/0.76
for FMA. That split includes the time before the matched lane started,
and the tail includes signal delivery and rescheduling. Earlier waits
at the same address remain unattributed. These are overlapping views.
The two FMA runs straddled the control FPS range. No stable FPS gain
or 60 Hz result, no 02.11 or low-core test.

Reproduce from a CPU record (`GT5P_FRAMEREC=@RaceStart+10,8`,
`GT5P_FRAMEREC_CPU=1`) with
`python scripts/diag/critpath.py <run.rec.csv> --window 5 7 --w4 --json out.json`.
Time zero is the first walker u(0). The analysis retains prior events
for release lookup and rejects dropped or crossing runs. The two window
counts and mean W4 CPU matched the independent lane reader within 0.001
ms. Occupancy and critical-path totals each matched cycle duration.
Synthetic checks in `scripts/test/w4_capacity.py`.

**Function profile, separate control boot** (`ga-r1x-prof`, excluded
from comparisons). Same executable, 50.90 FPS with the sampler on.
`GT5P_SAMPLE=12 GT5P_SAMPLE_GRAIN=16 GT5P_SAMPLE_WID=4
GT5P_SAMPLE_WID_TOP=4096 GT5P_SAMPLE_TOP=1 GT5P_SAMPLE_JITTER=1`.
Use `scripts/diag/lanecomp.py gt5.map <log.err> --exe gt5.exe --wid 4
--rounds 14-15`. Timestamp 6b1d92e6 matched, 107656 unwind ranges.
The two ten-second rounds span the recording and surrounding race,
so these are sampled instruction locations across the opening, not
crowded-only CPU times. 19,974 W4 samples, 881 unprinted (4.4% retained
in denominator). Sampling can perturb scheduling and includes blocking.

- Lifted car code 47.0%, dispatch 10.7%, native kernels 8.5%, DMA/copy
  8.5%, lock line 4.4%. The largest named runtime functions were
  `spu_wrch_impl` 6.9%, `spu_indirect_branch` 6.4% and
  `spu_drain_call_impl` 4.3%. Inlined helpers count under their caller.
- Grouping by lifted function entry with `--regions`, [0x9400,0xA400)
  accounted for 10.8% and [0xB800,0xD400) for 18.5%. Splitting the latter
  at C318, CC00 and CD30 gave 7.1%, 4.8%, 0.3%, 6.2% (rounded).
  These are address buckets, not semantic boundaries or removable time.
  The top three lifted entries were 9500 (3.3%), C318 (2.9%) and
  96A0 (2.8%). The earlier 9400 loop merge slowed its offline benchmark.
- Next, capture the high-volume unpack and packing loops on this route
  and compare byte-exact native SIMD against the existing code including
  dispatch and handoff costs. Check the W4 time outside runs and the
  walker's own busy time alongside it. A narrow matrix rewrite or another
  cull-only change has little support here. No consumer bypass.

**2026-12-13, batching transient vertex uploads on replay.**

`RSX_VRAW_BATCH=1` in the D3D12 backend keeps the normal draw-time copy
from guest memory into a CPU mirror. The walker compares the live bytes for
ring reuse and extends or replaces regions as before. Replay copies the used
prefix of the mirror to the mapped upload heap once after the GPU wait,
before either early or late command submission. This also runs when VRAM
staging is disabled. It shifts the second copy off the walker and combines
small writes. It does not reduce the guest bytes read or eliminate the
second copy. The contiguous upload includes alignment holes and guard
bytes. Vertex formats, grouping, index handling, guest writes, W4 publication
and the persistent vertex area remain unchanged.

The mirror has one half per frame parity (48 MiB extra at default size).
`rt_submit` publishes the completed extent in the job before switching
recording to the other half. Replay reads its own parity and extent.
`rt_wait_idle` prevents recycling that half during replay. Synchronous
rendering uses the live cursor. Allocation failure or a nonzero
`RSX_VTXGPU_FLOATIN` uses immediate uploads. Unset or zero rolls back.

Both arms also check the stream identity after a region hash match and
bound the comparison against the actual copied length. With padded
vertices, an adjacent batch can begin after the preceding copy ends.
Subtracting that start from the end previously underflowed an unsigned
length. Such gaps and hash collisions now take the fresh-copy path.

`scripts/test/rsx_vraw_batch.py` extracts production ring placement,
comparison, staging and flush functions with synthetic memory, two frame
slots and a stub page map. It compares referenced bytes for four alignments
after recording both frames and changing guest data. Other cases cover
remapped and missing pages, extension, replacement, conflicting layout,
gaps, capacity, callbacks and fallback. It simulates the handoff serially.

Runtime `644e12ef`. The full patch applied to a fresh index at 5244db9
and reproduced the tested backend blob. The differential test and
`scripts/test/rsx_ix_fast.py` passed. Updated the latter's disabled W4
stubs to compile the current indexed upload path.

Private 01.04 Monza, same exe `9a29a7d0...` in run order. Relinked the
vertex program experiment's objects with the new backend (stale profile
warnings on changed code), without the concurrent walker affinity change.
Separate copies of one warmed cache and seed. Packet state and command
checks on, VP reuse and W4 experiments off. Frame recorder CPU enabled
at RaceStart+10 for eight seconds. Files in `D:\pt5-geom104\rawbatch`,
local drivers `scratch/raw_race.py`, `raw_read.py` and `raw_crowd.py`.

Race clock seconds 2-12. Times in ms/frame. Replay and early copy are
wall times, with the flush included in early copy. Late is the percentage
of presentation intervals over 25 ms. Clock is guest seconds per wall second.

| Run | Walker CPU | Active | SPU wait | Replay | Early copy | FPS | Clock | Late % | p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| raw1off | 13.74 | 15.33 | 4.09 | 10.87 | 0.178 | 45.76 | 0.9948 | 22.17 | 50.79 |
| raw1on | 13.45 | 15.48 | 4.04 | 10.80 | 0.618 | 45.81 | 0.9986 | 19.65 | 44.71 |
| raw2on | 13.13 | 15.19 | 2.44 | 11.08 | 0.604 | 45.86 | 0.9695 | 17.55 | 79.75 |
| raw2off | 12.97 | 15.65 | 1.85 | 10.56 | 0.185 | 49.85 | 0.9972 | 11.02 | 41.23 |

Crowded section (recorder seconds 5-7, same definition as the affinity
screen), 73/77/62/84 cycles, none excluded. Walker CPU in run order was
15.22/14.97/15.43/14.53 ms per cycle. W4 summed lane CPU was
78.74/75.98/75.81/72.36 ms. The two baselines differed substantially
in wait time. Neither the full window nor the crowded section shows
repeatable walker savings. Early copy took 0.44 and 0.42 ms longer.
The second enabled run also lost race clock and had poor p99 pacing.
Keep batching off. No claim of a causal FPS loss from this small sample.

All runs passed command checks with no reported drops, disjoints or
PSO failures. The screenshots show the scene and HUD after the field
had left, so close-car visual parity remains unchecked. No release,
02.11, low-core or combined affinity result.

**2026-12-13, walker on its own CPU (`GT5P_WALKER_CPUS`, port, default off; 01.04 Monza measured: gain).**

`src/gt5p_present.cpp`. `GT5P_WALKER_CPUS=<hex>` pins the walker (present) thread to those
logical CPUs, by affinity and thread CPU set. `GT5P_WALKER_RESERVE=<hex>` (default: the
walker mask) is removed from the SPURS lanes' and replay thread's ceilings
(`g_spurs_lane_allowed_mask`, `g_rsx_replay_allowed_mask`) and from the process default CPU
set, so threads without their own mask avoid it as well. Guest PPU CPUs are never used.
Unset or `=0`: exactly as before. With `PS3_HOST_AVOID_PPU=0` the lanes may also use the
PPU CPUs. A `[sched] GT5P_WALKER_CPUS:` line reports the masks.

Question: the critical-path profile gave the walker 2.35 ms/frame busy but off CPU
(preemption by lanes and replay on shared CPUs), and asked whether W4 can keep up at 60.

Host i5-12400F (6 cores / 12 threads); guest PPU threads on CPUs 2-5. Private relink of
the packet-state screen objects (runtime `c93faa22`, `RSX_PACKET_STATE=1`, both W4
experiments off, `RSX_CMD_CHECK=1`), exe `4cc3d048...` for base-1/r1-1/r2-1 and
`d3a83466...` (adds the AVOID_PPU=0 case only) for the rest. Same seed, separate copies of
the warmed cache, `GT5P_FRAMEREC=@RaceStart+10,8 GT5P_FRAMEREC_CPU=1`. Scripts
`scratch/wcpu_build.py`, `scratch/wcpu_race.py`; data `D:\pt5-geom104\walkercpu`.
FPS, clock, p99, walker CPU/active and SPU wait cover race seconds 2-12; off-CPU from
`critpath.py`; "crowded" is recorder seconds 5-7 (`scratch/monza-lane-cost.py`), where the
field is on screen.

| Arm | Masks | FPS | Walker CPU | Active | Off CPU | SPU wait | p99 ms | >25 ms | Crowded frame | Crowded W4 CPU |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| base (4 boots) | - | 50.44 | 13.03 | 15.39 | 2.49 | 1.71 | 41.1 | 9.4% | 24.0 | 74.3 |
| r1x (3 boots) | walker 0x800 | **53.02** | 13.17 | 13.41 | **0.34** | 3.05 | 35.5 | 7.5% | 23.0 | 71.6 |
| r1 | walker 0x1 | 52.05 | 13.33 | 15.03 | 1.78 | 1.84 | 41.0 | 7.9% | 23.4 | 73.7 |
| r2 | walker 0x1, reserve 0x3 | 46.93 | 11.65 | 12.89 | 1.34 | 6.02 | 51.5 | 24.7% | 26.6 | 75.1 |
| r2x | walker 0x800, reserve 0xC00 | 49.95 | 10.93 | 10.97 | 0.19 | 7.06 | 40.5 | 14.8% | 25.5 | 75.4 |
| r2n | as r2x, `PS3_HOST_AVOID_PPU=0` | 51.71 | 11.28 | 11.35 | 0.19 | 5.20 | 37.8 | 9.8% | 23.8 | 73.9 |

Base boots in order: 49.87, 51.84, 52.18, 47.88 FPS (base-4 clock 0.979); r1x: 53.28, 52.52,
53.28. Every r1x boot beat every base boot. Order: base-1, r1, r2, r1x, r2x, r2n, base-2,
r1x, base-3, r1x, base-4. No command-check reports, PSO failures, dropped or disjoint
presents, or excluded recorder cycles.

Reading:
- **One CPU for the walker removes its preemption** (2.49 -> 0.34 ms/frame) and gains about
  2.6 FPS (+5%), with better p99 and fewer frames over 25 ms. CPU 0 does worse than CPU 11
  (1.78 ms still off CPU): interrupts and other work land there.
- **A whole core** (sibling idle too) also removes hyper-threading contention: walker CPU
  13.0 -> 10.9-11.3 ms, busy 11 ms. At that point the walker alone would allow about 90 FPS.
  But the lanes lose two CPUs and W4 sets the frame (SPU wait 5-7 ms), so FPS falls.
- **W4 is the next limit.** In the crowded stretch W4 needs 71-75 ms of lane CPU per frame
  in every arm (about 37-40 ms with few cars), independent of lane capacity, so it is work
  rather than waiting. W4 runs on four lanes (guest maximum contention 4 on the five-SPU
  instance), so at 60 FPS it has 66.7 ms. Even with the walker on a whole core, the crowded
  frame stays 23-25 ms.

For a locked 60 at Monza on this machine: W4's crowded-stretch work must fall by about a
quarter (to roughly 55 ms/frame, about 14 ms per lane), and the total lane load must fit
the CPUs left after giving the walker a core. Keep the switch default off: topology choice
(which CPU, how many logical CPUs) is untested on other machines and low-core layouts.

**2026-12-13, repeated vertex program lookup in indexed draw recording.**

`RSX_VP_REUSE=1` in `libs/video/rsx_d3d12_backend.c` adds a second lookup
after a miss in the last-generation memo. The walker still selects the
program start and END extent on each such miss. A 256-entry table uses
three sampled dwords and the byte count to choose a candidate. Only an
exact comparison of all bytes in that extent can reuse the original FNV
hash. A difference replaces the entry. Programs over 2 KiB go through the
original lookup. Storage is about 516 KiB, static to the draw recording path.

CPU input and GPU fetch have separate slot hints. A hit requires a current
in-range slot with the matching backend hash. The live shader table appends
one entry per hash. A stale hint falls back to the original search. Pending
compilation is retried, interpreter registration and diagnostics still run,
and no compiled object or guest pointer is retained. The backend's existing
32-bit hash identity remains unchanged. No changes to guest memory,
texture state, draw order or the W4 path. Default off.

`scripts/test/rsx_vp_reuse.py` compiles the production hash and reuse helpers
with a stub shader table. It compares 18,000 lookups against hashing and
scanning, plus directed bucket collision, pending, table reset and CPU/GPU
cases. It does not exercise compilation or driver behavior.

Private Monza 01.04 executable
`0745f981bf110cc5c1de45c48b4f6b28835527aed1e5a695d802e67cf3b375a7`
used the packet screen objects below with the backend rebuilt (stale PGO
warnings). Same save seed and separate copies of the same warmed cache.
Both boots used `RSX_PACKET_STATE=1 RSX_DRAWPROF=1 RSX_CMD_CHECK=1` with
both W4 experiments off and the same frame recorder settings as below.
The stage figures use full five-second drawprof intervals after RaceStart,
discarding the first report that straddles the milestone. Weight each
reported ms/frame and calls/frame by frames. Their ratio estimates time per
call from rounded TSC measurements including probe costs and preemption.
The separate FPS, clock and walker figures cover race seconds 2–12.

| Run | Reuse | Profiled frames | Lookup ns/call | Lookup ms/frame | Indexed ms/frame | Walker CPU ms/frame | FPS | Clock | p99 ms | >25 ms / intervals |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| vpr1off | Off | 1014 | 328.3 | 0.577 | 7.066 | 13.70 | 48.98 | 0.9995 | 45.59 | 56 / 490 |
| vpr1on | On | 1014 | 202.1 | 0.357 | 6.775 | 13.85 | 48.51 | 0.9941 | 42.20 | 65 / 488 |
| vpr2on | On | 1006 | 208.8 | 0.369 | 6.790 | 13.53 | 49.20 | 1.0000 | 38.58 | 76 / 492 |
| vpr2off | Off | 1040 | 340.6 | 0.598 | 6.840 | 13.52 | 50.88 | 0.9958 | 36.49 | 43 / 511 |

Mean lookup fell from 334 to 205 ns/call, about 0.22 ms/frame saved in
this stage. In the shorter race-clock window, mean walker CPU rose from
13.61 to 13.69 ms/frame, FPS fell from 49.93 to 48.86, and intervals over
25 ms increased in both pairs. No game-level gain established. Keep off.
Roster differences, draw profiling and the private relink limit inference.
The eight-second recorder windows had 279, 278, 281 and 282 new PSOs in
run order. No command-check reports, PSO failures or dropped/disjoint
presents. Screenshots near second 17 showed the track and HUD without
nearby cars. No car parity or 02.11 validation. Runtime `c93faa22`. The
full patch applied to a clean index at `5244db9` and produced the same
backend blob.

**2026-12-13, RSX walker packet processing (private Monza 01.04 screen).**

`RSX_PACKET_STATE=1` opts into processing more of an incrementing FIFO packet
inside `rsx_process_method_run` in the runtime's `libs/video/rsx_commands.c`.
The existing walker bounds each call to the mapped part of one header on
one IO page. No lookahead into another header, publication cache or new
guest memory access is needed.

- Consecutive vertex formats and offsets use the existing attribute handler
  directly. Index address and DMA stop before DRAW_INDEX_ARRAY. BEGIN, END,
  dirty state callbacks, draw coalescing, uploads, reports, barriers and
  guest writes follow the existing paths.
- SSSE3 builds byte-swap four dwords at once for full vectors of vertex
  microcode and aligned transform constants. Integer compares preserve the
  exact generation increments, including NaN payloads, signed zero and the
  existing same-value switches. Previously untouched microcode always
  advances generation. Partial extensions, tails and bank crossings use the
  scalar run. Every valid constant write still marks the touched slots dirty.
- Default off. The existing method-run and hot-method gates still apply.
  Active replay capture disables the new paths. Unset the switch or use
  `RSX_PACKET_STATE=0` to roll back. No change to either W4 default.

`python scripts/test/rsx_packet_state.py` extracts the production run,
attribute handler and state definition from the patched runtime. It compares
the consumed count and entire state to the old run with scalar attribute
and index setters. The harness controls the switch and stubs capture hooks.
It checks generation changes, capture fallback and 24,000 randomized
packets. It does not exercise GPU execution or the outer FIFO loop.

Private executable `d6533e5d04fcb3907b1fd86246327d26cc56ec81a6f71f9dcad534a624aeff5e`
used the [W4 comparison relink](w4-ix-consumer.md#measurements) with this
command processor. Stale profile warnings on changed code. Monza 01.04,
one boot per row, separate copies of the same shader cache and the same
save seed. Set `GT5P_NATIVE_GEOMETRY=0 GT5P_W4_IX=0 RSX_CMD_CHECK=1`,
`GT5P_FRAMEREC=@RaceStart+10,8 GT5P_FRAMEREC_CPU=1` and toggle
`RSX_PACKET_STATE`. No frame generation or VSync. Opponent rosters vary.

Guest seconds 2–12 from the longest monotonic clock segment in each frame
CSV (release gate). Walker CPU, active wall and SPU wait are ms per frame.
Clock is race seconds per wall second.

| Run | Packet | FPS | Clock | Walker CPU | Active | SPU wait | p99 ms | >25 ms | >33.4 ms | Intervals |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| pkt1off | 0 | 48.97 | 0.9995 | 14.30 | 16.71 | 1.23 | 46.81 | 58 | 6 | 490 |
| pkt1on | 1 | 50.53 | 0.9986 | 13.02 | 15.39 | 2.09 | 35.68 | 54 | 8 | 506 |
| pkt2on | 1 | 50.92 | 0.9984 | 12.91 | 15.24 | 1.95 | 44.09 | 58 | 7 | 510 |
| pkt2off | 0 | 49.04 | 0.9967 | 14.22 | 17.05 | 0.88 | 45.32 | 51 | 7 | 492 |

Shorter recorder window using `scripts/diag/critpath.py` and
`scripts/diag/w4_geometry.py` on the paired files. Walker busy includes
preemption. W4 here is the wall time attributed to a running W4 lane on
the critical path, excluding overlapping execution. All times in ms/cycle.

| Run | Cycles | Cycle | Walker busy | Walker CPU | W4 | Draws/frame | New PSOs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| pkt1off | 390 | 20.48 | 16.87 | 14.31 | 0.70 | 2043 | 276 |
| pkt1on | 398 | 20.05 | 15.50 | 12.95 | 1.50 | 2039 | 274 |
| pkt2on | 400 | 19.93 | 15.30 | 12.84 | 1.47 | 2040 | 278 |
| pkt2off | 387 | 20.62 | 17.14 | 14.26 | 0.67 | 2040 | 275 |

Both orders reduced walker CPU (mean 14.26 to 12.97 ms/frame) and improved
throughput (49.00 to 50.72 FPS). The two CPU savings were 1.28 and 1.31 ms.
Mean SPU wait rose from 1.06 to 2.02 ms. Critical-path attribution gives
about 0.8 ms more to running W4 lanes. This suggests the faster walker
reaches unfinished work sooner. It does not identify a particular W4 job
as the cause. Intervals over 25 ms were mixed. No dropped/disjoint presents,
recorder cycle exclusions, command-check reports or PSO failures. Screenshots
around race second 17 showed track, mirror and HUD. No close cars were
visible, so car rendering parity remains unverified.

Keep this opt-in pending source-fit release profiling, 02.11 and low-core
validation. Runtime commit `31150f82`. The full compatibility patch applied
to a temporary index at `5244db9` and the resulting command processor matched
the tested source byte for byte.

**2026-12-13, W4 geometry and index reuse, 01.04 private screen.**

The W4 publication hook now snapshots and widens u16 runs in one pass.
The walker can use a prepared run after checking the address, first index,
count and live bytes while holding the slot. Busy or changed slots fall
back. The previous optimistic copy could race a writer. Vertex fetch,
command walking, guest writes and synchronization remain unchanged.

The combined Monza run gave 46.38 FPS against 49.47 baseline, with 89
versus 45 intervals over 25 ms. One boot per setting, different opponent
rosters. Leave both features off by default. See the
[four-run comparison and reproduction steps](w4-ix-consumer.md#measurements).

**2026-12-12, native W4 draw records checked against the renderer (01.04, diagnostic, default off).**

`GT5P_W4_DRAWREC=[@<milestone>+]<start_s>,<len_s>` builds a native draw record for every W4
`b0196FF40` `func_0001036C` publication and compares it with the renderer's own decode when the
walker consumes the block. There is no consumer bypass: every guest write, barrier, semaphore and
fallback runs unchanged.

- **Producer side.** The record uses the existing `0x1036C`/`0x4128`/`0x4170`/`0x41A0`/`0x10764`/`0x1078C`
  hooks (`src/gt5p_w4_drawrec_impl.h`, included by `src/gt5p_w4_pub_shadow.cpp`; no CMake or config
  change). Each invocation's geometry PUTs are copied from the final LS bytes, after fixups, into
  per-thread scratch. The command-block PUT is decoded from the exact bytes about to be published:
  attribute offsets, index buffer and format, begin, batches. Per-batch index min/max and an FNV hash
  come from the invocation's own geometry. The record is inserted PENDING and becomes PUBLISHED only
  after that PUT (`0x41A0`).
- **Consumer side.** The runtime calls a new callback, `g_ps3_w4_drawrec` (`include/ps3emu/w4_drawrec.h`,
  runtime `fb65547c`, one predicted branch when off). It reports each indexed draw as decoded,
  with rdtsc time for the whole draw and for its index/vertex upload. The record is found by the
  block's guest EA. The walker reaches blocks through another IO alias, so IO-offset keys matched
  nothing in the first run. Generation is confirmed when the live command bytes equal the record's.
  The fields compared are: attributes, index offset and format, primitive, base/restart, that the call
  is a whole run of batches, min/max, index bytes now in guest memory, and that every vertex byte
  read lies inside the invocation's geometry PUTs.
- **Tests.** Core `src/gt5p_w4_drawrec_core.h`; synthetic test `scripts/test/w4_drawrec.py`, 13 cases,
  PASS. The cases cover lifecycle, pending race, slot reuse, ambiguity, field and byte mismatches,
  batch tiling, abort, 16 KiB splits, unsupported blocks, cap, 4 producers + walker, consumption
  coverage and IO aliases.

Private relink: 0.5.1-rc-104 objects plus backend/commands from runtime `fb65547c` and this
port file, `D:\pt5-release\drawrec-exe`. Monza `@RaceStart+10,2` (`drawrec3`, 2.0 s, armed run
41.6 FPS, clock 0.997):

| | count |
|---|---:|
| W4 publications recorded | 49,253 (0 dropped, 0 aborted) |
| of which state-only (no `0x1824` batch) | 7,212 |
| renderer indexed draws | 189,338 (about 2,270 per frame) |
| matched to a W4 record | 44,772 (23.6%) |
| fully verified | 42,037 |
| continuation of a >1024-index run (1 carried index, min/max not comparable) | 2,735 |
| any field or byte mismatch | **0** (attributes 164,615 equal, index hash 44,772 equal, vertices inside 44,772) |
| pending race (new record over the slot being read) | 4, attributed to neither |
| record consumed exactly once / partly / twice / never | 42,037 / 0 / 0 / 7,216 (7,212 state-only) |
| draws from blocks no in-window W4 publication wrote | 144,562 (76%) |

The 42,894 "stale" draws read a range an older in-window record covered, but the bytes had since been
overwritten. In every sampled case the write did not come from an in-window W4 publication, so a
different producer shares these ring addresses. W6's RSX-only output is a candidate; it was not
identified.

**Renderer cost of the verified W4 draws** (rdtsc inside the draw, observer excluded, armed run):
68.9 ms/s, which is 1.65 ms per frame at 41.6 FPS (3.28 us per draw). The index decode and vertex
upload part is 31.8 ms/s, 0.76 ms per frame (1.51 us per draw). Other draws cost 5.07 ms per frame.
W4 draws are therefore about a quarter of the backend's draw-recording time. A direct consumer
could remove at most part of that: the upload still has to produce the same index and vertex
data unless W4 writes it in upload form. The method decode of the block itself was not timed.
The observer costs 164 ms of walker time and 140 ms of SPU time per 2 s window, and the armed run is
slower (41.6 against about 51 FPS unarmed). These per-frame figures are armed numbers, not a ceiling.

Not established: that nothing else reads or rewrites a block or its geometry between publication
and consumption. Equal bytes at the read do not exclude a change and restore. Also open: what
writes the stale ranges, 02.11, and other tracks. Next step if pursued: time the walker's block
decode and see whether W4 could emit the upload form, before any bypass design.

**2026-12-12, native car projection and triangle compaction (01.04, opt-in).**

The private headless Monza capture sampled 240 entries to W4 `b0196FF40` at
`0xAB00`, starting 14.4 seconds after RaceStart. The separate probe at
`0xB5D8` saw no entries while the first probe counted at least 310,000. This
sample supports working on projection and culling. It says little about
other passes, views or versions.

`GT5P_NATIVE_GEOMETRY=1` in `src/gt5p_native_cull.c` selects the existing
`0xAD30` batch boundary with three changes. The transform leaves host-order
vertices for this call as well as writing the original big-endian scratch.
The pattern 5 coverage test looks up eight thresholds at once, using aligned
dwords inside the 512-byte table. The packer compacts four records at a time
using a stable permutation and masked stores. It reproduces the last aligned
pair, including the residual bytes of rejected and padded triangles.

Only an uninterrupted batch with matching projection address and size can
reuse those vertices. An overlapping stack frame, list alias, nonzero write
cursor or unusual alignment leaves the cull to the existing code. No list
bytes change before all decisions and counter checks succeed. The interrupt
exit at the computed branch, publication, DMA and walker remain in place.
Unset the switch to restore the previous configuration. The separate
`GT5P_CAR_BATCH=1` still selects the old batch when native geometry is off.
Both switches default off.

Use `python scripts/test/native_cull.py --geometry --states <capture>` on
a hooked lift, then repeat with `--irq` and with `--expand --patterns 1,5`
on a small subset. Keep captures and dumps private. The test compares
hashes of the full local store, return PC, interrupt enable and registers
outside volatile r2–r79. The offline bench stubs the publication observer.
The bench checks every coverage-table phase at and around its threshold.
It compares all 131,070 masks for 1–16 triangles with the old store model,
including guards, unused bytes and register updates.

On the 240 captured states, both arithmetic policies matched the lifted
reference. A separate byte comparison of the dumps verified the store,
nonvolatile registers and PC, including a second run with interrupts pending.
225 calls reached the batch hook, 195 using the coverage table. Every one
completed natively on the normal replay and exited at the interrupt hop
with an interrupt pending. Expanding the first six captures to 432 cases
with smaller counts, both facing signs and patterns 1 and 5 also matched
in both arithmetic modes. 288 completed natively and 144 took the fallback.

Offline timing used one bench executable per arithmetic policy with counters
off. Each number is the median of four interleaved runs summing the 240
per-state median times (15 repetitions per state). With double intermediates
the default took 906.4 µs, the old batch 879.6 µs and native geometry 721.9 µs.
With FMA they took 638.8, 615.0 and 449.5 µs respectively. These are costs of
the captured routine only. The renderer and the rest of W4 are outside this
measurement. No race FPS or pacing gain is established.

Against a separate build of the unmodified `0470363` cull, the opt-in
path also took less time. In an eight-run interleaved repeat (seven
repetitions per state), original / switch off / switch on took
1020.8 / 1028.1 / 798.5 µs with double intermediates and
664.4 / 683.6 / 475.4 µs with FMA. The small switch-off increase also
appeared in the first four-run comparison (+2.2% and +2.7%). Build layout
and timing variation are uncontrolled. Treat this as a possible default
regression before release. A private forced-inline loop split was mixed
and was left out.

The private `geom-trial1` Monza smoke reached RaceStart and ran for another
21 seconds with `GT5P_NATIVE_GEOMETRY=1 GT5P_CAR_BATCH_STATS=1`. The final
periodic report counted 259,219 native completions (222,921 with coverage)
in 278,842 batch entries. The other 19,623 left the cull to the original
path. That counter includes interrupt exits. This used a private relink of
the 0.5.1-rc-104 objects with stale profile data for changed functions and
`PS3_HEADLESS=1`. The GPU backend was disabled. Rendered parity, full-frame
performance and 02.11 remain unverified.

**2026-12-12, critical-path profile of the Monza frame (`scripts/diag/critpath.py`, 01.04, measured).**
- **Question:** exactly what the frame time is spent on, so work goes where it shortens the frame.
- **Tool:** `scripts/diag/critpath.py <rec.csv> [--map] [--json]` reads a `GT5P_FRAMEREC` record. A frame is one walker cycle (user command 0 to the next), as in `framerec.py`. Every moment of it goes to exactly one cause:
  - the walker's own work;
  - its waits, each followed back up the chain: covering SPU PUT -> the producing lane run -> that pass's dispatch -> the latest ready event before it -> the releasing lane run or PPU thread, recursively; main-ring and new-command waits go to gFKsE (running, or blocked in a call over 20 us);
  - replay and GPU-fence submit waits.
  The causes add up to the cycle (checked: attributed = mean cycle).
- **Recorder additions** (port only, `src/gt5p_framerec.cpp`):
  - `GT5P_FRAMEREC=@<milestone>+<s>,<len>` opens the window relative to a milestone, e.g. `@RaceStart+10,8`. Note: the race clock starts about 7.8 s after the `RaceStart` milestone, so `+10,8` covers about race clock 2-10 s (the gate measures 2-12 s).
  - `GT5P_FRAMEREC_CPU=1` adds each thread's CPU cycle count to every event (8th column, `#tsc_hz`), so each cause splits into the CPU its thread used and time off the CPU (interpolated between that thread's events; exact for the walker's busy time).
  - Both are off unless set; `framerec.py` reads the extra column.
- **Validation:** over the record's exact window the gate's frame CSV agrees (walker active 16.46 against 16.47 ms, main-ring waits 3.61 against 3.55, replay 0.37, GPU 0.17). 0 events dropped; FPS with the recorder on 51.9 (normal for this engine).
- **Result** (engine `D:\pt5-release\rtcrit-exe\gt5.exe`, release-gate Monza, `@RaceStart+10,8`, 412 frames, 19.38 ms mean; `D:\pt5-release\rtcrit\crit2.csv/.json`):

  | What the frame waited on | ms/frame | share | CPU | off CPU |
  |---|---|---|---|---|
  | walker's own work | 16.18 | 83.5% | 13.83 | 2.35 |
  | gFKsE (frame build) running, walker waiting for its commands | 1.78 | 9.2% | 1.62 | 0.15 |
  | W4 lane (car pass) producing a parked word | 0.39 | 2.0% | 0.34 | 0.05 |
  | SPU-ring waits with no covering PUT | 0.20 | 1.0% | | |
  | user-command delivery | 0.20 | 1.0% | | |
  | gFKsE blocked in calls (syscall 107, HLEs) | ~0.4 | ~2% | | |
  | replay thread, GPU fence | 0.19 | 1.0% | | |
  | W5, W6, SPURS scheduling | 0.04 | 0.2% | | |

- **Reading:**
  - The frame is the walker. W6 (the busiest SPU lane, ~15-18 ms a frame) is not on the critical path (0.03 ms/frame): it has slack. W4 is on it for 0.4 ms. Replay and GPU are off it.
  - Walker CPU 13.8 ms: draw recording about 6.5-6.8 (`RSX_DRAWPROF`, option 5 audit) and command interpretation about 7 (m143c/m144: inline image transfers the largest known class).
  - **The walker's 2.35 ms "busy but off CPU" is preemption.** Outside sampler (`os_state.exe`, `D:\pt5-release\rtcrit\crit3.os.csv`; the sampler perturbs, FPS 48.5): running 67.6%, ready without a CPU 17.9%, waiting 14.1% (matching its logged waits). The walker runs at normal priority (dynamic 12-13) on mask `FC3`. The SPURS lanes (ABOVE_NORMAL, 13-14) and the replay thread (14) share those CPUs; when the walker was ready, on average 6.4 lanes and the replay thread were running.
- **Walker priority experiment** (`GT5P_WALKER_PRIO=above|highest|critical`, port, `src/gt5p_present.cpp`, unset = normal as before):
  - A/B `normal` against `highest` (order OFF ON ON OFF OFF ON; `D:\pt5-release\rtcrit\wprio-ab\results.json`): FPS OFF/ON 51.14/53.55, 50.43/52.44, 47.65/46.83 (the third pair degraded in both arms, race clock 0.98/0.96). Walker active lower in all three pairs (-1.7 ms/frame), walker SPU waits +1.3 ms/frame.
  - Critical path with `highest` (`crit4`, 393 frames, 20.32 ms): walker busy 14.93 (CPU 14.76, preempted 0.17); W4 now 1.69 ms on the path (its lanes preempted 0.48); SPU-ring waits without a covering PUT 1.16.
  - **Reading:** the preemption moves to W4's lanes on the shared CPUs, and the walker's own CPU rises about 0.9 ms (more park retries while it waits). No gain is established; it stays off.
- **What to work on, in order** (from this profile):
  1. **Walker CPU (13.8 ms/frame)**: draw recording (upload/`vgpu_finish`, constants) and command interpretation (inline transfers). Each ms removed here shortens the frame until W4 or gFKsE takes over.
  2. **Walker CPU time that does not come from the lanes' share**: about 2.35 ms/frame of preemption. Priority alone moves it to W4; a CPU the lanes do not use would be the test.
  3. Not worth working on for frame time at Monza: W6, W5, replay, GPU. W4 and gFKsE matter only after the walker is faster.

**2026-12-12, `tex_snap_draw` memo (`RSX_TEX_SNAP_MEMO`, runtime, default off; 01.04 Monza measured: no gain).**
- **What it does:** in a race one volatile texture entry stays live, so every draw took the SRW lock and compared 16 units with 16 entries. With the memo on, a draw skips the locked pass when its bindings (the offset of each set, non-cube unit), the frame, the recording frame set and a snapshot generation all equal those of the last draw whose full pass changed nothing.
  - **The generation `s_tex_snap_gen`** is bumped by every writer of what the pass reads: volatile mark, sweep and expiry, the pass's own copies, the copy-protection snapshot paths, and the frame-done and next-frame resets.
  - **Switches:** unset or `=0` runs every pass as before; `=1` on; `=2` check mode runs every pass and logs a skip that would have changed state (`[tex-snap-memo]`, with the cause: sweep, expiry or copy).
  - **Commit:** runtime `perf/draw-cpu` `b7772483`. The `rsx_d3d12_backend.c` patch section was regenerated (identical at `7af8f11e` before), and a fresh 5244db9 plus the patch gives the file exactly.
- **Check-mode history:**
  - The first detector counted any generation change as a miss and reported many. The replay's frame-done reset bumps the generation without the lock, so the detector now counts only changes made by the pass itself.
  - The second run reported **1 real miss in about 3.5 million passes**. Cause found in the code: after unlocking, the memo stored `frame_count` again. If the replay advanced the frame between the pass and that read, the memo claimed the new frame without its sweep, and the next draw would skip it.
  - Fix: store the frame read inside the lock, and keep the memo only if the frame did not move during the pass.
  - With the diagnostic build before the fix: 0 misses in 4.93 million passes. With the fixed engine (`D:\pt5-release\rtsnap-exe\gt5.exe`, `fbf67593...`, `scratch/pv/snap-check3.err`): **0 misses in 3.74 million passes**, 0 `CMD_CHECK`/`PSO FAIL`, race clock 0.999.
- **Effect on the draw cost** (`=1`, `RSX_DRAWPROF=1`, race; `scratch/pv/snap-on.err`): about 52% of draws skip. `tex_snap` 0.50-0.68 ms/frame against 0.79-0.88 in the option 5 audit run. Picture correct (`scratch/pv/snap-on.menu2.png`).
- **A/B** (`=0` against `=1`, no profilers, order OFF ON ON OFF OFF ON, pre-fix engine; the fix changes only the rare race; `D:\pt5-release\rtsnap-ab\results.json`):

  | | OFF | ON |
  |---|---|---|
  | walker active ms/f | 16.58, 15.96, 16.42 (mean 16.32) | 16.10, 16.23, 16.35 (mean 16.23) |
  | FPS | 50.92, 52.05, 51.27 (mean 51.41) | 51.65, 50.58, 51.63 (mean 51.29) |
  | replay work ms/f | 9.86 mean | 9.80 mean |
  | race clock | 0.999 | 0.998 |

- **Reading:** walker pair deltas are -0.48, +0.27 and -0.07 ms/f: mixed, within run-to-run noise. The instrumented saving of about 0.25 ms/frame is below what this harness resolves on the walker, and FPS does not move. **No gain is claimed.** As with `RSX_VCB_RANGE` and `SPU_WRCH_INLINE`, it stays off.

**2026-12-12, option 5 audit (skip CPU vertex analysis on GPU-fetch draws): nothing to remove (01.04 Monza, measured).**
- **Question:** whether the walker's GPU-fetch path still counts, scans or classifies vertices for results it never uses, as GT6 did with distinct-vertex counting.
- **Answer: no.**
  - On GPU fetch, `ix_vertex` returns the guest index at once: no per-vertex hashing, conversion or distinct counting.
  - The index decode and min/max are one fused SIMD pass (`RSX_IX_FAST`), and the range feeds the copy.
  - `vgpu_finish_impl` already skips its key loop when `RSX_IX_FAST` is on.
  - 0 uploads fell back to the CPU, and 0 were left to the CPU as sparse.
- **Where the walker's per-draw time goes** (`RSX_DRAWPROF=1`, race, about 2,300 indexed calls per frame; `scratch/pv/dprof.err`): `draw_indexed` 6.5-6.8 ms/frame in total.

  | Stage | ms/frame |
  |---|---|
  | upload | 2.7 |
  | of which `vgpu_finish` | 1.85 |
  | of which `ix_begin` | 0.17 |
  | constants | 1.05-1.13 |
  | `tex_snap` | 0.8-0.9 |
  | `vs_lookup` | 0.55 |
  | surface | 0.45-0.5 |
  | record | 0.36 |
  | merge | 0.1 |

- **What `vgpu_finish` does** (`RSX_VTXSTAT=1`, per 5 s; `scratch/pv/vstat.err`):
  - about 2,400 GPU-fetch uploads per frame;
  - the cross-frame vertex cache compares about 5.5-7.4 MB of guest bytes per frame (stable streams once a frame, whole);
  - the ring copies about 3.3-3.7 MB per frame (guest to mirror to upload heap);
  - 145-150k new ring regions against 8-16k reused.

  That is exact byte work. Removing the compares needs an identity proof (option 7); write-watch was measured slower in 0.3.4.
- **Walker candidate found instead: `tex_snap_draw`, 0.8-0.9 ms/frame.**
  - In the race, a volatile texture entry stays live, so every draw takes the SRW lock and checks 16 units against 16 entries.
  - A snapshot is copied at most once per frame per texture.
  - An exact cheaper check (a lock-free generation-tagged copy of the live offsets, or skipping units whose binding has not changed since the frame's snapshot) would shrink that cost.
  - Not built.

**2026-12-12, shared texture tables (`RSX_SRV_SHARE`, runtime, default on; 01.04 Monza measured).**
- **What it does:** the replay pre-pass resolves every draw's texture units into the draw's own table (`DRAW_SRV_BASE + d * 16`). A draw whose resolution inputs equal those of the previous draw that resolved its own table (the "owner") now reuses the owner's result. It binds the owner's table (`srv_table_of`, used by the replay bind and by the interpreter's `fp_interp_bind`), takes the owner's flags (`tex_sc/dz/disp/mip/self/self_tgt/rtcube/shd`, `dz_sel`, `tex_rt[]`) and writes the owner's texture-scale constants into its own constant slot.
  - **Inputs compared:** the sampled-unit mask (`s_fp_used`, or all 16 with `RSX_SRV_FAST=0`) and those units' whole texture records; colour target and MRT offsets (which decide self-copy); stencil bit 26 (mask passes skip the self-copy); whether the draw has a constant slot.
  - **Global state that must be as the owner left it:** the target-table generation (`s_rtm_gen`, bumped by every `off_rt_get`/`off_rt_retire`), the sub-viewport capture count, and the display/depth copy pointers.
  - **Exclusions:** the scene/HUD boundary draw (`FR->mv.disp`) never shares and is never shared from, because `mv_substitute`/`dlss_substitute` rewrite its own table at replay. Owners never cross frames.
  - **Why repeated uploads are safe to skip:** `vp_upload_tex_slot` returns a slot already used this frame without a check, so the owner's slot is what the draw would get.
  - **Switches:** `=0` resolves every draw as before; `=2` check mode resolves every candidate itself and compares views (`s_srvc`), flags and constants against the owner's, printing `[srv-share]` mismatches. A `[srv-share]` line every 600 frames gives the shared share.
  - **Caveats:** diagnostics that print from inside the unit loop see owners only. Interpreter copies of units outside the program's sampled mask come from the owner's (unwritten, unread) slots instead of the draw's own.
  - **Commits:** runtime `perf/draw-cpu` `7af8f11e`; patch sections for `rsx_d3d12_backend.c` and `rsx_fp_interp_backend.inc` regenerated (identical at `9b522f15` before), and a fresh 5244db9 plus the patch gives both files exactly.
- **Small fix from the request:** already done in step B (the `RSX_TEX_MIP_VIEWS` getenv is read once into a static, and `GetDesc` is called once).
- **Engine:** `D:\pt5-release\rtshare-exe\gt5.exe` (`b8ab956d...`, map beside it), built the same way as the five-switch engine (0.5.1-rc-104 objects, PGO profile kept).
- **Check mode** (`RSX_SRV_SHARE=2 RSX_CMD_CHECK=1`, one Monza run): about 2.5 million candidate draws compared, **0 mismatches**, 0 `CMD_CHECK`/`PSO FAIL`, race clock 0.998 (`scratch/pv/share-check.err`).
- **Hit rate (on):** 79% in the menus, 56% at loading, **33-35% in the race**, close to Ascension-R's reported 33% for its adjacent-draw pre-pass. Picture correct (`scratch/pv/share-on.menu2.png`).
- **Instrumented split** (`PERF=20`, race windows): pre-pass texture resolution 3.95 -> 3.05 ms/frame, `vp_upload_tex_slot` calls 4,600 -> 2,900 per frame (`scratch/pv/prof-srv.err`, `share-on.err`). The 0.45 ms/frame "textures" figure in the earlier replay profile is the replay loop's bind work, not this pre-pass.
- **A/B** (`=0` against `=1`, no profilers, order OFF ON ON OFF OFF ON; `D:\pt5-release\rtshare-ab\results.json`):

  | | OFF | ON |
  |---|---|---|
  | replay work ms/f | 10.55, 10.37, 10.27 (mean 10.40) | 10.10, 9.77, 9.57 (mean 9.81) |
  | FPS | 52.17, 51.08, 52.15 (mean 51.80) | 51.53, 52.04, 50.95 (mean 51.51) |
  | walker active ms/f | 15.71, 16.37, 15.95 | 16.13, 16.14, 16.59 |
  | race clock | 0.999 | 0.999 |

- **Reading:** replay work is lower with sharing on in all three pairs (-0.45, -0.60, -0.70 ms/f; mean **-0.59 ms/f, -5.6%**). FPS does not follow (-0.3 mean, 1 of 3 pairs higher), within run-to-run noise. Monza's frame is set by the walker and the game's SPU work, not by the replay thread, so the replay saving shows up as replay-thread headroom, not frames. Walker active time was +0.28 ms/f higher in the on arm; the walker does not run this code, so this is read as noise, not established. **No FPS gain is claimed.** Not measured: 2.11, the car list (79% menu hit rate, where the replay may matter more), and low-core machines.

**2026-12-12, five draw-CPU switches: live check and same-exe Monza A/B (01.04).**
- **Engine:** `D:\pt5-release\rtperf-exe\gt5.exe` (`09a8fc4c...`, map beside it): the 0.5.1-rc-104 objects with `rsx_d3d12_backend.c` and `rsx_commands.c` from `perf/draw-cpu` `9b522f15`, compiled with the release flags and its PGO profile (stale for the changed functions, the same in both arms). Harness: `release_gate.py`'s `monza_104` scene (SLS, race clock 2-12 s, bench stage `bench-775e252-monza`), arms by env only. Results: `D:\pt5-release\rtperf-ab\results.json` and per-run CSVs.
- **Check mode** (`RSX_GF_DEFCMP=2 RSX_GVA_CACHE=2 RSX_RT_FIND_FAST=2 RSX_CMD_CHECK=1`, one run): 0 `[gf-defcmp]`, `[gva-cache]` or `[rt-find]` lines, 0 `CMD_CHECK`/`PSO FAIL`, race clock 0.999; the race frame draws correctly (mirror, HUD, all standings names; `scratch/pv/perfab-0-check.menu2.png`).
- **A/B** (all four switches =0 against =1; B has no switch and is in both), order OFF ON ON OFF OFF ON:

  | | OFF | ON |
  |---|---|---|
  | FPS | 51.13, 47.76, 50.33 (mean 49.74) | 51.49, 51.60, 50.43 (mean 51.17) |
  | walker active ms/f | 16.27, 17.70, 16.66 | 16.15, 16.00, 16.32 |
  | replay work ms/f | 10.81, 10.68, 10.50 | 10.57, 10.31, 10.45 |
  | constant-bank copies / calls | 49-50% | 32% |

- **Reading:** the second OFF run was perturbed (race clock 0.981, p99 42 ms; the check run also read 47.3), and it drives most of the +1.4 FPS mean. Excluding it, the FPS difference is +0.2 (within run-to-run noise). In each of the three pairs, ON had lower replay work (-0.24, -0.37, -0.05 ms/f; about -0.2 ms/f, ~2%) and lower walker active time (-0.12, -1.70 perturbed, -0.34 ms/f). Walker SPU wait rose (0.31 -> 0.59 ms/f), consistent with a faster walker waiting for the same SPU work. `RSX_VC_SAME` cuts bank copies by about a third (about 9,300 -> 6,000 per 5 s window sum), the one per-switch effect measured directly. **No FPS gain is established;** a small per-frame CPU reduction is consistent across pairs. Not measured: 2.11, per-switch attribution, process CPU, the low-core topology.

**2026-12-12, five per-draw CPU reductions in the D3D12 backend (runtime; built as objects only, not run).**
- **Where:** runtime branch `perf/draw-cpu` (worktree `D:\pt5-release\rt-perf` of `ps3recomp-tourline5`). `51a0a1ac` is 5244db9 plus the patch as of `13fcf49`; one commit per step on top. `../ps3recomp-tourline5` itself was stale (no #102 or standings fix), and the release-build tree `D:\pt5-release\rt060` was left untouched. Only the `rsx_d3d12_backend.c`, `rsx_commands.c` and `rsx_commands.h` sections of `patches/ps3recomp-5244db9-local.patch` were regenerated (`git diff --binary 5244db9`; at the baseline commit this reproduced the old sections byte for byte). 5244db9 plus the patch applies cleanly and gives those three files exactly as on the branch.
- **A, `RSX_GF_DEFCMP`** (`e75871b5`; `=0` old hash, `=2` check mode, `[gf-defcmp]`): the GPU-fetch merge test compared a byte FNV-1a of `s_gf_def` (256 bytes, hashed per record and per merge attempt). Now the last committed GPU-fetch record's bytes are copied where the hash was taken (before `vgpu_mask_dup`, which `vgpu_write_desc` runs later; a merge writes no descriptors), promoted at `draw_count++`, and compared with `memcmp`. The copy is tagged (frame set, slot, `ix_gen`): `gf_slot()` passing implies the tag matches (dropped records clear their stamp and never commit; `draw_count` resets and parity changes come with `ix_frame_reset`). A mismatched tag refuses the merge and is counted. The exact compare can only refuse merges that a hash collision used to allow. `dr->gf_defhash` is now 0 unless `=0`/`=2`; only the merge test read it.
- **B, `srv_write_ex`** (`44e85e10`, no switch): `RSX_TEX_MIP_VIEWS` read once and `GetDesc` called once per miss instead of getenv plus up to two `GetDesc`; the view is written in the same order with the same values (null, 3D, cube).
- **C, `RSX_GVA_CACHE`** (`e73337da`; `=0` old, `=2` resolves every call too, `[gva-cache]`): replay call sites name their buffer (`fgva`); the address is kept per replay (epoch bumped at `render_frame_body_inner` entry) with the upload resource and `s_vram_on` it was resolved for. The six upload buffers and their mirrors are created once at startup and released at shutdown (no regrowth in this tree); `s_vram_on` drops to 0 when a frame copy list cannot be reset, possibly mid-replay at a split, which re-resolves the entry.
- **D, `RSX_VC_SAME`** (`a4d977ec`; `=0` every write advances): `vc_gen` advances only when a transform-constant write changes the stored 32 bits (u32 compare: NaN payloads, -0), at all three write paths; the store, dirty flag, lo/hi range and rcap capture are unchanged. Its only reader is `vp_record_cb`'s reuse of the last copied bank, so a re-send of identical constants between two draws with no differing write in between no longer forces a copy; nothing else in the runtime reads `vc_gen` (the backend's `s_vc_gen` is the vertex cache's). Copies/calls per frame were already on the `[present-thread]` line ("constant banks"), for an ON/OFF comparison.
- **E, `RSX_RT_FIND_FAST`** (`9b522f15`; `=0` old scans, `=2` both, `[rt-find]`): a compact mirror (offsets, 0 without a resource; lowest start and highest end of the `off_rt_find_in` extents) with an SSE2 four-wide `off_rt_find` that returns the lowest matching slot, and an extent reject before `off_rt_find_in`'s original loop. A grep of every write to `res`, `off`, `pitch`, `h`, `aa`, `w` (and `CreateCommittedResource`'s out-pointer) finds them only in `off_rt_get_impl` and `off_rt_retire`; both now mark the mirror stale and advance a generation on entry and exit, and lookups inside them use the scans. `cached_rt` reuses the unit's first `off_rt_find(raw)` through a one-entry (offset, generation) memo: exact by construction, since any target creation, eviction or retirement in between (`off_rt_self_ensure`, depth/screen copies, sub-viewport paths) advances the generation.
- **Checked:** each step compiled with the 0.5.1 01.04 release build's flags (`rsx_d3d12_backend.c`, `rsx_commands.c`, unprofiled); no new warning classes. **Not done:** no linked engine, no check-mode run (`RSX_GF_DEFCMP=2 RSX_GVA_CACHE=2 RSX_RT_FIND_FAST=2` with `RSX_CMD_CHECK=1` would confirm A, C and E live), no visual check, and no performance measurement, so no gain is claimed. A same-exe ON/OFF A/B (all five switches) at Monza on both engines is owed before any claim.

**2026-12-12, Master Mod Options hint (2.11): the hint now follows the game's OptionProject, not screen files.**
- **Fault (Master Mod only):** the "SELECT PC settings" hint is set by 2.11's Options marker (`9/JW/EG`) and cleared by the GTLife marker (`9/B5/X4`, #79), `top_menu_word 0x017E3C88=16` or `options_word 0x017E0D1C=1`. Master Mod (2.0.0, overlay of 697 files) ships none of those markers, so GT Mode never fires GTLife; with it the top-menu word reads 0x29/0x4A at the top menu, and the options word is 1 in GT Mode too. Run `hint-mm1` (0.5.1 2.11 engine): hint stuck in GT Mode (twice) and at the top menu; only leaving the Manual cleared it (options word 2). Select at the top menu took the mod's "Press SELECT for the debug menu". Vanilla 2.11 logs GTLife (`r93d-deal`, 24 s) and #79 was verified there: not affected.
- **Signal:** 18 memory snapshots (`GT5P_MEMSNAP`, F9) across GT Mode, its gear popup, Options from GT Mode and from the top menu, the Options exit question, the top menu, the Manual and the demo. Word diffs were heap noise; a static chain at `0x0183D198` pointed at whichever screen was open (the Manual's object while it was open), so it was dropped. The game's menus are UI projects (GTModeProject, GTTopProject, OptionProject, ManualProject, NewsProject, ...), each held by a container with vtable `0x016F1A88` (container +0x18 -> project, project +4 -> name), in heap near `0x4F350000`. OptionProject was loaded in all 6 Options snapshots, the exit question included, and in none of the other 12.
- **Change** (`src/gt5p_settings_ui.cpp`, `options_project_state()`): every 250 ms the page re-reads the containers it found (rescan every 2 s, or when one's vtable goes; up to 256; `GT5P_PROJECT_RANGE`, else the listbox range, else 0x40000000-0x50000000) and sets the hint and the Select shortcut from OptionProject being loaded; outside races only, unknown falls back to the file markers. `options_project_vtable` in `config/targets.json` (2.11 only), env `GT5P_PROJECT_VTABLE=<hex>[:<proj off>:<name off>]`, `=0` off; `GT5P_OPTIONS_PROJECT` names the project. Log: `[settings-ui] <ms> ms options project loaded/not loaded (N containers)`.
- **Measured** (test engine `D:\pt5-release\hint_fix\gt5_211.exe`: the 0.5.1 2.11 objects with `main.cpp` and the settings page recompiled). Master Mod (`hint-fix-mm`): 2 -> 7 containers, loaded 281 ms after the Options marker; hint in Options from GT Mode and from the top menu and on the exit question, gone back in GT Mode and at the top menu; Select at the top menu opened the mod's debug menu. Vanilla (`hint-fix-van`): loaded in Options, not loaded on return to GT Mode, hint shown and cleared accordingly. Not tested: Select opening the page from Options, because scripted pad presses and synthetic keys do not reach the page (it reads physical buttons only); it uses the same test as the hint. 01.04 has no vtable set and is unchanged.

**2026-12-12, 0.5.1 release build and gate.**
- **Contents.** 0.5.0 (`main`, `76bf93c`) plus the 0.6.0 runtime patch: the #102 taskset deadlock fix (`SPURS_TASK_START_FIX`) and the standings-names fix (`RSX_RT_EVICT_WW_DRAW`); no other code change.
- **Build** (`D:\pt5-release\build_0.5.1.ps1`, from `59fd5c6`, 4 compile jobs on 16 GB). The 0.5.0 private inputs and training env files were gone; rebuilt as `D:\pt5-release\0.5.1-private-104`/`-211` (ELFs and DLSS SDK from the dev checkout, 2.11 SPU captures from the 0.5.0 2.11 build tree, both ELF pins and all registered captures checked) and `0.5.1-training-104.env`/`-211.env` (the bench stage's roots, save seeds restored before training). Both engines 0 stale profile functions (1,185 and 640 unexercised); ZIP SHA-256 `2922d7a3...3d36242`.
- **Gate** (`D:\pt5-release\gates_051`, `verify_0.5.1.ps1`). Gates 0-3 pass; the 600-frame hashes equal 0.5.0's. Gate 4: `monza_104` 51.00 FPS (+3.5%), `solo_tt_104` 59.94 (+0.1%), `monza_211` 44.90 (-6.4%, cold cache, runs rising 42.1/44.3/48.3). Warmed, alternating n=3: 0.5.1 49.90 against 0.5.0 51.13 FPS (-2.4%, 0.5.1 lower in two of three pairs; cause not established). Waiver accepted by the user.
- **Release-engine checks.** 2.11 opening movie, masks 555/155/55F/7F/3F x2 with priorities mapped: 10 of 10 played (`D:\pt5-release\movie051`). #110 route (2.11, `h110-051`): the Photo Travel preview's write-back still refused, icons correct.
- **Antivirus.** Defender clean. VirusTotal: ZIP 1/60, `gt5.exe` 1/67, `gt5_211.exe` 1/66 (Webroot), `tourline5.exe` 1/69 (APEX), all else 0.

**2026-12-12, blank race-standings names: the eviction write-back refused name images the game had written before they were drawn.**
- **Shape:** at Monza (01.04) only about 3 of 16 standings rows had a name, the player's included; the named set changed each boot and each name moved with its driver.
- **The names exist:** a memory snapshot mid-race (`GT5P_MEMSNAP=RaceStart+60000`) holds all 16 in a race table at `0x421D4596` (0x82-byte entries, the player as "User"). Each also has a text-cache entry pointing at a texture descriptor: a 256x48 image in local memory (0x0F445180 up, 0xC000 apart). The board samples those images; nothing in the snapshot told drawn and blank names apart beyond that.
- **Cause** (`RSX_RT_EVICT_WB_DBG=1`): those images are render targets drawn once, retired after 120 undrawn frames (`RSX_RT_RETIRE_FRAMES`) through the eviction write-back. 5 of 12 were refused with "guest rewrote all 13 pages" (`RSX_RT_EVICT_WW`, the #110 rule) and they were the blank rows (e.g. 0x0F499180 refused/blank, 0x0F4B1180 written back/shown). The rule's mark (`ww_gen`) was taken only when the target was filled from guest memory, so guest writes before the name was drawn (the slots are reused; the guest hash still matched) counted as after it.
- **Fix** (runtime, `rsx_d3d12_backend.c`, `RSX_RT_EVICT_WW_DRAW`, on; `=0` old): in the replay's per-frame target pass, a target drawn this frame harvests write-watch for its range and moves `ww_gen` there, so only writes after its last draw block the write-back. #110's case (icons reloaded after the preview was drawn) still refuses. The harvest runs at replay, about a frame after recording: a guest write in that gap counts as before the draw.
- **Measured:** 01.04 test engine (0.5.0 sources plus this and the #102 runtime fix, `D:\pt5-release\names_fix\gt5_namesfix.exe`), one Monza run: 12 of 12 name images written back, every visible row named (`scratch/pv/names-fix.menu4.png`). Not run on 2.11; #110's Photo Travel route and performance not re-measured.
- **Runtime patch:** only the backend section was regenerated; a fresh 5244db9 checkout plus the patch matches the runtime (`diff -rq` empty).

**2026-12-12, #102 root cause: a self-deadlock in the runtime's taskset start path; the CPU-topology rule is withdrawn.**
- **The topology rule was a symptom:** an 01.04 Monza boot with all 12 CPUs and priorities mapped (`D:\pt5-release\issue115\names\i115-names.*`) froze in the opening movie the same way, and a 2-s thread-dump run at mask 555 played once and froze once. Priority mapping and fewer cores only change the odds. The `GT5P_PRIO_MAP_MIN_CORES` rule of the previous entry (`da8334e`) is reverted.
- **Shape in every frozen log (13 of 13, both engines):** exactly one `[taskset] start task N of taskset ... (after task M exited)` line and no dispatch after it; playing runs have none. The decoder is full (8 pictures queued, `DecodeAu` returns `0x80610103` busy) because the game stops calling `GetPicture`. Its movie thread (`PDI`, tid 44 on 2.11) sits in `cellSpursCreateTask2` in every thread dump for the rest of the run (49 dumps, ~100 s). The game makes four conversion tasks (taskset slots 0-3, ELF `0x01560680` on 2.11, `0x01704280` on 01.04) per picture; the last batch stops after the third.
- **Mechanism** (runtime, `runtime/spu/spu_workload.c`, `libs/spurs/cellSpurs.c`): `cellSpursCreateTask` publishes a task (enabled/ready bits, `spurs_taskset_add_task`) before its dispatch marks it running (`SPURS_TASK_MARK_EARLY`). A task that exits in that window runs `spu_taskset_task_exited`, which sees the new task ready and not running and dispatches it while holding `ts_lock`, a non-reentrant spinlock; the dispatch's early mark takes `ts_lock` again on the same thread and spins for ever, and the game's next `CreateTask` waits on the lock.
- **Fix** (`SPURS_TASK_START_FIX`, on; `=0` old): `cellSpursCreateTask` marks the task running (`spu_taskset_claim`) before publishing it, releasing the mark if it is not dispatched; `spu_taskset_task_exited` collects the tasks it starts under the lock and dispatches them after releasing it. The first closes the double start that `SPURS_TASK_MARK_EARLY` only narrowed; the second removes the self-deadlock for tasks that genuinely need starting by an exit (SPU-created or SPU-readied tasks).
- **Measured** (2.11, the 0.5.0 sources with only these two runtime files changed, priorities mapped, 75 s of movie, `movie_loop.py`): masks 555, 155, 55F, 7F and 3F 2 of 2 each, 10 of 10 played (0.5.0: 23 of 30 froze on those masks). Not run: 01.04 with the fix (same runtime code; its freeze was rare here), races, and the other tasksets (audio, Havok-style titles) that use the exit-start path.
- **Runtime patch:** only the `cellSpurs.c` and `spu_workload.c` sections of `patches/ps3recomp-5244db9-local.patch` were regenerated (the old `cellSpurs.c` section's hunks were aligned differently by git; both apply to the same file). A fresh 5244db9 checkout plus the patch matches the edited runtime across the whole tree.
- **#115** (4c/4t Sandy Bridge, a 01.04 race freeze with every SPURS workload idle and the walker on an unpatched jump slot) is a different shape, did not reproduce in a 33-min 4-CPU Monza soak with the car-pass natives off, and is parked at the user's request (old PC).
- **Race standings:** rows without names appear with normal settings too; cause and fix in the entry above.

**2026-12-11, #102: the 2.11 opening movie freezes when guest priorities are mapped on partial-core layouts.**
- **Repro:** the 0.5.0 2.11 engine, opening movie, no presses, `GT5P_CPU_MASK` on this 6-core, 12-thread PC (`D:\pt5-release\movie102`, scratchpad `movie_loop.py`; a run counts as frozen when its decoded pictures stop for over 3 s or fall well short of 30 a second). Frozen: 155 (5 CPUs, 0 full cores) 4 of 4, 555 (6, 0) 8 of 8, 3F (6, 3 full cores) 2 of 4, 7F (7, 3) 3 of 4, 55F (8, 2) 3 of 3. Played: FF (8, 4) 7 of 7, the whole machine 4 of 4, and 55 and 0F, which were already unmapped by the four-CPU rule.
- **Shape:** the video decoder stops being fed (last `DecodeAu`/`GetPicture` about picture 81 or later) while the game keeps presenting; no stall dump fires.
- **Cause found by switch, not by mechanism:** with `PS3_PPU_PRIO_SCHED=0` the same 155, 555 and 7F masks played in 11 of 11. Which guest thread starves the demuxer feed is not traced. CPU count alone does not separate the cases (55F and FF are both 8 CPUs).
- **Fix** (`src/main.cpp`, `full_cores_in_process_mask()`): priorities are mapped only with at least `GT5P_PRIO_MAP_MIN_CORES` (4) physical cores whose two hardware threads are both in the process mask; 4 or fewer CPUs stay unmapped. A rebuilt 0.5.0-source 2.11 engine played all 12 runs (555, 55F, 7F, 3F, FF and FFF, 2 each, 90 s); short launches confirmed 555 and 55F log "not mapped" and FF and FFF keep the mapping. Not checked: 01.04 on these layouts, races, and real CPUs without SMT, which now go unmapped.

**2026-12-11, soak lane fixes and the Monza race-start stall.**
- **Scoring fixes** (`scripts/test/release_gate.py`, test `release_gate_soak.py`, 15 checks):
  - Monza soaks are capped at 55 min (`--soak-no-cap`), and everything after the race's own end (race clock falling > 60 s after >= 3,600 advancing frames) is cut. Time Trial is not cut.
  - Walker + replay growth is judged per draw: per frame it follows the cars near the camera (6.6-11.2 ms/frame through one race, no trend; per draw 8.4-9.1 us).
  - The race starts at the first steady clock run of >= 600 frames, at its first second of motion. The old rule took Monza's loading values, about 2 min early: a 6-min check soak read clock 0.908x from the still grid. Gaps are still checked from 30 s before the start.
  - Re-scored with these rules, the two 0.5.0 Monza soaks (63.7 / 63.3 min of racing): early and late 59.7-59.9 FPS, median 16.67 ms, p99 19.1-20.5 ms, clock 0.995-0.999, per-draw walker time flat. Only 01.04's 2.6 s start stall fails.
  - A 6-min `monza_104` check soak with the new harness: 59.94 FPS, clock 0.999, max gap 134 ms, four 100 ms test dumps written without failing.
- **The 2.6 s stall** (01.04 soak, race clock 4.45 s, walker waiting on the main thread) did not recur in 12 short Monza races (`D:\pt5-release\stall_ab`, 6 each with `RSX_PSO_SCOPE_SWAP=0`/`1`, 1 s stall dump armed): longest gap 267 ms. The 0.5.0 gate's 1.9 s gap (`monza_104_r2`) was at frame 1,119, during boot/menus, not at race start, so it is another event. The low-RAM swap is not implicated (0 of 6 each, weak evidence). About 1 in 16 Monza race starts; cause unknown. The soak lane now arms a 1 s stall dump (`--soak-stall-dump-ms`) so the next one records the main thread's callers. The original soak's game log was overwritten by the check soak (same tag); its frame CSV is kept.
- **Seen in passing:** every race load logs `[pager] fault ... by tid 1 was not recovered in 10000 ms; committing` (Monza and High Speed Ring alike); no present gap goes with it. Not investigated.

**2026-12-11, 0.5.0: Monza soaks (01.04 and 2.11, released engines).**
- **Run.** `release_gate.py --soak-only --soak-scenes monza_104,monza_211 --soak-minutes 120` on the 0.5.0 release engines (`D:\pt5-release\0.5.0-rc-104\src\build\gt5.exe`, `0.5.0-rc-211\src\build\gt5_211.exe`), output `D:\pt5-release\soak_050_monza`. The gate reports FAIL for both; the failures are a harness limit, not a measured regression, except the 01.04 start stall below.
- **The races end at about 63 min of race clock** (01.04: race clock 3,799 s, then reset; 2.11 at the same point). The game then plays the replay (trackside camera, no HUD, last window shot) at a steady 30 FPS, which the gate's late window scored as "frame time 16.7 -> 33.4 ms" and "walker+replay grew". Monza Arcade cannot fill a 120-min soak with Cross held; the lane needs a race-end check or a 60-min cap for Monza.
- **Race part (to ~63 min), both engines:** 59.8-59.9 FPS in every 10-min bucket after the first, median 16.67-16.68 ms, early p99 19.4 ms (01.04) / 20.5 ms (2.11), race clock 0.997x / 0.998x, present queue 0, no crash, working set fell (01.04 -226 MB, 2.11 -141 MB).
- **01.04 start stall:** one 2,600 ms present gap at race clock 4.45 s (race start), with the walker waiting 2,580 ms on the main thread (`walker_wait_main_ms`), no new pipelines. 2.11 longest gap 245 ms. The High Speed Ring soak's longest early gap was 821 ms at 1.9 min. Cause not investigated; one occurrence.

**2026-12-11, 0.5.0 release build and gate.**
- **Build** (`D:\pt5-release\build_0.5.0.ps1`, from `127153a`). The first run died a minute in, after the runtime setup, with no error; its relaunch refused the leftover folder. The third stopped at the first PGO training race: `51126d3`'s frame-log read refused the file the game still held open (fixed in `127153a`). Both engines 0 stale profile functions (1,185 and 640 unexercised); ZIP SHA-256 `ff41a26b...216a7a`.
- **Gate** (`D:\pt5-release\gates_050`). Gates 0-3 pass; the 600-frame hashes equal 0.4.2's. Gate 4: `monza_104` 52.12 FPS (+5.7%), `solo_tt_104` 59.94 (+0.1%), `monza_211` 45.64 (-4.9%, fail).
  - **`monza_211`:** runs 42.6, 45.5, 48.9, the cold-cache pattern of 0.4.2 (the stored 2.11 cache predates 0.4.2's shader change). Warmed, alternating n=3: 0.5.0 51.67 against 0.4.2 51.74 FPS. Waiver accepted by the user, as for 0.4.2.
- **Antivirus.** Defender clean. VirusTotal: ZIP, `gt5.exe`, `gt5_211.exe` 1 engine each (Webroot), `tourline5.exe` 1 (APEX), all else 0.

**2026-12-11, 0.5.0: soak lane, High Speed Ring 2-hour run.**
- **Run.** `release_gate.py --soak-only` with engines relinked from the 0.4.2-rc objects plus the 0.5.0 sources (`D:\pt5-042-issues\b104-dump`, `b211-050`); low-RAM scope swap on (15.8 GB).
- **Result, first 120 min of the race (throttle held), scored with the gate's rules** (`scratch/pv/soak-050-solo_tt_104.score.json`): 430,923 frames, 59.93 FPS, median 16.66 ms, p99 18.95 ms, race clock 0.999x, present queue 0, pipeline 7.56 ms/frame early and 7.54 late. Longest gap 821 ms at 1.9 min (limit 2000), 9 gaps over 100 ms, none over 250 after that. 0 crashes, 0 `[stall]`, 0 DXGI errors. Pass.
- **Whole run.** The game raced on idle (throttle hold ended) to 6 h 41 min: 59.94 FPS, same p99 and clock, one 227 ms gap at 6.7 h. The working-set sampler's data was lost when the stuck gate was stopped; at the end the game held 3.3 GB working set, 4.0 GB private. Not a growth measurement.
- **Why it ran 6.7 h.** gt5boot's `-FrameTest` statistics appended to a PowerShell array per frame (quadratic) and never finished on ~430,000 frames; the gate's timeout killed only the driver, orphaning the game, and the gate then blocked on pipes the game held. Fixed in `51126d3`: list-based statistics (2 h in 13 s), `-NoFrameStats` for soaks, gate output to files and a tree kill plus a kill of any game from the same exe on timeout (tested with a stand-in child).
- **Not run.** Monza 01.04 and Monza 2.11 soaks: left out by decision after the restart.

**2026-12-10, 0.5.0: manual import of unpacked or user-supplied updates.**
- **Before.** The `--updates` input needed all 21 packages under their official names, at the top of one folder. An imported installation without a decrypted ELF or `rpcs3.exe` stopped setup and asked for one.
- **Packages by content.** `verify_packages` (`launcher/launcher.cpp`) now walks the folder to depth 3, skips reparse points and caps the walk at 50,000 entries. It hashes only files whose size is a pinned package size, so other files cost nothing, and matches each by SHA-1 (without the 32-byte footer, as before). `install_updates` installs the matched path per version. The failure message names the missing versions, official names of the wrong size, and `.pkg` files of a pinned size with other contents. `PT5_UPDATE_SCAN=0` is the old rule.
- **Installed or unpacked folder in the packages input.** `installation_in` (`PARAM.SFO` BCUS98114 at the target's `APP_VER`, plus `USRDIR\PDIPFS`, in the same candidate layouts `installed_folder` uses) routes it to the installation import (`PT5_UPDATES_INSTALLED=0` off).
- **Decryption by setup's own RPCS3.** Easy Setup falls back to `managed_rpcs3()` when no ELF or `rpcs3.exe` is found. Native setup's executable dialog offers it first. Both mark the run managed, so the tool is removed afterwards (`PT5_IMPORT_MANAGED_DECRYPT=0` off).
- **Tests.** `player_setup.py` all pass. The fixture RPCS3 maps a renamed package to its stage by payload. New cases: packages renamed and nested at depths 0-3 with a decoy; the old rule refusing that folder; one missing plus a wrong-size official name; an installed 2.11 folder imported with no package installs and decrypted by the setup RPCS3; and both switches. `recomplauncher_manifest.py` passes with the new input label. Not run against the real 21 packages or a real RPCS3 2.11 folder.

**2026-12-10, 0.5.0: local crash dump.**
- **What.** `report_crash` (`src/main.cpp`) ends with `write_minidump`: dbghelp.dll from System32 only, `MiniDumpNormal | WithThreadInfo | WithUnloadedModules` (no guest memory), to `logs\crashdumps\crash-<date>-<time>-<pid>.dmp` under the working directory, which is the version's storage root (`GT5P_ROOT`) under the launcher. It runs after the text, which stays first. It prints `[GT5P]   minidump: <path> (<n> KB)`. Switches: `GT5P_MINIDUMP=0` off, `GT5P_MINIDUMP_KEEP` (default 5).
- **Report.** `crash_report.h` takes the file name and size from that line into the issue text ("**Crash dump:**") and never adds the file to the ZIP.
- **Checked.** Relinked 0.4.2-rc 01.04 objects (`D:\pt5-042-issues\b104-dump`) with `GT5P_CRASH_TEST`: a 754 KB dump. Its streams included the exception record (0xC0000005 on the crashing thread), 62 threads and 64 modules. With `GT5P_MINIDUMP_KEEP=2` and three older files, only the newest old dump and the new one remained. `player_setup.py` all pass, with a new assertion on the summary line and that no `.dmp` is in the ZIP. The dump was not opened in a debugger: no cdb or WinDbg is installed here.

**2026-12-10, 0.5.0: low-RAM pipeline scope swap (free after warm-up).**
- **Trigger.** The 0.4.1 measurement (`notes/0.4.1-cache-ram.md`) found a 16% second-launch warm-up CPU share and +786 MB resident after warm-up. That pulled free-after-warm-up / low-RAM sizing into 0.5.0.
- **What the warm-up memory is.** Boot to the menu (0.4.2-rc objects, 01.04, warm cache, about 105 s; scratchpad `memarm.py` sampling `GetProcessMemoryInfo`):

  | Arm | Private | Working set |
  |---|---:|---:|
  | Warm-up on (8,563 prepared pipelines held) | 3,845 MB | 4,127 MB |
  | Warm-up on, `RSX_PSO_RESIDENT_MAX=64` | 2,984 MB | 3,250 MB |
  | Warm-up off | 2,986 MB | ~2,760 MB |

  The extra memory is the prepared-pipeline table: about 860 MB private, about 100 KB per pipeline. It holds the menu set (about 4,500) and the race set (4,096). The race set is held through the menus, although the loading gate rebuilds it from the race pack in about 1 s on four threads.
- **Change (runtime, `RSX_PSO_SCOPE_SWAP`).** The table holds one scope's set at a time:
  - Startup prepares the menu set only.
  - A race load releases prepared pipelines outside the race index: all of the menu set, since none of it is in the race index.
  - Leaving a race releases those outside the menu index, then prepares the menu set again in the background.

  Pipelines the renderer has drawn keep their own reference in its cache, so only prepared-but-undrawn ones are freed.
- **Switches.**
  - Auto: on below `RSX_LOW_RAM_GB` (default 24) GB of physical memory, which includes 8, 12 and 16 GB PCs.
  - `=1` forces it on and `=0` restores the old behaviour.
  - The decision is logged as `[low-ram]` and shown in the F3 profiler's new memory line (RAM in use, private, prepared pipelines, "low-RAM swap"). It is also in the F8 report (`scope_swap=`, `phys_mb=`, allowlisted switches).
- **Measured.** Test engine: 0.4.2-rc objects with this branch's `main.cpp`, profiler and report sources and the patched backend (scratchpad `relink_rt.py`). 01.04 High Speed Ring Arcade race, exited to the menus by a scripted pause-bar route. Private memory:

  | Scope | Swap off | Swap on |
  |---|---:|---:|
  | Menu after startup | ~3,870 MB | ~3,545 MB |
  | In the race | ~4,200 MB | ~3,790 MB |
  | Back in the menus | 4,167 MB | 3,875 MB |

  - Startup preparation: 10.0 s -> 0.8-0.9 s. The race gate: 0 -> 1.1-1.3 s (pack, four threads).
  - The menu set was prepared again in 0.9 s after the race. The race released 3,950 pipelines, and 146 race pipelines are also menu members.
  - High Speed Ring frame test on the same engine: swap off 59.0 FPS, 4.2% late; swap on 59.3 FPS, 6.0% late. This is within this host's noise; it was busy.
- **Not measured.**
  - Menu pop-in during the 0.9 s re-preparation after a race.
  - 2.11.
  - A PC with 8-12 GB, where the saving matters most.
- **Tests.**
  - `scripts/test/pso_scope_swap.py` (source wiring).
  - The runtime patch's backend section was regenerated with `core.autocrlf=false`. A fresh `5244db9` apply reproduces the work copy's backend byte for byte.

**2026-12-10, #110: My Home icons garbled after Photo Travel (2.11), fixed after 0.4.2.**
- **Not fixed by 0.4.2.** 0.4.2's #110 change shrank debug reports only. The reporter's purple blocks are in-game UI icons, and they appear after the user views photos in Photo Travel and then goes back to GT Home.
- **Reproduction.** 2.11 with GT5 Master Mod and a restored save, driven by a scratchpad route (`ia_home.ps1`, `ia_pt.ps1`): My Home, then Photo Travel (popup OK), then the Photo Album, then back. The icons are noise after the return (runs h110b/c/d in `scratch/pv`).
- **Cause.** Photo Travel draws an 800x452 preview into local `0x5D9DB80`-`0x5F0CF80` (pitch 3328). That memory belonged to My Home's icon textures (around `0xC5E02480`-`0xC5E2EC00` in the RSX address space).
  - The host target was seeded from guest memory and its guest-byte hash (`gsum`) stored. Our guest memory never receives the target's draws.
  - On the way back the game reloads the icons with the same bytes. 121 frames later the target retires, and `off_rt_evict_writeback` writes the preview's pixels over them. The hash guard passed because the bytes were unchanged.
  - Found with `RSX_TEX_REPL_DUMP` (texture offsets), `GCM_VAL_WATCH` (the texture word had location local, ruling out a main-memory hypothesis) and `RSX_RT_EVICT_WB_DBG=1`.
  - `RSX_RT_EVICT_WB=0` removes the corruption (h110m).
- **Fix (runtime, `RSX_RT_EVICT_WW`, on; `=0` rollback).**
  - Each target records the write-watch generation (`tex_ww_harvest`) when it is seeded.
  - On eviction, pages whose `s_tww_page_gen` is newer are not written back: the whole write-back is dropped when all are, otherwise pixel by pixel.
  - The port's own writes into guest memory (the eviction write-back itself, `wb_flush`, `lrb_flush`) advance overlapping targets' generations (`off_rt_ww_own_write`), so they are not taken for guest writes.
  - The old hash guard is kept, so the rule only removes write-backs.
  - Limit: if our own write lands after a guest write into another target's pages, that target's mark moves past the guest write, and it falls back to the hash guard as before.
- **Checks** (relinked 0.4.2 runtime with the fix, `D:\pt5-042-issues\b211-rt`, `b104-rt`):
  - **#110 route (h110q):** `evict 0x5D9DB80 800x452: no write-back (guest rewrote all 354 pages)`; the icons are correct and the Collector's Dealership star is red.
  - **#93 Viper dealer (2.11, v110a):** silver with blue stripes, no noise. Eight evictions skipped some pages, which is expected.
  - **High Speed Ring (01.04, v110hsr, training root):** 59.9 FPS, p99 21.2 ms, 2.9% late, 0 `CMD_CHECK`, 0 `PSO FAIL`. The race shot looks normal; 11 evictions skipped some or all pages.
  - Monza and Eiger not run. 01.04 dealers not run.
- **Test:** `scripts/test/issue_110_evict_ww.py` checks the source wiring only. The write-watch path needs GetWriteWatch and was checked live.

**2026-12-10, 0.4.2 release build and gate.**
- **Pre-build races (01.04).** A 0.4.2 runtime relink of the 0.4.1 objects (`D:\pt5-042-issues\b104-cc`, the six changed runtime files) against the shipped 0.4.1 engine, on the 0.3.5 training root: High Speed Ring 59.9 vs 59.9 FPS, Eiger Nordwand in rain 59.5 vs 59.6, the same shots apart from random opponent colours, 0 `CMD_CHECK` (on in the 0.4.2 runs), 0 `PSO FAIL`. 01.04 dealers not run.
- **Build** (`D:\pt5-release\build_0.4.2.ps1`, from `0aadd51`). The first attempt stopped: the release lift regenerated `src/gen/ppu_hle_nids.cpp` with #113's `cellGcmZpassDeliver`, which the committed copy lacked (fixed in `0aadd51`). Both engines 0 stale profile functions; ZIP SHA-256 `5075e871...a717a2`.
- **Gate** (`D:\pt5-release\gates_042`). Gates 0-3 pass; the 600-frame hashes equal 0.4.1's, so the colour clamp changes nothing in that Monza capture. Gate 4 failed `monza_211` (43.35 vs 47.99 FPS).
  - **Cause: cold shader cache.** The colour clamp changes the HLSL of every fragment program reading COL0/COL1, so those programs miss a cache warmed by 0.4.1. In the stored 2.11 cache (22,165 entries in the DXC folder), a few Monza runs added about 3,900. 0.4.2 runs rose with each run from a fresh cache copy (43.0 -> 52.6; 43.2, 45.0, 49.4, 52.5), with draws per frame unchanged (~1,930) and GPU, replay and SPU-wait times high in the slow runs.
  - **Warm cache, alternating n=3:** 0.4.2 52.37 FPS against 0.4.1 51.87. `RSX_ZPASS_QUERY=0` (#113) made no consistent difference (46.0, 49.0, 52.5 cold).
  - The user accepted the waiver. `docs/release-gate.md` records it and now says to warm the candidate's cache when a release changes shader source.
- **Old caches are safe.** Compiled shaders are keyed by source text, pipelines by bytecode, and the fast-lookup table by the exe's size and time, so no old entry is reused for a changed program. The replaced entries stay on disk; recipes and their bytecode are pruned after 14 days unused, the main DXBC and pipeline files are not.
- **Tooling note.** `release_gate.parse_frame_csv` returned 0 FPS for some 0.4.1 runs whose frame logs look complete (3 of 10 here). Not investigated.

**2026-12-10, #93 harsh reflections FIXED: unclamped COL0 in the cube's studio draws.** Supersedes the "level sampled" reading in the entries below.
- **Ground truth.** The user's live RPCS3 run of the Viper GTS '99 looks soft, like the console references. It was captured with RenderDoc (`renderdoccmd capture` of the RPCS3 GUI, triggered by target control; `D:\pt5-042-issues\rpc93\live_frame6161.rdc`).
  - RPCS3 gives the car-body cube one mip level and samples it with a plain implicit LOD, so it always reads level 0. The softness is therefore not the level sampled.
  - RPCS3's cube faces are soft studio gradients: a thin horizon band, small lamp spots, a dark-grey floor.
- **Ours** (`D:\pt5-042-issues\capV\o_frame6934.rdc`, same car and scene). The same draws fill the faces in the same order with the same blending (four studio draws per face, ONE/ONE, sRGB encode in the shader). But our faces were 2-4 times brighter: the band and the lower half clipped to white, and the floor measured 162 against 76.
  - Even one draw into a cleared face differs (rows 45/58 against 71/105), so the shader output differs, not the blending.
- **Cause.** The two fragment programs do the same arithmetic. RPCS3 clamps the interpolated diffuse colour to [0,1]; our decompiler read `input.col0` raw. The studio draws' vertex program outputs `COL0.x` up to 30-40 (an intensity; `TEXCOORD2` carries the same value). The RSX clamps COL0/COL1, and our interpreter already did (`saturate(input.col0)`), which is how the earlier forced-interpreter check could look the same on the paint program alone.
- **Fix.** `rsx_fp_decompiler.c`: COL0/COL1 are read through `saturate()` (`RSX_FP_COLOR_CLAMP`, on; `=0` raw). The new text changes those programs' cache keys, so they compile once.
  - Checked on 2.11 with Master Mod: the Viper GTS '99, over six turntable angles, matches RPCS3 (soft silver, soft door and bonnet bands, blue stripes). The Speedster Turbo '00 is deep green with soft reflections.
  - Not checked: races, other cars, 01.04.
- `RSX_CUBE_LOD_BIAS` stays as an off-by-default diagnostic. Its +6 match only smeared the over-bright cube.
- **Tools.** Scratchpad `rd_trig.py` (target-control trigger), `rd_cubes.py`, `rd_rt256.py` (draws into 256-wide targets with blend and view), `rd_vsout.py` (post-VS output ranges), `rd_cubesave.py`.
- **Capture note.** An RPCS3 Alt+C (`.rrc`) capture of this dealer frame holds only the 2D compositing, and its 3D image is stale guest memory, hence the striped "RPCS3 Viper" below. Use RenderDoc on a live RPCS3 session instead.

**2026-12-10, #93 harsh reflections: RPCS3 is no ground truth for the cube level; gt5-recomp has nothing either.**
- **gt5-recomp** (`origin/main` `45d3d41`, 2026-12-09): its D3D12 renderer builds the reflection cube as we do (level 0 from each face, mips from the rows below). Its shaders apply only the game's filter bias plus an upscaler bias. No changelog entry or GitHub issue describes harsh or mirror-like paint, so there is nothing to borrow.
- **RPCS3 capture** `BCUS98114_20261118232055_capture.rrc.gz` (the user's, a race in the bumper view). It was replayed with `rpcs3 --rsx-capture` under `renderdoccmd capture`, and the capture was triggered through target control (`r_frame175.rdc`, kept outside the repo in `D:\pt5-042-issues\rpc93`).
  - Every cube in the frame has one mip level in RPCS3. That includes the 256x256 car cube in the rear-view mirror's car draws (events 2838-2879, `tex14`) and the 8x8 half-float `tex11` cube.
  - The paint's lookup is a plain `ImageSampleImplicitLod`, so RPCS3 always reads level 0. Its race cube faces are sharp.
  - RPCS3 therefore cannot show the console's blur. Read its look as level 0, like ours unbiased.
- **Raw-coordinate LOD hypothesis rejected for this program.** If the console took the LOD from the derivatives of an unnormalised coordinate, a magnitude near 64 would explain the +6. The cube coordinate here is `-(N * 2 dot(N, -V)) - V`, with `V = normalize(tc5)` and `N = normalize(tc2)` (normal map applied), so its length is about 1.
- **Pixel debugging** of RPCS3's SPIR-V in RenderDoc is unavailable on these draws ("Pixel debugging unavailable").
- **The second capture** (`BCUS98158_...`) is Prologue's High Speed Ring road reference (2026-10-18), not GT5.
- **Dealership capture** (the user's Alt+C, `BCUS98114_20261210152937`, Viper GTS '99, green). The replayed frame has only 14 draws: the 3D picture arrives as an image upload (event 49), so the capture holds RPCS3's already-rendered frame, not the car's draws.
  - That picture (`scratch/pv/i93-rpcs3-viper-dealer.png`) shows the Viper covered in moiré stripes. **It is not RPCS3's look.** It is the 3D target's guest memory as saved in the capture, which RPCS3 doesn't write back, so the bytes are stale. The user's live RPCS3 screenshots of the same car show soft, console-like reflections (silver body, soft door and bonnet bands).
  - So **RPCS3 is a valid reference for the dealership.** Its race capture reads level 0 of a single-mip cube (above), yet the dealer car looks soft there. Either the dealer car cube differs in RPCS3 (view, levels, content), or the reflection weight differs. A RenderDoc capture of a live RPCS3 session at the dealer is needed: an Alt+C capture holds no 3D draws for this scene.
- **Earlier plan (now done):** an RPCS3 view of the Viper GTS '99 in the dealership would decide where the blur lives. If it looks soft at level 0, the blur is in the cube content and can be compared directly with ours. If it looks harsh like ours, the softness is console sampling behaviour that RPCS3 does not reproduce either.

**2026-12-10, #93 harsh reflections on standard cars (2.11, Master Mod 2.0.0): the console looks like a far blurrier cube level; cause open.**
The paint now has its right colours (entry below), but the user still sees harsh reflections. The 4K pair in the issue shows them: our port has thin, sharp white streaks and a grey wash. The reference has broad, soft gradients.
- **Scene.** Opel Speedster Turbo '00 and Dodge Viper GTS '99 (Master Mod dealerships, standard cars), 1440p native on a private 2.11 relink. The guest scene is 1280x720 here. The paint program (`fp 0x06382381` on this route) samples the car-body reflection cube on unit 14. Its faces are the six 256x511 targets at `0x4D40000` (stride `0x7FC00`); their mips are stacked below level 0.
- **What the paint does with it** (HLSL dump, `FPK_FP` constants). The reflection is `3 x (0.03 + 0.97 (1 - N.V)^5) x alpha x cube`, and the diffuse is scaled by `1 -` that weight.
  - `alpha` is the base DXT5 texture's alpha. An alpha of exactly 1.0 switches the reflection off (a `SEQ` against `c9.x = 1`).
  - The Speedster's body alpha is 254/255 in the texture data itself: its DXT5 blocks are mostly `a0=250, a1=255`, with index 5. So the reflection is meant to be on.
- **Ruled out, one run each:**
  - The forced interpreter (`RSX_SHADER_INTERP=2`) looks the same.
  - The damage map's alpha on unit 8 is 1.0, and N.V is plausible (`FP_SHOW`).
  - Cube content (RenderDoc, layer by layer):
    - The floor face is mid-grey.
    - The white band on the side faces comes from the light-beam mesh on its own. It is not additive overlap, so sRGB-space blending is not the cause.
    - The game's 8 mip passes per face are 2x2 box downsamples.
  - No sRGB encode on the cube faces (a temporary experiment): the paint is somewhat greener, but the reflections are still mirror-like.
- **The difference is the level sampled.** `CalculateLevelOfDetailUnclamped` on the paint is strongly negative over almost all of the body: level 0 is magnified, as a standard LOD gives for a near-mirror.
  - A bias of +1 or +2 changes almost nothing.
  - With +6 the Viper matches the reference closely: smooth silver, soft door band.
  - Why the console samples so blurry a level is not known. The unit's state gives no bias: filter bias 0, `ctl0` min LOD 0, trilinear, 9 levels, and the instruction is a plain `TEX`.
- **Added.** `RSX_CUBE_LOD_BIAS=<levels>` (default 0, off): every `TextureCube` sample takes that bias. It is not a fix. It applies to every cube, the static race cubes included, and the right value is unmeasured. `FP_HLSL_DUMP=all,<dir>` dumps every program's HLSL (up to 4000 texts).
- **Next.** A ground truth at the same turntable angle. The turntable rotates, so screenshots at different moments cannot be compared panel by panel. Options: an RPCS3 or console capture of the same frame, or a reporter shot together with our engine's at a matching angle.

**2026-12-10, #93 standard cars (2.11, Master Mod 2.0.0): rainbow noise and black/chrome paint are stale render targets; fixed.**
Supersedes the follow-up entry below. Neither symptom came from the paint shaders or the cube.
- **What the car samples.** The standard-car body programs bind each car's 256x512 damage map on unit 8. The game creates the map with a single clear to opaque black (`cc 0,0,0,1`, surface format `0x148`) and never draws into it. They also bind a 64x4 lookup table on unit 2 (`fmt 0x85`, swizzled). The dealer frees a car's memory when it shows the next one, and the next car's map and textures land partly over the old maps.
- **Rainbow noise (rear rows).** Retiring an old car's map (`0x6920580`) wrote its pixels back into guest memory. That memory now belonged to the current Viper map (`0x68F9100`), whose row 157 onwards overlaps it, and the old map is older in GPU order.
  - The Viper map's own retirement then found its guest bytes changed ("guest changed") and skipped its write-back. Rows 0-156 kept stale memory, which is the rainbow.
  - `RSX_RT_EVICT_WB_DBG=2` now records a target's guest bytes when its hash is taken and names the rows that differ.
  - **Fix.** The write-back skips bytes that a more recently drawn target covers (`RSX_RT_WB_NEWER`, on; `=0` old).
- **Black car, then pop-in.** The new car's 64x4 table loads inside an old map that has not retired yet (120 frames, `RSX_RT_RETIRE_FRAMES`).
  - The containment lookup (`off_rt_find_in`) resolved the table to that stale target, which is black. A RenderDoc capture with retirement off shows `t2` bound to the 256x512 target instead of the 64x4 upload.
  - The car stayed black until the old map retired: the pop-in the user saw, which only looked tied to shader compiles. With `RSX_RT_RETIRE_FRAMES=0` it stayed black for good (3 of 3 runs).
  - **Fix.** A texture over a target not drawn this frame is that target only while the guest bytes under it are unchanged since the target's last draw (`RSX_RT_ALIAS_GUEST`, on; `=0` old). This applies to all three lookups: exact low unit, containment, and exact high unit. Each 4 KB page gets a sparse hash, taken on first use after a draw, checked once per frame and page range. `RSX_RT_ALIAS_LOG=<n>` logs aliases and drops.
- **Results** (private 2.11 relink, Viper GTS '99, Opel Speedster '00 and Speedster Turbo '00):
  - The Viper is silver with blue stripes from its first frame, with no rainbow after retirement.
  - With retirement off, the Viper is silver with the check and black with `RSX_RT_ALIAS_GUEST=0`. One earlier on-run came out silver by chance, before the containment lookup was covered.
  - Speedster silver and Turbo green, as their thumbnails.
  - Monza (`gt5boot -Monza`, `RSX_CMD_CHECK=1`): 47.3 FPS with 0 `CMD_CHECK` and 0 `PSO FAIL`. That is not an A/B against the old engine. The check dropped one target in the Arcade car list (same case).
  - 01.04 was not run.
- **Test.** `scripts/test/issue_93_rt_alias.py` compiles the real check against synthetic guest memory and checks the switch wiring.
- **Diagnostics added.**
  - `RSX_CAP_RT=s<w>x<h>` / `r<lo>-<hi>` with `RSX_RDOC=2`: the RenderDoc trigger by surface size or address range. The range form logs each draw's clear colour and format.

**2026-12-10, #93 follow-up (2.11, GT5 Master Mod 2.0.0 standard cars): the cube fix does not change standard cars; open.**
- **Route.** The reporter's own scene: Master Mod overlay, Dealerships, Triangle (standard cars), Dodge, Viper GTS '99 (Lv9). Driven by acknowledged PAD_FILE presses from a restored save (the mod's daily login popup and main-menu attract mode break timed PAD_HOLD routes).
- **Result.** Builds before and after `cf068c8` look the same on this car: chrome-white sides, no blue stripes (the console reference and the game's own thumbnail show them). The fix only changes cube filtering, which these panels barely show.
- **Rear rainbow noise.** Intermittent per boot, also present before the fix. Sources ruled out, each by one run:
  - `RSX_TEX_CUBE_MIPS=0`, `RSX_HIGH_PRECISION=0`;
  - an empty shader cache;
  - `RSX_SHADER_INTERP=0`;
  - `RSX_SHADER_INTERP=f`. Forcing the interpreter still shows the noise, so that program is probably one the interpreter cannot take.
  - The reflection cube `0x4D40000`: a temporary per-face log showed all six faces found as targets and copied each frame, so no face is left uninitialised.
- **Rear-panel program.** Per `FP_IDCOLOR`, the rear is a different program from the side paint. Its colour maps (after the scene's tone shift) to `fp 0x068C6681`: 280 instructions, four outputs, a second cube on unit 3, and a normal map on unit 0.
- **Side paint `fp 0x068F7FC1`.** `FP_SHOW=h[7]` (the reflection term alone) is already near-white chrome on the sides.
  - With `RSX_SHADER_INTERP=f` the same panels draw grey, and the roof stripes show (`scratch/pv/i93-compiled-vs-interp.png`).
  - The compiled and interpreted arithmetic agree: same source modifiers, no fp16 rounding in either. The difference is therefore in texture sampling or the bound cube; the interpreter is not yet proven to be the reference.
  - The program masks the reflection with a colour key: the base texture's alpha compared exactly against c1, which selects c4.x, else the alpha.
- **Debugging caveat.** `FP_SHOW`/`FP_IDCOLOR` edits stop applying once a cache directory has recorded the program; later boots kept the unmodified pipeline. Use a fresh `RSX_SHADER_CACHE` per debug view.
- **Next.** Dump the HLSL of both programs in this scene, and compare the base texture, the reflection mask and the cube between the compiled and interpreted paths, on a fresh cache per view. The user notes the noise appears once shaders finish compiling.

**2026-12-09, #93 (harsh car reflections), 2.11: anisotropic filtering on reflection cubes; fixed, reporter check owed.**
- **Report.** The reporter's references (Viper GTS '99 and Speedster Turbo '00 in the dealership) show soft reflections, against our hard-edged bands that wash the paint out. 0.3.2's static-cube mip fix did not change it.
- **Capture.** 2.11 used-car detail page (S2000), `RSX_CAP`:
  - The car shaders (for example `fp 0x062DEA81`) read the specular reflection from unit 14, a cube at `0x04D40000`. The game renders it every frame: six linear 256x256 faces, each 256x511 with its mip chain stacked below (9 mip draws per face, each sampling the level above).
  - `[RTCUBE]` builds it with 9 levels, and the captured mips are correct downsamples.
  - The sample is wrapped in `rsx_s2l` (address gamma bits 7, faces written with `sw=1`). This decode runs after filtering, not per texel; that is a smaller difference, not changed here.
- **Cause.** The game's filter `0x02062000` (trilinear) maps to bank sampler 13, which `RSX_ANISO` (default 16) makes anisotropic. DLSS also adds a negative bias to it. On curved panels the reflection vector's derivatives are very uneven, so anisotropic filtering picks far sharper mips than the console's isotropic trilinear.
- **Measurement.** 4K, matched angles:
  - `RSX_ANISO=1` against the default: visibly softer reflections on the hood and side.
  - The fix matches `RSX_ANISO=1` on the car.
  - No `PSO FAIL` or `CMD_CHECK` reports.
- **Fix.** `rsx_samp_key()` sends a filtered cube unit (`format & 4`) to `s1`: trilinear, no anisotropy, no bias. Rollback: `RSX_CUBE_ANISO=1`. The interpreter fallback builds its own samplers and is unchanged.
- **Not done.**
  - No same-scene comparison with the reporter's references: neither the Speedster nor the Viper dealership was driven.
  - Premium cars' reflections soften the same way; this is the console's filter.
  - 01.04 was not run, but it uses the same runtime path.

**2026-12-09, #104 (Unlock event rules): checked on 2.11; 01.04 mapped, not run.**
- **Request.** NASCAR Special Events force ASM on, and the reporter wants it off.
- **Where the rules come from.** Event rules are the `<constraint>` block of `textdata/gt5/special_event/*.xml`. A value of -1 means the player's choice; any other value is forced.
  - Jeff Gordon NASCAR School tier 3 (`gordon301`-`303`) has `asm=1`, `tcs=0` and `driving_line=0`.
- **Constraint struct.** The layout is the same in both engines:
  - +0 transmission, +4 driving_line, +8 asm, +0xC tcs, +0x14 abs;
  - tyres at +0x18/+0x1C/+0x24/+0x28;
  - +0x34 active_steering.
- **The native reader is not the path.** 2.11 `func_000F2568` (exit `0x000F3FAC`) and 01.04 `func_000F1820` (exit `0x000F2C94`) did not run for this event.
- **The accessors are.** The scripts fill the struct through the `Constraint` accessors (2.11 registration `func_000F2200`). The setter `stw r3,off(r28)` runs at event load.
- **Fix.** Hooks at each accessor's setter store and getter `extsw` replace a forced value with -1:
  - level 1: transmission, driving line, ASM, TCS, ABS and active steering;
  - level 2: also tyre limit/need.
  - The reader-exit hook stays for the native path.
- **Live check, 2.11.** Private relink of the 0.4.1 rc objects with the hooks hand-inserted. Route: NASCAR tier 3 "Raceday: Exiting Pit-lane", then Driving Options, run as `r104-h` (off) and `r104-g` (`GT5_PATCH_UNLOCK_EVENT_RULES=1`).
  - **Off:** ASM shows On, and driving line and TCS show Off, all locked.
  - **On:** all three have drop-downs, and ASM shows the save's Off.
  - **Log:** `[event-rules] set assist 0/1 -> -1` in sets of three.
  - Skid Recovery Force is not a constraint field and stays locked.
- **Not done.** A race was not driven with the change. The 01.04 entries were found by matching function shapes and have not been run.

**2026-12-09, #114 (white flickering floor after buying a used car, 2.11): not reproduced, no fix.**
The reporter's 0.4.0 report (2160p, DLSS Quality, FG 4x, MSAA 1, Master Mod, both interpreters on) shows
the "use this car now?" presentation with the floor white and smeared. The car and the backdrop look normal.
The reporter fixed it with a restart and could not trigger it again. Their log shows a long session: many
races, the game speed raised to 3x before the purchase, and then the scene target `0x1980000` growing from
2560x1440 to 3840x2160 ("kept its picture"), so DLSS ran 3840 -> 3840. Shortly after that, `0xA303880`
was recreated 768x432 -> 1920x432 -> 1920x864, and `0x3B80000` was recreated 1088x160 -> 3840x2160.
Three private 2.11 runs bought the S2000 Type V '03 from the Used Car Dealer with the late-game save. None
showed the white floor:
- 720p without DLSS;
- 2160p with DLSS Quality, FG 4x and MSAA 1;
- the same 2160p settings, with game speed 3x set before the purchase confirm (`GT5P_GAME_SPEED_AT`).

The DLSS run showed the same target churn as the report (`0x1980000` 2560x1440 <-> 3840x2160, the DLSS
feature re-created), so that churn alone does not cause it. Hypotheses, all untested: stale contents in a
grown or reused target that the floor reflection samples, or DLSS/FG history after a long session.
Evidence shots are outside the repo. Reproduction routes: Used Car Dealer, then DOWN, DOWN, then Cross x3.

**2026-12-06, Step 6 (S0 + P + R, Monza fronts paused):**
- **B0 (`SPU_MFC_FAST`, W6-only): parked, re-test at 0.8.0.** Committed default OFF in `88d12cc` (per-op kill switches `SPU_MFC_FAST_GET=0`, `_PUT=0`, `_TAG=0` preserved). Interleaved ABAB `n=4+4` on 01.04 crowded Monza failed the flip-ON gates: paired `dFPS = +0.96 ± 2.56` (`95% CI [-1.60, +3.53]`, crosses 0; `42.68 -> 43.65 FPS`), `gpu_ms` flat (`4.85 -> 4.76 ms`), `walker_active p99.9` regressed (`26.21 -> 32.65 ms`). 200k-op golden test and 30-min soak were not run.
- **C0/C1 skipped:** both Step P triggers fired on 2.11 (`+5.19 FPS` ahead of 01.04 on VSync-ON, and `subch 1–7` is 17× smaller on 2.11 at ~2.2k vs ~37k calls/frame).
- **For the 0.6.0 2.11 decision (recorded only, not acted on):** 2.11 VSync-on reads `47.57` vs `42.38 FPS` and `QPC >25 ms` about `77` vs `142` per 10 s, with `walker_active` `13.42 / 22.04 ms` (mean / p99.9) and `subch 1–7` at about `2.2k` vs `37k` calls per frame. Known weaknesses: `replay_work p99.9` at `38.92` vs `21.19 ms`, unstable VSync-off runs (`35.10` to `46.12 FPS`), and a pre-race load about `2 s` longer.
- **Step R per-release gate (`scripts/test/release_gate.py`, `docs/release-gate.md`, `config/release-gate-baseline.json`):** one-command gate (exits non-zero on fail) enforcing: (1) 60-frame offline replay digest `0x97FC2E5D8F8F2BC4`, (2) 600-frame per-frame backbuffer hash (`cum_hash 0x883481B649F0CC9D`, `sha256 630752f8fe4d7e1a...`, 600/600 exact across 2 runs), (3) B0 8,000-op mid-race golden test at shipping defaults (`mismatches=0`), and (4) 3-scene live perf suite (`monza_104`, `solo_tt_104`, `monza_211`, `n>=3`, interleaved when `--baseline-exe` is supplied, failing on `>3%` FPS drop or any `disjoint > 0`). Instrumentation-band check (`p104_s17` `+6.4%` vs `s0_off`) traced to `n=1` against Monza's `1.4–1.8 FPS` per-run SD plus `SPURS_LANE_CYC=1` in `s0_off`; clean interleaved `RSX_FRAME_CSV` OFF vs ON (`n=3+3`, `2–12 s`) showed zero slowdown (`42.83` vs `44.97 FPS`, `p = 0.29`). Clean baseline recorded from diagnostic-free builds (`monza_104` `39.15 FPS` with an `r2=34.80` host-load outlier vs `42.14/40.50`; `solo_tt_104` `59.88 FPS`; `monza_211` `45.69 FPS`). All Monza perf fronts paused.

**2026-12-03, live completion-wake check (m136-m138):** after two excluded OFF-only measurement-setup failures,
the final live Monza OFF baseline validated. ON completed without game errors but never bound/signalled;
the set stopped before later arms. No valid live optimization comparison or live gain. The hook only runs
in the timer tier, so a different live caller versus faster waits is unproven. No guard widening/default
change. See `docs/cwake-prototype.md`, live check, for all deviations, raw readings and scope limits.

**2026-12-03, m135 root replay screen:** the user asked root to run while the implementation provider was
unavailable. Unchanged private completion-wake exe `72A5A465...`, source `124ce45` harness, OFF/ON/ON/OFF,
all four valid. Meets the predeclared promising-screen rules for clock/wall and CPU per replay second;
FPS/pacing mixed, no release or general-game claim, no default change. See `docs/cwake-prototype.md`, m135,
for all arms, adverse outcomes, counter coverage and limitations. No further campaign run.

Coordinator M2 review: the native Variant-A compiler computes scene outputs,
but the strict effect checker initially omitted atomic tags. Comparing those
tags now rejects job 5's first allocator operation (reference 7, native 0).
The historical M2 output/order matches remain useful; full effect parity,
live input ownership, runtime tags and manager/IRQ handoff remain open.
See the reviewed Milestone 2 section in `docs/v035-scene-producer-contract.md`.
Milestone 3 (below) resolves the tag comparison; live ownership and mid-pass interrupts stay open.

This log records measurements for the retail US disc build of Gran Turismo 5,
separately from both GT5 Prologue targets. The working branch is `gt5`.
Machine-specific dump and RPCS3 paths are in the ignored `AGENTS.local.md`.

## Largest W6 jobs and repeated reads (01.04, 2026-12-04)

The m105 Monza trace has 16 complete cycles grouped by pass-context EA.
Two serial jobs average 4.455 and 2.507 ms of body wall per cycle, together
34.6% of the 20.114 ms in body `b0173BF00`. The first publishes 10 W5 jobs
per complete cycle, and the second publishes none. The job wall times
include internal waits. The trace does not measure exclusive CPU or how
much of each span delays the frame.

The separate m108 fixtures match the context addresses and pass order.
In `trk_02/17` and `trk_03/18`, both jobs run the same model's node pass 1
(flags `0x0411`) into the 1280x720 race scene surface
(`0x01980000`, depth `0x02880000`, format `0x5148`). This indicates main
scene work. The trace and fixtures come from different executions.
The first captured job has two W5 descriptors and the first traced job has
ten. The fixture supports structural attribution, with exact live content
and ownership still open.

A read-only probe in a temporary copy of the harness from
`scripts/test/w6_replay.py` compared the local-store bytes immediately before
each captured plain GET
was applied. The probe left each GET and ordered output in place and all
four replays matched the transcript and checked manager handoff.

| Fixtures | Equal source payload at repeated EA and size | Destination already equal | Destination needed a copy |
| --- | ---: | ---: | ---: |
| `trk_02/17`, each | 3,140 | 563 | 2,577 |
| `trk_03/18`, each | 2,056 | 393 | 1,663 |

The repeat address and destination offset were both equal to those of the
first GET in each row. In the lighter pair, shader-pass staging at LS
`0x2B260` accounts for 184 equal-source repeats, with 100 already in local
store. The other repeats span many records. The larger pair separately
shows 21 changing repeat sources in each fixture, including the W5 queue
header and model records. A cache for already-resident bytes has a much
smaller candidate set than source repetition suggests. A cache that
supplies the other copies still has to populate local store, preserve
transfer effects and establish a source generation and lifetime. The
replay supplies captured bytes and omits live interrupts and concurrency.

Park this candidate for the crowded opening. A later replay timing
identified the secondary shader-program setup as a substantial part of
the two saved job bodies. That exercise did not observe live
synchronization or a frame deadline. The m140 thread timings, older
draw-off experiment and m105 W6 lifetimes do not link this job to the
live critical path. See [the indexed draw fast-path review](indexed-draw-fast-path.md)
for the decision and the remaining renderer evidence.

## GT6 recomp release review and auxiliary draw evidence (2026-12-04)

The two newest GT6 releases fix launcher startup and update rollback and add
Steam Controller support. The previous graphics release adds a native
quadratic-curve loop (`eb5784355e56`), twelve native DSP loops and several
resolution and graphics fixes. Its curve loop avoids expensive extended-range
fix-ups on unused SPU lanes, then runs the final lifted iteration to restore the
full register state. GT5's graphics helpers use a different floating-point
path. Applying the technique requires a costly complete GT5 loop and an exact
way to preserve its outputs and live registers.
[GT6 releases](https://github.com/PrimeTimerer/Project-Grand-Tourer-Advanced/releases)
[GT6 curve implementation](https://github.com/PrimeTimerer/Project-Grand-Tourer-Advanced/blob/a89a19f3c95b9b1be21d20954b1fc6a7b7ee68c0/gt6_native_eb57_4958.c)

The November 28 crowded-start release measures a D3D12 command-recording
worker and direct branches for the SPU interrupt-toggle idiom. GT5 already
has a D3D12 replay worker, early upload and mid-frame submission. GT6 queues
driver calls as it builds a frame, so it adds a different point of overlap.
In the saved m146 c1 race log's consecutive heavy windows, GT5's replay takes
13.18-14.73 ms per frame while the walker waits 0.11-0.23 ms for that worker.
Those windows are aggregate wall times. They indicate little exposed walker
wait at handoff and leave other overlap and frame-time effects unmeasured.
[GT6 crowded-start release](https://github.com/PrimeTimerer/Project-Grand-Tourer-Advanced/releases/tag/v20261128-2136)

Applying GT6's published three-instruction branch recognizer to GT5 01.04
finds 111 static matches in W6 and zero in W4. W6's three hottest matching
sites in the printed m142 replay pairs are inside the current native DMA
and gather ranges. Two m142 report labels refer to the preceding add. The
raw branches are at `0x23348`, `0x11084` and `0x110B4`. Those three account
for 3,258 of 6,473 and 41,182 of 89,080 computed branches in the two replay
sets with natives forced off. This is replay coverage of the existing native
ranges. Live branch counts outside them remain unmeasured.

The saved `cap_rd_road1` RSX manifest contains 1,159 draw records and 21 clears.
The three shadow-atlas scissor regions account for 84, 39 and 11 records, and
the six reflection-cube faces account for 244. This is one older frame
without crowded-start timing or car ownership. In the separate m50 PPU race
profile, the shadow pass uses about 1.02 ms of inclusive CPU per cycle,
including all its visitors. The dynamic environment pass uses about 0.55 ms.
Both figures omit downstream SPU and draw costs. The combined evidence
supports measuring shadow and reflection contributions by pass on the live
opening before selecting any quality change.

## m146: where the opening's 16-byte writes land and who reads them (live Monza opening, 2026-12-04)

**Offline first (no run):**
- **Runtime source:**
  - `gcm_2d_method` stores each NV308A colour word with `vm_write32` at surface base + y x pitch + 4x.
  - `vp_record_cb` (draw record, on the walker thread) re-reads the bound fragment program's inline constants from
    guest ucode at every draw (`rsx_fp_collect_constants_to`).
  - The shader identity hashes code without constants.
- **Saved boot lines** (not race): local-memory writes whose half-swapped values decode to 5, 5, 5, 1.
- **Root, read only:** `src/gt5p_native_w6.cpp` reconstructs W6 side lists with this exact nine-word pattern as
  fragment-uniform patches. Saved W6 fixtures contain it in PUT payloads; these are pattern matches, not executed
  live FIFO.
- **What offline data could not give:** live coverage, address reuse or repetition, so a live set was run.

**Observer:** `GT5P_FKOBS=1`, private and default off, never in CMake. Code: `src/gt5p_fkobs{_core.h,.cpp}`, hooks
from `scripts/diag/fkobs_rt_patch.py` (`GT5P_FKOBS_RT`), build `walkacct_build.py --fkobs`.
- **Two private copies:**
  - `cellGcmSys.c`, just before the NV308A store. The hook reads only the guest word at the address that the next
    statement stores to.
  - `rsx_d3d12_backend.c`, after the collector's read. It parses the same bytes the collector parses.
- **Counters only:** no clock reads, and no addresses or values printed.
- **Build gates:** per-file gates A/B identical and no new profile warning. The backend copy keeps `__LINE__` via
  `#line`; the first build failed gate B on a `__LINE__` shift and was not used.
- **Tests, all PASS:**
  - `scripts/test/fkobs.py`: core counters exact. The production walker, in the default, burst-off and fast-path-off
    configurations, gives identical effects off/on, and its counters equal an independent simulation.
  - `scripts/test/fkobs_read.py` 11/11.
- **Reader fix after the run, stated openly:** the dump thread reads counters one after another while the walker
  runs. In 4 of 180 dumps that tore a per-call identity by up to 33 words, so the identities are now checked within a
  256-word slack. This is a retrospective analysis tolerance, not the predeclared exact-identity check. Root's
  read-only re-analysis with `--slack-words 0` rejects the last segment (`slot+noslot` gap: 12 words over 540 frames).
  The relaxed results are descriptive; they do not establish that the original reader gate passed unchanged.

**Set:** as m145. One excluded warm-up on a copy of m144's seed, then c1 (unset) and o1 (`GT5P_FKOBS=1`), each on a
fresh seed copy (77,757 files, digest `E127E45B...`).
- **Gates:** POST host 7.6-8.4%, free commit at least 21.4 GiB, clock/wall at least 0.993.
- **Validity:** `cwake_live` valid for c1 and o1; the reader passes under the retrospective 256-word tolerance above.
  Both hooks ran on one thread; no table overflow, no parse failure, no misaligned program or transfer.

**Result (o1, per frame; guest 2-12 / 12-22 / 22-32 s):**

| | 2-12 s | 12-22 s | 22-32 s |
|---|---:|---:|---:|
| NV308A transfers (4 colour words each) | 4,992 | 2,305 | 1,824 |
| words to a span some draw reads as an FP constant slot | 96.4% | 93.1% | 91.3% |
| transfers whose surface base is a used program's address | 96.4% | 93.1% | 91.3% |
| words whose store changes nothing (memory already equal) | 65.3% | 78.5% | 72.7% |
| words that are no-op after a draw had visited the slot since the last write | 59.0% | 71.3% | 64.7% |
| words overwritten before any draw visited the slot | 8.9% | 7.8% | 9.5% |
| draws / constant-slot visits | 2,042 / 30,044 | 1,475 / 13,553 | 1,163 / 10,495 |
| distinct slots / programs written or used per second | 5,363 / 548 | 1,866 / 283 | 1,371 / 195 |

- **Destination (measured, address level):** almost every word lands in local memory at an inline-constant slot of a
  fragment program that draws use. Of the 19,835 spans ever written, 19,467 were visited as slots. The surface base
  is the program itself. These are fragment-constant patches, re-sent for about 540 programs each second at roughly
  one patch per slot per frame.
- **Repetition:** 65-79% of the words store the value already there. "Same as the last inline value" equals "no-op"
  exactly: no foreign write was seen between two inline writes.
- **Producer:** W6 side lists are a candidate (root's offline match), not measured here.
- **Limits (root's source-scope note):**
  - The draw side records that a draw *visited a slot address* (parsed again from ucode). It does not record that
    the inline value survived to that draw or was the value collected.
  - A foreign write between an inline write and a draw is invisible unless another inline write follows.
  - The parse visits slots past the collector's 256-constant copy cap and does not apply its 2048-slot abort, so slot
    counts are an upper bound.
  - None of this establishes value lifetime, consumption correctness or permission to skip a store. A native handoff
    would need the collector's actual per-draw values (`ts[20]`) with generation evidence.

**Synthetic skip scenario, not a live bound:** the m145 writes-only benchmark works out to about 1 ns per word under
its conditions; that is not a measured live-store cost. A decoder-side no-op check still has to read the command and
destination values. Applying m145's synthetic 75 ns per transfer to 65% of 5,000 transfers gives about 0.25 ms/f,
but the observed 65% is a word share, not a measured share of fully redundant transfers. No fast path was timed.
This scenario does not establish a live ceiling, and it does not measure producer command construction or the full
parameter-to-draw route. No material live saving or safe skip contract is demonstrated.

**Observer perturbation** (single control, no range claim): o1 against c1 walk wall was 14.08 / 8.90 / 6.59 against
12.54 / 8.79 / 6.41 ms/frame (+1.5 ms in the opening). FPS 51.5 / 59.5 / 59.9 against 52.3 / 58.6 / 59.9; cores and
clock the same.

**Decision:**
- Identity and destination established at address level: per-frame fragment-constant re-patching, mostly of values
  already in place.
- No prototype: no removable class of at least 1 ms/f with an ordering contract is shown.
- Do not revive W6 native or dispatch work from this.
- Walker critical-path status: unknown.

**Native parameter route still unmeasured:** the broader candidate is to carry a material's parameter updates into
immutable native draw data, avoiding command construction, FIFO decoding, guest shader-memory patching and subsequent
constant extraction within a proven boundary. The store-only scenario above does not evaluate that route. Its missing
contract is specific: identify the live producer and its input ownership; associate patch destinations with constant
indices for a verified shader-code generation; retain actual collected values and update/draw order; account for guest
readers and other writers; and retire each draw's parameter snapshot only after replay no longer uses it. Guest writes
remain necessary until those readers and effects are accounted for. Existing W6 fixtures and the collector's actual
`ts[20]` values are starting evidence, not a live handoff contract. This set adds no such prototype or new live run.

Evidence: `scratch/pv/m146-*`, `m146-o1.fkobs.json`, `m146-cache-*.json`.

## m145: what the subchannel 1-7 words are (live Monza opening, 2026-12-03)

**Observer:** counters only, no clock reads. It is private and default off (`GT5P_SUBHIST=1`) and never in CMake:
`src/gt5p_subhist{_core.h,.cpp}`, hooks in a patched copy of `cellGcmSys.c` (`scripts/diag/subhist_rt_patch.py`,
`GT5P_SUBHIST_RT`), built with `scripts/diag/walkacct_build.py --subhist`.
- **Counted separately:**
  - true main-loop headers by subchannel, type and first method, with their declared words;
  - data-less headers;
  - general-body words attempted;
  - words handed to `gcm_2d_method`;
  - burst peeks rejected on a nonzero-subchannel header;
  - NV0039 copies, with bytes.
- **Header hook position:** right after the decode, the hook changed the walk's PGO CFG hash (bisected). It sits just
  before the semaphore test instead, with no exit in between.
- **Root's fix before any launch:** the dump printer could advance past its 1 MiB buffer. It is now bounded; a dump
  that does not fit is refused whole (`[subhist-error]`), and the reader rejects it.
- **Tests, all PASS:**
  - `scripts/test/subhist.py`: the production walker on a synthetic FIFO with `GCM_SUBCH1_M2MF=1`, in the default,
    burst-off and fast-path-off configurations. Effects are identical off/on, copies are done and counts are exact.
  - `subhist_read.py` 8/8, `subhist_print.py`.
- **Exe:** `D:\pt5-subhist145c\gt5.exe` `243C8B42...`. Gates A/B identical, no new profile warning.

**Set:**
- One excluded warm-up (m145-w0) on a copy of m144's seed; the user's cache was not touched.
- Then c1 (unset) and o1 (`GT5P_SUBHIST=1`), each on a fresh seed copy (77,621 files, digest `57DFE944...`, 3,003
  learned entries each).
- All gates passed: host CPU 3.0-9.6%, free commit at least 20.5 GiB, clock/wall at least 0.998. The reader is valid
  with no `[subhist-error]`.
- A first chain was held in its cache copy for root's fix: no gate, no launch.

**Identity (o1, per frame; guest 2-12 / 12-22 / 22-32 s):**

| subch | object (per the walker's handling) | headers | words | what the words are |
|---|---|---:|---:|---|
| 5 | NV308A image-from-CPU | 9,981 / 4,688 / 3,656 | 34,934 / 16,407 / 12,796 | per transfer: 0x304 x3 (point, size out, size in), then 0x400 x4 colour words, each a 4-byte `vm_write32` into guest memory; 4,991 / 2,344 / 1,828 transfers |
| 3 | NV3062 context surface | 1,731 / 1,002 / 819 | 2,879 / 1,664 / 1,360 | 0x184 (DMA) x2, 0x300 (format, pitch), 0x30C (offset): about one surface per 8.7 transfers |
| 6 | NV3089 scaled image | 20 | 75 | 5 blits per frame |
| 1 | NV0039 copy | 5.8 / 0.7 / 0.3 | 21 / 2.5 / 1 | 1.9 / 0.2 / 0.1 copies, 307 / 97 / 3 KiB |
| 7 | user command 0xB00 | 1 | 1 | early exit before `gcm_2d_method` |

- **Data-less headers on subchannels 1-7:** none.
- **Burst peeks rejected on a nonzero subchannel:** about 53 per frame, so the words do not come from burst
  interleaving.
- **Words:** words attempted equal words declared, and every one except the user command reaches `gcm_2d_method`.
- **Check against m144:** subchannels 5 and 3 together give about 37,800 words per frame in the opening. That matches
  m144's 37,410 "calls" (a different run) under the corrected meaning, words plus peeks.

**Cost estimate (offline, production object):** `scratch/pv/m145-inline_bench.cpp` links the candidate's runtime
library and walks the same method pattern (subch 3 setup per 9 transfers, subch 5 7-word transfers) with synthetic
values and destination addresses, under the benchmark's cache conditions and with no observer:
- 10 ns per word and 75 ns per transfer, against 3.5 ns per transfer for the same writes alone;
- about 0.4 ms/frame at the opening's 5,000 transfers.

Subtracting those synthetic timings and applying the live transfer rate gives about 0.35 ms/frame of dispatch
overhead under the benchmark's conditions. This is a screening estimate, not a demonstrated ceiling on live savings:
the benchmark does not reproduce the live addresses, values, SPU-to-walker cache ownership, or producer/consumer timing,
and the writes-only pass runs after the walker has touched the destination lines. No dedicated fast path was timed.
m144's live 2.71 ms (an upper bound including observer cost) is far above the estimate. The difference is unmeasured:
possible contributors include FIFO and destination cache misses and observer cost. Neither their contribution nor
their removability by a faster path is established.

**Observer perturbation:** single control, so no range claim. o1 walk wall against c1 was 12.83 / 8.62 / 6.20
against 12.91 / 8.61 / 6.33 ms/frame; FPS, cores and clock were the same.

**Result:**
- **Identity established.** The opening's subchannel load is about 5,000 small NV308A inline image transfers per frame
  (16 bytes each into guest memory) plus their NV3062 surface setups. These are effects (guest memory writes) and are
  not assumed redundant.
- **No prototype.** No removable cost of 1 ms/frame or more with a correctness contract is established. The synthetic
  dispatch estimate is about 0.35 ms/frame; it does not rule out a larger live saving.
- **Possible next step (not run):** find out where the 16-byte writes land and what the game does with them (for
  example the same values rewritten), before any batching.
- **Walker critical-path status:** unknown.

Evidence: `scratch/pv/m145-*`, `m145-o1.subhist.json`, `m145-cache-*.json`, `m145-hold-record.txt`.

## m144: command-layer split of the live Monza walk, controlled cache (2026-12-03)

**Observer:** private, default off, never in CMake. `scripts/diag/walkacct_build.py --rt` compiles a patched copy
of the runtime's `cellGcmSys.c` (`scripts/diag/walkacct_rt_patch.py`, `GT5P_WALKACCT_RT`) ahead of the runtime
library. Its coarse exclusive scopes are per packet or run: lock, flip, tail, header decode/jumps/parks (residual),
and twelve method classes. Backend callbacks keep their own categories and refuse nested switches.
- Build gates: the runtime source reproduces the candidate object; the patched copy without the macro disassembles
  identically; with the macro there is no new PGO warning.
- Tests: `scripts/test/walkacct.py` passes. It runs the production walker on a synthetic FIFO (fast, scalar, burst,
  park, lock, parser-only) with identical effects and exact per-class packet counts. `scripts/test/walkacct_read.py`
  passes 8/8.
- The reader is hardened: it fails on missing files, no dump pair, zero frames, any decreasing counter, conservation
  and outer-total misses.
- Exe `D:\pt5-walkacct144b\gt5.exe` `8C6BDA74...`, source `be09ed9`.

**Cache control:**
- The user's cache was only read: it was copied once, 77,519 files.
- One excluded warm-up, `m144-w0`, learned the new exe's fast-lookup table (tag `725a4e46...`, 0 entries before).
- Its result became the seed `D:\pt5-cache144\seed` (77,593 files, digest `4B0B1CE6...`).
- c1, o1 and c2 each ran on a fresh copy verified identical to the seed. Every arm loaded 2,844 entries and had the
  same recipe, bytecode and race-pack identities.
- End-of-run counters differ: o1 met 48 new pipelines, c1 241, c2 221. Opponent cars are not controlled.
- Still shared and uncontrolled: the driver shader cache and the OS file cache.
- A first w0 launch never started a game: the driver's own log file tripped the runner's evidence guard before any
  gate.

All gates passed. PRE/POST host CPU was 5.9-16.9%, free commit 17.7-18.7 GiB, and clock/wall at least 0.9984.

**Attribution (o1, ms per frame):** the reader is valid; the categories sum to the walk and match the frame log
within 0.3%.

| guest s | walk | backend draws etc. | header decode | subch 1-7 | other 3D state | vtx array | draw methods | xform prog | tex | xconst | rest | walks/f |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 2-12 | 14.27 | 6.25 | 0.94 | 2.71 (37,410 calls†) | 1.17 | 0.95 | 0.77 | 0.47 | 0.41 | 0.29 | 0.31 | 30.6 |
| 12-22 | 9.74 | 4.83 | 0.50 | 1.33 (18,818) | 0.85 | 0.62 | 0.55 | 0.31 | 0.28 | 0.22 | 0.25 | 8.7 |
| 22-32 | 7.07 | 3.65 | 0.34 | 0.59 (14,286) | 0.71 | 0.46 | 0.42 | 0.25 | 0.24 | 0.16 | 0.22 | 7.0 |

- **Indexed draws:** 2.5 us each, as in m143.
- **Lock, flip and tail:** together under 0.02 ms/f.
- **Method classes:** every class costs 0.04-0.09 us per packet, except texture (0.2 us).
- **Subchannels 1-7** stand out:
  - The class was entered 37,410 times per frame in the opening (falling with the walks).
    † **Corrected in m145:** these are not packets. The hook sat inside the general per-word loop, so it counts
    attempted data words plus rejected burst peeks. m145 measured about 11,700 true headers and 37,900 words.
  - GT5 sets `GCM_SUBCH1_M2MF=1`, so they never take the fast path or the burst. Each one leaves the burst, takes a
    main-loop header decode and goes through the general per-word body, ending in `gcm_2d_method`.
  - Their count is close to the number of main-loop header decodes (41,839 / 23,607 / 15,733), but those are
    words, not headers (see the correction above).
  - Which subchannels and methods they are was not recorded here; m145 identifies them.

**Observer perturbation (o1 against c1/c2):**
- **Walk wall** is outside the controls in all three segments:
  - 2-12 s: 14.35 against 12.91/13.40 ms/f;
  - 12-22 s: 9.77 against 9.01/9.04;
  - 22-32 s: 7.10 against 6.56/6.47.

  That is +7-11%, about 7 ns per scope event over roughly 170,000 events per frame in the opening. High-count classes
  (subchannel, header decode, state, vertex array) are overstated the most.
- **FPS, cores and clock** are inside or at the edge of the controls' range:
  - FPS: 50.9/59.3/59.9 against 50.5-50.6/58.8-59.6/59.9;
  - cores: 7.78/5.98/4.28 against 7.74-7.91/5.79-6.03/4.30-4.36.
- Being inside that range does not exclude total perturbation.

**Result:** one coherent class reaches about 1 ms/frame or more, and only in the opening: subchannel 1-7 packets on
the general body, 2.71 ms/frame at 2-12 s, an upper bound that includes observer cost. 12-22 s reads 1.33 and is
within the observer error.
- **Redundancy is not established:** what the packets are (NV0039 copies, 2D, user commands or padding) and whether
  any of their work is removable are unknown.
- **No prototype was built:** the predeclared bar needs plausibly redundant work with a correctness contract.
- **Next step, not run:** identifying the packets needs a method/subchannel histogram, which means a new live run
  needing root's authorization.
- **Everything else** is spread over classes of 0.1-1.2 ms at 0.04-0.09 us per packet, with no redundant block.
- **Not claimed:**
  - that walker CPU is on or off the critical path, which stays unknown;
  - that per-draw recording cannot be optimized.

The observations favour the scene/geometry workload as the opening's sustained load; first-use and loading may
contribute.

**Caveat on m143c (below):** its c1 ran on the user's cold-for-that-exe cache while o1 and c2 were warmer. That
confounds the observer comparison, so o1 lying inside c1/c2 there does not cleanly exclude total perturbation.
m144 controls the cache and measures +7-11% walk inflation.

Evidence: `scratch/pv/m144-*`, `m144-o1.walkacct.json`, `m144-cache-*.json`. Owned caches `D:\pt5-cache144\{w0,seed,c1,o1,c2}`
(about 1.5 GB each) can be removed by the user.

## m143: FIFO walk accounting of the live Monza opening (2026-12-03)

**Observer:** private, default off (`src/gt5p_walkacct*.{h,cpp}`, `scripts/diag/walkacct_{build,read}.py`,
`scripts/test/walkacct.py`, 8/8 checks).
- It splits `walk_fifo`, which is `cellGcm_rsx_process_fifo` including its lock, into exclusive categories: the calls
  through the backend table, wrapped once on the walker, and a residual.
- Build `D:\pt5-walkacct143b`, exe `5F78529D...`: candidate `007FB68D` with only `gt5p_present.cpp.obj` replaced.
  The provenance gate passed: without the macro, the object disassembles identically to the candidate's.
- Excluded attempts, all preserved: two PRE-gate refusals before any launch (m143 attempt 1 at 25.98%, m143b at
  21.72%). Their cause is not established.
- **m143c** (after the user reported the PC idle): c1/o1/c2 all valid; PRE/POST host 5.5-13.6%; free commit 18 GiB.

**Conservation:** in every segment the categories sum to the observer's walk total, and that total matches the
frame log's walk wall over the same dump interval: 13.26 against 13.32, 8.93 against 8.95, 6.44 against 6.46 ms
per frame.

| guest s | walk ms/f | residual | draw_ix (draws/f) | draw_arr | draw_imm | state | tex | clear | walks/f |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 2-12 | 13.26 | 6.77 | 6.08 (2,330) | 0.11 | 0.15 | 0.07 | 0.07 | 0.01 | 48.3 |
| 12-22 | 8.94 | 3.87 | 4.66 (1,738) | 0.12 | 0.16 | 0.05 | 0.05 | 0.01 | 10.0 |
| 22-32 | 6.44 | 2.81 | 3.27 (1,262) | 0.12 | 0.16 | 0.04 | 0.04 | 0.01 | 7.5 |

- **Indexed draw recording** costs a constant 2.6 us per draw.
- **The residual** (FIFO parsing, method handlers, direct calls, lock) is the other half of the walk and grows faster
  than draws (2.2 -> 2.9 us per indexed draw).
- **Walks per frame** rise from 7.5 to 48.3 in the opening: each walk ends at a park, which fits a walker catching
  up with its SPU producers. A two-parameter fit (about 2.0 us per draw plus 45 us per walk) reproduces the late
  segment, but draws and walks rise together. It is not a measured per-walk cost, and the walk entry and tail show
  no heavy per-walk work (getenv is cached per call site).

**Observer perturbation**, o1 against c1/c2:
- **Guest 2-12 s:** inside the controls' range for FPS (50.6 against 50.5/49.7), cores (7.66 against 7.58/7.71) and
  walk CPU (12.92 against 13.13/12.97). Late share 44.5% against 36.6/43.6% (higher); p99 28.2 against 37.8/33.5 ms.
- **Guest 12-22 s, adverse:** FPS 57.8 against 59.6/59.6, late 7.8% against 3.0/2.9%, walk wall 9.46 against
  8.84/8.92 ms.
- **Guest 22-32 s:** inside the range.
- **Clock/wall:** at least 0.9948 in every arm and segment.
- **Thread poller:** about 2.8-2.9 CPU s per run in every arm.

**Result:** no single coherent redundant block of about 1 ms per frame or more was identified.
- About half the opening walk is per-draw recording at a flat cost.
- The other half is unsplit command interpretation.
- Splitting the residual by method class would need a private compile of the runtime's command layer, which was not
  done.

Nothing here shows that walker CPU is on the opening's critical path: 48 short walks per frame and the earlier
no-draw result both point at producer-fed work. Evidence: `scratch/pv/m143c-*` (screenshots deleted).

## m142: why SPU_IB_DIRECT barely touches W6 (offline audit); direction stopped (2026-12-03)

**Method:** `scripts/diag/w6_ibd_audit.py`, offline only.
- It builds `w6_replay.py`'s complete-operation oracle against a private copy of the W6 TU in a temporary folder.
  Each rewritten site's guard is renamed to a probe that records the site, the target and the per-context guard
  terms, then returns 0, so the trampoline path is unchanged.
- Generated sources, fixtures and the runtime are unmodified.
- Fixtures: `w6_fixtures` (6 ops) and `w6_fixtures_trk` (32 ops); every op matched the oracle.

**Result:**
- The 207 rewritten sites account for 27.1% of replay hops in both sets.
- **Only 2 of 5,678 (and 20 of 77,753) site executions branch to a target in the site's case list.** The rewrite's
  candidates are the entries the body loads with `ila` near the branch. W6's actual computed targets are something
  else; all are registered lifted entries:
  - **pc-relative interrupt toggles:** `brsl $2, next; ai $2,$2,8; bid $2` at `0x23344`, and `bie` to the next
    instruction at `0x110B4`/`0x11080`. Live, these mostly run inside the native scene DMA/gather hooks, which the
    replay forces off;
  - **relative jump tables:** `0x1E8C0` (16 entries indexed by r4, base `0x1E8F4`) and `0x12CDC`;
  - **link-derived returns:** `0x0A6A0 -> 0x087B0`, `0x08940 -> 0x06478`. These are not statically constant.
- So for W6 the switch almost never has a matching case. **This is a target-set miss, not a guard rejection.** The
  replay cannot evaluate the guard's runtime-global and resident-span terms, and it delivers no interrupts, so live
  pending-event refusals are not modelled. In the replay, irq_saved and pending were 0.
- **Compiled candidate:** `007FB68D`'s W6 object contains the guard and switch at `func_0001E8C0`, with a
  `g_spu_ib_direct` read and the `spu_ib_direct_init` slow path. The object has 70 `g_spu_ib_direct` references for
  207 sites because the compiler merged them.

**Screening estimate, not a demonstrated ceiling:**
- About 401 (6-op set) to 1,136 (32-op set) executions per W6 op, at about 42 W6 jobs per 20 ms opening frame
  (m105 rate).
- In m141, W4 lost about 9.8M hops per second with no CPU saving resolved by that single profiled pair. Dividing
  an assumed 0.1-core detection threshold by the hop change gives about 10 ns per hop; this is not a measured
  per-hop cost or a statistical upper bound. W4's code, guards and job mix do not establish W6's saving per hop.
- Applying that assumed cost and the separate m105 job rate gives a scenario of about 0.17-0.47 ms per frame.
  The live opening's fixture mix and applicable branch costs were not measured, so this is not a W6 ceiling.
  No material live benefit has been established to justify extending the rewrite. Covering all those branches
  would also require link-derived returns that are not statically derivable.
- **Stopped. No prototype was built.**

Limits:
- The fixture mix comes from a saved window, not the live opening.
- The replay has no natives and no interrupts.
- No transferable per-hop saving or upper bound was established.

## m140/m141: what the heavy opening of a live Monza race costs; no qualifying W6 hop reduction from SPU_IB_DIRECT (2026-12-03)

**Question:** what makes guest 2-12 s of a live Monza race heavy? The FPS drop there is 47-50 against 59.9 later.

**Method:**
- Clean candidate `007FB68D` (map/profile unchanged), on root's live runner with the exe and tags changed.
- An external 1 Hz per-thread CPU poller, `scripts/diag/thread_poll.ps1`, in every arm: read-only, about 2.9 CPU s
  per 50 s run, about 0.06 core.
- Lane threads are mapped to workloads by the `[hostthread] spurs-lane hosttid= wid=` lines.
- Reader: `scripts/diag/opening_read.py` (segments, threads, drawprof and lane-cyc windows).
- Validator: `cwake_live.py --profile-arm <name>`. A profile arm must show exactly the declared profiler; the
  validator first refused the drawprof arm as a control.
- Excluded setup attempt: the set log tripped the runner's evidence guard before any launch.

**m140, control / drawprof / control: all arms valid**

| guest s | FPS | cores | W4 (4 lanes) | W6 (1 lane) | present (walker) | present-replay | PPU 27 / 29 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2-12 | 50.4 / 50.1 | 7.74 / 7.77 | 2.44 / 2.37 | **0.91 / 0.91** | 0.68 / 0.69 | 0.71 / 0.71 | 0.44 / 0.43-0.46 |
| 22-32 | 59.9 / 59.9 | 4.36 / 4.47 | 0.34 / 0.35 | 0.50 / 0.53 | 0.37 / 0.40 | 0.38 / 0.41 | 0.46-0.49 |

- **Walker:** CPU per frame was 13.2 ms in the opening against 6.3 ms later.
- **drawprof** (windows anchored by fitting the race windows to 5 s; 6 ms mean error):
  - opening: about 2,290 indexed draws per frame, costing 6.2-6.6 ms per frame;
  - later: about 1,190 draws, costing 3.3-4.0 ms per frame;
  - both about 2.8 us per draw, so the extra walker cost is draw count, not a per-draw regression;
  - drawprof explains about +3 ms of the walker's +7 ms;
  - profile perturbation in the opening: walk +0.4 ms per frame, FPS -0.6 to -0.9, late share 50% against 41-43%.
- **W6:** in the opening it is one lane at about 18 ms of CPU per 20 ms frame. That is near saturation, but it
  does not prove W6 sets real-time frame pacing. The re-entry A/B also changed the clock and CPU.

**m141, activation pair** (both `SPURS_LANE_CYC=1`; `SPU_IB_DIRECT` 0 then 1; both valid):
- W6 trampoline hops in the two opening windows: 33.7M + 35.5M off against 37.8M + 35.7M on. No reduction, against
  the predeclared bar of at least 20%, so **no screen was run**.
- W4 hops halved (209.7M -> 111.7M). Yet W4 CPU did not fall measurably: lane cores 2.31 against 2.36, CPU per run
  5.75-6.95 against 5.95-6.08 ms. Fewer trampoline transfers did not show up as saved cycles at this resolution.
- Opening FPS was 47.4 against 49.5. That is a single profiled pair; no claim.

**Limit:**
- No source-backed candidate with a demonstrated removable millisecond in the opening was found this round.
- W6's opening cost is lifted-body work plus runtime per job, and no qualifying W6 hop reduction was demonstrated for the direct-dispatch rewrite (m142 explains why).
- Native W6 and W6 re-entry stay parked.
- The walker's extra cost scales with draws at a flat per-draw cost.

Evidence: `scratch/pv/m140-*` and `m141-a*` (logs, clock, frames, threads, opening JSON); window screenshots
deleted.

## m139: the live simulation thread never spins in its job-list wait (2026-12-03)

- Private, default-off spin-wait observer (`GT5P_SPINOBS_BUILD`, `scripts/diag/spinobs_*.py`, 24 tests); live Monza
  window guest 2.2-31.2 s, gates passed, clock valid (0.999, 6.04 CPU s per sim s).
- `9qstY` enters the W2 wait (`4024E080`) 1,019 times/s with a real job list, from `003E7CE4`/`00583810` (not the
  replay's `003E7458`), and makes zero spin-helper calls: every wait is over at its first check. No thread takes the
  unpatched `C3508C` copy of the loop. The completion wake has nothing to wake live; no new target or guard.
- See docs/cwake-prototype.md (m139).

## m134 continued: hardened route validated; completion-wake screen INVALID (n1 window edge, f3 POST gate) (2026-12-03)

- `m134-v1` (OFF): the route reached and showed the pinned Monza replay (dumps), loaded it and admitted exactly one Select.
- Screen f0/n1/n2/f3 on `72A5A465`: every arm navigated identically; the ON arms bound header 4024E080, state=1, no
  timer-after-fail, about 98-99% of steps ended by event.
- Invalid: n1's CPU window ends 1 ms past its clock log (refused by `cwake_ab.py`); f3's POST host CPU was 18.5%.
  The set script lacked those two checks, so n2/f3 ran past the first invalid run.
- Descriptive clock/wall: f0 0.962, n1 0.999, n2 0.994, f3 0.900. The OFF/OFF spread (0.062) is as large as any
  difference; no classification. See docs/cwake-prototype.md (m134).

## m134: replay route over acknowledged PAD_FILE commands; validation failed closed at the first command (2026-12-03)

- Test scripts only (`a942222`): after GT Life, the old schedule is sent one command at a time through cellPad's
  existing PAD_FILE path. Each command waits for a new matching admission; a timeout or exit fails closed, and nothing
  is overwritten or repeated. Admission is not proof of UI acceptance.
- `m134-v0` (OFF, `72A5A465...`, gates passed): the first DOWN was refused because `gt5boot.ps1` initialises the file
  with a bare CRLF and the guard tested length > 0. No command was sent; the run stopped; no rerun, no screen.
- Fixed after the stop (whitespace counts as empty; 25 fixture checks pass), not run. See docs/cwake-prototype.md (m134).

## Replay route diagnosis for the completion-wake screen: cause not found, no screen (m133, 2026-12-03)

Two authorized off-arm, menu-only diagnostics on `72A5A465...`.
- **`m133-d1`:** the normal route navigated correctly, shown by sparse GPU dumps of the GT Life cursor.
- **`m133-d2`:** with one DOWN removed, the CROSS opened neither Replay Theater nor the `Transmission` file.
- **So:** a single lost tap does not reproduce m132-f0. Present hitches do not explain it either.
- **Mechanism, not shown to have happened:** `PAD_HOLD` taps are unlatched wall-clock windows.
- **Correction:** the earlier controller and input-merge suggestion was wrong; the replay route sets
  `PAD_HOLD_MERGE=0`.
- **Outcome:** no fix, so no screen. See docs/cwake-prototype.md, last section.

## Completion wake live screen: invalid at the first run, stopped (m132, 2026-12-03)

Root authorized one off/on/on/off replay screen on the review exe `72A5A465...` (`D:\pt5-cwake132-review`).
- **First run `m132-f0`** (off arm, prototype inert): the gates passed (free commit 18.5 GiB, host CPU 9.3%), but
  the scripted menu route diverged after GT Life (`Transmission` at 47.5 s instead of `ReplayTheater`).
  `gt5boot.ps1` stopped: "Replay details were not reached." No crash or stall. Cause unknown.
- **Stopped per the rules:** no rerun, and the other three runs were not started. There is no live evidence on the
  completion wake.
- See docs/cwake-prototype.md, last section.

## Completion wake for `9qstY`'s wait: protocol prototype and tests, offline only (m132, `perf/v0.3.5-draw-prep`, 2026-12-03)

This tests a new hypothesis that root approved after m131 (not a pass of m131's rule). Full design, hashes and limits:
[docs/cwake-prototype.md](cwake-prototype.md).
- **Mechanism.** In `9qstY`'s timer step only, the waiter blocks on `{the same 100 us timer, one event}`. The
  runtime's existing commit watch on the W2 header line sets the event once the waited row reaches the target.
  - The waiter arms (`ResetEvent`, store, interlocked flag), re-checks the guest predicate, then blocks.
  - The watch fences, then CAS-signals at most once per arm.
  - So no wake is lost, every step stays bounded by the original timer, and the guest still decides completion.
- **Scope.** The scope is checked every step: thread name `9qstY` from the runtime's thread table, caller
  `0x003E7458`, the header from `cellSpurs_wkl_hd_ea(2)` matching the guest queue, and the call coming from
  `func_00C350C0`. A mismatch, a second matching thread, or any failure takes the original step. One process-lifetime
  event, never closed.
- **Build.** Private only (`scripts/diag/cwake_build.py`, `GT5P_CWAKE_BUILD`; switch `GT5P_CWAKE=1`). Without the
  macro, `gt5p_spin.cpp` disassembles identically to before. Exe `DB4195DE...` (`D:\pt5-cwake132b`).
- **Tests.** `scripts/test/cwake.py`: 40 checks pass.
  - Every commit and waiter ordering, unseen exits, stale signals, row reuse, timer and event failures, and a
    20,000-wait stress with 0 hangs, 0 early exits and 0 fallbacks.
  - The real build objects with the runtime's real lock and notify path: in synthetic waits, commit-to-exit median
    0.337 ms off and 0.006 ms on. Not a game number.
  - Scope mismatches and ambiguity fall back. The spin tiers and the Phase 42 inversion regression pass.
- **Known hazard.** The `SetEvent` runs under the lock-line lock (131 ns synthetic). The woken thread could preempt
  the lock holder; that is unmeasured.
- **Not run in the game.** A two-pair off/on/on/off replay screen is proposed with gates and a reading written before
  any run. No performance claim.

## Job-list wait of `9qstY`, live: one W2 job per wait, most of each wait after the job's commit (m131 continued, 2026-12-03)

After the user quit SignalRGB, a memory gate was added (free commit at least 8 GiB, logged before and after each run).
Then one discovery run and the predeclared off/on/off set ran on `D:\pt5-jobwait131b` (`514FB0FC...`).
- **Validity.** All runs valid, no event drops. `m131-d0` stays a failed-before-arm attempt.
- **d1 perturbed.** The discovery run's window ran at clock/wall 0.52 with 1.4 GiB RAM available; it was used only for
  identity and buffer sizing.
- **Observer effect: not excluded.** p1's CPU per replay second was 0.15 below both off runs, against a 0.03
  difference between them. Its FPS was 0.8 lower.
- **Coverage.** p1's 2,048-episode table filled at 2.25 of 3.15 s, so the readings cover replay about 12.0-14.1 s.
- **What `9qstY` waits for.** Every recorded wait is for one job of workload 2, `Wws_Job/ElemSetUpdate` (header
  `0x4024E080`), from caller `0x003E7458`.
  - All job entries point at one descriptor, `0x422493C0`. Its body image is not identified: the code address is not
    at descriptor +0x10 for this list.
  - 911 waits per second, 59.6% of `9qstY`'s covered wall time.
- **Per wait, medians:** 15 us unclaimed, 68 us in flight, 448 us from the commit to the recorder's probe read.
  - That read happens right after the spin call returns. It is not the guest's observation.
  - Time split: commit-to-probe 85.9%, in flight 11.0%, unclaimed 3.1%.
  - The 100 us timer sleep step lasts 523 us of wall time at the median; timer granularity and ready time are not
    separable.
- **GPU command-list span:** mean 7.0-7.2 ms, p95 8.1 ms, at about 41 ms frame intervals.
- **Next target.** None is named under the predeclared rule, which did not cover this case. Waking this one poll on
  the commit is offered as a candidate for root's decision, not implemented.
- See docs/diagnosis-m128.md section 8.

## Job-list wait of `9qstY`: identified in source, recorder built and tested; discovery run crashed before arming (m131, `perf/v0.3.5-draw-prep`, 2026-12-03)

- **The wait.** `9qstY`'s poll `func_00C350C0` is the spin-patched loop of the wait at `0x00C3503C`. It exits when
  the minimum of the WWS job-list row reaches a target. The row is `header(queue+0x80) + 0x40 + 16*q`, and the
  minimum is taken over its claim cursor at `+2` and its per-SPU in-flight markers at `+4..+0xE`. The other exits are
  the status sign bit and the generation leaving a 3-deep window.
- **Completion becomes visible** at the `PUTLLC` commit on the header line, which reaches the runtime's line watch.
- **Recorder.** `src/gt5p_jobwait.cpp`, `src/gt5p_jobwait_core.h` and a hook in `src/gt5p_spin.cpp` compiled in only
  with `GT5P_JOBWAIT_HOOK`; all are default off and in no production build.
  - It records each wait's identity and the guest's own exit test, every committed header write, and the job
    descriptors.
  - The analyzer (`scripts/diag/jobwait_read.py`) splits each wait into unclaimed, in flight and commit-to-probe
    time (the probe is the recorder's own read after the spin call, not the guest's observation), using lock order and rejecting row resets.
- **Tests:** `scripts/test/jobwait.py` and `scripts/test/jobwait_read.py`, all pass.
- **GPU timestamps:** `RSX_GPU_TIME` was audited. Its pair spans the frame's main command list across the mid-frame
  split, including the GPU gap while the second half is recorded. It is not busy time.
- **Live run.** The one discovery run (`m131-d0`) crashed during the opening movie, before the window, with 3,006
  decoder `get_buffer` failures. After the game exited, the host had 3.3 of 65.4 GB of commit free, with 31 GB held by
  one desktop application.
  - The recorder now commits its tables only when the window opens (exe `514FB0FC...`).
  - There was no rerun, so no causal timeline and no optimization.
- See docs/diagnosis-m128.md section 8.

## Lock-line cost on a quiet host: material but modest, no intervention passes the bar (m130, `perf/v0.3.5-draw-prep`, 2026-12-03)

A default-off probe of `g_lockline`, predeclared, on a private relink of the clean candidate (`D:\pt5-llprof130`, exe
`00392B88...`; not release performance). It accounts per thread, keyed by call site and SPURS workload, over replay
12-15 s.
- **Runs:** three on a quiet host, probe off, on, off; all valid. No observer effect was detected: CPU per replay
  second was 8.23 / 8.24 / 8.51.
- **Probe cost reading:** contended-path CPU bracket 0.205-0.215 cores (2.6-2.7% of process CPU), including
  probe work; not strict production wait-CPU bounds. Lock busy 13.3%. 1.25 M acquisitions/s,
  11.6% contended. Predeclared: "material", not a serialization candidate.
- **Holders:** `spu_wrch` line commits hold 70% of lock time at about 96 ns each. `cellSpursReadyCountStore` holds
  15% at a 3.2 us mean, with a 0.1-1.3 ms tail, and was the first holder seen in 43% of wait wall time.
  The W4 lanes are the main waiters.
- **Suspected cause:** condition-variable wakes in `spu_coh_notify_write` run under the lock, and LOWEST-priority
  holders are preempted. This is a hypothesis.
- **Next step:** none justified by the predeclared 50% rule. The candidate (wakes after unlock) and its lifetime
  hazard are in docs/diagnosis-m128.md section 7. Coordinator review withdraws the saving ceiling derived
  from wait wall time: wait CPU by holder was not measured. Controls do not exclude an observer effect.
- **Code (default off, not in the build):** `src/gt5p_llprof*`, `patches/experiments/lockline-prof/`,
  `scripts/diag/llprof_{build,read}.py`, `scripts/test/llprof.py` (includes the Phase 42 inversion test, armed and
  unarmed).

## Priority screen of `9qstY` on the saved replay: inconclusive (m129, `perf/v0.3.5-draw-prep`, 2026-12-02)

One temporary diagnostic, predeclared, on a private relink of the clean candidate (`D:\pt5-prio129`, exe
`68B65714...`; not release performance). Exactly the guest thread `9qstY` was set to Windows NORMAL in alternate
3-replay-second clips. The guest's own priority calls (about 965/s) kept the phase, and the reading compared the same
clip across runs.
- **Runs:** four, all valid on a quiet host: no-op phase 0, active 0, active 1, no-op phase 1.
- **Same-clip result:** normal was faster in 7 of 10, mean +0.049 clock/wall, against an across-boot no-op spread of
  0.083. Predeclared verdict: **inconclusive**. No follow-up campaign.
- **Pattern:** every normal clip ran at 0.976-1.007 and every no-op clip at 0.827-0.965; FPS was unchanged. This is
  descriptive only, limited by carryover, boot drift and a clock that cannot much exceed real time.
- **Code (default off, not in the build):** `src/gt5p_prio_screen*`, `patches/experiments/prio-screen/`,
  `scripts/diag/prio_screen_{build,read}.py`, `scripts/test/prio_screen.py` (28 checks).

See docs/diagnosis-m128.md section 6.

## Saved Monza replay: OS trace of replay 12-15 s, reader v2 (m128 step 3/4, `perf/v0.3.5-draw-prep`, 2026-12-02)

The user's elevated capture `m128-etw2` (`D:\pt5-diag128\etw2`) is read by `scripts/diag/etw_m128.py` v2 (synthetic
checks `scripts/test/etw_m128.py` 16/16).
- **Reader v2:** it requires exe, map, trace image and capture hashes to agree; it attributes by exact `.pdata`
  extents with all map aliases, charging nothing for no-unwind addresses (1.2% of game leaf samples); it uses xperf's
  own sample stacks, and log-order resolution for the other stacks.
- **What v2 replaced:** v1 paired stack references by event time, which differed from xperf on 29% of sample stacks,
  and charged addresses to the preceding map symbol. v1's stack figures are superseded.
- **Trace status:** xperf reports 0 lost buffers and events; state and occupancy conservation hold.
- **Identity:** taken from the run log (`9qstY` = host 98204, `gFKsE` = 63896).
- **GPU:** execution time is not in the trace.
- **Perturbation:** this run was heavily perturbed (12-15 s clock 0.574 against 0.78-0.94; about 4.2 cores of other
  processes), so what follows holds for this run only.

In this run `9qstY` ran 25.9% of the window and was ready without a CPU 44%, mostly behind higher-priority threads. It
was in a timer-polled wait on SPU job-list progress (`func_00C350C0` via `gt5p_spin_pause`) about 40%; the list and
the detection latency are unknown. `spu_lockline_lock` spent about 0.5 core spinning: 95% of its 2,645 samples are in
its disassembled `pause` loop on `g_lockline`. Proposed, not built: a within-run alternating priority test of
`9qstY` alone, with a no-op toggle control. See docs/diagnosis-m128.md sections 4-5.

## Saved Monza replay: clean baseline, unstable controls, provisional diagnosis (m128, `perf/v0.3.5-draw-prep`, 2026-12-02)

Clean source-fit PGO candidate (`007FB68D...`, map `70C50B7E...`, profile `5A11926F...`, 0 stale / 21 no record, built in
`D:\pt5-pgo128` with the new `GT5P_PGO_STAGE`; default profile and `build\` untouched). Replay controls on production
defaults are **not stable** (a1-a4 clock 0.733-0.879, CPU per replay s range 7.5%). Apart from the a4 outlier,
presented FPS is approximately steady while guest-clock speed varies. That does not establish discarded steps or absence of dropped frames. The simulation thread `9qstY` costs a constant
0.37-0.38 CPU s per replay second but gets less CPU per wall second in slow runs; in a 250 ms outside sample of Windows
thread state it is runnable-without-CPU in 28-36% of observations on the four guest CPUs, at host priority 8 under lanes and
present threads at 12-14. Fencing every other thread off those CPUs cut that to 13-15% but lowered the clock (0.77,
0.72): the SPU/render side then waited. Lanes and present threads burn a constant share of wall time (W6 lane 0
0.84-0.87 of a core), so their CPU per simulated second rises when the clock falls; whether that is polling or
contention needs CPU stacks. **The elevated OS trace (step 3) was not possible** (no `SeSystemProfilePrivilege`;
`wpr -start` refused); `scripts/diag/etw_capture.ps1` and the exact administrator command are ready. Proposed, not built:
`PS3_PPU_PRIO_LOW=normal` scoped to the simulation thread. Coordinator review keeps step 4 provisional: sampled-state fractions are not elapsed ready-time measurements, and neither a speedup ceiling nor a CPU-saving estimate is established. See docs/diagnosis-m128.md.

## Saved Monza replay route (`perf/v0.3.5-draw-prep`, 2026-12-02)

Added `gt5boot.ps1 -Route replay -ReplayFixture <private.json>`: restore a
hash-pinned save/replay into a marked isolated root, boot GT Mode -> Replay
Theater, verify the selected file before Play, and send Select once for bumper
view. No throttle. Samples use the measured 01.04 replay HUD clock (`421850BC`),
with frame/CPU endpoints and clock ratio retained. No runtime, build or native
activation change. Native W6 remains parked.

Two fresh boots on the published 0.3.4 EXE selected the same Monza SLS AMG
recording and sampled clock 2.000-32.016 / 2.000-32.000 s; bumper view verified.
Twelve synthetic fixture/route checks pass; the player's original eight files
are hash-unchanged. Playback was below real time (0.572x / 0.609x), including
the repeat; cause unknown. These functional/cache-warming runs establish no
performance gain and do not replace live-race controls. See
[replay-benchmark.md](replay-benchmark.md) for usage, evidence and limitations.

## Native W6 parked after payoff review (`perf/v0.3.5-draw-prep`, 2026-12-02)

Coordinator review: preserve the offline native code, tests and fixtures; stop input-class expansion and live activation. No game-level performance gain is demonstrated. Current coverage is partly inferred, current whole-operation cost is unmeasured, and the remaining contracts are substantial. The concurrency experiment cannot calibrate an FPS prediction, and body-wall coverage is not job-count coverage. Reopening requires an acceptance/cost measurement before more implementation. See "Native W6: what it is worth" in `docs/v035-scene-producer-contract.md`.

## PS3_HOST_AVOID_PPU repaired, W6 re-entry retried and parked (`perf/v0.3.5-draw-prep`, 2026-12-02)

Lane pinning no longer undoes `PS3_HOST_AVOID_PPU` (still opt-in; `=0` is now off): 0 lane samples on guest CPUs live. On it, W6 re-entry (one extra lane) put work on lanes 1-3 but the replay clock was 0.063 to 0.133 lower in both pairs, CPU per replay second +11 and +20%, live CPU per simulated
second +3 to +9%, live clock mixed. Parked. Tests `host_avoid_ppu.py`, tool `scripts/diag/lane_affinity.py`. See docs/w6-scheduling-reentry.md.

## Native W6: one-read texture record, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The depth pass reads a texture record once, when it binds it (get returning to `F4A0`, after the state's commands), and emits from it; unsupported records continue in the lifted code there. `trk_05`: 205 of 205 forced hand-offs, 34 of 34 on the real runtime, texture gets identical in 441 runs;
supported changes 38,610 exact, unsupported 17,160 exact, wrong 0 (old behaviour 10,989 and 2,442 wrong). With a flush forced between the material and the texture read: 87,360 exact (reading after the material: 2,772 wrong). State, shader pass, vertex format, node and flags reads stay open.
Test: `native_w6_texture.py`. See the contract document, with an assessment of what native W6 is worth: about 4% of W6 wall, no demonstrated gain, pause recommended.

## Native W6: one-read material record, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The depth pass reads each alpha-tested draw's material record once, at the lifted read point (get returning to `17DA8`), and draws from it; unsupported values continue in the lifted code there with the same bytes. `trk_05`: supported changes 24,780 exact, unsupported 8,850 exact (5,010 handed over),
wrong 0; the old behaviour is wrong in 9,081 and 4,012 of the same runs. A second read is rejected (629 of 802). Real runtime 34 of 34. Texture, state, shader pass, vertex format, node and flags-halfword reads stay open. Test: `native_w6_material.py`. See the contract document.

## Native W6: interrupt and list-stall feasibility, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The job's own stall-and-notify and the real handler, delivered at each hand-off state with SRR0 there: 172 of 172 identical to the lifted job, 12 of 12 negative controls, pending at entry still declines. Only that event is enabled and the pass issues no list, so in this runtime none can become
pending inside a native segment. Blocker: a lifted take between the allocator pair and the stream PUT of one operation (`22040`) has no boundary (106 over 69 slab sizes). The captured handler issues no command, so a handler with effects could not be tested. Test: `native_w6_irq.py`; no source change. See the contract document.

## Native W6: one-read list index, look-ahead retired, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

A changed list index resumes the lifted pass at `0x15334`, after its one read, with the bytes read: 86 of 86 entries exact, 1,470 of 1,470 one-read schedules exact (reading it again is wrong in 697 of 980), 7,620 late
indices exact, 148 of 148 on the real drain code. The retired look-ahead's 170 differences are traced: its extra read moved the writer, and all 170 are exact when writers count semantic reads only; it decided on bytes it did not use, so it is out of the source and kept
only as the test's negative control. `trk_05`, offline. See the contract document.

## Native W6: continuation inside a list entry, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The native prefix can also resume the lifted pass inside an entry, at `0x11F40`, right after the one read of a submesh record whose bytes it keeps. `trk_05` only: 161 of 161
operations exact with byte-identical state outside justified dead ranges, 46 of 46 on the real drain code, 27 of 27 planted faults, and the five late submesh kinds go from 70 and 729 terminal (50 and 345
with the boundary between entries) to 0. Return addresses become `0x15108`, `0x157BC` and `0x549C`, each shown equivalent. Offline, no live use; interrupts, other read-once classes, unknown commits and concurrency stay open. See the contract document.

## Native W6: continuation study, one boundary works, mid-entry does not (`perf/v0.3.5-draw-prep`, 2026-12-02)

Offline, `trk_05` only. A native prefix now hands the node-list pass to the unmodified lifted suffix at the registered entry `0x157E0` (between two list
entries): 75 of 75 boundaries exact, state byte-identical to the lifted checkpoint outside disassembly-justified dead ranges, 150 of 150 on the
real drain and coherency code, 19 of 19 planted bridge faults caught. The saved return address must be `0x549C`, because `0x5450` is not a registered entry. It
closes late list indices (441 stopped runs, now 0) and part of the late unsupported submesh values (70 to 50 of 276 terminal); the rest changed after their
own entry's effects, which this boundary cannot carry (finer one named, not built). Not recovery from sink or allocator errors; no live use. See the contract document.

## Native W6: depth-pass read schedule, submesh record repaired, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The lifted read point of every input class is recorded and probed. The submesh record is now read where the body reads it: 55 of 276 changed-value
schedules differed on `trk_05`, 0 now; all ten fixtures exact, 39/39 planted faults, adapter 10/10. Not closed: a record that turns unsupported after
effects has no continuation, and the other classes are still read once. `trk_05` 45 -> 14 us, `res_03` 80 -> 22 us. See the contract document.

## Native W6 Milestone 4, second step: shadow cascades, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

The context's matrix cache and register-binding words are decoded, and the complete depth pass (opaque draws, long node
programs) is exact on 10 of 42 fixtures (3 before). 34 of 34 planted faults rejected, runtime adapter 10/10 on all ten, 0 wrong. `res_03`
whole pass 79 -> 20 us median (PGO). Four earlier errors were found and fixed. Offline only, no coverage or FPS claim, live
contracts unchanged. See the contract document.

## Native W6 Milestone 4: first real track pass, offline (`perf/v0.3.5-draw-prep`, 2026-12-02)

A second pass shape (node-list depth pass, flags `0x0453`) is exact on two captured track fixtures
(`trk_05`/`trk_20`): 13 ordered events, 13/13 planted faults caught, runtime adapter 10/10, 0 wrong in a one-in-three
byte sample. Whole pass 45.4 -> 13.0 us median (PGO). Offline only; live contracts are unchanged and no coverage or FPS
is claimed. Three Milestone 3 errors were found and fixed. See the contract document's Milestone 4.

## VRR / allow-tearing setting integrated, default off (`perf/v0.3.5-draw-prep`, 2026-12-02)

- `video.vrr` / `RSX_VRR=1`, F1 VIDEO "Variable refresh / allow tearing" (restart). Runtime `056dd634`, patch `68ccc37f`. 832 policy checks, settings and manifest tests pass; 14 short races on 01.04 and 2.11 without errors, clock kept in matched pairs. Nothing about the monitor is proved. See [plan-vrr.md](plan-vrr.md).

## VRR policy helper and its tests, not wired in (`perf/v0.3.5-draw-prep`, 2026-12-02)

- Runtime `31ea37e5` adds `libs/video/rsx_vrr.h` (opt-in `RSX_VRR=1`, unused by the backend); patch `9109ce2f` (fresh apply: 690 files raw-identical, 13 by line endings only, 0 different).
- `scripts/test/vrr_policy.py`: 736 checks; with `--device` a real window on the RTX 4060: legal tearing S_OK, interval 1 + tearing INVALID_CALL, one real fallback. Results and limits: [plan-vrr.md](plan-vrr.md).

## 02.11 PGO retained; packaging checks the 2.11 profile; VRR audit (`perf/v0.3.5-draw-prep`, 2026-12-02)

- `--profile-211`/`--pgo-profile-211` validated nothing before; now target, hash and "used by this build" (`scripts/test/player_package.py`, `pgo_target.py` 27 checks). Identity manifest saved beside the profile; `D:\pt5-211
oot` and `shadercache` recycled.
- VRR: source and capability audit only, [plan-vrr.md](plan-vrr.md). Tearing capability is supported here; no sign that VRR is on. No code yet.

## First source-fit 02.11 PGO build (`perf/v0.3.5-draw-prep`, 2026-12-02)

- `pgo.py` and `clean_build.py` know the target: separate paths, pinned executable, profile record, wrong-target refusal (`scripts/test/pgo_target.py`); 01.04 behaviour and files unchanged (`4ceff838`, map `16990df4`, profile `9b0a3bef`).
- Control `ce6e52e3` (non-PGO) and candidate `fa345576` (profile `edfd8f04`, 0 stale, 21 without record), same tree, lift, runtime, options.
- Monza A B B A, 30 s on the same endpoints: 29.0 -> 32.7 FPS, CPU/frame 240.7 -> 203.4 ms (-15.5%), CPU per simulated second -4.9%, race clock 0.9958 -> 0.9966. Car list 37.4 -> 39.3 FPS, CPU/frame -7.9%.
- 2.11 picks random opponents each boot (different fields, some new shaders in each run); stock root, no mod covered.
- `src/gen/ppu_hle_nids.cpp` regenerated: a 0.3.5 clean build would have refused its stale copy.
- Record: [pgo.md](pgo.md), "2.11 profile-guided build". Not a default, not released.

## 0.3.5 W6 re-entry with one extra lane: pilot failed, recommend parking (`perf/v0.3.5-draw-prep`, 2026-12-01)

- `GT5P_W6_REENTER_MAX_EXTRA` (default 1, only with the still-off `GT5P_W6_REENTER`) caps newly taken lanes per pass; tests pass for 0, 1 and 3.
- Functional run clean: 1,024 unique claims, work spread over four lanes (peak overlap 4: not a two-lane mode).
- Clock pilot with CPU and clock on the same endpoints, first 10 s: clock/wall 0.992 OFF, 0.952 one extra; 4 against 27 steps short; CPU per simulated second +8.7%. Early pacing better (p99 48 to 37 ms), FPS +1.2 then none.
- Stopped by its own rule. Park the prototype and go to the isolated 02.11 PGO. See [w6-scheduling-reentry.md](w6-scheduling-reentry.md).

## 0.3.5 W6 re-entry race-clock loss diagnosed: simulation thread starved, not timers or vblanks (`perf/v0.3.5-draw-prep`, 2026-12-01)

- Race clock read from guest memory at each vblank (`scripts/diag/clock_rec.py`). Four OFF/ON pairs: first 10 s 0.991-0.997 OFF against 0.947-0.983 ON; 1-5 steps lost OFF, 14-43 ON; 6-9% more CPU per simulated second. Vblanks and timers are not lost or late.
- The simulation thread does the same work but waits ready 19% to 38% of the heavy phase, its slack falls from 27% to 6%, and the guest CPUs go from 16% to 4% idle.
- A placement change for the woken lanes (`GT5P_W6_REENTER_AVOID`) did not help (22 steps lost against 15) and was removed.
- Missing edge: which threads occupy the guest CPUs. Details and next test: [w6-scheduling-reentry.md](w6-scheduling-reentry.md). `GT5P_W6_REENTER` stays off.

## 0.3.5 W6 re-entry prototype (`GT5P_W6_REENTER`, default OFF): faster pacing, more CPU, slower race clock (`perf/v0.3.5-draw-prep`, 2026-12-01)

- A committed ready store may wake W6 lanes pruned from the running pass, once per pass, within the guest's limits (01.04 registration only). Both gate tests pass; a 400 ms functional run had 221 launches on expanded lanes, 490 unique claims and retirements, 0 render errors.
- Monza, same non-PGO executable, OFF/ON/ON/OFF: 44.46, 47.23, 48.39, 46.44 FPS; late 51.8, 44.1, 41.6, 49.0%; busiest lane 18.2, 9.9, 9.8, 18.1 ms a frame; process CPU 153.3, 156.1, 154.8, 147.4 ms a frame.
- **Race clock over real time 0.991, 0.968, 0.971, 0.988: about 2% slower ON, both pairs, cause unknown.** Two pairs, one route; the OFF runs alone differ by 2 FPS. Stays off.
- Details, host checks and limits: [w6-scheduling-reentry.md](w6-scheduling-reentry.md). Raw: `scratch/pv/m112-*`, `m115-*`.

## 0.3.5 W6 pruning/re-entry diagnostic checkpoint (`perf/v0.3.5-draw-prep`, 2026-12-01)

One default-off private diagnostic relink, one rendered Monza window (401.4142 ms)
and a same-executable unarmed control; no concurrency override or native model
expansion. New `scripts/diag/w6_sched.py` / `w6_sched_probe.cpp` record bounded
host selection/join snapshots and sparse WWS queue decisions; neither is in the
production build. Actual-recorder and conservative-correlator tests are in
`scripts/test/w6_sched.py`. Full source contract, causal sequences, observer
limits and next fix design: [W6 re-entry](w6-scheduling-reentry.md).

**Confirmed host re-entry exclusion, not universal serial W6:** actual guest
priorities `07 07 07 07 07 07 00 00` at `0x4FFC2BD8`, max 4, ready 8, nSpus 5,
dispatch allow FF. Of 192 dispatches, 144 select lane 0 only; 626 launches split
532/38/1/55 across lanes 0/1/2/3. 591 successful type-1 claims in 31 complete
passes follow a failed join and a new claim decision while otherwise priority/
host-mask-eligible lanes remain pruned. These are scheduling opportunities,
not independent jobs or saved milliseconds. Full-lane retries show both real
multi-lane work and early exits at zero entries/nonzero dependency barriers.

Evidence `scratch/pv/m111-*`: 15,184 records, zero drops/quiesce waits; 191 complete
passes plus two edges. Three host snapshots detect changes; the snapshots are
not globally consistent even when before/after fields agree. Ready notification
associations are time candidates, not verified producer enqueue generations.
Private engine `78F9AC6F...` is a non-PGO two-unit relink of `D:\pt5-w6cap`.
Armed/control 43.4/42.0 FPS, 6.65/6.71 process cores; armed max interval is worse
(170.3/87.3 ms). One pair and a 400 ms observer in a 30 s mean cannot exclude
overhead or support a performance claim. The m110 headless pilot skipped the
backend and is not accepted as the rendered race/control result.

Next design only: initialize excluded lanes' arguments before pass publication,
coalesce committed ready notifications, and permit at most one W6-only pruned
lane reconsideration burst per pass under existing join_lock/remaining/CAS/event
accounting and guest bounds. Continuous readyCount polling has different wake
storm behavior. First validate unique queue claims, lane progress/retirement,
barriers, publication lifetimes and exactly-once host accounting in a bounded
harness; a live scheduling experiment requires the next review decision.
Existing lifted IRQ/body behavior remains; native M4's full ownership/partial-
effect blockers are not imposed wholesale on this scheduling investigation.

Production runtime remains clean at `04e4ee20`; cumulative patch, reference
exe/map, profile, partial M4 and private fixtures are retained. No PGO/02.11/VRR
campaign or live native activation. The actual-pass-argument oracle correction
and historical qualifications in the previous checkpoint remain in force.

## 0.3.5 W6 scheduling audit checkpoint; native expansion paused (`perf/v0.3.5-draw-prep`, 2026-12-01)

Coordinator direction changed at the safe boundary: preserve model-family work,
audit W6 concurrency read-only, then stop for direction. No new live native hook,
game run, concurrency override, whole-game build, second-target build or PGO work
in this continuation. Runtime HEAD `04e4ee20` and its clean working tree retained.
The coordinator's runtime check establishes source equivalence after line-ending
normalization, not raw-byte identity; the pinned-HEAD warning was not silenced.

- **Scheduling lead:** saved startup registers W6 `MdlSetJobArray` with min/max
  contention 1/4 on PDI's five-SPU instance, with four host lane threads. Saved
  `m105-w6w5.csv` has 835 body starts on one thread, 108 dispatches sending one
  lane and one sending four, all with ready 8. In that four-lane pass, all lanes
  leave empty by 35 us; next body starts at +879.1 us. Host idle pruning and joins
  restricted to `lane_in` are a concrete re-entry lead. They do not prove cause,
  guest-intended parallelism or job independence. Actual W6 priority bytes and
  complete WWS queue/publication ordering remain missing. Reproducer:
  `scripts/diag/w6_dispatch_audit.py`; evidence `scratch/pv/m109-*`.
- **Preserved partial M4:** split the model rejection into seven structural
  reasons, retaining all checks. `w6_model_inventory.py` inspects manager-delivered
  initial LS headers: 38/42 fixtures have the 230-node family and the same two
  expression groups, with three short colour/scale programs. This is not 175
  expression programs and the 96.3% M3 number is first rejection at a compound
  gate, not expression-evaluation cost. Node-list rendering and bindings remain
  separate unsupported operations. No complete track pass is newly eligible.
- The offline compiler now compiles a bounded material-expression form to typed
  arithmetic (add/subtract/multiply and negation), keeping the packed stack's
  fourth output word. 144 changed-program/value **complete passes** are exact
  against lifted execution. This is a preparation step for the common family,
  not completion of M4, new live coverage or a new cost/speed-up result. No new
  byte-fuzz campaign or real-runtime-adapter check was run on this extension.
- **Oracle correction:** mutation helpers had read initial LS `0xC40`, a previous
  job's pass pointer, before the body's descriptor GET. They now target the actual
  r3 observed at pass entry `0x5158`. Job 5 has initial `0x41B4FBF0`, actual
  `0x41B4C0F0`. Earlier M2/M3 targeted-mutation counts do not prove the named active
  inputs were changed. The corrected suite passes (`m108-correct-pass-suite.txt`):
  144 expressions, 1,021 slab sizes, 229 allocator states (95 declined, 33 reference
  failures), 256 tag masks, 32 relocations, 45 chains, 400 matrix sets, 300 camera
  sets, 200 visibility sets; no wrong results. Writer and input-changed/terminal
  cases remain separate. Broad byte mutation, unmodified-fixture matches and
  the separate adapter test are not automatically invalidated by this address bug;
  the one-fixture live-out and ownership limitations remain.
- All 32 track fixtures captured by Opus pass transcript+handoff replay
  (`m108-track-replay.txt`); private raw inputs and the bounded header-size capture
  filter are preserved. The earlier 42-fixture structural suite had one exact
  original shape and 41 no-effect declines. Current complete-pass validation uses
  job 5; remaining native track expansion is paused.
- Future candidates inventoried only: isolated source-fit 02.11 PGO (current
  helper paths are 01.04-centric; verify exact Master Mod overlay/routes), and
  optional VRR (current swapchain/Present paths have no tearing support). Other
  proposed optimizations retain the coordinator's qualifications.

Details, missing evidence and the next bounded observation:
[W6 concurrency audit](w6-concurrency-audit.md).

## 0.3.5 Native Scene-Processing Milestone 3: integration candidate, offline; 1.9% coverage (`perf/v0.3.5-draw-prep`, 2026-12-01)

- The tag mismatch the coordinator found is resolved: lock-line commands ignore the tag, the traced value is the last `MFC_TagID` write, and native now models that latch. All tags are compared; 256 other manager tag masks are exact.
- Boundary is the pass function `0x5158` (return `0x42FC`); lifted setup, finish and manager stay. `scripts/test/native_w6.py`: job 5's 118 events identical, 0 wrong in every changed-input set and in byte mutation (78,535 exact, 5,780 declined). Runs where the reference stopped are counted apart.
- `scripts/test/native_w6_runtime.py`: adapter on the real runtime, manager, prefetch and interrupt; 10/10 cases identical. Pass median, lifted to native: 207.9 to 38.8 us (PGO), 205.4 to 29.4 us (PGO + FMA). Offline, one warm fixture.
- Live, observation only (`scripts/diag/w6_cov.py`, `GT5P_W6_COV`), one Monza second: **48 of 2,487 workload 6 jobs (1.9% of body time) are the supported shape**; 96.3% of the time declines at the model's expression/animation tables. About 0.25 ms a frame if the offline ratio held, so no live substitution is proposed.
- Raw results: `scratch/pv/m107-*`. Limits and the contracts still open: Milestone 3 in [v035-scene-producer-contract.md](v035-scene-producer-contract.md).

## 0.3.5 Native Scene-Processing Milestone 2: offline Variant-A operation, strict effect parity (`perf/v0.3.5-draw-prep`, 2026-12-01)

- `src/gt5p_native_w6.{h,cpp}` (offline only: not in the build, no switch, no live run) compiles one complete W6 operation, an instanced static-mesh MDL3 pass, from descriptors. `scripts/test/native_w6.py` compares it with the real lifted `b0173BF00` + `wwsjob` in isolated memory: all 68 ordered external effects of `w6_job_05` are identical, bytes and padding included. 1 of 10 fixtures is eligible; 9 decline with no effects.
- Changed-input comparison, all exact: 1,021 slab sizes, 382 allocator states, 32 relocations, 45 chain lengths, 400 matrix sets (6,842 instances culled), 300 camera sets, 200 visibility sets. Byte mutations (all inputs, three edits each): 80,106 exact, 5,900 declined without effects, **0 wrong** (22 more put the allocator outside the captured table and both stop).
- Corrections to the first draft, found by disassembly and by the mutation run: the free list is a count and stack, not a mask; EA to IO goes through the guest table; the instance list is chained 31-entry blocks; the node program is byte-coded; material/pass/texture/vertex-format strides are 52/40/68/120; `LS 0x39640` etc. are the previous job's leftovers; culling, visibility bits and fragment-constant generations exist; its 43-word comparison was vacuous.
- The pass context and model header are per-job input DMA, so their exit local store is dead.
- `w6_replay.py` hardened (LSA, tag, exact IRQ-prefetch identity, hand-off check, explicit unhandled channels): 10/10 match, 8/8 tampered fixtures rejected. `GT5P_W6_FIXTURE` bounds file bytes before writing and removes partial files; the scene DMA/gather natives decline while the MFC trace is armed (syntax-checked, not run in game).
- Not measured: timing, live coverage, contention. See the Milestone 2 limits in [v035-scene-producer-contract.md](v035-scene-producer-contract.md).

## 0.3.5 Native Scene-Processing Milestone 1: W6 (`b0173BF00`) -> W5 (`b01968CC0`) Boundary Contract & Executable Replay (`perf/v0.3.5-draw-prep`, 2026-12-01)

Coordinator qualification (`d453919`): the results below establish useful address/order
associations and captured-span output transcripts. They do not establish committed queue
generations, input immutability or full-state/IRQ/concurrency parity. Q fires before push
commit; the analyzer pairs descriptor EA chronology. Replay injects recorded read/atomic
responses and skips selected manager-prefetch-classified events. Independently replaying
the six Variant-A fixtures reproduced their transcript matches, but all six have 36 final
GPR differences and 224–731 differing LS bytes, excluded from current acceptance. The
"immutability proof" and unqualified full-contract claims below are superseded by these
limits and the reviewed M1 section in `docs/v035-scene-producer-contract.md`. Proceed with
an offline native Variant-A semantic implementation while hardening the oracle; retain
original allocator operations/publication order. No live allocator batching, cached input
snapshot or native job substitution yet.

- **Targeted instrumentation (default OFF; `scratch/runtime` `04e4ee20` adding default-OFF `g_ps3_mfc_trace` in `spu_wrch`, cumulative patch `B88F3097...` fresh-apply verified onto `5244db9`; `D:\pt5-w6cap\gt5.exe` non-PGO scratch build, reference `build\gt5.exe` `4CEFF838...` untouched):**
  - Fixed `wwsjob 0x3080` `desc_ea` halfword mask (`(w0 & 0xFFFF) == 1`), added `'M'`/`'U'` (`dma1`/`dma2`/`userData`) at `wwsjob 0x31B0` for W5+W6, added void observer `gt5p_chain_w6_push` (`'Q'`) at `b0173BF00 0x1B668`, and added bounded `GT5P_W6_FIXTURE` capturer (`src/gt5p_w6_fixture.cpp`, `32 MiB` hard cap).
- **Exact `W6 -> W5` producer-consumer identity (`m105-w6w5.csv`, `scripts/diag/w6w5_link.py`, 400.5 ms Monza, `0` drops, `0` W6 bails):**
  - **`1,157 / 1,157` (`100.0%`)** of `W5` (`b01968CC0`) jobs matched 1-to-1 by chronological `desc_ea` to a preceding `W6` `type=1 size=80` push into `W5` `hd_ea = 0x01AC1600` (`overwritten_before_consume=0`, `1,022` unique `desc_ea`s, `135` reused, `W6 push -> W5 start` median `42.6 us`, `1..14` W5 jobs per Variant-B W6 job).
  - Complete-span wall: `W6` `835` jobs = `346.70 ms` (`median=123.3 us`, `p95=1,998.2 us`, `max=5,296.6 us`); `W5` `1,157` jobs = `52.59 ms` (`median=24.7 us`).
- **Complete-operation fixtures & executable reference replay (`scripts/test/w6_replay.py`, linking real `b0173BF00/spu_recomp.c` + real `wwsjob/spu_recomp.c`):**
  - Captured **10** real complete `W6` operations (`7.68 MiB` total, `0` truncated): `6` Variant-A RSX-only (`scratch/pv/w6_fixtures`, `321–963` ops) + `4` Variant-B `W6 -> W5` emitting (`scratch/pv/w6_fixtures_w5`, `529–9,923` ops, `1–14` W5 job descriptors, up to `284` RSX-allocator atomic pairs per job).
  - **Executable replay: `10 / 10 PASS` (`0` mismatches)** across `20,701` MFC ops (`17,216` GETs, `1,304` PUTs = `571,704 B`, `2,150` atomics, `31` explicitly accounted `wwsjob` next-job IRQ prefetches).
  - **Immutability proof:** `0` scene/model/material GETs changed across re-reads (`17–2,427` identical redundant re-reads/job); only WWS queue headers (`0x01AC1600`/`0x01AC0C80`) and W6's own atomic cache line mutated mid-job.
- **Full boundary contract & implementable native host design:** documented in [docs/v035-scene-producer-contract.md](v035-scene-producer-contract.md) (Milestone 1 section). Checkpoint sent to coordinator before starting native Variant-A/B implementation.

## 0.3.5 `SPU_LS_DIRECT` W6 quiet-host retest (`m104`, 3 balanced Monza pairs) — FLAT / NO MATERIAL GAIN (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Context (user steering):** User reported running another game during the earlier `m103` screen, which is a plausible external contention confound for `m103`'s Pair B drop (`m103` is labeled potentially affected, preserved unchanged, and not retrospectively corrected). Deferred archival/closeout to retest the exact same `2ed1da2` / `scratch/runtime` `0c2b3e68` experiment under verified quiet-host conditions.
- **Rebuilt paired non-PGO 01.04 candidates (staged & kept on `D:` for review; reference `build\gt5.exe` `4CEFF838FEF4F033...` and `build\gt5.map` untouched):**
  - Identical Release non-PGO toolchain (`-DGT5P_TARGET=BCUS98114-v104 -DGT5P_PGO_AUTO=OFF -DCMAKE_EXE_LINKER_FLAGS=/MAP`, `clang-cl 23.1.3`, `scratch/runtime` `0c2b3e68`, paired DXC DLLs `F79943B0...` / `62736E99...`, `GT5P_SPU_FMA` unset), differing **ONLY** in `GT5P_SPU_LS_DIRECT_W6`:
    - `OFF`: `D:\pt5-w6dir-off\gt5.exe` (`129511D301B7C9B7...`, `gt5.map` `25.6 MB`)
    - `ON`:  `D:\pt5-w6dir-on\gt5.exe` (`A4E9A621298B33B3...`, `gt5.map` `25.6 MB`)
  - Verified in `build.ninja`, `.map`, and `b0173BF00/spu_recomp.c.obj`: `0` PGO mentions in both; `SPU_LS_DIRECT=1` ONLY on portable `b0173BF00/spu_recomp.c` in ON; `ls_ptr` loads in `17C38+23AB0` = `48` (OFF) vs `0` (ON); `spu_register_function_direct_ls` present in ON `.map` only. (Prior `m103-on-smoke` / `m103-off-hud` functional/HUD controls remain valid since sources did not change.)
- **Quiet-host verification (`scratch\pv\m104-host-check.log`, 7 short-interval 2 s checks pre-each-run & post-last):**
  - `HostCPU`: `8.31%` to `14.58%` across 12 logical CPUs (mean `10.6%`; top process `SignalRgb` `7.9–19.2%` of 1 core = `<1.6%` total); `GPU3D`: `0.22%` to `0.28%` on all 7 checks (no concurrent game or background load; zero runs aborted).
- **Three predeclared balanced uninstrumented Monza pairs AB / BA / AB (`-Monza -Cpu -Settle 30`, `RSX_DRAWPROF=0 RSX_REPLAYPROF=0 GT5P_PRESENT_PROF=0`, `0` profiler lines and `0` `PSO FAIL`/`FATAL`/`CMD_CHECK` in all 6 `.err` logs; startup `[spu] build: SPU_LS_DIRECT_W6=0` vs `1` verified on every run):**
  - `m104-off-1` (`OFF`): `47.0 FPS` (`1,420` f / `30.20 s`, med `19.1`, p99 `45.9`, max `128.1`, late `44.7%`), `ProcCPU/f 144.60 ms` (`6.80` cores), `walk 13.38/13.06`, `Pres/f 12.92`, `Rep/f 12.86`, `TopLane/f 16.90 ms` (`79.5%`c), `SumLane/f 74.98 ms` (`17`L).
  - `m104-on-1` (`ON`): `46.0 FPS` (`1,387` f / `30.20 s`, med `19.6`, p99 `45.4`, max `144.4`, late `47.4%`), `ProcCPU/f 147.95 ms` (`6.80` cores), `walk 13.49/13.09`, `Pres/f 13.24`, `Rep/f 13.25`, `TopLane/f 17.81 ms` (`81.9%`c), `SumLane/f 76.98 ms` (`17`L).
  - `m104-on-2` (`ON`): `48.1 FPS` (`1,450` f / `30.10 s`, med `18.8`, p99 `35.3`, max `55.0`, late `42.2%`), `ProcCPU/f 142.50 ms` (`6.85` cores), `walk 12.99/12.63`, `Pres/f 12.67`, `Rep/f 12.73`, `TopLane/f 16.82 ms` (`80.8%`c), `SumLane/f 74.44 ms` (`16`L).
  - `m104-off-2` (`OFF`): `47.6 FPS` (`1,439` f / `30.20 s`, med `19.2`, p99 `36.6`, max `58.6`, late `44.6%`), `ProcCPU/f 145.22 ms` (`6.92` cores), `walk 13.31/12.94`, `Pres/f 12.98`, `Rep/f 12.52`, `TopLane/f 17.48 ms` (`83.3%`c), `SumLane/f 75.16 ms` (`16`L).
  - `m104-off-3` (`OFF`): `47.6 FPS` (`1,436` f / `30.20 s`, med `19.2`, p99 `35.5`, max `69.5`, late `45.1%`), `ProcCPU/f 144.40 ms` (`6.87` cores), `walk 13.23/12.85`, `Pres/f 13.26`, `Rep/f 12.59`, `TopLane/f 17.10 ms` (`81.3%`c), `SumLane/f 75.30 ms` (`16`L).
  - `m104-on-3` (`ON`): `48.1 FPS` (`1,451` f / `30.20 s`, med `18.9`, p99 `35.5`, max `69.8`, late `42.0%`), `ProcCPU/f 143.16 ms` (`6.88` cores), `walk 13.04/12.65`, `Pres/f 12.66`, `Rep/f 12.15`, `TopLane/f 17.13 ms` (`82.3%`c), `SumLane/f 75.01 ms` (`16`L).
- **Paired deltas (`ON - OFF`, all 3 predeclared pairs included):**
  - **Pair 1 (AB):** FPS `-1.00 (-2.13%)`, Late `+2.70 pp`, `ProcCPU/f +3.35 ms (+2.32%)`, `TopLane/f +0.91 ms (+5.38%)`, `SumLane/f +2.00 ms (+2.66%)`, `WalkC/f +0.03`, `Pres/f +0.32`.
  - **Pair 2 (BA):** FPS `+0.50 (+1.05%)`, Late `-2.40 pp`, `ProcCPU/f -2.72 ms (-1.87%)`, `TopLane/f -0.66 ms (-3.78%)`, `SumLane/f -0.72 ms (-0.96%)`, `WalkC/f -0.31`, `Pres/f -0.30`.
  - **Pair 3 (AB):** FPS `+0.50 (+1.05%)`, Late `-3.10 pp`, `ProcCPU/f -1.25 ms (-0.86%)`, `TopLane/f +0.03 ms (+0.16%)`, `SumLane/f -0.28 ms (-0.38%)`, `WalkC/f -0.20`, `Pres/f -0.60`.
  - **3-Pair Mean (`OFF -> ON`):** **FPS `47.40 -> 47.40` (`+0.00`, `0.00%`)**, Late `44.80% -> 43.87%` (`-0.93 pp`), Med `19.17 -> 19.10 ms`, p99 `39.33 -> 38.73 ms`, Max `85.40 -> 89.73 ms`, **`ProcCPU/f` `144.74 -> 144.53 ms` (`-0.20 ms`, `-0.14%`)**, `Cores 6.86 -> 6.84`, **`TopLane/f` `17.16 -> 17.25 ms` (`+0.09 ms`, `+0.54%`)**, **`SumLane/f` `75.14 -> 75.48 ms` (`+0.33 ms`, `+0.44%`)**, `WalkW/C 13.31/12.95 -> 13.17/12.79 ms`, `Pres/f 13.05 -> 12.86 ms`, `Rep/f 12.66 -> 12.71 ms`.
- **Conclusion (STOP — no material gain under quiet host):** Under verified lower-contention conditions (`GPU3D 0.22–0.28%`, `HostCPU 8.3–14.6%` on short pre/post checks; note these support lower apparent contention but do not prove continuously zero external load or identify the cause of every run difference), `SPU_LS_DIRECT` on portable W6 (`b0173BF00`) established **no reproducible material speedup** across the predeclared three pairs (`0.00 FPS` mean, `-0.14%` ProcCPU/f, `+0.09 ms/f` top lane, `+0.33 ms/f` sum lanes; 2/3 pairs slightly favor ON by `+0.50 FPS` while Pair 1 favors OFF by `-1.00 FPS`, and even Pairs 2–3 alone average only `-0.32 ms/f` top lane and `-0.50 ms/f` sum lanes). Top host-lane CPU is not exclusive W6 CPU, non-W6 thread deltas are not excluded, and no release-wide/all-image impossibility claim is made.
- **Zero-cost closeout completed (2026-12-01):**
  - Archived complete reproducible experiment as optional, private-source-free patch bundle under `patches/experiments/spu-ls-direct/` (`runtime.patch` `8,230` B, `repo.patch` `41,159` B, `README.md`; NOT read or auto-applied by `scripts/setup_runtime.py`).
  - Reverted `scratch/runtime` to `42884383` and restored canonical cumulative `patches/ps3recomp-5244db9-local.patch` (`4,284,311` B, SHA-256 `1AAA8770C1A0FBDD...`, byte-identical to `4586213`); verified fresh-apply onto `5244db9` (`autocrlf=false`) and verified both optional archive patches pass `git apply --check`.
  - Removed `GT5P_SPU_LS_DIRECT_W6` from `CMakeLists.txt`, startup log from `src/main.cpp`, and `scripts/test/spu_ls_direct.py` from the active tree (`0` hits for `SPU_LS_DIRECT`/`g_spu_any_direct_ls`/`spu_enforce_direct_ls` across `scratch/runtime`, `CMakeLists.txt`, `src/`, `scripts/`).
  - Recycled obsolete `D:\pt5-w6dir-off` (`758.7 MB`) and `D:\pt5-w6dir-on` (`758.7 MB`) to the Windows Recycle Bin (not emptied; `C: 42.32 GB` / `D: 184.17 GB` free). Reference `build\gt5.exe` (`4CEFF838FEF4F033...`) + `build\gt5.map`, `m103`/`m104` raw evidence, and HUD captures preserved.
  - **Retained 0.3.5 branch inventory (HOLD pending coordinator direction):**
    - Production gains: `RSX_IX_FAST=1` + `RSX_VCB_WB=1` desktop defaults (Monza walk CPU `-7.6%`, `present` CPU `-7.1%`, HSR walk CPU `-9.9%`; rollback `=0`), plus `933dfa9` `<=4`-CPU startup protection (defaults both OFF on `<=4` logical CPUs due to unresolved 4c/4t adverse result; explicit env still overrides).
    - Default-OFF diagnostics retained: `GT5P_W4_PUB_SHADOW`, `GT5P_CHAIN_REC` v2 (with `spu_coh_unwatch_line`), and `GT5P_SAMPLE_WID_TOP`.
    - Release-prep / limitations owed before any 0.3.5 release: resolve or keep documented the `<=4`-CPU 4c/4t adverse behavior, rebuild/refresh PGO profiles for both 01.04 and 02.11 if shipping, run full release acceptance/AV checks, and confirm no stale unguarded experiments.

## 0.3.5 `SPU_LS_DIRECT` W6 non-PGO live screen — INCONCLUSIVE / STOP (`perf/v0.3.5-draw-prep`, 2026-12-01; potentially affected by concurrent game)

- **Paired non-PGO 01.04 builds (staged on `D:`, cleaned after screen; reference `build\gt5.exe` `4CEFF838FEF4F033...` and `build\gt5.map` untouched; fixed `CMakeLists.txt` `GT5P_MAIN_DEFS` ordering so `GT5P_SPU_LS_DIRECT_W6_COMPILED=1` reaches `src/main.cpp`):**
  - Identical Release non-PGO toolchain (`-DGT5P_TARGET=BCUS98114-v104 -DGT5P_PGO_AUTO=OFF`, `clang-cl 23.1.3`, `scratch/runtime` `0c2b3e68`, paired DXC DLLs beside each EXE, `GT5P_SPU_FMA` unset), differing **ONLY** in `GT5P_SPU_LS_DIRECT_W6=OFF` (`3F5FFD3BCC73DADB...`) vs `=ON` (`397AC2299227EF5A...`).
  - Verified in `build.ninja` & linked `.obj`: `SPU_LS_DIRECT=1` on portable `b0173BF00/spu_recomp.c` only (`0` other files, `0` PGO launchers); `b0173BF00` `ls_ptr(17C38+23AB0)` `48 -> 0`; `spu_register_function_direct_ls` & `spu_enforce_direct_ls_slow` linked.
- **Functional smoke ON & normal-speed HUD clock controls (separate from perf runs; sparse real GPU backbuffer `CELLMARK_DUMP`):**
  - `m103-on-smoke` (`ON`, `RSX_CMD_CHECK=1`): `[spu] build: SPU_LS_DIRECT_W6=1 (portable b0173BF00 only)`, `0` `CMD_CHECK`, `0` `PSO FAIL`, `0` `FATAL`, `0` audio NaNs/underruns; inspected BMPs show clean 3D rendering/HUD; HUD elapsed `0:15.966 -> 0:23.083` (`7.117 s` over `7.160 s` wall = **`0.9940x`** real time).
  - `m103-off-hud` (`OFF`, uninstrumented): `[spu] build: SPU_LS_DIRECT_W6=0`; HUD elapsed `0:17.216 -> 0:24.000` (`6.784 s` over `6.779 s` wall = **`1.0007x`** real time).
- **Two balanced uninstrumented Monza AB/BA pairs (`-Monza -Cpu -Settle 30`, `0` `[drawprof]`/`[replayprof]`/`[present-prof]`/`[sample]` lines verified in all 4 `.err` logs; non-PGO screening experiment, not compared to PGO release):**
  - `m103-off-a` (`OFF`): `47.93 FPS` (`1,449` f, med `18.9`, p99 `44.5`, max `120.2`, late `41.6%`), `walk 13.03/12.66 ms/f`, `ProcCPU/f 142.34 ms`, `TopLane/f 16.58 ms`, `SumLane/f 74.17 ms`, `Pres/f 12.57`, `Rep/f 13.14`.
  - `m103-on-a` (`ON`): `48.17 FPS` (`1,454` f, med `18.5`, p99 `41.2`, max `125.4`, late `40.5%`), `walk 12.87/12.53 ms/f`, `ProcCPU/f 140.21 ms`, `TopLane/f 16.45 ms`, `SumLane/f 72.12 ms`, `Pres/f 12.78`, `Rep/f 12.96`.
  - `m103-on-b` (`ON`): `40.73 FPS` (`1,231` f, med `23.5`, p99 `52.5`, max `76.0`, late `69.8%`), `walk 14.52/13.89 ms/f`, `ProcCPU/f 162.79 ms`, `TopLane/f 20.02 ms`, `SumLane/f 83.25 ms`, `Pres/f 13.75`, `Rep/f 13.62`.
  - `m103-off-b` (`OFF`): `38.11 FPS` (`1,156` f, med `25.1`, p99 `46.6`, max `82.8`, late `82.8%`), `walk 15.14/14.35 ms/f`, `ProcCPU/f 170.75 ms`, `TopLane/f 20.33 ms`, `SumLane/f 85.37 ms`, `Pres/f 14.71`, `Rep/f 14.40` (also `pso-worker 1.55 s`).
  - **Paired deltas (`ON - OFF`):**
    - Pair A (clean ~48 FPS regime): FPS `+0.25`, `ProcCPU/f -2.13 ms (-1.5%)`, **`TopLane/f -0.13 ms (-0.8%)`**, `SumLane/f -2.05 ms`.
    - Pair B (~20% slower host/regime shift across all threads on both runs): FPS `+2.62`, `ProcCPU/f -7.97 ms (-4.7%)`, **`TopLane/f -0.31 ms (-1.5%)`**, `SumLane/f -2.12 ms`.
- **Decision (STOP — keep `GT5P_SPU_LS_DIRECT_W6` default OFF; no HSR or 4c/4t campaigns):** Both pairs favor ON for FPS and process/lane CPU per frame, but substantial variation between pairs prevents a confident attribution or a release gain claim. The top host-lane delta is **`-0.13` to `-0.31 ms/frame` (`-0.8%` to `-1.5%`)**; it is not an exclusive W6 measurement. Identical code in other lanes does not prove their changed costs are unrelated: scheduling and producer/consumer effects can propagate. The data also do not establish the cause of the slower second pair, so "host/regime shift" is descriptive, not a diagnosis. No sufficiently isolated saving is established for promotion. Keep the option off; do not broaden images or retrain PGO to chase this result.

Coordinator closeout: preserve this reproducible experiment and compact evidence, but remove its unconditional guard checks from the normal build before treating it as parked. The current OFF build still reads `g_spu_any_direct_ls` on dispatch/drain paths. Archive the experiment separately or gate its whole implementation at compile time; disabled must produce no new hot-path checks. No further game runs or builds are needed for this closeout. Retained renderer improvements and <=4-CPU protection stay unchanged.

## 0.3.5 `SPU_LS_DIRECT` guard/build integration (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Runtime guard completion (`scratch/runtime` `0c2b3e68`, `patches/ps3recomp-5244db9-local.patch` refreshed `+545 B` and fresh-apply verified `3/3 PASS`):**
  - Inline fast-path `spu_enforce_direct_ls` in `runtime/spu/spu_context.h` (`if (__builtin_expect(!g_spu_any_direct_ls || !ctx || ctx->ls == ctx->ls_store, 1)) return;`, zero registry scan on normal hops) now guards **all 5 runtime dispatch/drain/IRQ call sites**: `spu_run_with_halt`, `spu_indirect_branch` (fast & slow paths), `spu_drain_call_impl` (`fn(ctx)` and IRQ vector `vf(ctx)`), and `SPU_DRAIN` macro (`_tf(ctx)`).
  - Audited all `->ls =` assignments across runtime & `src/`: no callee reachable during `b0173BF00` execution modifies `ctx->ls` (only `spu_context_init`, `spurs_job.c:215`, and `spu_raw.c:311` at raw-SPU creation), so straight direct calls/tail calls/`spu_ib_direct` continuations preserve `ctx->ls == ctx->ls_store` once guarded at entry/re-entry. Image-level tracking (`s_direct_ls_img[]`) conservatively rejects any image sharing an `image_id` with a direct-LS TU on alternate `ctx->ls`.
  - Added compile-time `#error` in `spu_context.h` if `SPU_LS_DIRECT=1` is combined with a pre-existing `#define spu_register_function` (protecting FMA/audio wrappers).
- **Scoped default-OFF CMake integration (`CMakeLists.txt`, `src/main.cpp`; zero full build / zero live runs / `build\gt5.exe` `4CEFF838FEF4F033...` untouched):**
  - Added `GT5P_SPU_LS_DIRECT_W6` (default **OFF**), scoped **ONLY** to portable `${GT5P_SPU_GENERATED_DIR}/b0173BF00/spu_recomp.c` (fails loudly if absent; never applied to runtime, FMA/audio/native wrappers, other images, or 02.11).
  - `src/main.cpp` logs explicit startup build identity (`[spu] build: SPU_LS_DIRECT_W6=1 (portable b0173BF00 only)` vs `0`).
- **Strengthened offline verification (`scripts/test/spu_ls_direct.py` + `scripts/test/native_scene_dma.py` — ALL PASS):**
  - Stage A assembly gate counters are explicitly labelled as **heuristic static regex estimates** (body `rsp_ld/st` trims 25 prologue/epilogue insns; not exact runtime memory-op counts).
  - Stage B parity now compares **exact logical trampoline target IDs** (`off_*`/`on_*`/`spu_indirect_branch`/`NULL`) in addition to 128 GPRs, 256 KB LS, control/event state, callbacks, and 0 NaN bit diffs (`6` LS corners + `256` W6 function states + `20` real W4 `0x8EE8` states).
  - Added negative compile test for FMA `#define spu_register_function` conflict (`PASS`).
  - Guard suite now compiles a **real `-DSPU_LS_DIRECT=1` TU** (`direct_tu.c`) and verifies all **5/5** alternate-`ctx->ls` rejection paths before direct code executes: `spu_run_with_halt`, `spu_indirect_branch`, nested `spu_drain_call` -> `spu_drain_call_impl`, inline `SPU_DRAIN` macro, and `spu_drain_call_irq` (`bra 0x100` IRQ vector).
  - **Honest coverage boundary:** Offline parity covers 4 representative W6 functions (with mocked external callees), 20 real W4 `0x8EE8` states, LS corners, probes, macro guard, and all 5 dispatch/drain/IRQ guard paths; full-job/IRQ live parity and live performance remain unmeasured until an approved build + paired A/B.

## 0.3.5 `SPU_LS_DIRECT` Stage A assembly gate + Stage B offline parity (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Scope (default OFF, zero game build / zero live runs / zero PGO retrain; `build\gt5.exe` `4CEFF838FEF4F033...` and `build\gt5.map` preserved untouched):**
  - Runtime (`scratch/runtime` commit `dda36da5`, `patches/ps3recomp-5244db9-local.patch` refreshed and fresh-apply raw-byte-verified `2/2 PASS`):
    - `runtime/spu/spu_context.h`: opt-in `-DSPU_LS_DIRECT=1` (default OFF, rollback `=0`) addresses `&ctx->ls_store[lsa]` directly inside `spu_ls_read128`/`spu_ls_write128`, preserving `lsa &= SPU_LS_MASK & ~0xFu`, big-endian `SPU_LS_VEC` (`pshufb`), and all probe/watch/SMC paths; redirects `spu_register_function` to `spu_register_function_direct_ls`.
    - `runtime/spu/spu_channels.c`: release-enforced dispatch eligibility guard (`spu_enforce_direct_ls` at `spu_run_with_halt`, `spu_indirect_branch` fast path, and `spu_indirect_branch` slow path; plus `spu_direct_ls_eligible`). Generic runtime and pointer-backed images (e.g. `spu_raw.c` RAW SPU) remain pointer-backed and unaffected; entering or re-entering a `SPU_LS_DIRECT=1` image with `ctx->ls != ctx->ls_store` aborts loudly in Release builds.
- **Stage A Assembly Gate (`scripts/test/spu_ls_direct.py`, real `generated/spu_lifted/b0173BF00/spu_recomp.c` functions with exact production flags `/O2 /Ob2 /DNDEBUG /std:c17 -MD -msse4.1 -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES`; static counts are mechanism evidence only, not predicted live savings):**
  - Per-access fallback variants were screened and **rejected**: ternary (`ctx->ls == ctx->ls_store ? &ctx->ls_store[lsa] : &ctx->ls[lsa]`) eliminated `0` `ls_ptr`/`ctx_ld` loads and added `+12–20%` instructions (`+14..35` branches); out-of-line cold-call fallback inflated `00017C38` `+57%` (`350->549`) and `00023AB0` `+117%` (`1,474->3,203`, frame `168->776 B`).
  - Direct member addressing (`SPU_LS_DIRECT=1` vs `=0`) **PASSED**:
    - `00017C38`: `343 -> 317` insns (`-7.6%`), `ls_ptr` `14 -> 0`, `ctx_ld` `47 -> 29` (`-38.3%`), `ctx_st` `33 -> 32`, frame `40 -> 40 B`, `xmm_sv` `0 -> 0`, body `rsp_ld/st` `0/0 -> 0/0`, `jcc` `5 -> 5`.
    - `00023AB0`: `1,475 -> 1,154` insns (`-21.8%`), `ls_ptr` `34 -> 0`, `ctx_ld` `214 -> 54` (`-74.8%`), `ctx_st` `190 -> 183`, `jcc` `33 -> 33`. **Honest spill tradeoff:** promoting more loop values increased frame `168 -> 296 B`, `xmm_sv` `9 -> 11`, and body stack spills `0/0 -> 46 ld / 27 st` (net `-128` memory ops in body: `438 -> 310`).
    - `00010BA8`: `147 -> 143` insns (`-2.7%`), `ls_ptr` `3 -> 0`, `ctx_ld` `10 -> 8`, frame `32 -> 32 B`, `xmm_sv` `0 -> 0`, `jcc` `9 -> 9`.
    - `0001E9E0`: `1,021 -> 1,000` insns (`-2.1%`), `ls_ptr` `10 -> 0`, `ctx_ld` `30 -> 20`, `ctx_st` `81 -> 79`, frame `544 -> 544 B`, `xmm_sv` `12 -> 12`, body `rsp_ld/st` `30/23 -> 30/23`, `jcc` `16 -> 16`.
- **Stage B Strict Offline Differential Parity & Guard Verification (`scripts/test/spu_ls_direct.py` — ALL PASS):**
  - Separate OFF (`-DSPU_LS_DIRECT=0`) and ON (`-DSPU_LS_DIRECT=1`) TUs compiling the same actual production function bodies with real production headers; strict bit-exact equality on all 128 GPRs, full 256 KB LS, `pc`/control/event/`host_depth`/`drain_ret_pc`/trampoline, external callback caller-visible state hashes, and `0` NaN bit differences:
    - `ls_corners`: `6/6` edge-address & intra-LS alias cases (`0x0`, `0x3FFF0`, `0x40000` wrap, `0xFFFFFFFD` unaligned, overlapping LS stores/reads).
    - `w6_prod_funcs`: `4 x 64 = 256` states across `b0173BF00` `0x17C38`, `0x23AB0` (wrapping/overlapping 1..4 loop iterations), `0x10BA8`, and `0x1E9E0` (NaN/Inf/denormal bit patterns + callback mutations to `ctx->gpr`/`ctx->ls_store`/`ctx->image_id`).
    - `real_8EE8`: `20/20` real captured game states (`scratch/pv/blendstates/v0/state-*.bin`) on actual `b0196FF40` `0x00008EE8`.
    - `probe_enabled_direct_ls`: `SPU_LS_DIRECT=1` with `SPU_LS_NO_PROBES` undefined passes `&ctx->ls_store[0x3FFF0]` to `spu_ls_watch_slow`.
    - Release-enforced dispatch guard (real `spu_channels.c` + `spu_coherency.c` + `spu_drain.c`): `spu_direct_ls_eligible` + `spu_run_with_halt` allow direct image on default `ls`, allow pointer-backed image on alternate `ls`, and **abort loudly (`FATAL: SPU_LS_DIRECT`)** on both `spu_run_with_halt` and `spu_indirect_branch` when entering a direct-LS image with `ctx->ls != ctx->ls_store`.
  - Default-OFF regression checks on updated runtime: `scripts/test/native_scene_dma.py`, `audio_math.py`, `audio_extended.py`, `audio_coefficients.py` all PASS.
  - **Honest test boundary:** Offline parity covers 4 representative W6 functions (with mocked external callees), 20 real W4 `0x8EE8` states, LS corners, probes, and release dispatch guards; full-job/IRQ live parity and any live performance impact remain unmeasured until an approved build + paired A/B.

## 0.3.5 W6/W5 coherent-unit architecture check — HONEST STOP (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Scope & instrumentation (zero runtime changes — `scratch/runtime` stays at `42884383`, patch untouched; `build\gt5.exe` `4CEFF838FEF4F033...` + matching `build\gt5.map`, timestamp `6b0db59b`):**
  - Added opt-in `GT5P_SAMPLE_WID_TOP` (`src/gt5p_present.cpp`, default `300`, backward-compatible; `=4096` prints 100% of WID buckets with zero hot-path change).
  - Extended default-OFF `GT5P_CHAIN_REC` (`src/gt5p_chainrec_core.h`, `src/gt5p_chainrec.cpp`, `config/targets.json`) to resolve real loaded body `image_id`/`source_ea` from `ctx->resident_code[0..3]` at `wwsjob 0x31B0` and emit `'m'` metadata for `W5` (`scripts/test/chainrec.py` PASS, `scripts/spu_native_patch.py --check` PASS: `wwsjob` 7 hooks).
- **Capture #1 — `W5` body identity (`m102-w5id`, 400 ms Monza at `140 s`, `wid_mask=0x30`, `GT5P_SCENE_STATS=1`, all other profilers OFF):**
  - `PREFLIGHT: PASS`: `total_P=11,991`, `valid=11,987`, `INVALID=0`, `window_edge=4`, `id_mismatch=0`, `order_viol=0`, `dropped=0`, `quiesce=0.001 ms`, `0` W6 native bails (`43.0M` DMA / `157.0K` gather).
  - **100% of `W5` jobs (`1,486/1,486`, including all `15/15` committed `W5 -> W4` dep-releasing jobs on `0x01AC1080` and `0x01AC1400`) run `image_id = 50` = `b01968CC0` (`source_ea = 0x01968CC0`, `29,232` bytes).**
  - Static RE of `generated/spu_lifted/b01968CC0/spu_recomp.c`: small **6-C-function** binary (`CRT 0xAD9C -> main 0x95F8` -> loop over `r3` items walking a LS descriptor stream at `r14` -> `0x41A0` -> `0x6720..0x7A18`/`0x9010` -> `MFC_PUT` at `0x7F90`/`0x8750`/`0x8CE8`/`0x9290`; `fp=105`, `shufb=555`). Note `m102-w5id` recorded `dma0_ea=0x01968CC0` (code DMA entry 0) and `desc_ea=0` (halfword check mismatch at `0x3080`), so `W5`'s data-input EA was not directly captured.
- **Capture #2 — full printed `W6` (`b0173BF00`) sample readout (`m102-w6full`, `-Monza -Cpu -Settle 30`, `GT5P_SAMPLE=16 GT5P_SAMPLE_WID=6 GT5P_SAMPLE_GRAIN=16 GT5P_SAMPLE_WID_TOP=4096`, `RSX_DRAWPROF=0 RSX_REPLAYPROF=0 GT5P_PRESENT_PROF=0 GT5P_SCENE_STATS=1`):**
  - `1,525` frames / `30.3 s` = `50.4 FPS` (med `18.0 ms`, p99 `35.6 ms`, late `32.3%`, process `6.77 cores`), W6 `spurs-lane` `tid=79300` at `75.96%` (`23.0 CPU s` = `15.08 ms CPU/frame`), `0` W6 native bails (`58.7M` DMA / `219.5K` gather), `0` `[drawprof]`/`[replayprof]`/`[present-prof]` lines.
  - **`lanecomp.py` rounds 14–15 (`6,708 / 6,708` reported samples printed, `0` unprinted; `1.7%` unattributed and `0.2%` aliases remain):** Derived milliseconds below are screening estimates: workload-wide samples and whole-window host-thread CPU/frame cover different populations, not aligned exclusive timings.
    - **Lifted `b0173BF00` body:** **`57.1%`** (`~8.6 ms/f` screening share), **flat across `176` active C functions** (out of `271` C functions / `3,626` basic blocks):
      - Top `1` C function (`cfn_10BA8`): **`2.8%`** of ALL W6 (`4.9%` of lifted body, `~0.42 ms/f`).
      - Top `5` (`cfn_10BA8`, `cfn_11EE0`, `cfn_129E0`, `cfn_17C38`, `cfn_239F0`): **`12.6%`** (`22.1%` of lifted body).
      - Top `10`: **`20.5%`** (`35.9%` of lifted body); Top `20`: **`29.3%`** (`51.3%` of lifted body); Top `40`: **`40.3%`** (`70.6%`); Top `80`: **`50.8%`** (`89.0%`).
      - Top 4KB block (`blk_17000`: `cfn_17C38` `2.4%` + `cfn_17428` `1.7%` + `cfn_17578` `1.4%` + `cfn_170D8` `0.6%`) is `6.1%` across 4 separate C functions calling 25+ external helpers; each top C function has only `2–7` FP ops (pointer-chasing, flag/descriptor unpacking, and ~65 B blocking DMAs, not a dense arithmetic kernel).
    - **Host runtime (`42.9%`):** `dma/copy` `18.0%` (`spu_mfc_blocking_xfer_fast` `10.8%` + `spu_wrch` `6.6%` + `spu_rdch` `0.6%`), `dispatch` `8.7%` (`spu_drain_call_impl` `5.0%` + `spu_indirect_branch` `3.5%`), `other` `6.5%` (`gt5p_scene_23340` `2.3%`, `gcm_note_spu_put` `0.4%`, `wwsjob 0x1B70` `0.4%`), `lockline` `5.2%`, `unattributed` `1.7%`, `b01765480` `1.3%`, `spurs` `1.3%` (`spurs_ready_line_written` `1.1%`), `alias` `0.2%`, `sched/wait` `0.1%`.
- **Exact blockers — honest stop (no W6 native sub-unit or consumer bypass proposed):**
  1. **No qualifying coherent W6 sub-unit was identified in this bounded study:** `b0173BF00` (`main 0x4178` -> `0x19210` setup -> `0x09F38` -> `0x04688` -> `0x05158` scene-command compiler -> `0x19528` atomic 6-slot ring publish + `0x196C0` 4-byte PUT) has samples spread across **176 active C functions**, with `32` `0x23340` DMA callers and `58` direct `MFC_Cmd` sites. The top 20 functions account for roughly half of the lifted body's exclusive samples. This does not rule out an inclusive semantic operation spanning many functions; its input/output boundary and removable cost have not been established. Stop this investigation rather than claim such an operation cannot exist.
  2. **`W6 -> W5` produced-input / consumed-input EA linkage is not established:** Static RE shows `b0173BF00` publishing via `0x19528` (`GETLLAR`/`PUTLLC` to `EA = LS[0x39BC0]`, 2-word `(ptr, size)` from `LS 0x39BF0`) and `0x196C0` (`MFC_PUT` to `LS[0x39BD0]+12`), with `gcm_note_spu_put` (`0.4%`) and `spurs_ready_line_written` (`1.1%`) in `m102-w6full`, while `W5` (`b01968CC0`) data-input EAs were not linked to any `W6` PUT.

Coordinator direction: accept the bounded W6/W5 stop. Next, audit existing lifted code and matching machine code for one recurring, removable code-generation pattern across the measured W6 functions. Compare explicitly against prior rejected lazy-local, System V, cached-LS and register-promotion experiments in `docs/spu-codegen.md`. This is a source/disassembly assessment only: no new game runs, recorder, re-lift, build, PGO training or optimization prototype. A small original-function sample share is not a semantic-operation bound, and instruction counts alone do not establish runtime savings. Report one justified candidate and its semantic/test boundary, or stop with no candidate. Retained renderer defaults and the <=4-CPU protection remain unchanged.

## 0.3.5 `SPU_MFC_FASTCOPY` copy-only screen — DROPPED (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Exact binary disassembly verification (`build\gt5.exe` `73E69819...`):**
  - `spu_mfc_blocking_xfer_fast + 0x390` (`0x144805515: callq 0x14e243390`) and `spu_wrch + 0x790` (`0x1447dcc92: callq 0x14e243390`) are both confirmed direct calls to imported `VCRUNTIME140.dll!memcpy`.
- **Prototype & verification (reverted cleanly after screen; runtime stays at `42884383`, patch & `build\gt5.exe` unchanged):**
  - Tested inline SSE2 exact `16/32/48/64`-byte `spu_mfc_copy_bytes()` (`SPU_MFC_FASTCOPY=1` opt-in, `=0` old CRT `memcpy`) at the dynamic-size GET/PUT sites in `spu_dma.h` (`mfc_do_transfer`) and `spu_channels.c` (`spu_mfc_blocking_xfer_fast`), preserving all existing guards, locks, pre/post reservation checks, `spu_overlay_note_get`, notifications, and IRQ semantics.
  - **Assembly verified (`clang-cl /O2 /MD` + `llvm-objdump -d`):** `=1` lowered `16/32/48/64` to a 4-case jump table of pure `movups` loads/stores (zero CRT `memcpy` call); `=0` tail-called `VCRUNTIME140.dll!memcpy`.
  - **Correctness verified:** `scripts/test/native_scene_dma.py` PASS on both `=1` and `=0` (`0x23340` 500 exact + 15 fb + 3 IRQ/tail; `0x1105C` 200 exact + 6 fb); `VirtualAlloc` + `PAGE_NOACCESS` guarded-page & pre-sentinel tests PASS across `1, 2, 4, 8, 16, 32, 48, 64, 80, 128, 256` bytes.
- **Actual-path timing screen (16M runtime-sized ops, warmed CRT, interleaved OFF/ON/ON/OFF):**
  - `warm_small` (16/32/48/64 B, 32 KB working set): `3.13 -> 2.09 ns/op` (`-1.04 ns/op`).
  - `warm_mix` (75% small, 25% 128/256 B): `3.39 -> 2.41 ns/op` (`-0.98 ns/op`).
  - `cold16M_small` (16 MiB random RAM -> LS): `10.19 -> 9.25 ns/op` (`-0.94 ns/op`).
- **Decision (DROP — no live Monza/HSR campaign):** At `~1.0 ns/op` saved, applying the screen delta to the historical `~40–50K` W6 DMAs/frame projects only **`~0.04–0.05 ms CPU/frame`** at 100% hit rate. This is a screening projection, not a live measurement; the earlier `~0.20 ms/frame` whole-process projection has no current measured eligible-call total. The cold synthetic case retains most elapsed time, but it does not isolate cache misses or establish that 90% of the game's sampled memcpy time is memory latency. The low measured per-copy saving supports dropping this experiment without a live campaign. Runtime/patch/exe remain unchanged.

Coordinator next direction: stop individual copy and helper substitutions. Investigate one coherent W6 scene-processing operation feeding a W5 input, using the repaired body tokens only where necessary. Establish source-backed input snapshots, output publication and candidate whole-operation cost before a broader native implementation. A pure DMA wrapper or a speculative lock/overlay shortcut is not that boundary. Keep all guest writes and existing scheduling intact; no consumer bypass is approved. If a bounded pass cannot identify a meaningful unit, report that limit rather than expand diagnostics indefinitely.

## 0.3.5 coordinator acceptance of v2 body identity (2026-12-01)

- Source review confirms the active-slot distinction at WWS `0x31B0`/`0x3298`, and the post-successful-PUTLLC notification path through `0x3820` with LR `0x25E8`. The repaired body-token result is useful; the v1 full-chain claim remains withdrawn.
- The `c` event identifies the completing W5 source body and its committed dependency decrement/notification path. The analyzer lists such notifications in the interval before W4 starts; it does not record the particular destination item consuming that dependency generation. Treat that downstream association as a candidate, not a fully established item edge. W6-to-W5 input/output identity is still unknown.
- The covering PUT event does not itself carry a body token. Its association uses command EA, publisher thread and time within a verified body. Tightened the analyzer to reject a future P and a PUT after the observed body return; focused correlator tests PASS and the saved m100 preflight still matches all 252 covering PUTs.
- Same executable and `-Settle 20` make the unarmed run a useful control attempt, not a phase-matched estimate of observer overhead: RaceStart differs and the 20 s performance summary is broader than the 400 ms capture. Keep the recorder OFF for performance comparisons. Body-launch image ID here is the manager image, not an identified body binary.
- Next priority is a bounded W6 cost classification with causal recorders OFF, using existing sampling and exact exe/map identity. Separate native DMA/gather, copies/coherence, dispatch/manager, arithmetic and host scheduling; native hit rate does not establish arithmetic as the remaining bottleneck. No performance optimization or gain is established by this checkpoint.

## 0.3.5 coordinator W6 copy-experiment decision (2026-12-01)

- Approve one default-off, copy-only SPU DMA experiment. Start at measured out-of-line small-copy call sites, preserve all existing transfer guards, locks, pre/post reservation checks, overlays, notifications, ordering and IRQ semantics. Inline reservation checks, overlay bypass and lock striping are separate changes and are not approved in this experiment.
- `lanecomp.py` previously normalized percentages to printed buckets, discarding over half of m101 W6 samples. It now retains header totals and explicitly reports unprinted/unclassified samples. The WID sampler prints at most 300 buckets per round independently of the per-thread `GT5P_SAMPLE_TOP` value; do not call the workload table top-200.
- Missing buckets cannot be assigned to lifted arithmetic without evidence. A small largest printed function does not prove absence of a coherent multi-function hotspot. DLL-unwound samples name an executable caller, with fallback stack guesses possible; identify the actual imported memcpy call site in disassembly before treating all such samples as memcpy. Their elapsed copy cost includes data movement/cache misses, not just removable call overhead.
- Workload-wide samples across lanes and a whole-window top host thread CPU/frame are different populations. The sample shares and derived milliseconds are screening estimates, not aligned exclusive timings or guaranteed upper bounds. One control/sample pair also cannot isolate observer cost from run variation.
- The proposed 0.9-1.5 ms/frame saving is a hypothesis, not a measured gain or supported lower bound. A copy-only same-executable experiment can test it without changing coherence architecture. Lock striping additionally requires a design for shared bitmap-byte updates, reservation registry/mirrors, notifications, watchers and multi-line operations; address hashing alone is insufficient. Time in `spu_lockline_lock` does not by itself prove all samples are contention spins.

## 0.3.5 W6 (`b0173BF00`) CPU cost classification (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Setup:** Exact `build\gt5.exe` (`SHA-256 73E69819...`, PE timestamp `6b0dacbe`, `107,322` `.pdata` unwind ranges) and matching `build\gt5.map` (`Timestamp is 6b0dacbe`; note compiled against `9b0a3befc3a9` PGO with stale-profile warnings on `cellSpurs.c`/`cellGcmSys.c`/`spu_channels.c` from `chainrec` hooks — no PGO retraining for this diagnostic). All recorders (`GT5P_CHAIN_REC`, `GT5P_W4_PUB_SHADOW`, `GT5P_FRAMEREC`) and per-draw profilers (`RSX_DRAWPROF=0`, `RSX_REPLAYPROF=0`, `GT5P_PRESENT_PROF=0`) OFF; desktop `RSX_IX_FAST=1`, `RSX_VCB_WB=1`, `<=4`-CPU protection and default-on W6 native DMA/gather (`0x23340`/`0x1105C`) active (`0` bails in both runs).
- **Aligned 30 s Monza steady-race comparison (`-Monza -Cpu -Settle 30`):**
  - **Unarmed control (`m101-w6ctrl`):** `1,510` frames / `30.2 s` = `50.0 FPS` (med `18.1 ms`, p99 `35.4 ms`, late `33.9%`), process `6.58 cores` (`131.6 ms CPU/f`), top `spurs-lane` (`tid=64540`, W6 lane) `76.81%` = `23.22 CPU s` (`15.38 ms CPU/frame`, `0.768 CPU s/s`), `W6` natives `56.6M` DMA / `212.2K` gather (`0` bails).
  - **Sampled run (`m101-w6prof`, `GT5P_SAMPLE=16 GT5P_SAMPLE_WID=6 GT5P_SAMPLE_GRAIN=16 GT5P_SAMPLE_TOP=200`):** `1,482` frames / `30.3 s` = `48.9 FPS` (med `18.2 ms`, p99 `37.2 ms`, late `37.3%`), process `6.79 cores` (`138.8 ms CPU/f`), top `spurs-lane` (`tid=102912`, confirmed W6 lane: `2,417/2,741 = 88.2%` of its round-14 samples are `w6` with identical top buckets) `75.74%` = `22.97 CPU s` (`15.50 ms CPU/frame`, `0.757 CPU s/s`), `W6` natives `54.5M` DMA / `203.8K` gather (`0` bails). Observer delta: `+0.21 cores` / `-1.1 FPS`.
- **W6 sample partition (`scripts/diag/lanecomp.py --exe build\gt5.exe --wid 6 --image b0173BF00 --rounds 14-15`, saved `scratch/pv/m101-w6-lanecomp-r14-15.txt`; `4,839` total W6 samples = `29.6%` of `16,332` active SPURS lane samples; `2,355` = `48.7%` in top-200 printed buckets, `2,484` = `51.3%` in unprinted long tail of `~1,300` buckets of `1–3` samples; `0` folded-alias ambiguities; anchored to `~15.4 ms CPU/frame`):**
  - **Native scene DMA + internal copy/coherence/overlay:** `568` (`11.7%` ALL / `24.1%` top-200, `~1.81 ms/f`) — `spu_mfc_blocking_xfer_fast` `467` (`268` at `+0x0390` DLL `memcpy` + `199` runtime checks/overlay/coherence) + `gt5p_scene_23340` `101` (`6` DLL). `gt5p_scene_gather_1105c` `<0.2%` ALL.
  - **Remaining MFC/channel helpers:** `302` (`6.2%` ALL / `12.8%` top-200, `~0.96 ms/f`) — `spu_wrch` `270` (`153` DLL `memcpy` + `117` runtime) + `spu_rdch` `15` + `gcm_note_spu_put` `17`.
  - **Dispatch (`spu_drain_call_impl` `235` + `spu_indirect_branch` `167`):** `402` (`8.3%` ALL / `17.1%` top-200, `~1.28 ms/f`).
  - **Lock line / coherency:** `274` (`5.7%` ALL / `11.6%` top-200, `~0.88 ms/f`) — `spu_lockline_lock` `213` + `nounwind@47D5F90` (leaf after `spu_lockline_unlock`) `25` + `spu_coh_notify_write` `22` + `nounwind@47D6770` (leaf `spu_coh_is_reserved`) `14`.
  - **Manager / SPURS / IRQ:** `~86` (`1.8%` ALL / `3.7%` top-200, `~0.28 ms/f`) — `spurs_ready_line_written` `36` (DLL), `spu_irq_regs_maybe_restore` `29` (DLL), `wwsjob` `~14`, `b01765480` `~7`.
  - **Lifted `b0173BF00` body:** `671` in top-200 (`13.9%` ALL / `28.5%` top-200) + most of the `2,484` (`51.3%`) unprinted tail. **Completely flat:** #1 `fn 10BA8` is `62` (`1.3%` ALL, `~0.20 ms/f`), #2 `fn 174C4` `52` (`1.1%`), #3 `fn 15EE0` `38` (`0.8%`). No single lifted arithmetic hotspot exists.
- **Ranked Top 2 Coherent Targets (both shared runtime -> 01.04 & 02.11):**
  1. **#1: Shared SPU MFC fast-path & small-copy optimization** (`spu_channels.c:3403-3510` `spu_mfc_blocking_xfer_fast` + `mfc_do_transfer`/`spu_wrch` + `src/gt5p_native_scene.c` `gt5p_scene_23340`): `17.3%` of ALL W6 (`~2.67 ms/f`, including `418` samples = `8.6%` / `~1.33 ms/f` in out-of-line CRT DLL `memcpy` on mean ~65 B transfers, plus per-call `spu_overlay_note_get` 4-slot scans and double out-of-line `spu_coh_is_reserved` calls on PUTs). Screening upper bound: `~0.9–1.5 ms CPU/f` on W6 plus whole-process savings on W4/W5/W1/W0, with 100% preserved IRQ/coherence/overlay/lockguard semantics.
  2. **#2: Shared lock-line striping & SPU dispatch** (`spu_coherency.c` `g_lockline` `5.7%` / `~0.88 ms/f` on W6; `spu_drain_call_impl` + `spu_indirect_branch` `8.3%` / `~1.28 ms/f` on W6). Screening upper bound: `~0.5–0.7 ms/f` (lock-line striping) or `~0.4–0.8 ms/f` (dispatch) on W6 plus W4/W5/PPU.
- **Read-only W5 `job_idx` RE follow-up:** In `m100-preflight.csv`, all 13 committed `W5 -> W4` releases alternate between `W5 q0 (0x01AC1600) -> dep0=0x01AC1080 -> W4 q0 (0x01AC0C80)` and `W5 q1 (0x01AC1601) -> dep0=0x01AC1400 -> W4 q1 (0x01AC0C81)` on the final `W5` job index (`65..75`). `W5`'s `job_desc_ea` (at `list_ea[q] + 8*job_idx`), loaded body image ID (since `s.img` recorded manager `1`), and matching `W6` output EA are not yet observed; minimal future proof would match one `W5` `job_desc_ea` / input DMA EA + generation against a `W6` PUT.

## 0.3.5 `GT5P_CHAIN_REC` v2 active-body token repair & Monza preflight (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Root cause of invalid v1 `P` identities (verified from lifted `generated/spu_lifted/wwsjob/spu_recomp.c`):**
  - `wwsjob 0x31B0` copies the prefetched slot (`0..2`) from LS `0x12D0` -> **`0x12E0`** and launches the job body (`int_enable=1`, `lr=0x3280`).
  - `wwsjob 0x3298` runs *after* the body returns, copying `0x12E0` -> **`0x12F0`** and clearing `0x12E0 = -1`. Thus `0x12F0` is `-1` during every active body publication (`0x10754`), whereas `0x12E0` holds the live active body slot.
  - `wwsjob 0x2560` -> `PUTLLC` retry loop -> `0x3820` (`lr == 0x25E8`) -> `0x25E8`: `0x3820` with `lr == 0x25E8` is reachable *only* after `PUTLLC` commits `1 -> 0` with `ready_val != 0`.
- **Implementation (`GT5P_CHAIN_REC` v2, default OFF, 01.04 only; runtime `42884383`, fresh-apply raw byte identity `5/5 PASS` on `5244db9`):**
  - `src/gt5p_chainrec_core.h` & `src/gt5p_chainrec.cpp`: adds `CtxBodyTable` keyed by `(uintptr_t)spu_context*` (preserving nested IRQ/manager execution and distinct SPU contexts) minting a monotonic 32-bit `tok` at `wwsjob 0x31B0` (`'s'`), cross-checked directly at `b0196FF40 0x10754` (`'P'` via LS `0x12E0` + `0x1440`), closed at `0x3298` (`'e'`), retired at `0x342C` (`'J'`), and linked to post-`PUTLLC` committed `1 -> 0` dependency releases (`'c'` at `0x3820` with `lr == 0x25E8`; `pending_dep_ea` cleared at `0x25E8`).
  - Scoped by default to `W4`+`W5` (`GT5P_CHAIN_REC_WIDS=4,5`, `wid_mask=0x30`, 2 watched lines instead of 7); removes arbitrary guest `list_ea` reads from `on_wws_hd_line`; explicitly zeroes `slot_gen[wid][q]` on `list_ea` change, header `epoch` (`+0x0C`) change, or `>64` cursor jump; unregisters all coherence watches on disarm via `spu_coh_unwatch_line` (`runtime/spu/spu_coherency.c`) so zero hot-path callback work remains after disarm.
  - **Tests (`scripts/test/chainrec.py`):** **PASS** (actual analyzer identity/token/ordering/multi-P/window-edge tests + compiled `src/gt5p_chainrec_core.h` covering `CtxBodyTable`, `WwsQueueTracker` reset/epoch invalidation, overflow drops, real close-during-callback + quiesce timeout, concurrent 4-thread drain). `scripts/test/w4_pub_shadow.py` 12/12 PASS.
  - Corrected v1 report saved beside unchanged raw trace: `scratch/pv/m99-chain2-report-corrected.txt` (`valid=0, INVALID=56,124`, `PREFLIGHT: FAIL`).
- **Live Monza preflight & matched-time unarmed control (`build\gt5.exe` `73E69819...`, `-Settle 20`, `RSX_DRAWPROF=0`, `RSX_REPLAYPROF=0`, `GT5P_PRESENT_PROF=0`, `GT5P_SCENE_STATS=1`):**
  - **`m100-preflight`** (`GT5P_CHAIN_REC=140,0.4`, `wid_mask=0x30`, `scratch/pv/m100-preflight.csv`, report `scratch/pv/m100-preflight-report.txt`):
    - **`PREFLIGHT: PASS`**: `total_P=11,383`, **`valid=11,379`**, `INVALID=0`, `window_edge=4`, `id_mismatch=0`, `order_viol=0`, `dup_tokens=0`, `dropped=0`, `quiesce=0.001 ms`, `105,054` events (`262,316/s`), `W6` natives `41.9M` DMA / `150.9K` gather (`0` bails).
    - `k -> w` matched: `252` (`0` ambiguous, `24` `missing_w` timeouts); `w -> verified 'P'`: **`252 / 252`** (`0` missing, `0` ambiguous).
    - Coalesced same-`park_ea` stall episodes (`252` resolved, `37.22 ms` = `1.86 ms/cyc` QPC WALL across `20` cycles: `12 <=20ms, 8 >20ms`, `med 19.625 ms`, `mean 19.421 ms`): `first_k -> body_start ('s') = 26.27 ms` (`70.6%`, `9` episodes); `max(k0,'s') -> 'w' = 10.95 ms` (`29.4%`); `unmatched = 0`.
    - Active body WALL (`'s' -> 'e'`): `W4` `n=11,746` (`med 0.051 ms`, `p90 0.134 ms`); `W5` `n=1,473` (`med 0.019 ms`, `p90 0.085 ms`).
    - **Committed `1 -> 0` dependency releases (`'c'`, post-`PUTLLC` commit):** `w5 -> w4 dep_ea=0x01AC1080` (`7/7` linked to exact completing `W5` body token) and `w5 -> w4 dep_ea=0x01AC1400` (`6/6` linked to exact completing `W5` body token). Representative verified chain (`cyc=17`, `6.505 ms` wait on `0x41229500`): `W5 body_tok=11193 (job_idx=75, dur=0.026 ms)` -> committed `c(w5->w4, dep=0x01AC1400, rdy=4)` -> `+55 µs` `W4 s(tok=11197, q1, job_idx=4)` -> `P/w(tok=11197, 0x41229500)` -> `e/J(tok=11197, body WALL 0.158 ms)`.
  - **Matched-time unarmed control (`m100-unarmed`, same binary & `-Settle 20`, `GT5P_CHAIN_REC` unset):** `48.1 FPS` (`med 19.0 ms`, late `40.5%`, walk `13.73 ms/f`, `0` W6 bails across `45.1M` DMA / `165.5K` gather) vs `m100-preflight` 20 s window `44.2 FPS` (`med 21.0 ms`, late `61.3%`, walk `14.40 ms/f`; `RaceStart` also differed by `4.7 s`). Observer overhead is therefore NOT claimed to be zero; keep `GT5P_CHAIN_REC` default OFF.
  - **What remains withdrawn / unproven:** `W6 -> W5` producer-output to consumer-input item identity is NOT yet linked (beyond `W5` body -> `dep_ea` -> `W4` body), and no W6 non-DMA/non-gather arithmetic hotspot is proven; no optimization or consumer bypass is implemented.

## 0.3.5 coordinator chain-recorder audit: full-chain result withdrawn (2026-12-01)

- Independently decoded the saved `m99-chain2.csv`: all 56,124 `P` records carry active slot `0xFFFF` and zero `hd_q`/`job_idx`. Every direct P identity differs from the subsequent J. The analyzer had ignored those invalid fields and substituted the next same-thread J within 2 ms, then the latest preceding A. This is not an exact publication-to-job binding. The corrected analyzer excludes invalid P records: valid P=0, full W4 item associations=0; the 4,925 sequence-matched park/PUT observations remain useful independently. Added five focused analyzer-gate checks to `scripts/test/chainrec.py`; the core buffer suite still passes.
- Source check: WWS `0x23A8`/`0x23BC`/`0x2498` advances the row's first halfword in the manager's claim path. Legacy event E is a claim-cursor advance, not observed producer enqueue. All 78,674 W4 E records in this capture originate on W4 itself. Therefore the 50% before-enqueue/release conclusion is withdrawn; it measured time before a candidate consumer claim marker. Labels now distinguish this.
- A/C are inflight progress occupancy wall intervals, not body-exclusive compute or thread CPU. They can include manager/prefetch/DMA and preemption. W6 native DMA/gather eligibility remaining active does not remove the time spent in those native helpers, copies, coherence or dispatch. The proposed non-DMA/non-gather kernel target is not established.
- The d hook reads a dependency word before the real GETLLAR/PUTLLC retry loop. It records an attempt-side sample, not the successful decrement/zero transition. W5/W6 activity within a stall window is co-occurrence until a particular producer output and dependency generation are linked to the awaited W4 item.
- The capture has 59 cycles averaging 25.05 ms (2 at most 20 ms; 57 above), unlike the reported 52.2 FPS over the encompassing 30 s run. This is not a phase-matched observer-cost comparison. Removing FRAMEREC's native fallback confound does not establish zero recorder overhead. Over 500k events in 1.5 s, including watched-line work under the global coherence lock, need explicit qualification.
- Keep both diagnostics default OFF; no optimization/consumer bypass is authorized from this result. Repair and validate the active-job token and queue/dependency semantics first. No new live run, rebuild, PGO or runtime change during coordinator review; raw logs are preserved unchanged. Analyzer re-run and focused tests use self-cleaning temporary outputs.

## 0.3.5 upstream item-level gate isolation (`GT5P_CHAIN_REC`, `perf/v0.3.5-draw-prep`, 2026-12-01; superseded by audit above)

- **Goal:** Identify what prevents an awaited W4 (`b0196FF40`) command publication from being released across `gFKsE / w1 / w6 / w5 / w4` at normal speed with W6 native scene DMA/gather (`0x23340` / `0x1105C`) 100% active (no `GT5P_FRAMEREC` confound). Diagnostic-only; no optimization, consumer bypass, queue change, or PGO retraining.
- **Guest-native WWS protocol (`wwsjob`, `image=1`):** Every WWS workload (`w0..w6`) has a 128-byte Job List header at `hd_ea = s_workloads[wid].data` (`+0x30+4q` = `list_ea[q]`, `+0x40+16q` = `{be16 head, be16 tail, be16 inflight[6]}`). On job completion (`wwsjob 0x342C`), LS `0x1440 + slot*32` holds `{hd_ea|q, ..., job_index, dep_ea[0..3]}`. `wwsjob 0x2560(dep_ea)` atomically decrements `*(be16*)dep_ea` and when `old_cnt == 1 && ready_val != 0`, calls `wwsjob 0x3820(target_wid, ready_val)` (`cellSpursReadyCountStore`).
- **Implementation (`GT5P_CHAIN_REC=<start_s>,<len_s>`, default OFF, 01.04 only; runtime `17a1df6b`, clean `git apply --check` on `5244db9`):**
  - Core & observer: `src/gt5p_chainrec_core.h` (preallocated bounded 32 MiB chunked ring buffer with `seq_cst` `enter`/`leave`/`close_and_quiesce`, and `WwsQueueTracker` assigning monotonic `slot_gen` per `(wid, q, slot & 1023)` on `'E'`, explicit `'B'` on jumps `>64`, `'A'`/`'C'` with `slot_gen`), `src/gt5p_chainrec.cpp`, `include/ps3emu/chainrec.h`, `spu_coh_watch_line` capacity 8 -> 24 (`spu_coherency.c`), guarded `PS3_CHAINREC` in `cellSpurs.c` and `cellGcmSys.c` (independent of `g_ps3_frec`), 3 `void` observer hooks on `wwsjob` (`0x342C`, `0x2560`, `0x3820`) in `config/targets.json`, and `gt5p_chain_w4_pub` at `b0196FF40 0x10754` (via `gt5p_w4_pub_cmd_prep`).
  - **Synthetic unit tests (`scripts/test/chainrec.py`, compiles actual `src/gt5p_chainrec_core.h`):** **PASS** (slot reuse/ABA `slot_gen`, multi-enqueue & `>64` burst `'B'`, window-edge `gen=0`, simultaneous multi-SPU `A`/`C`, overflow drop accounting, out-of-order QPC, real close-during-callback + quiesce timeout with a worker held inside `enter()`, concurrent 4-thread drain). `scripts/test/w4_pub_shadow.py` also 12/12 PASS.
  - **Analyzer:** `scripts/diag/chainrec.py <csv> [--chains N]` (reproducible command below).
- **Live Monza captures (`build\gt5.exe` `74BA20E4...`, includes `32b4079`; `RSX_DRAWPROF=0`, `RSX_REPLAYPROF=0`, `GT5P_PRESENT_PROF=0`, `GT5P_FRAMEREC`/`GT5P_W4_PUB_SHADOW` OFF, `GT5P_SCENE_STATS=1`):**
  - **Unconfounded W6 natives confirmed:** `m99-chain` (`130,1.5`, starting-grid burst, 41 cycles, 392,371 events, 0 dropped, quiesce `0.001 ms`): `40.9M` DMA hits (`0` bails), `148.9K` gather hits (`0` bails). `m99-chain2` (`140,1.5`, steady-state race: 30.1 s window `52.2 FPS`, med `17.5 ms`, late `25.3%`; 1.5 s capture `59` cycles, `507,539` events, `0` dropped, quiesce `0.000 ms`, proc CPU `10,937.5 ms`): `57.7M` DMA hits (`0` bails), `217.6K` gather hits (`0` bails).
  - **Exact causal bindings (`m99-chain2.csv`, `.venv\Scripts\python scripts/diag/chainrec.py scratch/pv/m99-chain2.csv --chains 3`):**
    - `k -> w` by exact `park_seq`: `4,925` matched, `0` ambiguous (`233` `missing_w` = `1–2 ms` `WaitForSingleObject` timeouts on the same unreleased `park_ea` that re-parked as `seq+1`).
    - `P -> same-tid J`: `56,124 / 56,124` (100.0%). `w -> P -> J -> A -> E`: **`4,925 / 4,925`** (`0` missing, `0` ambiguous, `0` window-edge).
  - **Coalesced same-`park_ea` stall episodes (`4,925` resolved, `103` multi-park/timeout, total `356.18 ms` = `6.04 ms/cyc` QPC WALL):**
    - **`first_k -> E` (awaited W4 item NOT YET ENQUEUED/RELEASED):** **`178.03 ms` (`50.0%`, `3.02 ms/cyc`)** concentrated in **just `44` episodes** (all `W4 slot=4`, peaking at **`10.1–13.4 ms`** on late cycles!).
    - **`max(k0,E) -> A` (queued waiting for W4 lane):** `2.31 ms` (`0.6%`, `0.04 ms/cyc`).
    - **`max(k0,A) -> w` (W4 executing acquired item):** `175.83 ms` (`49.4%`, `2.98 ms/cyc`, med `0.024 ms`).
    - Walker `'w' -> 'I'` OS wake latency: `47.42 ms` (`0.80 ms/cyc`, med `0.008 ms`). Non-park `GET==PUT` idle: `92.26 ms` (`1.56 ms/cyc`, `86` sleeps).
  - **Exact upstream gate on top 3 late-cycle stalls (`m99-chain2.csv`):**
    - `cyc=42` (`33.21 ms`, `total_wait=13.408 ms`, `ea=0x41AF1A80`, 11 parks): `pre-E = 13.244 ms` -> `E/A(w4,q0,slot=4)` -> `P/w (+0.163 ms)`. During `13.244 ms`: `W6` `l->L = 13.24 ms (100.0%, 1 lane)`, **`W6 A->C job exec = 13.23 ms (99.9%, 28 jobs; top4: 2.02, 1.91, 1.80, 1.72 ms)`**; `W5` `25.0%` (48 tiny jobs across 42 dispatches); `W1` `24.8%`; `W4` `0.1%`.
    - `cyc=46` (`33.91 ms`, `total_wait=10.611 ms`, `ea=0x41AF2400`, 7 parks): `pre-E = 10.431 ms`; `W6` **`10.43 ms (100.0%, 1 lane; A->C = 10.43 ms, 16 jobs; top4: 1.92, 1.91, 1.59, 1.52 ms)`** drips 48 jobs to `W5` (`34.5%`, 38 dispatches); final `W5` job triggers **`d(w5->w4) dep=0x01AC1080 1->0 rdy=4`** at `+16.340 ms` -> `W4` acquires `slot=4` `+41 µs` later -> publishes `0x41AF2400` `+180 µs` later.
    - `cyc=52` (`35.00 ms`, `total_wait=10.139 ms`, `ea=0x41B7F180`, 7 parks): `pre-E = 9.952 ms`; `W6` **`9.95 ms (100.0%, 1 lane; A->C = 9.95 ms, 19 jobs; top4: 1.80, 1.65, 1.34, 1.32 ms)`** drips 48 jobs to `W5` (`37.6%`, 33 dispatches); final `W5` job triggers **`d(w5->w4) dep=0x01AC1080 1->0 rdy=4`** at `+19.749 ms` -> `W4` acquires `slot=4` `+34 µs` later -> publishes `+187 µs` later.
  - **Ranked #1 concrete optimization target:** Non-DMA/non-gather hot SPU compute inside **`W6` (`b0173BF00`)** on those `1.3–2.0 ms` single-lane jobs. `W6` is 100% single-lane saturated while `W5` is 62–75% idle, `W4` is 99.8–99.9% idle behind `dep=0x01AC1080`, and the RSX walker is stalled for `10–13.4 ms`.

## 0.3.5 coordinator diagnostic audit and upstream direction (2026-12-01)

- Keep `GT5P_W4_PUB_SHADOW` default OFF and park the owned-buffer consumer experiment. The live diagnostic supplies useful candidate byte agreement, not a safe freshness/generation contract for skipping renderer reads or comparisons.
- Withdraw the approximately 97% W4 publication-byte coverage claim: compared bytes include repeated reads, cache-hit bytes are unobserved, and no union of distinct publication ranges was measured. Unique candidate draws are not all W4 draws. The index callback re-reads guest bytes after decode; the vertex callback compares the actual WB mirror copy. The command match also re-reads guest bytes, not a retained FIFO-consumption snapshot. Live callback pass IDs are currently zero.
- `framerec.py --w4-decomp` selects the latest preceding positive ready event by timestamp. It does not have a dispatch-consumed release token. Source counts and before-release proportions are therefore heuristic candidate associations; zero reported ambiguity does not prove causal uniqueness. Updated analyzer output labels this explicitly. Upstream item-level release/completion identity is the next investigation.
- Small diagnostic fixes made during review: a covering in-progress command replacement prevents an older completed candidate from being called unique; exclusive address end at 4 GiB uses 64-bit arithmetic; command re-reads check committed/readable regions and handle an access fault; quiescence timeout skips the non-atomic detailed report and retains the arena. The 12-case actual-core suite PASS includes two new generation/address regressions. The actual Windows observer translation unit compiles successfully. The concurrency harness joins all workers before disarming, so it is not a test of production close-during-callback or timeout behavior.
- No game runs, full build, PGO training or runtime changes for this review. Existing `244546A4...` and live observations predate these source corrections. Temporary compiler outputs self-cleaned.

## 0.3.5 coordinator publication-boundary review (2026-12-01)

- Approved a bounded, default-off publication-snapshot diagnostic, initially 01.04. It preserves every guest write and command; no consumer bypass or arithmetic rewrite is approved. Revised Section 3 of [the contract](v035-scene-producer-contract.md) specifies invocation-linked split transfers, explicit ambiguous/unobserved coverage, actual consumer byte comparisons and a bounded CPU arena with quiescence instead of GPU-fence retirement.
- Corrected hook identity: `0x1040C` is the return continuation after the geometry allocator/PUT helper, not its issue entry. Capture final post-fixup bytes and destination at the real transfer boundary.
- Equal snapshots demonstrate observed byte agreement, not sole writership, global immutability or absence of other readers. Repeated reads need not be separate passes. Associated pre-release/in-flight wait intervals are not counterfactual speedup ceilings; the upstream item-level dependency remains unknown. Save the decomposition calculation with unmatched/ambiguous counts for reproducibility.
- The measured `37A03222...` engine predates `933dfa9`; verify the conservative small-CPU startup policy at the next ordinary relink. No new game runs or builds were performed for this review.

## 0.3.5 `GT5P_W4_PUB_SHADOW` diagnostic observer & `933dfa9` relink verification (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Reproducible W4 stall decomposition (`scripts/diag/framerec.py --w4-decomp`):**
  - Command: `.venv\Scripts\python scripts/diag/framerec.py scratch/pv/m97-frec-race.csv scratch/pv/m97-frec-race.err --w4-decomp`
  - Counts: `matched=2626`, `unmatched:uncovered=11`, `ambiguous=0`; unique W4 pass release sources `r:SPU w5=169, r:SPU w6=9, K:gFKsE=1` (workload-level release edges, not per-item job IDs; armed `w6` PUT fallback remains an unquantified observer effect).
- **Implementation (`GT5P_W4_PUB_SHADOW=<start_s>,<len_s>`, default OFF, 01.04 only; runtime `5f27d1d9`, patch SHA-256 `3A04022F0088FBA95AF27642CD4F380FB22FC6EEA48AADEEEA9C7A8BA4249768`, clean `git apply --check` on `5244db9`):**
  - Core & hooks: `src/gt5p_w4_pub_shadow_core.h`, `src/gt5p_w4_pub_shadow.cpp`, `include/ps3emu/w4_pub_shadow.h`, 6 guarded hot-path hooks in `rsx_d3d12_backend.c` (zero WC upload readback; compares WB `s_vraw_mirror` and WB index bytes), 8 `void` observer hooks on `b0196FF40` (`0x4128`, `0x4170`, `0x41A0`, `0x4330`, `0x1036C`, `0x10754`, `0x10764`, `0x1078C`) in `config/targets.json`.
  - Preserves 100% of guest writes, RSX commands, barriers, labels, IRQ semantics, and renderer defaults. CPU-only preallocated append-only arena (`104 MiB` default `<= 128 MiB` hard cap; `99.69 MiB` payload + `4.31 MiB` metadata), zero recycling during window, bounded 2 s CPU quiesce before reporting/freeing.
  - **Synthetic unit tests (`scripts/test/w4_pub_shadow.py`, compiles actual `gt5p_w4_pub_shadow_core.h`):** **PASS** (10/10 cases: basic+repeated reads, split `>16 KiB` 3-chunk stitching, pre-`1036C` spill adoption, reused cmd-slot ABA disambiguation, overlapping identical-generation ambiguity, post-publish mutation mismatch, partial/incomplete span + cache-hit unobserved + unsupported draw, abort/nested/image-change/wrapping extents, arena exhaustion, 4-producer+1-walker concurrent quiesce).
- **Relinked `build\gt5.exe` (`244546A4E94DE307B6E5905CCE4B861653CA0243AA11821E410C614BDB717CD8`, no PGO retraining):**
  - **`933dfa9` startup policy verified live:** `GT5P_CPU_MASK=55` default -> `RSX_IX_FAST=0`, `RSX_VCB_WB=0`; `GT5P_CPU_MASK=55` with explicit `RSX_IX_FAST=1 RSX_VCB_WB=1` -> `1` and `1`.
- **Live diagnostic observations (`build\gt5.exe` `244546A4...`, `104 MiB` total cap):**

| Run / Window | Peak Mem (Drops) | Invocations (`pub`/`tot`, split16k) | Walker Draws (`unique`/`seen`, `amb`/`race`/`unm`/`unsup`) | Index Cmp (`eq` / `mis` / `inc`) | Vertex Cmp (`eq` / `mis` / `inc` / `cache_unobs`) | Repeated Reads (`same` / `later`) | Observer Cost (`spu` / `walker`, `quiesce`) |
|---|---|---|---|---|---|---|---|
| **Monza** (`m98-monza-shadow`, `132,0.5`, `500.2 ms`) | `84.93/99.69 MiB` + `4.31 MiB` (`0/0/0`) | `13,780 / 13,780` (`1,119` split, `83.54 MiB` geom) | `12,902 / 64,021` (`12,111` invs; `0`/`6`/`46,619`/`4,494`) | **`12,909`** (`8.24 MiB`) / **`0`** / `0` | **`12,649`** (`65.68 MiB`) / **`0`** / `0` / `795` (`7.15 MiB`) | `12,309` / `1,138` | `18.21 ms` / `16.88 ms` (`0.000 ms`, `busy=0`) |
| **HSR race** (`m98-hsr-shadow`, `92,0.35`, `351.3 ms`, `RSX_CMD_CHECK=1`) | `25.83/99.69 MiB` + `4.31 MiB` (`0/0/0`) | `4,832 / 4,832` (`522` split, `25.36 MiB` geom) | `4,506 / 36,601` (`4,237` invs; `3`/`0`/`27,553`/`4,539`) | **`4,506`** (`2.55 MiB`) / **`0`** / `0` | **`4,432`** (`19.73 MiB`) / **`0`** / `0` / `199` (`1.78 MiB`) | `4,348` / `386` | `6.11 ms` / `6.64 ms` (`0.000 ms`, `busy=0`) |

  - **HSR functional control:** `59.8 FPS` (`1.2%` late), `0` `CMD_CHECK`, `0` `PSO FAIL`, clean real GPU BMP (`m98-hsr-shadow-bmp\frame_001.bmp`). Earlier `58,0.5` window also exercised live arena exhaustion cleanly (`99.69/99.69 MiB`, `11,058` arena drops, `0` mismatches on `6,276` published invs, `0.000 ms` quiesce).
  - **Reviewed interpretation:** No mismatches were reported across `96.20 MiB` of index+vertex comparison bytes in these windows. These are candidate associations; the index source is re-read after decode, while vertex copies are observed in WB mirror bytes. Repeated comparison bytes and unobserved cache hits do not establish unique publication-byte coverage. This does NOT prove freshness, sole writership, absence of change-and-restore writes, global immutability, or absence of non-renderer readers, and does NOT authorize a consumer bypass or skipping guest writes/command encoding.

## 0.3.5 low-core follow-up & native producer architectural contract (`perf/v0.3.5-draw-prep`, 2026-12-01)

- **Output A — 4c/4t (`GT5P_CPU_MASK=55`) follow-up on existing consolidated source-fit PGO binary (`build_pgo_use\gt5.exe` `37A03222...`, `0` `[drawprof]`/`[replayprof]`/`[present-prof]`):**
  - **Per-thread audit of `m96-55-0a/1a`:** `present` (`9.57 -> 9.31 ms/f`) and `present-replay` (`11.04 -> 10.84 ms/f`) both decreased in `1a`, while the top 4 `spurs-lane` threads increased (`40.19 s -> 48.25 s`, `47.96 -> 71.38 ms/f`) and an unnamed PPU/driver thread increased (`7.67 -> 10.00 s`) under 4-core saturation (`3.79` vs `3.84` cores).
  - **Reverse-order ON/OFF attempt 1 (`m97-55-1b`/`0b`):** `m97-55-1b` (ON) stalled at the opening movie (`MusicDecode` not reached, `ib 0 raw 0 KiB`, prior to any indexed draw); `m97-55-0b` (OFF) completed (`24.3 FPS`, `733` frames, `walk 16.33/10.16 ms/f`, `present 10.02 ms/f`, exact proc `155.46 ms/f`, `pipelines 1592->2876`), with `frame_000.bmp` landing before the race HUD appeared.
  - **Calibrated reverse-order ON/OFF pair with sparse 2-BMP HUD-clock capture (`m97-55-1c` ON then `m97-55-0c` OFF, `CELLMARK_DUMP=2 MINDRAWS=1800 SKIP=380 EVERY=300`):**

| Run | Mode | Frames | FPS | Med / p99 / Max | Late % | Walk wall/CPU | `present` ms/f | `replay` ms/f | Exact Proc CPU/f | HUD Clock (`guest / host`) | Pipelines |
|---|---|---:|---:|---|---:|---:|---:|---:|---:|---|---|
| `m97-55-1c` | 4c/4t ON | 786 | 26.10 | 32.2 / 104.9 / 172.0 | 83.6 | 14.03 / 9.45 | 9.42 | 10.79 | 145.93 (`114.70s`) | `0:01.716 -> 0:12.583` (`10.867 / 15.485 s` = **`0.7018x`**) | `1538 -> 2882` |
| `m97-55-0c` | 4c/4t OFF | 846 | 28.10 | 29.9 / 112.9 / 210.5 | 81.8 | 15.38 / 12.55 | 10.64 | 10.34 | 133.81 (`113.20s`) | `0:04.183 -> 0:14.250` (`10.067 / 13.725 s` = **`0.7335x`**) | `1948 -> 3118` |

  - **Disposition (STOPPED):** Both matched 4c/4t pairs were adverse on FPS and process CPU/frame despite lower renderer CPU/frame. Only the m97 pair measured the HUD clock (`0.7335x` OFF vs `0.7018x` ON); m96 has no paired clock measurement. Workload/cache growth and phase differences remain confounders, so causality is unresolved. Following coordinator review, startup defaults both new renderer switches OFF for GT5 process masks with at most four logical CPUs; explicit overrides remain effective. This conservative policy does not establish which feature caused the adverse result or cure the pre-existing low-core slowdown. Existing measured binaries predate the policy; rebuild before validating it.
- **Output B — Arming-guard audit, refreshed Monza dependency capture, and architectural contract ([docs/v035-scene-producer-contract.md](v035-scene-producer-contract.md)):**
  - **Arming audit (`scratch/runtime/runtime/spu/spu_channels.c`):** `g_ps3_geotrace` bails both `0x23340` and `0x1105C`; `g_ps3_frec` (`GT5P_FRAMEREC`) keeps GETs (~97.5% of `0x23340`) and all `0x1105C` gathers native while intentionally bailing only `0x23340` PUTs (~2.5%) for covering-PUT attribution (`w`/`x`); `PS3_TIMELINE` perturbs nothing.
  - **Refreshed Monza race capture (`m97-frec-race`, `GT5P_FRAMEREC=132,4`, `195` race cycles, `49.1 cycles/s`, `0` dropped; unarmed 15 s control `m97-tl-ctrl`: `48.0 FPS`, `walk 13.42 / cpu 13.07`; `[scene-native] dma: 41.94M hits / 216,876 PUT bails only during 4s window; gather: 154,700 hits / 0 bails`):**
    - Cycle `20.35 ms` (`23.50` late vs `17.17` others): `walker busy 12.98 ms`, **`walker idle waits at IO >= 16 MB = 4.66 ms` (`6.69` late vs `2.61` others — `+4.08 ms` late-frame driver)**, main ring wait `1.13 ms`, GPU fence `0.64 ms`, `replay 13.85 ms` (overlapped; wait `0.08 ms`).
    - Covering-PUT stall attribution (`framerec.py`): **`w4 img51` (`b0196FF40`) `pc 0x04170` covers `2,660 / 2,672` (`99.6%`, `4.63 ms/cycle`)** of all `IO >= 16 MB` walker stalls, with **`36.50 ms/cycle` summed lane-run wall intervals** (`2.01` passes, `12,557` GETs / `4,541 KiB`, `2,229` PUTs / `3,337 KiB`). **`w6` (`b0173BF00`) covers `0` stall episodes (`0.00 ms/cycle`)**, with `18.29 ms/cycle` summed lane-run wall intervals (`6.87` passes). These are not thread CPU measurements or evidence excluding upstream W6 dependency.
  - **Causal decomposition & concrete `func_0001036C` publication-boundary contract ([docs/v035-scene-producer-contract.md](v035-scene-producer-contract.md)):**
    - Sequence-linked trace of `m97-frec-race.csv` (`195` cycles) decomposed the `4.60 ms/cycle` W4-covered walker wait into **`3.61 ms/cycle` (`78.5%`) pre-release** (`5.54 ms` late vs `1.66 ms` normal — **`+3.88 ms/c` = `95.8%`** of the late-frame spike occurs BEFORE W4 is released!), `0.02 ms` dispatch, **`0.72 ms/cycle` in-flight W4 exec** (`0.78` late vs `0.67` normal), and `0.24 ms` wake.
    - Covered W4 passes (`179`) are released by **`w5` (`169`)**, `w6` (`9`), and `gFKsE` (`1`); `w5` is released `94.3%` (`12,477/13,227`) by **`w6` (`spu-async`)**, fed by `gFKsE` (`12,670` `K` stores) and `w1`. Exact split of the pre-release gap between `gFKsE`, `w1`, `w6` (armed PUT-bail perturbed), and `w5` remains unknown without per-item job IDs.
    - Disassembly of `b0196FF40` `func_0001036C` (`0x1036C..0x107D0`, sole caller `0x7608`, PUT helper `0x40A0 -> 0x4128/0x4170`) established exact descriptor offsets (`job_desc +0x10..+0x28`, `w4_ctx +0x80..+0x480`), Write 1 (geometry PUT) -> Write 2 (optional semaphore) -> `MFC_BARRIER_CMD (0xC0)` -> Write 3 (`64..176 B` RSX command block `0x1710`/`0x08E4`/`0x1680+4*i`/`0x181C`/`0x1820`/`0x1808`/`0x1824` overwriting park-jump at `cmd_slot_ea`) / Abort (`4 B` `NOP`), linked to `cellGcmSys.c` + `rsx_d3d12_backend.c`.
    - **Reviewed direction:** Do **not** pursue a broad W4 arithmetic rewrite. Implement the diagnostic in the contract's revised Section 3 to measure generation-matched byte agreement and supported consumer coverage. It cannot prove absence of mutation or all readers. No consumer bypass is approved.

## 0.3.5 draw-prep: `RSX_IX_FAST` + `RSX_VCB_WB` consolidated defaults & `RSX_VRAW_DIRECT` (rejected) (`perf/v0.3.5-draw-prep`, 2026-11-30)

- **Default disposition:** Both `RSX_IX_FAST` (`RSX_IX_FAST=0` rollback) and `RSX_VCB_WB` (`RSX_VCB_WB=0` rollback) are **default ON**, with ordinary ring reuse kept (`RSX_VTXGPU_REUSE=1`). Temporary `RSX_VCB_PROF` timers/state/reporting removed from the production hot path; `RSX_VRAW_DIRECT` rejected and dropped. Shared runtime (`libs/video/rsx_ix_fast.h`, `libs/video/rsx_d3d12_backend.c`, runtime `9bd1b201`, tracked `patches/ps3recomp-5244db9-local.patch` SHA-256 `E8D0C8D2B1F5F77D070280BE64829B34CFE12A1FB99AE6636B31486F457DA422`, `0` raw byte mismatches on fresh `5244db9`).
- **Consolidated source-fit PGO & combined same-exe confirmation (`build_pgo_use\gt5.exe` `37A03222...`, 6-run PGO `9B0A3BEF...` covering 5 routes with retained defaults + Monza OFF-control, `0` stale hashes / `21` no record, paired DXC; prior IX-only baseline `54D07CA1...` preserved in `scratch\pgo\archive\gt5-54d07ca1.exe`):**
  - Genuine uninstrumented same-exe A/B (`BOTH OFF`: `RSX_IX_FAST=0 RSX_VCB_WB=0` vs `BOTH ON`: defaults, `RSX_VTXGPU_REUSE=1`, `0` `[drawprof]`/`[replayprof]`/`[present-prof]`, exact `process_cpu_seconds / frames` from `.cpu.json`):

| Run | Route / Mode | Frames | FPS | Med / p99 / Max | Late % | Walk wall/CPU | `present` ms/f | `replay` ms/f | Exact Proc CPU/f | Peak raw KiB / draws |
|---|---|---:|---:|---|---:|---:|---:|---:|---:|---:|
| `m96-comb-0a` | Monza OFF | 1537 | 50.90 | 17.6 / 41.0 / 126.0 | 27.5 | 12.03 / 11.70 | 11.81 | 11.93 | 131.09 (`201.48s`) | 12,835 / 2,902 |
| `m96-comb-1a` | Monza ON | 1571 | 52.10 | 17.5 / 34.5 / 54.9 | 25.2 | 11.29 / 10.96 | 11.04 | 11.94 | 126.37 (`198.53s`) | 12,793 / 2,889 |
| `m96-comb-1b` | Monza ON | 1576 | 52.20 | 17.4 / 34.8 / 53.7 | 25.1 | 11.21 / 10.90 | 11.15 | 11.46 | 129.29 (`203.77s`) | 13,349 / 2,895 |
| `m96-comb-0b` | Monza OFF | 1573 | 52.10 | 17.5 / 34.6 / 52.9 | 26.0 | 12.09 / 11.96 | 12.09 | 11.46 | 126.38 (`198.80s`) | 12,771 / 2,899 |
| **Monza Mean** | **OFF -> ON** | — | **51.50 -> 52.15** | — | **26.75 -> 25.15** | **12.06/11.83 -> 11.25/10.93** | **11.95 -> 11.10** | **11.70 -> 11.70** | **128.74 -> 127.83** | — |
| `m96-hsr-0a` | HSR OFF | 1799 | 59.70 | 16.6 / 19.8 / 26.2 | 0.8 | 7.81 / 7.34 | 7.41 | 7.42 | 94.57 (`170.13s`) | 8,420 / 1,714 |
| `m96-hsr-1a` | HSR ON | 1806 | 59.80 | 16.6 / 19.7 / 24.2 | 0.7 | **7.03 / 6.61** | **6.77** | 7.62 | 95.61 (`172.67s`) | 15,678 / 1,699 |
| `m96-55-0a` | 4c/4t OFF (expl.) | 838 | 27.80 | 31.0 / 103.2 / 141.4 | 78.6 | 14.62 / 10.23 | 9.57 | 11.04 | 136.28 (`114.20s`) | 12,860 / 2,899 |
| `m96-55-1a` | 4c/4t ON (expl.) | 676 | 22.40 | 37.6 / 129.9 / 225.4 | 88.4 | 15.14 / 9.56 | 9.31 | 10.84 | 171.00 (`115.59s`) | 12,823 / 2,902 |

  - **Monza (2/2 pairs):** combined walk CPU `-0.90 ms/f` (`-7.6%`), walk wall `-0.81 ms/f` (`-6.7%`), `present` thread CPU `-0.85 ms/f` (`-7.1%`, `-1.13 s` over 30 s), FPS `51.50 -> 52.15` (2/2 pairs), late `26.75% -> 25.15%` (2/2 pairs); exact process CPU/f split 1/2 (`128.74 -> 127.83 ms/f`).
  - **Capped HSR 60 FPS (1 pair):** walk CPU `-0.73 ms/f` (`-9.9%`), `present` CPU `-0.64 ms/f` (`-8.6%`, `-1.09 s` over 30 s); exact process CPU/f `+1.04 ms/f` (`94.57 -> 95.61`) from non-renderer threads (1-pair control).
  - **Exploratory 4c/4t (`GT5P_CPU_MASK=55`, 1 pair):** walk CPU `-0.67 ms/f` (`10.23 -> 9.56`) and `present` `-0.26 ms/f`, but FPS fell (`27.8 -> 22.4`, `RaceStart +100.1 s` vs `98.1 s`), pacing worsened and process CPU/frame rose. This is an unresolved possible low-core regression, not established noise. Guest-clock parity was not measured in this pair; renderer CPU savings alone do not establish smaller-CPU benefit.
  - **Interpretation:** walker CPU and `present` thread CPU describe overlapping work and must not be added. Renderer CPU savings are consistent in this short sample, but whole-process CPU savings are not established (the second Monza pair and the HSR pair increased CPU/frame). These are same-executable feature comparisons, not an end-to-end delta against published 0.3.4. Flat replay time or a small FPS change does not by itself identify the current critical dependency.
- **Both-target visual & functional smokes (retained defaults, `RSX_CMD_CHECK=1`, real GPU backbuffer `CELLMARK_DUMP`):**
  - **01.04 (`build_pgo_use\gt5.exe` `37A03222...`):** `m96-vis-104` (Monza menu `frame_001.bmp`) & `m96-vis-104-race` (HSR 3D race `frame_018.bmp`): `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`, clean 3D rendering, mirror, cars, driving line, and HUD.
  - **02.11 (`D:\pt5-staging\v035-211\gt5_211.exe` `0E507061...`, clean non-PGO engine build from `ecbc262`):** `m96-vis-211` (HSR 3D race `frame_015.bmp`, `RaceStart +47.6 s`, `43.9 FPS` with `RSX_CMD_CHECK=1` + 16 BMP dumps): `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`, clean 3D rendering, gantry, mirror, cars, and HUD.
- **Expanded unit harness (`scripts/test/rsx_vcb_wb.py`, compiled with `-msse4.1 -ffp-contract=off -fno-strict-aliasing`):** **PASS** across 12 draws (adds null `dr`, absent `b1` mapping, partial-range `c_lo=8..16` fallback, and ultrawide narrow 2D draw; stubs unrelated fragment-constant/remap helpers and verifies CPU upload prep only, not full GPU/replay parity). `scripts/test/rsx_ix_fast.py`: **PASS**.
- **What it does:** Fuses SSE4.1 BE `u16`/`u32` decode + `bias` + unsigned `min`/`max` in `upload_tris_vp_indexed` (and inline strip/fan `min`/`max` in `upload_strip_vp_indexed`), eliminating `vgpu_finish_impl()`'s min/max rescan and dead FNV hash loop; defers `vb` subtraction (`s_ix_sub`, preserving in-place subtract under `vgpu_check_on()`) into 128-bit SSE4.1 write-combined stores in `ix_write_range()`, eliminating merge-carry `memmove` (and preserving `s_ix_n = n` on fast merge).
- **Correctness:** `scripts/test/rsx_ix_fast.py` extracts and compiles the **actual production upload/finish/write routines** from `rsx_d3d12_backend.c` (`ix_begin_body`, `ix_vertex`, `vgpu_finish_impl`, `ix_end_body`, `ix_write_range`, `ix_write`, `ix_src`, `ix_read`, `upload_tris_vp_indexed`, `upload_strip_vp_indexed`) with `-msse4.1`: **PASS** (8-stage mixed sequence, `839` final GPU indices + post-sequence state bit-exact between `RSX_IX_FAST=0/1` + `160` SIMD edge cases). Coverage note: `commit_draw` is hand-copied and omits `FR->ix_slot_*` metadata/merge eligibility, and `RunSnap` checks final state after the last upload. Live `RSX_CMD_CHECK=1` (`m90-ix-chk`): `0` reports, `0` `PSO FAIL`.
- **Genuine uninstrumented 2-pair Monza A/B (`build_pgo_use\gt5.exe` `54D07CA1...`, 6-run PGO `EC768538...` covering all 5 routes `=0` + Monza `=1`, `0` stale hashes, paired DXC, via fixed `gt5boot.ps1` `639589e` with explicit `RSX_DRAWPROF=0 RSX_REPLAYPROF=0 GT5P_PRESENT_PROF=0`, verified `0` `[drawprof]` / `0` `[replayprof]` / `0` `[present-prof]` in every `.err`):**

| Run | `RSX_IX_FAST` | `dp/rp/pp` | FPS | Med ms | p99 ms | Max ms | Late % | Walk wall | Walk CPU | `present` % | `replay` % | Proc cores | Proc ms/f |
|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `m93-uninst-0a` | 0 | 0/0/0 | 50.80 | 18.0 | 34.9 | 54.2 | 30.4 | 12.51 | 12.16 | 63.28 | 58.21 | 6.70 | 131.89 |
| `m93-uninst-1a` | 1 | 0/0/0 | 51.20 | 17.7 | 34.6 | 54.7 | 29.6 | 12.24 | 11.90 | 61.76 | 57.77 | 6.65 | 129.88 |
| `m93-uninst-1b` | 1 | 0/0/0 | 51.00 | 17.8 | 34.6 | 50.2 | 29.5 | 12.30 | 12.05 | 62.34 | 59.81 | 6.66 | 130.59 |
| `m93-uninst-0b` | 0 | 0/0/0 | 49.50 | 18.4 | 34.7 | 52.5 | 37.3 | 13.23 | 12.77 | 65.27 | 60.92 | 6.74 | 136.16 |
| **Mean OFF** | **0** | **0/0/0** | **50.15** | **18.20** | **34.80** | **53.35** | **33.85** | **12.87** | **12.46** | **64.28** | **59.57** | **6.72** | **134.03** |
| **Mean ON** | **1** | **0/0/0** | **51.10** | **17.75** | **34.60** | **52.45** | **29.55** | **12.27** | **11.98** | **62.05** | **58.79** | **6.66** | **130.24** |

  - **2 of 2 pairs** improved FPS, walker CPU and process CPU/frame. Reported means: FPS `+0.95` (`+1.9%`), walk wall `-0.60 ms/f`, walk CPU `-0.48 ms/f` (`-3.9%`), `present` CPU `-2.23 pp`, process cores `6.72 -> 6.66`, whole-process CPU/f `134.03 -> 130.24 ms/f` (`-3.79 ms/f`, `-2.8%`), median `-0.45 ms`, p99 `-0.20 ms`, late `-4.30 pp`. This is a small two-pair sample, not a precise release uplift; the slower second OFF run increases the mean benefit. Maximum frame time increased slightly in pair A (`54.2 -> 54.7 ms`), so not every metric improved in each pair. CPU/frame above uses reported cores/FPS; direct thread-time totals divided by the recorded frame count give approximately `133.77 -> 130.11 ms/frame` (`-2.7%`).
- **Presence-flag audit of earlier runs on this branch (before `gt5boot.ps1` fix `639589e`):** `dp_on`, `rp_on`, and `GT5P_PRESENT_PROF` check `getenv` presence, so passing `=0` enabled all three (`[drawprof]`, `[replayprof]`, `[present-prof]`). Saved `.err` logs confirm **all** of `m90-ix-*` (9 runs), `m91-hsr-*` (4 runs), `m91-55-*` (4 runs), and `m92-pgo-*` (6 runs) were **symmetrically instrumented**, not uninstrumented:
  - **Instrumented source-fit PGO 3-pair Monza (`m92-pgo-*`, `54D07CA1...`, `15–16` `[drawprof]` / `31` `[replayprof]` / `31` `[present-prof]` per `.err`):** OFF `50.7/51.2/51.4` (mean `51.10 FPS`, walk CPU `12.34 ms/f`, proc `129.22 ms/f`) vs ON `51.2/51.3/51.5` (mean `51.33 FPS`, walk CPU `12.12 ms/f`, proc `130.59 ms/f`; 3/3 pairs better on FPS/walk/fifo, proc CPU/f `+1.37 ms/f` unexplained under instrumentation).
  - **Instrumented non-PGO (`build/gt5.exe` `7D76F3C8...`, warm DXC):**
    - `RSX_DRAWPROF=1` Monza (`m90-ix-dp0/dp1`): `vgpu_finish` `2.31 -> 1.89 ms/f` (`-0.42`), `draw_indexed` `8.37 -> 7.80 ms/f` (`-0.57`).
    - Capped HSR 60 FPS (2 pairs `m91-hsr-0a/1a/1b/0b`, 40 s): `present` `49.72% -> 48.52%`, walk CPU `8.45 -> 8.16 ms/f` (`-0.29 ms/f`, `-3.4%`), late `2.80% -> 2.30%`.
    - 4c/4t Monza (`GT5P_CPU_MASK=55`, 2 pairs `m91-55-0a/1a/1b/0b`, 30 s): `19.25 -> 22.20 FPS`, walk CPU `13.72 -> 12.50 ms/f` (`-1.22 ms/f`, `-8.9%`).
    - Non-PGO Monza (3 pairs `m90-ix-0a/b/c` vs `1a/b/c`): `47.30` vs `44.97 FPS` (`1a`/`1c` dipped to `43.5 FPS` with identical PSO counts/DXC and no concrete error cause — **unresolved** in that instrumented non-PGO build, did **not** reproduce on the source-fit PGO build).
- **`RSX_VCB_WB` write-only constant-buffer upload prep (OFF by default, `=1` opt-in, pending coordinator review):**
  - **Root cause & disassembly proof:** Both `s_d3d.vp_cb_mapped` (`b0`) and `s_d3d.vp_fpcb_mapped` (`b1`) are `D3D12_HEAP_TYPE_UPLOAD` (Write-Combined). Disassembly of `vp_record_cb` in `build_pgo_use` confirmed uncached WC loads on every draw (`cvttss2si (%r15), %rax` reading back `expansion[0]` from `vp_fpcb_mapped`) and on every VCB miss (`movss (%r12)` + 4x `movups 0x00..0x30(%r12)` reading back `c[0..15]` from `vp_cb_mapped`), plus WC read-modify-writes on `vpx[4..5]` (jitter) and `mvt[0..11]` (MV unjitter).
  - **Design & verification:** Prepares `b1` metadata (`ts_l`, `fog_l`, `exp_l`, `hi_l`, `mvt_l`) and `b0` `vpx_l` in WB stack locals and classifies garbage projection from CPU `st->vertex_constants[0]` on the normal full-bank path (`c_lo == 0 && c_hi >= 4`, retaining exact old path for `RSX_VCB_RANGE` partial copies and `RSX_VCB_DBG`/`VP_MVP`/`RSX_DBG_CB`), then writes sequentially to WC. `scripts/test/rsx_vcb_wb.py` compiles actual production `vp_record_cb`: **PASS** (bit-exact `vp_cb_mapped` + `vp_fpcb_mapped` + returned slots across 8 draws: `-0.0f`/NaN/`1e30`/zero fallback, `c03=0/1`, VCB reuse, parity/gen flip, jitter, MV unjitter, `shader_window`).
  - **Narrow attribution (`RSX_VCB_PROF=1`, Monza 15 s, `m95-vprof-0/1`, `0` broad profilers, `build\gt5.exe` `09087C0D...` with `1` PGO hash mismatch in `vp_record_cb`):**
    - `b0_vpx_fb`: `0.821–0.968` (mean `0.882`) -> **`0.082–0.101` (mean `0.092 ms/f`, `-0.79 ms/f`, ~9.6x faster)**
    - `b1_meta`: `0.757–0.918` (mean `0.821`) -> **`0.520–0.628` (mean `0.579 ms/f`, `-0.24 ms/f`, -29%)**
    - Total `vp_record_cb`: `2.457 -> 1.440 ms/f` (**`-1.02 ms/f`**, -41%).
  - **Genuine uninstrumented confirmation (`build\gt5.exe` `09087C0D...`, `RSX_IX_FAST=1`, `RSX_VTXGPU_REUSE=1`, `0` `[drawprof]`/`[replayprof]`/`[present-prof]`/`[vcb-prof]`, exact `process_cpu_seconds / frames` from `.cpu.json`):**

| Run | Route / WB | Frames | FPS | Med / p99 / Max | Late % | Walk wall/CPU | `present` ms/f | `replay` ms/f | Exact Proc CPU/f |
|---|---|---:|---:|---|---:|---:|---:|---:|---:|
| `m95-vcb-0a` | Monza `0` | 1551 | 51.40 | 17.5 / 41.0 / 118.2 | 26.4 | 11.90 / 11.71 | 11.79 | 11.70 | 131.10 (`203.34s`) |
| `m95-vcb-1a` | Monza `1` | 1546 | 51.30 | 17.6 / 35.4 / 73.8 | 27.8 | 11.35 / 11.03 | 11.15 | 11.64 | 130.87 (`202.33s`) |
| `m95-vcb-1b` | Monza `1` | 1573 | 52.10 | 17.4 / 35.1 / 52.4 | 26.3 | 11.01 / 10.81 | 11.00 | 11.39 | 127.95 (`201.27s`) |
| `m95-vcb-0b` | Monza `0` | 1565 | 51.90 | 17.6 / 34.4 / 49.4 | 27.2 | 12.03 / 11.62 | 11.84 | 11.66 | 128.08 (`200.44s`) |
| **Monza Mean 0 -> 1** | **AB/BA** | — | **51.65 -> 51.70** | — | **26.8 -> 27.1** | **11.96/11.66 -> 11.18/10.92** | **11.81 -> 11.07** | **11.68 -> 11.52** | **129.59 -> 129.41** |
| `m95-hsr-0a` | HSR `0` | 1804 | 59.90 | 16.6 / 19.5 / 24.2 | 0.6 | 7.62 / 7.23 | 7.40 | 7.94 | 95.74 (`172.72s`) |
| `m95-hsr-1a` | HSR `1` | 1801 | 59.80 | 16.7 / 19.3 / 35.6 | 0.7 | **6.87 / 6.58** | **6.86** | **7.41** | **94.43** (`170.06s`) |

  - **Summary:** **2/2 Monza pairs** cut walk CPU `-0.74 ms/f` (`-6.3%`) and `present` thread CPU `-0.74 ms/f` (`-6.3%`), with exact process CPU/f slightly lower in both pairs (`129.59 -> 129.41 ms/f`; SPU/game threads pace Monza FPS). Equal-throughput 60 FPS HSR control cut walk CPU `-0.65 ms/f` (`-9.0%`), `present` CPU `-0.54 ms/f` (`-7.3%`), and exact process CPU `-1.31 ms/f` (`-1.4%`, `-2.66 s` over 30 s).
- **`RSX_VRAW_DIRECT` mirror-bypass prototype (REJECTED & DROPPED from production runtime):**
  - **Audit & design:** Only 4 `s_vraw_mirror` consumers exist (`vraw_put`, `gf_ring_place` under `RSX_VTXGPU_REUSE=1`, `vgpu_cpu_decode`, `RSX_VTXGPU_FLOATIN=1`; `s_vper_mirror` is separate). `vraw_direct_on()` activates ONLY when `RSX_VRAW_DIRECT=1` AND `!vgpu_reuse_on()` AND `!vgpu_check_on()` AND `vgpu_floatin_mode() == 0`, copying guest bytes directly into `s_vraw_mapped` and marking regions `r->valid = 0`.
  - **Verification:** `scripts/test/rsx_vraw_direct.py` compiles actual production `vraw_copy`/`vraw_cmp`/`vraw_put`/`gf_ring_place`: **PASS** (2 parities, alignment `src_lo & 3` 0..3, non-contiguous 1 MiB page crossings, partial/unmapped page failure, ring-full boundary, `0xAA` mirror untouched & `r->valid == 0`, fallback to mirror for `REUSE=1`/`check`/`floatin`).
  - **Matched 3-mode genuine uninstrumented Monza screen (`m94-screen-A/B/C`, same `build\gt5.exe` `5B9D33B8...` with `RSX_IX_FAST=1` default, `2` PGO hash mismatches in `rsx_d3d12_backend.c`: `vgpu_finish_impl` & `vraw_put`, `0` `[drawprof]`/`[replayprof]`/`[present-prof]`, exact `process_cpu_seconds / frames` from `.cpu.json`):**

| Mode | Flags (`REUSE`/`DIRECT`) | Frames | FPS | Med ms | Late % | Walk wall/CPU | `present` ms/f | `replay` ms/f (wall) | Exact Proc CPU/f | Peak raw KiB | Peak draws |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **A** (`m94-screen-A`) | `1 / 0` (baseline) | 1541 | **50.9** | **17.6** | **27.6** | **11.86 / 11.63** | **11.72** | **12.03** (12.68) | **130.30** (`200.80s`) | **16,087** | **2,893** |
| **B** (`m94-screen-B`) | `0 / 0` (no reuse) | 1428 | 47.3 | 19.1 | 43.9 | 12.95 / 12.40 | 12.67 | 12.55 (14.57) | 139.48 (`199.17s`) | 17,807 | 2,998 |
| **C** (`m94-screen-C`) | `0 / 1` (direct) | 1411 | 46.7 | 19.0 | 42.6 | 12.79 / 12.14 | 12.40 | 12.44 (14.76) | 138.64 (`195.63s`) | 20,292 | 3,012 |

  - **Conclusion (STOP):** Direct WC copy saves only `~0.26 ms/f` walker CPU (`0.84 ms/f` process CPU) when reuse is already off (`C vs B`), whereas disabling ring reuse (`B/C vs A`) loses region reuse, extension, and draw merging (`+119` peak draws, `+26%` raw ring peak, `+1.9–2.1 ms/f` replay wall, `+8.34–9.18 ms/f` total process CPU, `-3.6 to -4.2 FPS`). Parked OFF / recommended drop; no further A/C pairs run.

## Release 0.3.4 build, verification and AV record (`v0.3.4`, 2026-11-30)

- **Tag / commit:** `v0.3.4` at `583714fcc168db10cd14df9030b9b807b45908a2` (runtime `7cb1e775`, tracked
  `patches/ps3recomp-5244db9-local.patch` SHA-256 `CAC9C08DA185452E048AF2837973C765D64A364D3F62801F03A70C63694FD819`,
  `0` byte mismatches on fresh `5244db9`).
- **5-route PGO profile (`hsr,rome,eiger,carlist,monza`):** `43C573002331CD907F968733594EB9B54675B14FD9F27630C3153A7AAB72D2DC`
  (`0` compiled function(s) lost their counts in the clean build, `951` no record).
- **Unified player ZIP (`project-tourline-5-v0.3.4-windows-x64.zip`, `134` files, no game data):**
  SHA-256 `9C0EB8DBB0F2B2DE24FC9B0BA06AFA117E376AF04A03B5384FDFA4B71050F275` (`gt5.exe` `F9E7FD2C...`,
  `gt5_211.exe` `6B3D577F...`, `tourline5.exe` `8E718C18...`, `pt5_upscale_dlss.dll` `958E0FE7...`).
- **4c/4t (`GT5P_CPU_MASK=55`) disposition (3 interleaved Monza `-Cpu` pairs on final 5-route PGO, warm DXC, `0` boot failures):**
  OFF `23.8 / 20.7 / 21.2` (mean `21.90 FPS`, med `40.97 ms`, late `90.73%`) -> ON `26.3 / 25.5 / 27.0`
  (mean **`26.27 FPS`, `+20.0%`**, med `30.77 ms`, late `82.43%`, CPU/frame `-16.7%`). Scene natives kept
  default-on for all CPU topologies.
- **Packaged smokes (warm `DXC v1.8.2502 SM 6.0`):**
  - 01.04 HSR 30 s (`RSX_CMD_CHECK=1`, `GT5P_SCENE_STATS=1`): **59.6 FPS** (med `16.7 ms`, p99 `21.9 ms`,
    late `1.7%`), `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`, `53.48M` DMA / `280.7k` gather hits (`0` bails).
  - 01.04 Monza HUD clock (`CELLMARK_DUMP=4` GPU readback, `RSX_REPLAYPROF=0`): **52.6–52.7 FPS**
    (med `17.3–17.4 ms`, p99 `34.2–34.3 ms`, late `24.7–25.1%`); HUD `Total Time` advanced `24.800 s` in
    `24.807 s` wall time (`0.9997x`, real time).
  - 02.11 race 15 s (`GT5P_SCENE_STATS=1`): clean boot to `RaceStart +49.1 s`, `0` `PSO FAIL`, `7.34M` DMA /
    `26.5k` gather hits (`0` bails).
- **AV (accepted & documented by user):** Windows Defender `0` threats on ZIP and extracted folder.
  VirusTotal (`D:\pt5-release\0.3.4-rc\virustotal-scan.log`, `vt.py` exit `1` / `FLAGGED`): ZIP `1/63`,
  `gt5.exe` `1/66`, `gt5_211.exe` `1/66` (`Webroot=W32.Malware.gen`), `tourline5.exe` `1/66`
  (`APEX=Malicious`), `pt5_upscale_dlss.dll` `0/0` (incomplete coverage), other 11 DLLs `0/66–72`; `0` on
  Bitdefender and Microsoft Defender. User explicitly accepted and documented these flags for 0.3.4 without
  weakening `ALLOWED`.

## 0.3.4 measured: early frame copy, a real 30 fps cap, 4-thread CPUs boot (`0.3.4`, 2026-11-29)

The first pass below, built and run after 0.3.3 shipped. `build/gt5.exe` against the private runtime
(`PS3RECOMP_DIR=scratch/runtime`) with the 0.3.3 PGO profile copied in: 3,513 functions lost their
counts, almost all in lifted SPU code, whose control flow the inline `spu_wrch` macro changes. So
compare within this build only, never with 0.3.3's numbers; refresh PGO before a release. Shader
cache: a copy of the 0.3.3 worktree's. The first two Monza runs (41.2 and 43.1 FPS) were warm-up
(the pipeline table's tag changed) and are left out below. Logs and shots: `scratch/pv/m34-*`.

**Build fix.** The audio images force-include `gt5p_spu_audio_math.h`, which includes
`spu_helpers.h` before the image's `spu_recomp.h`, so the new `spu_wrch` macro broke that file's
prototype (`j9804ABA8`). The macro is now defined only once `spu_recomp.h` has been seen
(`SPU_TAILCALL` defined); those images keep the plain call.

**Monza split (`gt5boot.ps1 -Monza`, steady runs, per frame).** 46-49 FPS, about 1,750-1,800 draws:

| Where | ms | Notes |
| --- | ---: | --- |
| Walk (recording) | 11.0-11.6 | `draw_indexed` 6.3-6.7 (upload 2.5, ix_end 1.9, vgpu_finish 1.9), constants 1.1-1.2 |
| Replay draw loop | 2.9-3.2 | pipeline 1.75-1.9 (lookup + SetPipelineState), textures 0.45, bind 0.2, draw 0.13 |
| Replay thread in all | 11.5-13 | the rest is D3D12 driver calls, as at Rome (2026-11-23) |
| Walker waiting for the GPU | 2.9-4.5 | at hand-off, for the frame before (rt_submit) |

- Pipeline changes: 790-860 per frame. Same-pipeline runs: about 600 draws in runs of 1, 300 in 2-3,
  280 in 4-7, 280 in 8-15, 250 in 16-63, and fewer than 15 in 64+. An ExecuteIndirect batch cannot
  change pipeline, so draw packets would cover runs of 2-63 at best: the pipeline count, not the call
  count, is the replay's cost.
- One SPU lane ran at 79% of a core (`-Cpu`), the replay thread at 56% and the walker at 56%.
- `RSX_PRESENT_SYNC=0` changed nothing (48.4 FPS): the display does not pace these frames.

**RSX_VCB_RANGE=1 and SPU_WRCH_INLINE=1: no measurable gain, both stay off.** Steady Monza runs: base
48.9 / 48.7, VCB 47.4, WRCH 48.3 / 46.2, both 49.0 / 48.2 / 48.5 FPS; the run-to-run spread is about
2 FPS. Constant bytes fell only 8.1 -> 6.7 MB a frame (most race programs read their bank relatively,
so they keep the whole bank), constants stage 1.16 -> 1.13 ms.

**Early frame copy (`RSX_FRAME_COPY_EARLY`, runtime, now on; `=0` old).** The frame's vertex, index,
vertex-constant, raw-vertex and fetch-descriptor buffers were copied into video memory by one copy
list submitted after the whole replay was recorded, so the GPU began only after the replay thread's
11-13 ms. The walker wrote all of them before handing the frame over; only the fragment constants are
rewritten during replay (texel scales of units 0-3, `render_frame_body_inner`). So the replay thread
now submits everything but the fragment constants at its start, after its GPU wait (both copy
allocators are then free), and the fragment constants alone at the end from a second list. Monza,
three interleaved pairs: walker's GPU wait 3.7 / 4.2 / 4.45 -> 1.95 / 1.95 / 2.1 ms, FPS 48.3 / 49.1
(and a 45.7 first run) -> 49.5 / 49.9 / 49.7, late frames 38-40% -> 35-37%. High Speed Ring stays at
its ceiling (59.9 FPS both, late 0.7% -> 0.2%). Race and car-list shots draw as before (the car list's
car appears a few seconds after the screen, with or without). Incremental:
`patches/incremental/frame-copy-early.patch`.

**Frame rate cap now holds (`GT5P_FLIP_INTERVAL=2`).** As first written, completing the flip only on
every second vblank changed nothing: Monza still presented 301 frames per 5 s, because GT5 does not
pace itself by flip status. On hardware a flip with a vsync interval also stops the RSX taking
commands until that vblank. `src/gt5p_present.cpp` now holds a flip the walker reached, and does not
walk the FIFO past it, until n vblanks have passed since the last present (`flip_gate`; with n = 1
exactly the old order). Measured: 151 frames per 5 s, and the race keeps real time: between the first
and last of four shots 30.30 s apart the HUD timer advanced 30.300 s (0:04.683 -> 0:34.983).

**Smaller CPUs (`GT5P_CPU_MASK`, Monza, 40 s windows).**

| Mask | Result |
| --- | --- |
| whole CPU (6 cores / 12 threads) | 51.2 FPS, 29% late |
| `FF` (4 cores / 8 threads) | 47.4 FPS, 40.5% late |
| `FF` + `GT5P_LOW_END=1` | 40.8 FPS, 42.5% late, replay 18 ms: worse |
| `55` (4 / 4) or `0F` (2 / 4) | **boot stops at the opening movie, 9 of 9 runs** |

- *4-thread boot hang, fixed by default.* The opening movie stays on its first picture (the GT logo);
  two or three `spu-async` workload threads and the loader thread (`PDI`, re-creating the movie's
  YUV-to-RGB tasks) spin at 80-92% of a core each, and only 14 task contexts are ever built. Neither
  `PS3_CORES_PROCESS_MASK=0`, `SPURS_LANE_PIN=0`, `PS3_PPU_CORES=55` nor `PS3_PPU_PRIO_LOW_MAX=0`
  helped; `PS3_PPU_PRIO_SCHED=0` (guest threads at normal host priority) reached the menu. So the
  guest thread the spinners wait for is starved at its lowered priority once spinners fill every CPU.
  `src/main.cpp` now defaults `PS3_PPU_PRIO_SCHED=0` when the process has four logical CPUs or fewer
  (`GT5P_FEW_CPUS=0` keeps the mapping); `GT5P_CPU_MASK=55` with nothing else then boots (28.3 s to the
  menu). Not verified on a real 4-thread PC: there the topology also has fewer cores, so placement
  differs.
- *4 threads in a race (`55`, mapping off):* 32.7 FPS, 56% late, and **slow motion**: the HUD timer
  advanced 25.883 s in 30.31 s of wall time (0.85), Phase 102's symptom. With the 30 fps cap and
  Low-end PC on: 19.1 FPS (median 40 ms: a frame that misses its vblank waits two more). With the cap
  alone the run froze at the car list (presents stopped after 1,701 frames; workload 0's lanes
  spinning at 0BB18), once; the uncapped and cap + Low-end runs passed the car list, so it is not yet
  known whether the cap matters.
- **Low-end PC as first defined hurt:** `RSX_PSO_RESIDENT_MAX=4096` evicts pipelines a Monza race
  keeps using (replay 13 -> 18 ms a frame on `FF`). It is no longer part of the preset
  (`src/main.cpp`). Rebuilt (with early copy on), `FF` Monza: 47.9 FPS without Low-end, 47.5 with it,
  late 39.1% / 39.3%: the rest of the preset costs nothing measurable. Its RAM saving went with the
  cap; `RSX_PSO_RESIDENT_MAX` stays available on its own. The walker's GPU wait on `FF` is now
  0.7-1.0 ms (3.7 before early copy).

### Second pass (same day): replay split, vertex write watch, where the time goes now

- **Mid-frame submit (`RSX_REPLAY_SPLIT`, runtime, now on; `=0` one submission; `=<n>` from draw
  n).** With the copy early, the GPU still began the frame's draws only when the replay closed its
  list. The replay now submits at the first render-target switch past half the frame's draws and
  carries on in the same list reopened on a second allocator: the switch rebinds the targets, and the
  loop puts back what it set before the loop (root signature, heaps, root CBV and table, vertex and
  index buffers, topology) and resets its state diff (pipeline, root arguments, viewport, stencil
  reference; the blend factor's static cache now also keys on a list epoch, `s_cl_epoch`). The
  fragment constants the replay has rewritten so far go to video memory first, in a list of their own;
  the end-of-frame copy still covers the rest. Only with `RSX_FRAME_COPY_EARLY` (everything else is
  already in video memory). Monza, three interleaved pairs: walker's GPU wait 1.49 / 1.67 / 1.51 ->
  0.68 / 0.57 / 0.53 ms, FPS 50.1 / 49.9 / 48.5 -> 50.6 / 50.7 / 49.4, late frames down 0.2-1.3
  points. High Speed Ring: base 51.3 (one 403 ms hitch) and 59.9, split 58.6 and 59.9; the matched
  pair is identical (59.9 FPS, 0.4% late). Race, mirror and car-list shots draw as before. On 4
  threads (`55`) it is neutral or better: 29.9 / 31.1 FPS off, 30.1 / 32.9 on (all lower than earlier in the day; the
  machine's state varies run to run). Incremental: `patches/incremental/replay-split.patch`.
- **Vertex cache write watch (`RSX_VTXCACHE_WRITE_WATCH`, existing, "off pending live A/B"):
  measured, stays off.** `=2` (verify every skipped compare) printed no mismatch at Monza. `=1`
  against base, three pairs: upload stage 2.50 -> 4.78-4.99 ms a frame, FPS 48.6 / 49.9 / 50.3 ->
  48.0 / 48.6 / 48.5: the write-watch queries cost more than the compares they save.
- **Where Monza's frame goes now (full CPU, both on).** Walker: walk 11.5 ms, waiting for the
  replay 0.3-1 ms and for the GPU 0.5-0.8 ms of an 18-20 ms frame, so about 6 ms a frame it waits
  for the guest's commands: the renderer is no longer the limit. The busiest thread is one SPU lane
  at 82% of a core (`-Cpu`), mostly the car render body `b0196FF40`. Lane samples over 40 s
  (`GT5P_SAMPLE=all`, resolved with a `/MAP` relink of `build/gt5.exe`), leaving out the idle wait
  in `spurs_pool_lane` (51% of samples): `spu_wrch` 14% (most of it inside the DLL it calls, the
  CRT `memcpy` of the DMA data itself, which is why inlining the field writes gained nothing),
  `spu_drain_call_impl` 8%, `spu_indirect_branch` 5%, `b0196FF40` code 31%, its native hooks
  (`nc_decide`, `gt5p_cull_*`) 9%. The SPU-side levers left are the lifter's call/return dispatch
  and fewer, larger DMAs, both architectural.
- **4 threads with the 30 fps cap and no Low-end:** 26.1 FPS (151 frames per 5 s outside the heavy
  stretches, 88-118 inside), race clock 27.717 s in 30.30 s (0.91, against 0.85 uncapped). The
  four CPUs are saturated (3.7 cores busy; the walker's 11.7 ms walk used 8.2 ms of CPU), spread
  over a dozen threads; no single waster. So a 4-thread PC gains only from cheaper frames overall.
- Tools: `scratch/cpu55.ps1` passed `-Vars a,b` through `powershell -File` as one string, so its
  sampling runs never set `GT5P_SAMPLE`; pass extra variables to `gt5boot.ps1` instead. A
  map file needs `-DCMAKE_EXE_LINKER_FLAGS="/machine:x64 /MAP"` (link only).

### What the walker's idle time at Monza is (same day)

The walker is idle about 6 ms of an 18-20 ms frame. Measured with `PS3_TIMELINE=140,4`
(`scratch/pv/m36-tl.csv`; the timeline itself stretches frames to ~27 ms), each frame is a serial
chain in the game:

1. The game thread `gFKsE` waits in `sys_cond_wait` until the walker reaches the frame's user command
   (`U`), ~15 ms into a traced frame.
2. It then builds the next frame: dozens of kicks of workload 0, workloads 1, 5 and 6, waits on PPU
   workers (`sys_lwcond_wait` is 78% of its samples, `sys_cond_wait` 13%; lifted game code is a few
   percent), and prepares the flip.
3. Workload 4 (car render body `b0196FF40`, four lanes) then runs one long pass (13-16 ms traced)
   writing command blocks; the walker walks each block as it lands (`B` events) and reaches `U` about
   2 ms after the pass ends.

The walker's own work is not on that chain: dropping every draw (`RSX_VTX_SKIP=1`) cut the walk from
~12 to 4.35 ms a frame and left Monza at 48.8 FPS, and workload 4's passes went only 15.3 -> 13.6 ms
a frame (traced), so ring space is a small factor. The idle time can only shrink by making the
game's own work shorter: workload 4's pass, or the frame-build phase.

- Lane samples at 16-byte grain (`GT5P_SAMPLE=all GT5P_SAMPLE_GRAIN=16`, `scratch/pv/m36-grain.err`):
  the busiest `spu_wrch` spot (5.8% of active lane time) is its call to the CRT `memcpy` (the DMA data);
  `spu_wrch`'s own logic is ~5%, `spu_drain_call_impl` (lifted call/return dispatch) 8%,
  `spu_indirect_branch` 5%. Workload 4's own functions are flat (the top one 1.8%); its natives are
  already in place for `AD30`, `F970`, `C440`, `A3C0`, `B210`.
- The busiest single thread, a `spu-async` lane at 61% (body `b0173BF00`, probably workload 6, whose
  ready count flips 8 -> 0 -> 8 all frame), is 40% `spu_wrch` of its active time.
- `GT5P_SPU_FMA=1` (FMA copies of the render bodies): Monza 49.8 / 48.6 -> 49.8 / 49.0 FPS. No gain;
  stays opt-in.

### The game threads, and direct SPU branches (same day)

**What the game threads do in the build phase.** Cycle-accurate (`QueryThreadCycleTime` from outside,
`scratch/cyccpu.ps1`) and Windows' tick-charged times agree at Monza: `gFKsE` 45% of a core, `9qstY`
46%, almost all user mode. The spin-waits are not it (`GT5P_SPIN_PROF=1`, `src/gt5p_spin.cpp`: a few
hundred calls per 5 s, no measurable cycles). In the timeline `gFKsE` is blocked 55% of the window
(`cond_wait` for the frame's user command) and makes ~240 workload kicks a frame; `9qstY` is in one
long lwcond wait during workload 4's pass. Which game code they run could not be measured here:
- The in-process sampler (`GT5P_SAMPLE`) under-reads busy non-lane threads badly: `gFKsE` 93-97% of
  samples in `NtWaitForAlertByThreadId`, 2-4% in its own code, against 45% CPU; the walker 15% in its
  own code against 60%. Sampling off the 1 ms tick (`GT5P_SAMPLE_JITTER=1`) and a time-critical
  sampler (`GT5P_SAMPLE_PRIO=1`) did not change it; both stay opt-in, and `[ps-sample] round=N raw:`
  now counts failed/executable/DLL samples. Lane tables look plausible; per-thread tables of the
  game and walker threads should not be trusted. ETW (WPR) would answer it but needs an elevated
  session.
- `PS3_LWC_PROF=1` (runtime, `ppu_sysprx.cpp`): per-thread wall and cycles inside `sys_lwcond_wait`,
  every 5 s. Its thread number is the runtime's `thread_id & 255`, which need not be the guest
  thread number.
- So the build phase is two PPU threads running game code half the time each; speeding it up needs
  a profile that can see them (ETW) or call counting on the lifted PPU code.

**Direct dispatch for computed SPU branches (`SPU_IB_DIRECT`, runtime + new required post-SPU-lift
step `scripts/spu_ib_direct.py`).** `SPU_IBHIST=1` at Monza: ~17 million indirect branches a second,
the top targets the car body's own blocks (`0x9500`, `0xBB18`, `0xC318`, `0xBAE0`, `0xBD98`, ...) and
`0x2334C` in `b0173BF00`. The body closes its software-pipelined loops with `selb` between two `ila`
constants and `bi` to the result (`0x9418`-`0x9500`), which the lifter emits as a return to the drain
loop and a lookup. The script rewrites each such tail in the job bodies (1,245 of 2,087 sites have
candidates) into a `switch` over the entries the body loads with `ila` within 0x800 bytes, falling
back to the trampoline; the runtime guard `spu_ib_direct_ok` takes the direct path only under the
same conditions as `spu_indirect_branch`'s fast path, with no interrupt pending, the target in the same
resident code span, and the same side effects. `0x2334C` (entry into an unrolled run of one-instruction
blocks, address computed) is not covered. This worktree's `generated/` is now its own copy (it was a
junction to the deployed 0.3.3 lift).
- Full CPU, Monza, three pairs: 49.6 / 49.7 / 49.7 -> 49.3 / 49.4 / 49.5 FPS; render lanes 39.1% ->
  35.0% of a core each, process 6.45 -> 6.11 cores. The lanes' CPU is not the frame's limit: in a
  traced frame they run ~13 ms and use about half of it, and the pass is started by an SPU write to
  workload 4's ready count, not by the PPU.
- 4 threads (`GT5P_CPU_MASK=55`), two pairs: 27.9 / 28.8 -> 30.0 / 32.3 FPS. On by default with four
  logical CPUs or fewer (`src/main.cpp`, with `GT5P_FEW_CPUS`); with it, the 4-thread Monza run
  reached 32.6 FPS with no switches set. `SPU_IB_DIRECT=0` off. Incremental:
  `patches/incremental/spu-ib-direct.patch`.

### Car geometry batch, first milestone (`GT5P_CAR_BATCH`, experimental, not yet run)

Asked for (relayed from another T3 thread, at the user's request): a bounded native unit of the
car-render body `b0196FF40` beyond single-instruction helpers and inner-loop hooks, with an
explicit interface, guarded selection and prepared differential validation; no new runs yet.
Everything below is built (it compiles in the game and in the bench harness, both arithmetic
policies) but has not been executed.

**The unit mapped** (01.04 only; from the lifted code and the existing hooks):
- *Callers.* The cull function at `0xAB00` is called (`brsl`) from two sites of a per-batch loop,
  blocks `0x78A8` (returns to `0x79B0`) and `0x7A44` (returns to `0x7AB0`). Arguments are taken per
  batch from table registers rotated by `r81`: `r3` triangle list, `r4` the batch header line
  (triangle count, vertex count; the kept count is written back into it), `r5` view/projection
  rows (its first byte is the sample pattern the `0xAB00` hook records), `r6`/`r7` flags and
  per-batch constants, `r8` the scratch for transformed vertices, `r9`, `r10` the input vertices.
- *Stages.* `0xAB00` prologue (straight-line, LS constants at `0x110F0`/`0x11520`/`0x11380`/
  `0x11580`/`0x112F0`); `0xAD30` vertex transform loop [native kernel `nc_vtx_transform`] and its
  tail (more constants: `0x113A0`/`0x11070`/`0x11650`/`0x11060`, the variant selector `r56`);
  `0xAEB4`..`0xAF14` counters and masks, a 320-byte stack frame (back chain, `r0` at `+0x150`,
  `r80`-`r97` at `+0x20`..`+0x130`) and a computed branch to `r56`; `0xAF88` plain or `0xB210`
  coverage-table triangle cull [native kernels `nc_decide` + `nc_pack`]; `0xB4E0` frame restore and
  kept-count store, then return or more of the same function at `0xB5D8`.
- *Guest-visible effects of `0xAD30`..`0xB4E0`:* local store only: the scratch vertex lines, the
  stack frame, the in-place packed triangle list. No channel, DMA, label, interrupt or completion
  activity occurs inside it; the job's output DMAs and completion come after the function returns
  and keep their order. Inputs are the registers the prologue leaves and local store.
- *Variants.* Cull plain or coverage table (`r56`); sample patterns 1 and 5 and float exponent 255
  stay lifted inside the cull kernel (existing rules); the coverage variant only for pattern 5.
- *Arithmetic.* The kernels' policy: fused in the FMA copy, through doubles otherwise (the hook's
  `fused`); the glue is integer/shuffle work and one `fs`.

**What was built.** `gt5p_carbatch_ad30` (`src/gt5p_native_cull.c`), a multi-target jump hook at
`0xAD30` ahead of the existing transform hook (new hook form in `scripts/spu_native_patch.py`: a
list of targets, the function's return picks one; `config/targets.json`, 01.04 only):
1. the transform kernel and its exact tail (the existing, validated `gt5p_cull_ad30`), which
   declines before writing anything (then 0: the lifted `0xAD30` runs);
2. `0xAEB4`..`0xAF14` with the registers in locals and one write-back, and the frame stores;
3. a pending interrupt now leaves through the trampoline at `r56` (-1), as the lifted branch at
   `0xAF14` is a drain hop where it would be taken; otherwise the cull kernel for the variant
   `r56` names; done: 1 (lifted `0xB4E0`); declined: 2 (lifted loop at `0xAFC0`, the `0xAF88`
   block being only its hook) or 3 (`0xB240`, the `0xB210` block being its hook and nops).
- Explicit interface: `gt5p_car_batch_in` (list, scratch, header, triangle and vertex counts,
  pattern, variant) and `gt5p_car_batch_out` (kept, stage). For now they carry the batch's
  description and result; the kernels still take part of their state from `ctx->gpr` (the
  cull's packer reads its carried quadwords and fill registers there).
- Registers: every one the lifted `0xAD30`..`0xAF14` writes is written, except the transform
  loop's own temporaries, which the existing `0xAD30` hook already leaves unset and the
  whole-function comparison holds dead.
- Switches: `GT5P_CAR_BATCH=1` on (off by default); `GT5P_CAR_BATCH_STATS=1` prints
  `[car-batch]` every ~10 s (batches, done natively, transform declined, cull left to the lifted
  loop, vertices, triangles in and kept, lifted block dispatches skipped). It defers to
  `GT5P_NATIVE_VTX`, `GT5P_NATIVE_CULL` and `GT5P_NATIVE_CULL_TABLE`. Rollback: unset (or `=0`),
  or `scripts/spu_native_patch.py --restore` for every hook.
- Identity: selected by the body's directory and lifted entry table (01.04 `b0196FF40`, lifted
  from that body's bytes); the 2.11 body (`b017BD780`) has no batch entry and no claim is made
  for it. The FMA copy gets the hook with `fused` = 1.

**What it eliminates, and what remains (honest scope).** The heavy work was already native
(transform, cull, pack). Per batch the new path removes: the dispatch of five lifted blocks
(`0xAEB4`, `0xAECC`, `0xAEE4`, `0xAEFC`, `0xAF14`), the computed branch at `0xAF14` (a drain hop
or, with `SPU_IB_DIRECT`, a guarded switch), the `0xAF88`/`0xB210` block entry, and about 35 glue
operations through `ctx->gpr`. It does not remove the `0xAB00` prologue (lifted; a hand
reimplementation would be a large transcription of lifted code for one block a batch), the
`0xB4E0` epilogue, the transform and cull kernels' own `ctx` traffic, the caller's per-batch loop,
or anything after `0xB5D8` (index compaction and the later stages up to the command blocks,
including the `0xC440` normal packer, are separate calls). So the expected saving is small: a few
hundred host instructions per batch. It is not expected to raise full-CPU FPS: at Monza the car
lanes are not the frame's limit (direct SPU branches cut their CPU 10% with no FPS change, above).
Its value is the boundary: one host call that knows a batch's inputs and outputs, which the next
milestone (producing PC draw records directly instead of PS3 commands) needs.

**Prepared validation (not run).**
- Whole-function differential on the saved `0xAB00` captures (60 Rome states,
  `GT5-work/scratch/pv/cullcap.bin`; copy into this worktree's `scratch/pv/` first):
  `.venv\Scripts\python scripts\test\native_cull.py --batch [--expand]`: the lifted reference
  (`NC_FORCE_OFF`) against the batch forced on (`NC_CAR_BATCH_TEST`), each state run from `0xAB00`
  to the function's return, local store and every register outside `r2`-`r79` equal, in both
  arithmetic policies; fails unless batches completed natively (`car batch: N calls, ...`).
  `--expand` adds smaller batch counts and both facing signs. Not covered by these captures: the
  coverage-table variant (it needs pattern 5 states, `scratch/pv/b210cap.bin` holds some at
  `0xB210`, not at `0xAB00`), and interrupt-pending exits.
- Live: `GT5P_CAR_BATCH=1 GT5P_CAR_BATCH_STATS=1` on Monza and the car list: hit and decline counts,
  shots, then an A/B with `-Cpu` (car lanes' CPU), and `RSX_CMD_CHECK=1`.
- The bench harness (`scripts/test/spu_loop_bench.c`) gained the globals the `SPU_IB_DIRECT` guard
  reads (it declines there: the bench has no resident code span), without which the lifted body no
  longer links in it.

### Car geometry batch, validated and measured (testing allowed)

**Differential (`scripts/test/native_cull.py`, the 37 saved Rome `0xAB00` states, both arithmetic
policies, local store and every register outside `r2`-`r79` at the function's return):**

| Run | Cases | Done natively (coverage) | Cull left to lifted | Result |
| --- | ---: | ---: | ---: | --- |
| existing natives (harness change check) | 37 | n/a | n/a | identical |
| `--batch` | 37 | 37 | 0 | identical |
| `--batch --expand` (counts 1..n, both facings) | 854 | 854 | 0 | identical |
| `--batch --expand --patterns 1,5` | 2,562 | 1,708 (1,204) | 854 (pattern 1) | identical |
| `--batch --irq` | 37 | 0 | 37 (trampoline exit) | identical |
| `--batch --expand --patterns 1,5 --irq` | 2,562 | 0 | 2,562 | identical |

`--patterns` sets the batch's sample pattern in copies of the captured input: 5 selects the
coverage-table cull from the same captured table (the old `b210cap.bin` states start at `0xB210`
and cannot drive the batch), 1 makes the plain native cull decline (return 2: the lifted loop
finishes from `0xAFC0`). `--irq` (bench `BENCH_IRQ_PENDING=1`) runs every state with an interrupt
pending. The bench now echoes the batch's counts and fails if the batch never ran (or, with
`--irq`, if it did not leave at the interrupt hop).

**Fix found live: interrupt-pending batches.** With `GT5P_CAR_BATCH_STATS=1` at Monza, 6-11% of
batches were declined, every one for an interrupt pending at `0xAD30` (new per-reason decline
counters). In the lifted flow nothing between `0xAD30` and `0xAF14`'s computed branch can take
an interrupt (a local loop and direct tail calls); that branch is the first drain hop. So the batch
now runs the transform without the standalone hook's interrupt check (`nc_ad30_run`, `irq_ok`) and
leaves through the trampoline at `0xAF14` (-1), where the drain takes the interrupt and the cull's
own hook then runs. Live after the fix: 0 transform declines; ~25k batches a second, about 90%
done natively (about 75% of those with the coverage table), the rest leaving at the interrupt hop;
~150k lifted block dispatches skipped a second.

**Live correctness.** Monza and the car list with `GT5P_CAR_BATCH=1 RSX_CMD_CHECK=1`: 0 command-check
reports (14,400 list closes checked), race and car-list shots draw as without it (the car list uses
only the plain cull: 6,269 of 6,270 batches natively).

**A/B, Monza, same exe (stale PGO for both sides; interleaved; `-Cpu`; HUD shots ~30.3 s apart):**
- Full CPU, three pairs: 52.0 / 51.9 / 52.5 FPS off, 52.6 / 52.2 / 52.3 on; process 5.87 -> 5.82
  cores; the four car-render lanes 29.7-30.0% -> 28.9% of a core each (about 3% less lane CPU);
  race clock 30.27-30.35 s of HUD time per 30.3 s either way. No FPS or pacing change.
- 4 threads (`GT5P_CPU_MASK=55`), five pairs: off 32.4 / 35.6 / 33.3 / 30.2 / 32.7 (mean 32.8), on
  29.2 / 32.8 / 36.0 / 29.4 / 33.7 (mean 32.2); differences -3.2..+2.7 FPS: neutral within the
  4-thread noise. Race clock in the first two pairs 0.86 / 0.90 off, 0.80 / 0.86 on, within the
  same spread.
- So the batch stays off by default: exact, but its saving (the glue around kernels that were
  already native) is too small to see in frame time. Its value is the boundary for the next step.

**The output path after the unit (static map, for the draw-record bridge).** The cull function
returns at `0xB8B8` (or earlier, at `0xB4E0`, with nothing kept); `0xB5D8`..`0xB8B8` is post-cull
work inside it. Its callers are the per-batch loop blocks `0x78A8` (which also calls `0x102E4` and
`0x4040` around it) and `0x7A44` (`0x4040`); a sibling path `0x7B10` calls `0x4040` and the `0xF6C0`
block next to the native `0xF970` transform. DMA puts (`MFC_Cmd` with `EAL`/`EAH`/`Size`/`LSA`/`TagID`)
are in shared helpers from `0xDF80` on. Not yet established: which code assembles the RSX command
words for a batch (the blocks the walker reads), how a batch's kept triangles map to draws (one
draw per batch is plausible: ~500 batches a frame against ~1,750 draws, but unmeasured), and
where the vertex/index data lands in main memory. Indirect calls do not show in this static view.
A correct PC draw record needs all three, so no bridge was written. Next: tag the SPU-written
command blocks per batch (DMA `PUT` targets inside the FIFO ring, from the helpers at `0xDF80`) and
the walker's draws that read them, to measure that contract before implementing against it.

### Producer-to-renderer contract (`GT5P_GEOTRACE`, measured; corrected analysis)

**Instrument.** `GT5P_GEOTRACE=<start s>,<length s>` (`src/gt5p_geotrace.cpp`; runtime hooks in
`include/ps3emu/geotrace.h`, one pointer load when off) records, out of band, every SPU DMA put
(`P`: SPU context, the image owning the putting pc via the resident code spans, EA, size, LSA, pc),
the walker's FIFO jumps, calls and returns, flips, label writes, every draw call (FIFO position,
index array EA, first, count; then `V`: first vertex array EA, stride, base offset and index), and
the car body's batch entries (`B`, the `0xAB00` hook) and kept counts (`K`, a plain hook at `0xB4E0`
that every batch reaches, native or lifted). Preallocated (default 3 M events, 36 bytes each),
written when the window closes with the IO-to-EA map of the pages it touched; nothing goes into guest
memory. A 2 s window records ~1.4-1.6 M events (~780k/s); a traced 30 s Monza run measured 47.3 FPS
against ~49-52 untraced, so no frame time here comes from a traced window. Evidence:
`scratch/pv/m40-gt.bin` (Monza, 140-142 s) and `scratch/pv/m40-gtcl.bin` (car list, 55-57 s);
analyzer output `scratch/pv/m40-gt-v2.txt`, `m40-gtcl-v2.txt`.

**Analysis limits (the analyzer was corrected after review).**
- `rec()` takes its array slot before it reads QPC, so file order is not time order across threads
  (1,352 adjacent inversions at Monza, 1,093 at the car list). `geotrace.py` now sorts by (QPC, file
  index). In slot order, per host thread and per SPU context, there are 0 inversions in both files.
- Draws are now paired with the next `V` of their own host thread, not the next event of the file:
  all 197,739 / 204,803 draws pair, with 0 unpaired records. (Pairing by file adjacency missed 7,378
  and 5,522.)
- Provenance is by address. The command check is one address (the draw command's FIFO position). The
  index check samples the index range (EA + first*2, count*2 bytes; the index type is not
  recorded, 2 assumed) at its start, end and every page boundary: *sampled* coverage, since a
  later sub-page write could replace an unsampled middle. The vertex check is one address
  (attribute 0 at the draw's base); the vertex range a draw reads needs the index values, which the
  trace does not have. So a match means the last write seen at that address came from that put, not
  that every byte the draw reads did. "No SPU put seen" in a 2 s window does not prove static or
  PPU-written data.
- A put is linked to the latest batch entry on its SPU context before it: a *candidate* owner. The
  trace has no job, pass or generation id, so buffered or delayed puts cannot be ruled out.
- The flip hook (`F`) recorded nothing in either file: GT5's flips do not go through the counted
  path, so these traces have no frame boundaries, and nothing here is placed per frame.

**Monza (2 s).** 197,739 draw calls (184,639 indexed). 183,314 have their command address last
written by an SPU put, from two images:
- *Image 51, the car body `b0196FF40`* (four SPU contexts, its lanes): 57,195 draws. For each, the
  command address and the sampled index range were last written by one put of this body, issued from
  LS `0x4170` (16752) or `0x4128` (16680), on the same context as the command put; the vertex address
  is written by the same body (57,273 draws). Candidate links: every car put looked up follows its
  candidate batch's kept count (169,332), or the candidate has no kept count (2,331, window edges);
  none fall between a batch's entry and its kept count. Each draw has at most one candidate batch;
  48,422 of 56,049 batches have a draw, 44,036 one draw and the rest 2-11 (256-index packets). Of
  51,442 batches with a kept count, 6,240 kept nothing (first kept count after the entry; the first
  analysis took the last one and reported 3,051). Put-to-draw-call lag median 2.2 ms, p90 7.1 ms.
  This is consistent with one batch -> one command block, index and vertex data -> one draw (in
  packets), with in-order completion, but the generation is not proven.
- *Image 36* (one SPU context; the putting pc lies in `b0173BF00`'s range, so most likely that body):
  126,119 draws whose command address it last wrote; their index ranges had no SPU write in the
  window. Lag p10 16.5 ms, median 19.7 ms. That says when the bytes were written, not whether the
  frame waits for this producer: the buffer generation and its completion dependency are not
  measured.
- 14,425 draws have no SPU write at their command address in the window.

**Car list (2 s).** 204,803 draw calls: car body 109,537 with the same pattern (the sampled index range
from one put, lag median 0.07 ms); image 42 34,463 (command lag median 26.6 ms, its own vertices);
image 36 15,151.

**A draw-record bridge: not built for now.** It would let the renderer take a car batch's
indices and vertices without the walker decoding its command block and re-copying them; ~580 draws a
frame at Monza are of that kind (a draw share; per-draw walker cost is not uniform, so it is not a
CPU share). The measured renderer-side limit: dropping every draw (`RSX_VTX_SKIP=1`) cut the walk
from ~12 to 4.4 ms with the frame rate unchanged, in this configuration. That bounds what removing
renderer work alone gains; it does not show that a combined producer and renderer bypass could not
help. Building one needs the vertex formats and state the command stream sets, proof that nothing
else reads the skipped guest writes, and the generation identity this trace lacks.

### The PPU frame build, attributed (`GT5P_PPROF`), and the frame chain (measured)

**Why not ETW.** This session is not elevated and has no `SeSystemProfilePrivilege`, so a WPR kernel
CPU profile cannot be taken. The in-process sampler is not used as evidence (it under-reads these
threads). Instead:

**Instrument.** `GT5P_PPROF=<start s>,<length s>` (`src/gt5p_pprof.cpp`; output `GT5P_PPROF_OUT`,
read by `scripts/diag/pprof.py --log <run.err>`):
- A diagnostic build wraps lifted PPU functions with entry/exit probes: `scripts/diag/pprof_patch.py`
  rewrites `generated/` (55,332 of 84,810 functions: every one that calls something or has 30+
  lines; small call-free leaves count in their caller). Build it into `build_pprof`
  (`scratch/build_pprof.cmd`, PGO off), never `build/`. `--restore` moves the originals back with
  their own timestamps, so `build/` does not recompile; `--reapply` swaps the patched copies back in
  for runtime-only changes, so `build_pprof` does not either.
- The runtime's `include/ps3emu/pprof.h` hook adds spans for HLE imports (kind 1), lv2 syscalls (2),
  the SPURS ready-count store's parts (3) and indirect-call dispatch (4). Kinds 1-3 also read the
  thread's own cycle count, so their wall time splits into CPU and blocked. Unset, each costs one
  pointer load.
- Per host thread: inclusive and exclusive TSC ticks, calls, instrumented descendants, caller ->
  callee edges. Frames pair by a depth token, not a stack address: the exit probe becomes a tail jump
  once optimized, and the first, address-based version discarded nearly every span (stale).
  `scripts/test/pprof_probe.cmd` checks nesting, a `longjmp` that skips exits, blocking HLE spans and
  recursion (8 of 8 pass).
- Probe cost is calibrated at arming: 72-82 ticks a probed call, ~31 inside the span and ~41-49
  charged to the caller; `pprof.py` subtracts both. Reconciliation against each thread's
  `QueryThreadCycleTime` over the window: `9qstY` 804 ms/s of CPU against 160 probes + 640 lifted
  exclusive + 32 HLE = 832, and `gFKsE` 486 against 75 + 422 + 18 = 515. So the spans attribute
  *more* than the threads ran: ~6% over on `gFKsE` (m42); in m44, with dispatch spans added,
  `9qstY` -87 of 878 (~10% over). (This entry first called that "at most ~3.5% unattributed",
  which was wrong.) A small total also cannot bound per-function errors: over- and
  under-estimates cancel. Stale frames: 0.
- Corrections after review, for the m42-m44 dumps:
  - The thread CPU there is `QueryThreadCycleTime` cycles read as TSC ticks. Microsoft documents
    that those cycles must not be converted to elapsed time, so that equivalence is unvalidated.
    The same goes for the CPU/blocked split of HLE, syscall and ready-count spans, which subtracts
    such cycles from TSC deltas: those splits are indicative only.
  - Calibration set the shared probe flag while the guest ran, so guest threads could record before
    the window.
  - The end snapshot was read after a 300 ms wait while spans still completed.
  - The profiler now calibrates without the flag, closes the accounting at disarm, snapshots each
    thread then, and reports thread CPU from `GetThreadTimes`; `pprof.py` labels which source it
    used. This is not yet re-run live.
- The wrapped, non-inlined, non-PGO build changes code shape even when unarmed: this wide profile
  locates candidates. Its percentages are approximate (inclusive shares of recursive ancestors
  overlap and must not be added), and a candidate needs confirming in a normal build.
- The instrumented build is slower even unarmed (no PGO, every wrapped body a separate function):
  45.0-45.7 FPS over the 30 s Monza frame test against 48.7 for `build/` (`m46-ref`). Absolute
  times are inflated, and shares carry the error above.

Evidence: `scratch/pv/m42-pp.csv`, `m43-pp.csv` (ready-count sub-spans), `m44-pp.csv` (dispatch
spans), each with `.report.txt`; Monza 140-143 s.

**What the two frame threads run (Monza).**
- `gFKsE` (the frame-build thread): 486-512 ms/s of CPU; blocked 466-487 ms/s in `sys_cond_wait`
  (waiting for the walker to reach the frame's user command). Its exclusive time is flat: 1,815
  functions, the top one 3.6%, the top 10 20%, the top 200 66%. Inclusive, from its frame loop
  `func_009AE104`: `func_0099BB38` ~68% of its CPU -> ... `func_00DE02F4` ~47% -> `func_004CD73C`
  ~39%. The latter is a recursive dispatcher: `func_009F90E4` -> `func_009FA988` / `func_009FA7CC` /
  `func_009FA8CC` -> ... -> `func_009F90E4` (the scene renderer's passes, identified in the next entry),
  with its time spread over many nodes. A second branch `func_009AC4C0` -> ... `func_0027A660` is
  ~17%; `func_00782D2C` ~13%.
- `9qstY`: 798-878 ms/s; 2,413 functions, top 10 16%, top 200 61%; from `func_0099BA64`:
  `func_001868EC` ~76% -> `func_00183994` ~45%. It makes ~46,000 `sys_lwmutex_lock`/`unlock` pairs a
  second and kicks only workload 2.

**Concentrated costs, checked one by one.**
- *Ready-count stores* (`cellSpursReadyCountStore`) on `gFKsE`: 7,200-8,000 a second. Wall 29.6 ms/s
  (a QTC-derived split, unvalidated: "CPU 19.6, blocked 10.2"). Wall times of its parts: the kick
  of a running workload's lanes (`spurs_group_kick`, `SetEvent`) 11.1, line end 3.2, lock-line lock
  1.4 (so not contended), kernel wake 0.3. The whole store is under ~0.9 ms of wall a frame,
  probes included. Whether the kick's extra wall time is `gFKsE` (lowest priority) being preempted
  by the lane it wakes is a hypothesis. Small; not changed.
- *Indirect-call dispatch* (`ps3_indirect_call`): 534,000 a second on `gFKsE`, 1.34 million on
  `9qstY`. The span's own time (223 and 168 ticks a call) is only an upper bound: 45-53% of the
  targets are unwrapped leaves whose bodies count in it. Measured directly (a registered trivial
  target, unprobed), dispatch costs 25.3 ticks against 5.3 for a direct call: 20 ticks of overhead,
  about 4 ms/s or ~1% of `gFKsE`'s CPU. Not worth a fast path.

**The frame chain** (`scripts/diag/tl_wid.py` on the existing Monza timeline `m36-tl.csv`; the
timeline stretches frames to ~26 ms):
1. The walker reaches the user command; `gFKsE` wakes 16 us later.
2. Build, 10.6 ms (median). `gFKsE` kicks workload 5 at its start, then workloads 0, 6 and 1 throughout.
   The car pass is released by a workload-5 job's ready-count write (133 of 146 passes), a median
   ~1.0 ms after `gFKsE`'s last kick (workload 1 in 109 of 147). Some SPU lane runs for 8.2 ms of
   the 10.6.
3. The car pass (workload 4), 14.3 ms. Its lanes run from dispatch to end (busy share 100%, no gaps),
   and their runs are on-CPU (`SPURS_LANE_CYC`: wall exceeds CPU by 2-4%). The lanes do not wait
   mid-pass at the scheduling level; any waiting inside the SPU code would be spinning, which shows
   as CPU.
4. The walker reaches the next user command 1.1 ms after the pass ends.

So the build phase is gated by `gFKsE`'s own CPU (workload 5 trails its kicks by ~1 ms), and the
car pass by SPU compute. In this window `gFKsE` never waits for `9qstY`. Whether workload 2, which
`9qstY` kicks, feeds the chain is not measured.

**No optimization prototype.** No single safe, substantial hotspot: the largest concentrated items
are ready-count stores (~0.3 ms of blocking a frame) and dispatch (~1% of `gFKsE`). The levers left
are broad: the recursive `func_009F90E4` family (~35-39% of `gFKsE`'s CPU, spread over many nodes),
lifted PPU code in general, and the car pass's SPU compute.

**Remaining attribution error.**
- Probes are 16-20% of a thread's CPU; they are subtracted by calibration, leaving up to ~3.5% residual.
- Exclusive time includes preemption outside HLE/syscall spans.
- Cross-fragment trampoline code counts under the caller.
- HLE/syscall probes read the cycle count twice, and that cost lands on the calling function (the
  lwmutex wrappers `func_01174764`/`84` look heavier than they are).
- The instrumented build is ~7% slower, and the timeline stretches frames.

### The recursive subtree is the scene renderer; native block copy (`GT5P_PPU_MEMMOVE`, measured)

**What the subtree is.** RTTI names its nodes (`scripts/rtti.py`).
- `func_009FA988`, `func_009FA7CC`, `func_009FA8CC` and `func_009FAAD8` are slot `+0x08` of
  `PDIScene::PassScene`, `PDIScene::Pass`, `PDIScene::PassSortable` and
  `PDIScene::GlobalEnvironmentList`.
- Below them are renderers: `GTRender::CarGraphics::Impl::CallShadowRender` / `CallNormalRender` /
  `CallNormalRenderWithWheels`, `GTRender::CarDriverRenderObj`, the course `WorldRendererBase`,
  `PDIScene::ModelSetRender`, `GTEngineVFX::VarietyParticleRenderer`, `GTCourse::AudienceManager`,
  `GTRender::AsyncCourseGadgetRenderer`, `PDIScene::PassShadowLV` and `PDIScene::DynamicEnvMapRender`.
- So `func_004CD73C` -> `func_009F90E4` is the PPU side of scene rendering: passes walking their
  renderers through virtual calls. It is not a script interpreter. Its time is spread over many
  renderer types with guest-visible side effects (command and job data, SPU kicks), so no single
  native boundary for the walk itself is justified by this evidence. Disassembly stays in
  `scratch/re/` (private).

**The coherent operation inside it.** The hottest leaves include the game's block copy
`func_00D42090` (`r3` destination, `r4` source, `r5` length, returns the destination), which is
`gFKsE`'s top exclusive function in the wide profile, called ~20,000 times a second there.
- Its own behaviour: 0-7 bytes are copied forward a byte at a time; longer copies choose their
  direction from the page offsets of source and destination, not their addresses. So for
  overlapping ranges it is not C `memmove`, and the result depends on its own order.
- It is self-contained: one entry, no calls, 64-bit and byte loads, and stores through the inline
  helpers (1,642 direct call sites, 5 tail sites).
- Next to it, `func_00D3121C` is an allocator wrapper. It is left alone: it touches guest heap state.

**Native path** (`src/gt5p_ppu_native.cpp`, hooked by the new required post-lift step
`scripts/ppu_native_patch.py` from `ppu_native_hooks` in `config/targets.json`, 01.04 only):
- It copies natively only what it can reproduce exactly: 0-7 bytes the same forward byte copy
  (overlap included), and longer copies only when the ranges do not overlap (then every order gives
  the same bytes).
- It also requires both ranges inside the inline span and no SPU-coherent line in the destination,
  since those stores go through `vm_write` and the lock line.
- Everything else runs the lifted body.
- Guest page faults are served by the same handler either way (it does not depend on the faulting
  code). One difference by design: some lifted paths read whole doublewords past the end of the
  source, and the native copy does not.
- `GT5P_PPU_MEMMOVE=0` runs the lifted body only, `1` native, `2` native plus a report every 5 s.
  The default was 1 here and is 0 since the next entry.

**Tests.** `scripts/test/ppu_memmove.py` builds the real lifted function from `generated/` beside the
native one, over simulated guest memory. The cases:
- every length 0-300 at the source/destination alignments;
- short overlapping copies;
- long overlapping copies, which must be declined;
- 20,000 random copies up to 64 KB;
- span edges and coherent lines.

Result: 51,495 native and identical (memory and `r3`), 792 declined with memory unchanged,
0 failures.

**Live** (`GT5P_PPU_MEMMOVE=2`, Monza, `m47-mm2`):
- 29,000-41,000 copies a second go native (17-22 MB/s): 0-7 B ~660, 8-64 B ~14,000-22,000,
  65-512 B ~11,000-15,000, 513 B-4 KB ~3,000, 4-64 KB ~1,900-2,900, over 64 KB ~50.
- Lifted fallbacks: 1,250-2,550 a second for coherent destination lines, and none for overlap or
  span.
- The race is visually normal.

**A/B** (same exe, interleaved, `GetThreadTimes`-based per-thread CPU from `gt5boot -Cpu` over the
30 s frame test; profile still the stale 0.3.3 one, so this is a same-exe experiment, not a release
figure):

| Route (pairs) | Setting | FPS | median ms | p99 ms | late | `gFKsE` | `9qstY` |
|---|---|---|---|---|---|---|---|
| Monza (3) | lifted | 48.77 (48.3-49.2) | 18.70 | 35.2 | 41.1% | 42.2% (41.8-42.5) | 45.7% (44.6-46.9) |
| Monza (3) | native | 48.97 (48.7-49.4) | 18.63 | 34.8 | 40.0% | 41.3% (40.6-41.9) | 44.5% (44.4-44.5) |
| HSR (2) | lifted | 55.85 | 16.75 | 34.7 | 7.7% | 46.2% | 44.4% |
| HSR (2) | native | 55.85 | 16.80 | 34.5 | 7.7% | 45.4% | 43.0% |

So both frame threads use 0.75-1.45 points of a core less (about 2-3% of their CPU), and frame rate
and pacing are unchanged within run-to-run noise. On the frame chain that is roughly 0.2 ms of
`gFKsE`'s ~9 ms build phase, too small to see in FPS. Process CPU did not move measurably. Race
clock: not measured (screenshot HUD times differ by run-to-run shot jitter only). Default on: it
is exact where it acts, has a rollback, and saves CPU; it is not a frame-rate gain. (Since changed:
off by default after review; see the next entry.)

**Not done.** Narrow, near-production root timing of `func_004CD73C`'s subtree (outermost spans
only) was not built. The frame-chain conclusions rest on the timeline and the wide profile, with
the error stated above.

### Frame-build attribution in a near-production build (`GT5P_PPROF_NARROW`, measured)

**Copy hook follow-up first.**
- The native block copy now reads each destination line's SPU-coherence bit just before writing
  that line. A line an SPU reserved meanwhile is written through the runtime's `vm_write8` (lock
  line, lost-reservation event), as the lifted per-store checks would route it. Mode initialisation
  is thread-safe.
- `scripts/test/ppu_memmove.py` adds deterministic interleavings (a line reserved between two pieces
  of a copy; a short copy whose second line is reserved as it is reached): 51,503 identical,
  792 declined unchanged, 0 failures.
- New `scripts/test/ppu_native_abi.py` follows every return point after the 1,287 `bl` call sites
  (both ways at branches, up to 400 instructions per path). It looks for reads of a register the
  native code leaves different (`r0`, `r4`-`r12`, `ctr`, `xer`, `cr0`/`cr1`/`cr5`-`cr7`):
  1,286 clean, 1 unresolved at the limit, 0 reads.
- One OPD (`0x018E0920`) makes the copy reachable through a pointer. Such callers cannot assume
  anything about volatile registers.
- What is not reproduced: the lifted code's store order and widths (a concurrent reader can see
  a different partial copy), and its doubleword reads past the source end (a fault there is not
  taken).
- So the hook is now **experimental and off by default** (`GT5P_PPU_MEMMOVE=1` enables it): the
  saving is about a point of a core with no frame-rate change.

**Method.**
- Only 40 lifted functions are wrapped (`scripts/diag/pprof_patch.py --all --range ...`:
  `009AE104`, `004CD73C`, `00DE02F4`, `009AC4C0`, `00782D2C`, `0027640C`, `00277A58`, `009F90E4`, `009FA988`, `009FA7CC`, `009FA8CC`, `009FAAD8`, `00A1920C`, `009FA66C`, `009FA5F0`, `0030ECF4`, `0030E690`, `00309740`, `002CE5B8`, `0031D010`, `0031D5BC`, `0031DF34`, `0044A260`, `00A15370`, `004A7B54`, `00F04560`, `00F04004`, `00F03D1C`, `00F03980`, `00EFCA30`, `0048EE34`, `00496EDC`, `00A030BC`, `0048EB78`, `0067E764`, `006801D0`, `00185E20`, `009BB004`, `001868EC`, `00183994`): the frame loop, the frame organizer's slots, the
  scene root and its passes, the renderer entries (car, driver, course/world, model sets,
  particles, environment maps, audience, gadgets, glare), the UI contexts and `9qstY`'s two largest
  subtrees.
- Everything else stays in its normal optimized, profile-guided form (`build_narrow`, PGO auto on,
  as `build/`).
- `GT5P_PPROF_NARROW=1`:
  - spans use QPC for elapsed time and read the thread's cycle count;
  - the cycles are converted to CPU time only with that thread's own cycles per CPU-second over
    the same window, from `GetThreadTimes` (tick error ~1.6-1.8% of the window CPU);
  - import, syscall and dispatch spans are off;
  - frames come from the producing thread's own `sys_cond_wait` returns (the build waits there for
    the walker to reach the frame's user command);
  - root spans are logged per thread, so each root is placed inside its frame's build phase.
  `scripts/diag/pprof_narrow.py` reports it.
- Self time = inclusive minus wrapped children, so it includes all unwrapped code below. Self
  times add up; nested inclusive times do not.
- Probe cost ~0.42 us a call, 0.06-0.15 ms a frame. Over the 30 s Monza frame test the armed run
  measured 48.6 FPS and an unarmed run of the same exe 47.1 (run-to-run spread).

**Monza** (`scratch/pv/m50-nar.csv`, `.report.txt`; 5 s, 194 frames, frame period median 24.8 ms
in this heavy stretch):
- `gFKsE` build phase: median wall 10.2 ms, CPU 8.67 ms (p10-p90 7.5-10.0).
- Scene root `func_004CD73C`: wall 4.86, CPU 4.35 ms a frame, a median 48% of the build, starting
  3.7 ms into it.
- Per-car rendering spreads over several categories (self CPU per frame): `CarDriverRenderObj`
  0.68 (51 calls), `CallNormalRenderWithWheels` 0.59 (30.5), `CarRenderer` +0x20 0.65 and +0x1C
  0.34 (16.2 each, once per car), `CallShadowRender` 0.32 (45.7), `CallNormalRender` 0.14. About
  2.7 ms in all, the largest group.
- Then particles 0.58, the frame organizer slot +0x30 0.88, UI render context 0.75, model sets 0.41,
  environment parameters 0.39, course 0.29, gadgets 0.26, audience 0.17.
- No category exceeds ~0.9 ms self (~10% of the build).

**Car list** (`m50-narcl`; 297 frames, period 16.8 ms):
- Build wall 8.85, CPU 6.47 ms.
- The scene root is only 1.58 ms CPU (19% of the build).
- The UI render context (`mRenderContextPS3` +0x190, inside `MENU::MenuGameObject`) has 3.14 ms of
  self CPU, about half the build. A wide locator capture (`m51-ppcl`, older instrumented build)
  shows it is another polymorphic walk (`func_005BD5B8` -> indirect calls into widget functions),
  flat beneath: the thread's top exclusive function is 1.9% of its CPU.

**Candidate checked: driver bone composition.**
- `func_002FD96C`, a call-free leaf under `CarDriverRenderObj` (4x4 matrix compositions over 128-byte
  records, AltiVec), is the largest compute leaf found: about 0.46 ms a frame at Monza (wide-profile
  share of the narrow self time).
- Its lifted code is already SIMD (`mulps`/`addps`). What remains is per-operation byte-swaps and
  spills of the big-endian vector registers.
- A transform holding the vector registers in locals (written back around calls and returns) was
  exact: 3,000 randomized runs, 2,796 executing the loop, 0 differences. But it compiled to more
  spills (984 memory moves against 713, 283 swaps against 278) and timed 1.00x, so it was dropped.
- A hand-written kernel could save at most ~0.4 ms a frame (~2% of a frame), with a full semantic
  re-derivation of the function. Not done.

**Conclusion.** In both scenes the frame build is the main thread's own CPU, spread over many
renderer or widget categories, none above ~10% of the build. The concentrated items found (block
copy, ready-count stores, dispatch, the bone leaf) are each 1-5% of it, and the lifted vector code
is already SIMD. The common cost is the lifter's representation: big-endian vector registers with
per-op swaps and spills, and registers in memory. That is a lifter-wide change, not a
per-function native boundary.

### The car SPU pass in normal play: composition, and the natives' interrupt check (measured)

**Configuration.** `build/` (0.3.4, stale 0.3.3 PGO profile). Car batch off, copy hook off, all other
defaults. Lane CPU and composition come from `GT5P_SAMPLE=8 GT5P_SAMPLE_GRAIN=16` (per-thread tables;
the sampler only suspends threads, it does not change the SPU execution path) plus
`SPURS_LANE_CYC=1`. Diagnostic switches that change execution (`SPU_IBHIST`, regpromo check modes,
...) were not used. New analyzer `scripts/diag/lanecomp.py` groups a workload's lane samples into
classes:
- car-body lifted code, by local-store region;
- native kernels;
- DMA and copies (including the CRT memcpy charged to its caller);
- lifted call/return dispatch;
- lock-line and atomics;
- scheduling and waits;
- other.

**Sampler check.** At Monza (`m53-samp`, 48.8 FPS, so the observer cost is small) workload 4's four
lanes measured 40% CPU each, against 37% of their samples outside waits.

**Size.** Workload 4's lane time is 31-33 ms per frame summed over its four lanes, ~8 ms per lane, in
runs of 2.4-12 ms. Wall exceeds CPU by 2-4%, so a run is not blocked. At Monza that is about 40% of
a 20.5 ms frame, and with the frame build the pass is on the serial chain.

**Monza: composition of the lanes' busy time** (rounds 14-16 of `m53-samp`):

| Class | Share |
|---|---|
| Lifted car-body code | 50% |
| Lifted call/return dispatch | 11% |
| Native kernels | 10% |
| DMA and copies (`mfc_do_transfer` 5.7%) | 9.3% |
| Interrupt path (`spu_smc_microstep` interpreting the job manager's generated register save/restore stub 2.0%, `spu_irq_regs_maybe_restore` 2.1%, the policy module ~3%) | ~7-8% |
| Lock line and atomics | 4.4% |
| Other images | 2% |

- The lifted body is spread over ~40 functions in two main clusters.
- **Cluster A**, LS `0x9400`-`0xA400`, ~12%: integer and shuffle heavy (unpacking).
- **Cluster B**, LS `0xB800`-`0xD400`, ~20%: a software-pipelined multiply-add loop over indexed
  matrix loads (`0xCC00`-`0xCD2C`, skinning-like), then cross products with reciprocal square root
  (`0xCD30`-, normals/tangents), and loads/stores with shuffles (packing).

**Guest waiting.** The body has a 2,400-iteration decrementer back-off (`0x45F8`-`0x4610`) followed by
a DMA re-fetch and re-check, plus GETLLAR/PUTLLC retry sequences (`0x4258`/`0x4290`). The back-off and
`rdch` together are ~2% of busy time; atomics are within the 4.4% lock-line class. So polling is
small: the lanes compute.

**Car list** (`m54-sampcl`, lanes ~75% busy):

| Class | Share |
|---|---|
| Lifted body | 55% |
| Native kernels | 17% |
| Dispatch | 9% |
| DMA | 7% |
| Other | 9% |

Cluster A is 17%, cluster B ~13%, and the lifted `0xF970` function **8.8%**, although a native
kernel covers it.

**Why the kernels stand aside: the interrupt check.**
- Every car-body kernel (`0xAF88`/`0xB210` cull, `0xAD30` transform, `0xF970`, `0xA3C0`, `0xC440`)
  declined whenever an SPU interrupt was pending at its entry.
- DMA completes at once here, so the tag-update event is usually pending.
- `GT5P_NATIVE_F970_STATS=1` (new, off by default) counted 34,000 declines a second for
  "interrupt pending" against ~230 native calls on the car list (`m55-f970cl`): the kernel ran for
  0.7% of its calls.

**Prototype: `GT5P_NATIVE_IRQ_DEFER=1`** (experimental, off by default; `src/gt5p_native_cull.c`
`nc_irq_blocks`).
- The kernels run with an interrupt pending, and it is taken at the next trampoline hop of the lifted
  code that follows (as the car batch's interrupt exit does).
- The kernels never read interrupt state apart from this check. Whether moving the handler after a
  kernel's work is equivalent was argued from hardware asynchrony, not measured (see the next entry).
- Tests:
  - `native_cull.py --expand --irq` with deferral on: the natives run (1.94x / 2.89x) and results
    are identical to the lifted code.
  - `native_spu_extra.py` (`0xF970`/`0xA3C0`/`0xC440`): all bit-exact. This test needed the runtime
    include path and geotrace stubs, a regression since the geotrace commit, now fixed.
- Live: `0xF970` runs natively for 100% of calls (`m56-defercl`, 0 declines). The race and the car
  list render normally, and the race HUD time at the same screenshot is within its usual jitter.

**A/B** (same exe, interleaved, three pairs each, `m57-*`, `scratch/ab_irq.py`):

| Route | Deferral | FPS | p99 ms | late | workload 4 lane ms/frame | mean run ms |
|---|---|---|---|---|---|---|
| Monza | off | 48.87 | 37.7 | 40.0% | 32.96 | 4.97 |
| Monza | on | 49.05 | 34.8 | 39.2% | 31.55 | 4.71 |
| car list | off | 54.68 | 34.6 | 9.2% | 31.20 | 10.66 |
| car list | on | 54.56 | 34.8 | 9.0% | 31.66 (29.6-29.9 without one 35.5 outlier) | 10.73 |

So workload 4's lane time is ~4-5% lower (~0.35 ms of each lane's ~8 ms a frame). The frame threads'
CPU and the frame rate are unchanged within noise. That is not the ~1 ms target. It stays off. (Since
corrected: with matched intervals the reduction is -3.2% at Monza and none on the car list, and the
equivalence of moving the handler after a kernel is not established; see the next entry.)

**What a ~1 ms saving would take.** Shared runtime classes:
- dispatch 11%;
- DMA 9%;
- interrupt path ~8%. Its generated save/restore stub is interpreted on every interrupt, so a native
  replay of recognised stubs is a contained runtime change, worth ~2-3%.

Each is a few percent and architectural; dispatch has already been worked twice. The only single
target near 1 ms is cluster B (~20% of busy time: skinning-like blending, normal generation,
packing) as native kernels with the established capture-and-bench workflow. That is about 1,800 SPU
instructions over several functions, i.e. a multi-kernel project.

### The pending interrupt at the car kernels: what it is, and delivering it first (measured)

**Correction to the previous entry.**
- `GT5P_NATIVE_IRQ_DEFER` moves the interrupt handler after a kernel's work. Its offline checks
  (`native_cull.py --irq`, `native_spu_extra.py`) used a stub dispatcher with no handler, so they
  show only that the kernels' arithmetic and outputs do not depend on the interrupt state. They do
  not show that the handler's order relative to the kernel is equivalent.
- The "legal timing" argument for deferral is therefore unproven for an already-pending event. The
  switch stays experimental and off.
- Re-summarised with lane intervals wholly inside each run's CPU/frame window (`scratch/ab_irq.py`,
  real interval lengths), the deferral A/B is smaller than first reported:
  - Monza workload-4 lane time: 30.74 -> 29.75 ms a frame (-3.2%);
  - car list: 34.57 -> 34.92 (no reduction; the outlier run is kept).

**What is pending.** New gate counters (`GT5P_NATIVE_IRQ_STATS=1`) and a per-thread count of
interrupts taken in the runtime (`g_spu_irq_takes`, `spu_drain.c`) show the following on the car
list:
- the event pending at every kernel entry is **stall-and-notify (0x2) only**, never tag update;
- it is pending because the runtime deliberately holds stall-and-notify interrupts for a few drain
  hops (`SPU_SN_DEFER`, GT5 default 4). That models the MFC's asynchronous list processing; Phase 19
  found immediate delivery froze the car list.

So the lifted code takes it at its own fourth hop, a few iterations into the kernel's loop.

**`GT5P_NATIVE_IRQ_SERVICE=1`** (experimental, off by default; `nc_irq_gate`, `src/gt5p_native_cull.c`;
`scripts/spu_native_patch.py` now lets every hook form leave through the trampoline):
- A kernel that finds an interrupt pending sets `ctx->pc` to its own entry and returns -1. That is
  a branch to itself through the trampoline: a hop, where the runtime's normal path runs
  (`spu_take_interrupt`, the job manager's handler, the register save, SRR0 = the entry, and the
  unwind back).
- It repeats that hop while the runtime still holds the interrupt (up to 8), then runs natively once
  re-entered with nothing pending.
- If the interrupt is not delivered in 8 hops, or a new one is pending, it runs the lifted code.

Live, car list (`m61-svc1`):
- all 347,965 requests a 5 s window were delivered after exactly 3 further hops (4 in all, matching
  `SPU_SN_DEFER`) and re-entered clear;
- `0xF970` ran natively for 100% of calls;
- interrupts taken: 205,542 a 5 s window, against 203,000-204,000 with the switch off. Aggregate
  counts cannot show that no event was lost or duplicated (that inference is withdrawn); the take
  counter is per host thread and does not identify the context or the event.

**What this does and does not establish.**
- The interrupt is delivered by the runtime's own mechanism, but the self-branch hops consume the
  hold without the guest work that normally runs during it. So the kernel's first iterations move
  from before the handler to after it: a reordering, not the original timing (immediate delivery
  froze GT5 before). The preferred route is to keep the original delivery boundary: run the lifted
  prefix to its hop and handler, and continue natively from the post-handler state.
- Not established: the handler's LS read/write sets against the kernels' ranges, and per-event
  (rather than aggregate) delivery accounting under scheduled mid-kernel events. The offline
  benches have no handler.
- It stays off by default until those are measured.

**A/B** (`GT5P_NATIVE_IRQ_SERVICE=0/1`, same exe, interleaved, three pairs each, `m62-*`; lane
intervals matched to the CPU/frame window, outliers kept):

| Route | Service | FPS | p99 ms | workload 4 lane ms/frame | mean run ms |
|---|---|---|---|---|---|
| Monza | off | 48.60 | 38.8 | 30.70 | 4.23 |
| Monza | on | 48.90 | 35.2 | 29.88 | 4.19 |
| car list | off | 54.72 | 34.8 | 33.89 | 10.65 |
| car list | on | 54.73 | 40.0 | 32.69 (one run 35.47, with a 50.5 ms p99) | 10.18 |

Lane time is ~3% lower and frame rate, frame-thread and process CPU are unchanged within noise. The
existing kernels now run, but they were never a large share. The new cluster-B kernels (previous
entry) still need writing; with this switch they would actually be entered.

### The car skinning routine as a native kernel (`GT5P_NATIVE_SKIN`, measured; default off)

**What the routine is.** Body b0196FF40's stage at 0x8E80 calls, with `bisl`, one of three
entries chosen by the batch's mode: 0xC740 (positions only), 0xC760 (positions and normals) or
0xC778 (a third table variant, never entered at Monza: left lifted). The setup (0xC790) picks each
group's blocks through code-address rows at 0x116F0-0x117A0. Derived with a new tool,
`scripts/diag/spu_symbolic.py`: it replays a captured call concretely but carries every float lane
as an expression, so a software-pipelined block reads in its exact operation order (`--let`,
`--summary`, `--blocks`, `--model`).
- Inputs: r3 bone table (a bone is three row quads of a 3x4 matrix), r4 weight quads (one weight
  per vertex of a group per bone or step), r5 halfword stream (a bone's byte offset; bit 2 =
  another follows), r6 4-halfword steps (one bone per vertex; vertex j takes halfword 1, 0, 3, 2;
  lane 3's bit 2 = another step), r7 one control byte per group of four vertices, r8/r9 positions
  and normals, rewritten in place.
- Control (low four bits): 6 a weighted blend of shared bones, 10 of a bone per vertex, 4 one
  shared bone, 2 one bone per vertex, 0 the previous one-bone group again, 8/12/14 the end.
- Blend: `fm` with the first weight, then `fma` per bone, per row quad. Position: x' = (w + m0x
  px) + m0z pz + m0y py, each a fused step. Normal: rows' cross products dotted with n, length
  x^2 + y^2 + z^2, `fi(l2, frsqest(l2))`, n.w passed through. One-bone groups round the other
  product of each cofactor and add the z term first. The stored p.w lanes are pipeline leftovers
  (v3.x', v3.y', v0.y', +0; the positions-only entry stores each vertex's z' except in its last
  group). An address word carries the neighbouring halfword's two low bits into bits 16-17.
- `--model` reproduces every output word of all 47 Monza captures (24 + 24 states; the one
  exception is the declined case below).

**The kernel** (`src/gt5p_native_skin.c`, `src/gt5p_native_skin_kernel.h`, RET hooks at 0xC740 and
0xC760): typed SSE, matrices as row quads per vertex, then transposed so the transform, cofactors
and normalisation run one vertex per lane; built twice, for the plain copy's double-rounded fma and
the FMA copy's fused one. It plans the whole call first and writes nothing unless it can do all of
it. Declined (lifted code runs):
- an odd control or flag value: the lifted routine would branch to a computed address;
- a repeat (0) after a blended group: the lifted CF38 then reads leftovers of another layout
  (seen once in 47 captures, a 2-group call);
- r6 not on a quad: the setup primes the first per-vertex step from the unrotated quad at r6
  (found by the rebase expansion; every captured call starts on a quad);
- unaligned or wrapping ranges, any overlap of outputs/stack frame with what is read, more than
  64 bones in a group;
- a NaN result. A NaN's sign and payload depend on operand order and instruction form, which the
  lifted copy leaves to the compiler (the SPU has no NaN), and `frsqest`/`fi` read a NaN length's
  bits. The outputs are backed up and put back; every non-NaN result is the same in either order.

Live-outs: the routine restores r80-r127, r1 and r0 and never writes r3; the 50 frame quads it saves
are written identically. r2 and r4-r79 are not reproduced: the wrapper at 0x8EE8 and the stage
loop it returns to (0x5548 -> 0x53D8) write each before reading it.

**Interrupt pending at entry: resume after the lifted delivery.** A stall-and-notify is pending at
~99.5% of Monza entries (the runtime's `SPU_SN_DEFER` hold). The entry hook then arms: it saves the
entry registers and copies what the routine can read in its first hops (stream heads, the first 12
weight quads, groups 0 and 1's positions and normals, the bones of the first 12 entries and steps),
and the lifted routine runs, taking the interrupt at its own hop through the runtime's own path.
Jump hooks at the accumulation and post blocks (`gt5p_skin_blk`, `gt5p_skin_post`) resume natively
from the saved registers once the take has happened (`g_spu_irq_takes`), nothing new is pending,
at most 8 blocks and one post block have run, and the copied inputs are unchanged. The first post
block stores only pipeline leftovers, into group 0's slot (group 0's real values come with the
second): that slot is put back as copied before the kernel. Otherwise it disarms and the lifted
routine goes on. So the handler runs at the same point after the same guest work as without the
kernel; what was read before it is checked unchanged after it, and the rest is read after it in
both. `GT5P_NATIVE_SKIN_RESUME=0` declines instead. Not covered by the checks: the handler's
writes to anything the lifted routine read before the take but the copy misses (argued from the
blocks' loads, not measured: the copy is sized for the first 8 blocks), and events other than
stall-and-notify (never armed).

**Offline checks** (`scripts/test/native_skin.py`, lifted reference `-DNC_SKIN_FORCE_OFF`, both
arithmetic modes, local store and every register but r2/r4-r79): bit-identical on
- 816 states (seed 1) and 1,584 (seed 2): the captures plus count/tail cuts, rebased starts (any
  kind first), bone indices with address bits, LS-wrapping bones, aliased outputs, NaN, infinity,
  denormal, zero and large inputs; 413 and 773 native calls (55,856 / 102,901 groups);
- an interrupt pending throughout: all declined;
- a simulated stall-and-notify taken at hop 1, 2, 3, 4 and 6 (`BENCH_SN_HOPS`): 47, 47, 30, 23 and
  19 of 48 armed calls resumed; with the handler flipping a word (`BENCH_SN_POKE`) of group 0's
  positions or normals or the first weights, the change is caught and the lifted code goes on;
  a later group's word is read after the handler in both.
Offline speed: 0xC760 1.76x (double) / 1.92x (fused), 0xC740 3.1-3.3x.
`native_spu_extra.py` and `native_cull.py` still pass.

**Measured** (`scratch/ab_skin.ps1` / `.py`, prefix m65; same exe, built with the stale 01.04 PGO
profile, so no claim against a release; `GT5P_NATIVE_SKIN=0/1` interleaved, interrupt policy
decline; FPS, pacing and workload-4 time over the same union of `[lane-cyc]` intervals; a new
runtime counter, `SPURS_LANE_CYC` "w4 pass", times each pass from dispatch to its last lane):

| route | skin | FPS | p99 ms | late % | W4 lane ms/frame | W4 pass ms | cores |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Monza | off | 46.72 / 51.08 / 51.00 | 35.2 / 30.5 / 30.7 | 51.4 / 37.7 / 36.5 | 34.37 / 28.90 / 28.88 | 4.77 / 4.14 / 4.16 | 6.26 / 6.25 / 6.38 |
| Monza | on | 50.84 / 50.36 / 51.12 | 30.5 / 31.6 / 32.0 | 37.1 / 41.0 / 36.1 | 28.95 / 29.20 / 28.82 | 4.25 / 4.26 / 4.19 | 6.41 / 6.40 / 6.44 |
| car list | off | 56.49 / 55.76 / 55.99 | 34.5 / 35.2 / 34.5 | 6.4 / 6.9 / 6.7 | 32.86 / 32.18 / 31.72 | 8.37 / 8.47 / 8.24 | 3.73 / 3.51 / 3.47 |
| car list | on | 55.62 / 56.40 / 55.41 | 35.5 / 34.6 / 44.6 | 7.1 / 6.6 / 7.3 | 32.23 / 32.21 / 32.58 | 8.54 / 8.28 / 8.65 | 3.54 / 3.47 / 3.57 |

- Monza on: ~35,000 native calls a run (5.8M groups), ~95% of them resumed after the take; no
  "inputs changed", "new event" or kernel declines live. Off run 1 is an outlier (kept); against
  the other two, workload-4 lane time, pass time, FPS and pacing are unchanged within noise.
- Car list: the routine runs ~60 times a second there, and every armed call met a second post
  block before the take: 0-459 native calls a run, no resumes. No change.
- Why so little: from the offline per-group times (~0.37 -> ~0.21 us) and ~100,000 native groups a
  second, the saving is ~0.3 ms of workload-4 lane time a frame at Monza (~1%), inside run-to-run
  noise, and each resumed call still runs the lifted setup and first group. The routine is a much
  smaller share of the live pass than the earlier cluster-B estimate suggested.
- Default off (`GT5P_NATIVE_SKIN=1` enables it). Open: the third variant (0xC778); 2.11's body
  (b017BD780) not checked; a fresh PGO profile was not made (no gain to claim).

**Limits of the above (coordinator review, same day).** Parked off; not extended.
- The resume path is not established equivalent in production. After a first post block,
  `sk_block` exempts group 0's whole output slot from the change check, restores it as copied at
  entry, and replays: a real handler's write to that slot after the pipeline's store would be
  ignored and erased. The poke tests use a synthetic handler (clear the event, count a take), not the
  job manager's. And the kernel rewinds to the saved entry state rather than continuing from the
  post-handler state, so "bit-exact" holds for the offline harness, qualified by that read-set
  argument and the handler's effects.
- At Monza workload 4 is dispatched ~1.7-1.8 times per presented frame (`w4_pass_per_f`); the mean
  pass (~4.2 ms) is one dispatch, not the frame's workload-4 critical tail (`w4_pass_ms_f`, ~7.3 ms a
  frame, is the sum). A critical-path claim needs frame-linked release and completion, not a pass
  average.
- The skin hit and group counts in `scratch/ab_skin.py` total the whole log (the stats lines carry no
  time), while the timing uses the interval union, so they are not aligned: do not project live
  savings from them. The runtime's pass report exchanges the count and the sum separately while
  lanes may report concurrently, so small differences in it are not precise.

### Workload 4 re-attributed, and what removing SPU block transfers buys (measured; stopped)

**Attribution fixes** (`scripts/diag/lanecomp.py`):
- `--exe`: function extents from the exe's `.pdata`; it refuses a map whose timestamp is not the
  exe's and prints the exe's hash. A sample inside an unwind range with no map symbol is
  `unknown@`, outside every range `nounwind@` (labelled, not charged to the function before it).
  Folded functions (~1,900 map addresses carry several names) are reported as alias groups.
- `--wid 4`: the `GT5P_SAMPLE_WID` table (samples of whichever lane is running workload 4).
- `--entries lo-hi`: every lifted body function with an LS start in a range, each by its own extent.
- Bug fixed: a sampler header of another form (`tid=w4 cpu=lanes`, `raw:`) left `cur` on the thread
  before it, so the workload table's samples were charged to that thread.
- The earlier cluster-B figures cannot be re-resolved: their exe and map were overwritten by later
  builds (the new check would refuse them).

**Capture** (`m66-prof`, default policy: skin, interrupt service and deferral off; exe sha256
`1bef9cc11f9d7e76`, commit a392651, copied with its map to `scratch/prof/m66/`; Monza race rounds
14-15, `GT5P_SAMPLE=8 GT5P_SAMPLE_GRAIN=16 GT5P_SAMPLE_WID=4`), workload 4:

| Class | Share |
|---|---|
| Dispatch: `spu_indirect_branch` 13.4%, `spu_drain_call_impl` 8.9%, `spu_ib_direct_ok` 1.3% | 23.7% |
| Lifted body | 22.3% |
| DMA and copies (`mfc_do_transfer` 11.6%, `spu_rdch` 5.5%, `spu_wrch` 1.9%) | 19.0% |
| Native kernels | 12.2% |
| Interrupt path (`spu_irq_regs_maybe_restore` 5.6%, `spu_smc_microstep` 3.7%) and other | 12.3% |
| Lock line | 6.9% |
| Unattributed (no unwind data / no symbol) | 2.5% |

- **Profile versus skin.** The LS bucket 0xB800-0xD400 is 9.5%, of which the skinning routine's blocks
  (0xCAB0-0xD290) are ~1.9%; the rest is 0xBB18 (4.3%), 0xC318/0xC35C (2.2%), 0xBD98 (1.1%). The
  earlier "cluster B ~20%" (and "the routine ~9%") was a bucket by start address with nearest-symbol
  resolution over other code, not this routine: the ~1% A/B result above is what 1.9% predicts.
- **Transfers.** A new runtime count (`SPURS_LANE_CYC`, per-thread `g_spu_hops` from `spu_tlc`,
  attributed per lane run): ~268,000 trampoline transfers per frame in workload 4, ~430 interrupt takes.
  `SPU_IBHIST` (changes timing, not counts): the top targets are the body's software-pipelined loop
  heads (0x9500 alone 18.8M in a ~10 s window, then 0xBB18, 0xC318, 0xBAE0, 0xBD98, 0xCD30, 0x9138,
  0xCAB0, 0xCF38). 0x9500's loop closes with `binz $r31, $r23` (r23 = `selb` of two `ila` constants),
  each iteration ~25 instructions plus a full transfer and lookup. `scripts/spu_ib_direct.py` already
  emits a guarded `switch` for exactly these sites; its runtime switch is off above four CPUs.

**What the transfers cost the frame** (`m67`, same exe, `SPU_IB_DIRECT=0/1`, two interleaved pairs,
`scratch/ab_env.py`, matched lane intervals, CPU from thread times):

| ib_direct | W4 transfers/frame | W4 lane ms/frame | W4 pass ms/frame | lane cores | process cores | FPS | p99 ms |
|---|---|---|---|---|---|---|---|
| off | 268k / 268k | 29.38 / 29.42 | 7.41 / 7.42 | 3.39 / 3.42 | 6.34 / 6.40 | 50.88 / 50.44 | 31.4 / 31.8 |
| on | 128k / 144k | 25.60 / 27.86 | 6.46 / 7.02 | 3.33 / 3.31 | 6.26 / 6.30 | 50.28 / 50.96 | 31.5 / 31.6 |

Halving the transfers removed ~9% of workload 4's lane time (~2.7 ms a frame) and ~0.67 ms of summed
pass time a frame, and the frame rate and pacing did not move; process CPU fell ~0.09 cores. That is a
measured negative result for this reduction in this configuration, not proof that every workload-4
pass is off the critical path: there are 1.4-1.7 passes a frame (one "on" run had 1.38, the others
~1.7), they overlap other work, and timing varies between runs; how the frame depends on them is
unknown. Nor is it a linear bound on what register or region fusion could do. All four runs are in the
table. With no evidence that further transfer removal reaches ~1 ms of frame time or material CPU,
the experiment **stopped before a prototype**, as the coordinator's rule requires. On four logical
CPUs `SPU_IB_DIRECT` is already on by default (+8-12% FPS measured earlier).

On the profile correction: the old bucket mixed other routines, its parser charged one table to the
wrong thread, and its binaries are gone, so its 20% cannot be re-derived; 1.9% is one sampled share
with sampling error, consistent with the skin A/B but not a precise proof of the offline saving.

**Open (the architecture decision).** What gates the Monza frame at ~50 FPS is not established at
normal speed: the workload-4 reduction did not help; the PPU build (`gFKsE`), the FIFO walker or
present, or the job ring's release order are candidates. A frame-linked release/completion record
(not pass averages) is needed before choosing the next target.

### The Monza frame chain at normal speed (`GT5P_FRAMEREC`, measured)

**The record** (`src/gt5p_framerec.cpp`, runtime hooks `include/ps3emu/framerec.h`, analyzer
`scripts/diag/framerec.py`). `GT5P_FRAMEREC=<start s>,<length s>` arms a NULL-unless-armed hook
(off: one load and a predicted branch per site). Each event is one QueryPerformanceCounter read and a
store into the calling thread's own preallocated buffer (`GT5P_FRAMEREC_MAX` events a thread,
default 262,144, 24 bytes; 256 thread slots allocated on first use while armed): no lock, formatting
or disk until the window closes; overflow is counted per thread and the analyzer cuts the analysis at
the first full buffer. No per-walk thread-cycle queries (unlike `PS3_TIMELINE`/`GT5P_FRAME_LOG`), no
per-draw or per-DMA events. Events: PPU syscalls/HLE calls over 20 us (number, first argument),
SPURS ready-count stores (PPU and SPU), pool passes (dispatch, last lane), lane runs, joins, user
commands raised/delivered, flip requests, the walker's idle waits (with its FIFO offset and `put`),
frame-set submits (replay wait, GPU fence wanted/completed, go), replay start/end (fence value),
Present entry/return (sync interval, HRESULT), vblank. The file carries the QPC rate, the window,
thread names and the relevant environment; exe and map are copied by hash beside it
(`scratch/prof/m68`, `m69`). A cycle is the walker's arrival at user command 0 to the next: the
title's frame thread `gFKsE` blocks (syscall 107 on object 5) until that command is delivered.
Edges are matched by thread and order (fence values, command values), not by nearest timestamp;
unmatched ones are counted.

**Configuration** (same exe for all runs, sha256 `d2178d96ffb313c0` in `scratch/prof/m69`; race route
Tab 1 / Track 2 / Car 37 with the throttle held, no frame test or renderer profilers; window
129-149 s after launch, RaceStart+~4 s, the heavy full-field phase): vblank 59.940 Hz, Present sync
interval 1 (vsync), no frame generation, speed 1. Game clock against wall: the HUD timer advanced
10.084 and 10.100 s between window shots 10.107 and 10.103 s apart (file times): 0.998, 1.000.

**Observer cost.** Same exe, race phase 5-s present counts summed over the same windows: unarmed
1,369 frames, armed 1,366 (process CPU 6.43 vs 6.33 cores over 30 s). ~1 million events in 20 s
(~1,200 a frame, mostly ready-count stores); `gFKsE` and one lane filled their buffers ~0.7 s before
the window's end (cut).

**Chain, Monza heavy phase** (`m69-B`, 892 cycles, 46.1 a second, ib_direct off; ms per cycle,
mean / median / p90):

| | all | late (>20 ms, 555) | others |
|---|---|---|---|
| cycle | 21.67 / 20.97 / 26.74 | 23.94 / 22.92 / 28.14 | 17.93 / 18.04 / 19.66 |
| walker busy (recording, walking) | 14.74 / 14.45 / 18.44 | 16.16 | 12.40 |
| walker waits in SPU job rings | 3.68 / 3.82 / 7.06 | 4.45 | 2.40 |
| walker waits in the main ring | 1.46 | 1.23 | 1.84 |
| walker waits for new commands (after `u`) | 0.84 | 0.83 | 0.86 |
| walker waits for the GPU fence / the replay | 0.71 / 0.25 | 0.89 / 0.38 | 0.40 / 0.02 |
| replay start to Present (parallel) | 14.34 / 13.53 / 19.12 | 15.61 | 12.26 |
| `gFKsE` blocked > 2 ms (slack) | 11.68 | 13.99 | 7.87 |

- The walker (`present` thread) is the chain: the frame thread spends over half of each cycle blocked
  waiting for the walker to reach the user command, the replay runs behind it, the GPU fence and
  replay waits are small. The walker's busy time is CPU: its thread used ~63% of a core in a
  sampled run, ~14.8 ms of a 23.5 ms cycle there.
- SPU-ring waits co-occur with w6's lanes (running at the end of 15,620 of 15,719 waits, 3.7 ms a
  cycle); with w4 for only ~1.4 ms a cycle, although w4 runs ~40 ms of lane time a cycle. A
  co-occurrence, not a proven dependency.
- First record (`m68`, an earlier build, 42.6 a second): the same shape (walker busy 15.4, SPU-ring
  waits 3.6, GPU fence 1.2, replay wait 0.9).

**The perturbation** (`m69-C`, same exe and window, `SPU_IB_DIRECT=1`, 900 cycles): w4 lane time
40.0 -> 37.2 ms a cycle (-7%), cycle 21.67 -> 21.59 ms, walker busy 14.74 -> 14.77, SPU-ring waits
3.68 -> 3.51 (those coinciding with w4 1.38 -> 1.13). The saved car-pass work became slack: the walker
seldom waits for it. That is why the frame rate did not move in the `m67` A/B.

**Car-list control** (`m69-D2`, 898 cycles): display-bound, 59.93 presents a second (vblank 59.94):
cycle 16.69 ms, walker busy 7.23, SPU-ring waits 5.44 (co-occurring with w4, 5.39), no GPU or replay
wait. There the walker does wait on the car pass, but the display caps the rate.

**What the walker's busy time is.** The renderer profilers of the `m67` runs (profilers on, so
inflated; proportions only): recording at ~1,800 draws a frame, `draw_indexed` 7.7 ms a frame
(upload 3.1), index finish 2.0, GPU vertex finish 1.9, constants 1.2, record 0.7; the rest walking
and method decode.

**The next boundary (an architecture decision, not prototyped).** Move per-draw recording off the
walker: the walker decodes the FIFO and captures each draw's state; workers turn draws into the
frame set's records (vertex/index/constant copies and uploads, pipeline lookups) in parallel,
appended in FIFO order. Contract: every guest byte a draw reads must be copied before the walker
lets the producer reuse it, i.e. before the walker passes the next semaphore release, label or
report write, flip or ring wrap that the guest or an SPU job could be waiting on (the walker drains
its workers at those points, and at frame-set submit); render-target and texture state stays on the
walker; caches shared by workers (vertex cache, pipeline tables) need ownership or locking. Expected
removable time: most of the walker's ~10-12 ms of recording a cycle, until the next bound, the replay
thread (~14.3 ms a cycle, ~84% inside D3D12 calls by an earlier profile) plus the GPU, at roughly
15-16 ms (vsync caps at 16.7). Unknown: how many such drain points a frame has (labels and reports
are not in the record), which decides how much recording can overlap.

### How much the walker's draw preparation can buy, and drain points (measured; prototype not built)

**Recorder and analyzer corrections** (coordinator review):
- The pool is allocated and touched 3 s before the window, threads take 32k-event chunks with one
  atomic add (no per-thread cap), and closing uses a writer protocol instead of a sleep: each writer
  marks its own slot busy before it checks the window is open; the closer clears "open" and waits for
  every slot to be idle before reading (`#quiesce` in the file: 0.0 ms, 0 writers busy in both runs
  below; 0 dropped; 95-103 of 128 chunks used).
- New drain-point counts, incremented only while armed by the walker's thread and emitted once per
  user command (`C` events): get publications, label writes (0x1D70/0x1D74), reports, reference
  writes, guest copies, main-ring wraps, jumps into IO >= 16 MB, calls, indexed and array draws,
  surface setups.
- The analyzer now names what it measures: "idle waits at IO >= 16 MB" are the walker's outer
  kick-event waits while it stands in an SPU-written ring, not proven stalls on a producer's data;
  "residual" is wall time left after the logged waits (recording and walking, but also pumping,
  unlogged waits and preemption). `gFKsE`'s blocking spans are unioned (they can nest); a cycle whose
  submit stages are not exactly 0,1,2,3 is counted as unmatched; command value 0 repeats, so edges are
  matched by order, not by a unique token.

**Exclusive cost of the walker's indexed draws** (renderer profilers of the `m67` runs, profilers on,
proportions only; ms a frame; `draw_indexed` 7.66 is the inclusive parent): texture snapshots 0.59,
index decode and the rest of the upload 1.01, `ix_begin` 0.13, `vgpu_finish` 1.94 (index min/max, vertex
streams placed from the cache or copied from guest memory into the raw ring, index rebase), the rest
of `ix_end` 0.04, merge 0.33, record fields 0.72, vertex-shader lookup 0.51, surface 0.34, constant banks
1.23, descriptors 0.06, unaccounted 0.76; array draws 0.30 more. The vertex range a draw needs is known
only after its indices are scanned, and the copy writes straight into the GPU-visible ring, so an
owned-input worker could take only what follows the copies (rebase and index write, constant-bank
building, record fields) unless the copies themselves move (a second copy).

**Drain points per cycle** (`m70-base`, 875 cycles, heavy Monza phase; mean / median / p90): indexed draws
2,269 / 2,221 / 2,647; label writes 625 / 536 / 913 (one per ~3.6 draws); calls 842; jumps into SPU-written
rings 428; get publications 21 / 15 / 44; surface setups 124; array draws 164; reports 7; guest copies 2.3;
main-ring wraps 0.9.

**Upper bound: `RSX_VTX_SKIP=1`** (`m70-vtxskip`, same exe `6924830c1a411c53` in `scratch/prof/m70`, same
window). `vp_room` returns 0, so every draw's upload emits nothing and no record is made: the index decode,
`vgpu_finish`, record, constants and the replay, Present and GPU work all go; the FIFO walk, method
decode, texture snapshots and state handling remain. Ms per cycle (mean), normal -> skip:

| | normal (875 cycles) | skip (981) | skip + `SPU_IB_DIRECT=1` (1,001) |
|---|---|---|---|
| cycle | 22.82 (43.8/s) | 20.35 (49.1/s) | 19.94 (50.1/s) |
| walker residual | 14.89 | 5.30 | 5.21 |
| idle waits at IO >= 16 MB | 4.17 | 11.62 | 11.35 |
| idle waits in the main ring | 1.70 | 2.57 | 2.54 |
| waits for replay / GPU fence | 0.68 / 0.55 | 0.03 / 0.00 | - |
| w4 lane time | - | - | 34.22 |

Removing all draw preparation frees ~9.6 ms of the walker's cycle but shortens the cycle by only
~2.5 ms: the freed time becomes idle waits in the SPU-written command rings (w6's lanes running at the
end of 109,588 of 110,130 such waits). With the walker unburdened, cutting w4's work (`SPU_IB_DIRECT`)
still moves the cycle only 0.4 ms. So in this phase the walker's draw preparation is worth at most
~2.5 ms a cycle (11%), after which the SPU command-ring production (chiefly w6) gates the frame. The
older `RSX_VTX_SKIP` results were other phases and titles (High Speed Ring near the vsync cap; the
Prologue dealer bound by its own threads), not this one.

**Scope of these readings (coordinator review).** The skip delta is an observed envelope for this
configuration, not a strict ceiling: skipping also removes the replay, Present and GPU work and
changes synchronisation and competition, and it says nothing about what a producer-side change, or a
combined producer and walker change, could expose. The label count does not prove every label needs
worker completion; dependencies and lifetimes decide that, and the pipeline is parked for its cost and
risk, not by a no-overlap proof. Earlier `RSX_VTX_SKIP` evidence also exists from GT5 itself (Monza,
`m36`, a different build, phase and configuration; its provenance is not fully recorded). `gFKsE`'s
spans over 2 ms are elapsed calls, not proven blocking unless the call is a known wait, so its "slack"
is an upper estimate. If the recorder's close ever times out with writers still busy, the capture is
not dumped as valid (the two runs above closed cleanly).

**Decision.** The bounded owned-input draw-preparation pipeline is not built: its ceiling here is ~2.5 ms
a cycle for removing everything, and an owned-input worker could move only the post-copy part
(~3-4 ms of the ~7.7 ms, profiler-inflated) with a label every ~3.6 draws, so a realistic gain is a
fraction of that ceiling. The narrower replacement on the walker, if wanted: cheaper indexed-draw
preparation in place (the index decode, `vgpu_finish`'s scan and rebase, constant banks), each
bounded by the same 2.5 ms. The larger lever is the next bound itself: the SPU command-ring production
(w6, with w4 and w5 co-running), which a faster walker exposes. That needs its own frame-linked
dependency record (which job lists w6 produces, what releases them) before any change.

### Producer-to-walker contract and scene-job DMA (`b0173BF00 0x23340`)

**Causal matching (`GT5P_FRAMEREC` parks, covering PUTs and episodes).** Each walker park (`k`: IO
offset, blocked-word EA, monotonic park sequence and kind) is matched to the SPU PUT (`w`) or atomic
store (`W`) covering that EA, and the writer thread emits `x` (resident image id, SPU PC, LSA).
Consecutive parks at the same `(io, ea)` are grouped into one stall episode (removing 1 ms timeout
retries from uncovered counts; note that same-IO/EA grouping can still be confounded by ring reuse or
mixed park kinds, and write coverage is not automatically full-delay coverage). On `m76-base` (929
cycles, 21.50 ms mean = 46.5/s):
- **99.1%** of SPU-ring stall episodes are causally matched to their covering PUT (`11,162 / 11,267`,
  `2.84 / 2.93 ms/cyc`; `105` uncovered, `0.09 ms/cyc`): the immediate releasing writer is overwhelmingly
  `w4` (`b0196FF40 pc 04170`, `11,157` episodes, `2.83 ms/cyc`) with `w6` (`b0173BF00 pc 196C0`, `5`
  episodes, `0.01 ms/cyc`). Median `park -> covering PUT` is `0.028 ms`, `PUT -> walker resumes` is
  `0.008 ms`.
- **`w6` (`b0173BF00`) serial occupancy vs upstream hypothesis.** Although `w6` rotates across lanes 0..3,
  its union wall time is `19.93 ms/cyc` against `19.99 ms/cyc` summed (`92.7%` of wall clock, 1.003x
  parallelism); `w5` runs `67 passes/cyc` (`4.23 ms/cyc`) and `w4` `1.91 passes/cyc` (`40.9 ms` summed /
  `10.29 ms` union across 4 lanes). Direct observed releasing writer is `w4` (`04170`); `w6 -> w5 -> w4`
  causality remains an upstream hypothesis (not yet linked by explicit ready/store/job-identity events),
  supported by the live `w6` perturbation below.
- **Where `w6`'s time goes (`m72-w6prof`, `m77-pchist-w6` with `SPU_DMA_PCHIST=w6`).** `w6` issues
  ~38.5k GETs (`10.5 MiB`) and ~2.6k PUTs (`1.2 MiB`) per cycle (mean `276-292 B`). `74%` of its
  samples were in SPU runtime + `b0173BF00 0x23340..0x23380`. By PC histogram (5 s): `0x23370` (the
  `wrch MFC_Cmd` inside `0x23340`) alone issues **6.63M GETs** (`80.3%` of w6 GETs, mean `64.7 B`) and
  **169k PUTs** (`40%` of w6 PUTs, mean `71.8 B`); `0x110A8` (inside `0x1105C..0x110DC`) issues **792k
  GETs** (`9.6%` of w6 GETs, 16 B each).

**`SPU_WRCH_INLINE` default on (`=0` rollback).** Interleaved Monza A/B (`m74`, 3 pairs, uninstrumented):
`48.90 -> 49.57 FPS` (`48.7/48.9/49.1 -> 49.4/49.7/49.6`), late frames `40.2% -> 36.2%` (-4.0 pp),
median `18.6 -> 18.3 ms`.

**Native scene-producer DMA and sparse 16B gather (`src/gt5p_native_scene.c` +
`spu_mfc_blocking_xfer_fast` / `spu_mfc_sparse_get16_batch` in `runtime/spu/spu_channels.c`; both
default on, `GT5P_NATIVE_SCENE_DMA=0` and `GT5P_NATIVE_SCENE_GATHER=0` roll back; ported to both
01.04 and 02.11):**
- **Target mapping (measured from private 01.04 and 02.11 `EMAIN.ELF`):**
  - **01.04 (`b0173BF00`, 144,288 B):** `0x23340` (`gt5p_scene_23340`, issue `0x23370`, `RET`) and
    `0x1105C..0x110DC` (`gt5p_scene_gather_1105c`, tag LS `0x273A0`, issue `0x110A8`, resume `0x110B8`,
    exit `0x110DC`).
  - **02.11 (`b01599C80`, 146,080 B):** `0x238F0` (`gt5p_scene_238f0`, issue `0x23920`, `RET`; **100%
    byte-identical** to 01.04 `0x23340` across `+00..+44`) and `0x11114..0x11194`
    (`gt5p_scene_gather_11114`, tag LS `0x27AA0`, issue `0x11160`, resume `0x11170`, exit `0x11194`;
    **33/34 words byte-identical** to 01.04 `0x1105C`, only differing word is `+0x18` `lqr r3` tag LS
    relocation `0x273A0 -> 0x27AA0`). Shared runtime/renderer changes (`SPU_WRCH_INLINE`,
    `RSX_FRAME_COPY_EARLY`, `RSX_REPLAY_SPLIT`, `GT5P_FEW_CPUS`, `GT5P_FLIP_INTERVAL`, `SPU_IB_DIRECT`
    on `<=4` CPUs) apply to both 01.04 and 02.11; only `ppu_native_hooks` (off by default) and
    `b0196FF40` experimental car-batch/skin hooks (off by default) remain 01.04-only.
- **Contracts closed:** exact externally observable ordering (`int_enable=0`, latch `mfc_*` + `pc`,
  clear `mfc->tag_completed &= ~mask`, copy + overlay/lockguard/coherence/`g_spu_put_hook`, then set
  `tag_completed |= mask`, `mfc_tag_mask`/`mfc_tag_status`, then `int_enable=1`); `list_stall_mask`
  guard; full dispatcher/diagnostic guards (`g_spu_fast`, `g_yz_lockstep_on`, `g_spu_tlc_fast`,
  `g_spu_stack_reset_n`, `g_pm_flow_ctx`, `ctx->irq_saved`, `g_spu_task_any`, `spu_dma_diag()`,
  `spu_rd_diag_on()`, `g_ps3_geotrace`); race-free `_InterlockedExchange` config init; gather
  non-aliasing, `resident_code`, overlay-EA, and **per-element `(ctx->event_status & ctx->event_mask)`
  IRQ resume at `resume_pc` (`0x110B8` / `0x11170`)** (when an enabled event is pending after element
  `k`, `spu_mfc_sparse_get16_batch` reconstructs full 128-GPR guest state for `resume_pc` and returns
  `2` -> hook returns `-1`, bouncing through the trampoline so the real dispatcher delivers the IRQ at
  `srr0 = resume_pc` and resumes the lifted loop for remaining elements; guarding gather to
  `event_mask == 0` yielded `0 / 193,822` live hits in `m83-gather-elig` because `w6` runs with
  `event_mask != 0`).
- **Real-production differential test (`scripts/test/native_scene_dma.py`):** compiles and links the
  actual `spu_channels.c`, `spu_coherency.c`, `spu_drain.c`, `gt5p_native_scene.c`, and real lifted
  bodies for both **01.04 (`b0173BF00 0x23340` & `0x1105C`)** and **02.11 (`--v211-elf`, `b01599C80
  0x238F0` & `0x11114`)**. Passes both targets: DMA `500` randomized GET/PUT states (incl. hook-time
  ordering, real peer `SPU_EVENT_LR` coherence, real overlay eviction) + `15` unchanged-state
  fallbacks + `3` real IRQ/tail checks; gather `200` randomized bitmask states + `4` unchanged-state
  (ctx + full 256 KB LS) fallbacks + `5` real IRQ-mutation checks (entry IRQ, `w=0`/`w=5` first-element
  `ie=0` IRQ, and 2 deterministic mid-batch IRQ cases starting with `event_status=0, int_enable=1`:
  after element #2 in `w=0` (`done_before=16`) and after element #4 across `w=0 -> w=2` (`done_before=48`),
  verifying all 128 GPRs + MFC/event/control state at handler entry and mutated `0xA5` final LS).
- **Live hit/bail coverage (`m82-stats`, `GT5P_SCENE_STATS=1`, exe `58322D4B9A234A91`):** `0x23340`:
  **46,137,344 hits, 0 bails (100%)**; `0x1105C`: **172,669 hits, 0 bails (100%)**, `3,987,649` 16B
  elements gathered (mean `23.1` elements/call).
- **Fresh 5-route source-fit PGO (`build_pgo_use/gt5.exe`, `9A3D9FA42E582ACF`, routes
  `hsr,rome,eiger,carlist,monza`):** `0 function(s) the profile no longer fits, 21 it has no record of`.
  *(Note: `m84` ran a standalone copy in `scratch/prof/m84/` without `dxcompiler.dll` + `dxil.dll` beside
  it, triggering cold FXC SM 5.0 fallback and 6 compile workers; invalidated as a benchmark.)*
- **Clean warm-DXC fresh-PGO validation (`m85`, `build_pgo_use/gt5.exe` `9A3D9FA42E582ACF`, all runs
  confirmed `DXC v1.8.2502 SM 6.0`, uninstrumented):**
  - **Monza interleaved (2 triples `base1, dma1, both1, both2, dma2, base2`):**
    - `base` (`0,0`): `47.91 / 49.89` -> mean **48.90 FPS**, med `18.47 ms`, late `39.4%`, `132.3 ms CPU/f`,
      `w6` `16.75 ms CPU/f` (`81.9%` core).
    - `dma` (`1,0`, `0x23340` only): `51.45 / 52.15` -> mean **51.80 FPS (+5.9%)**, med `17.61 ms (-0.86 ms)`,
      late `27.8% (-11.6 pp)`, `129.0 ms CPU/f (-2.5%)`, `w6` `14.82 ms CPU/f (-11.5%)`.
    - `both` (`1,1`, `0x23340` + `0x1105C`): `52.28 / 52.23` -> mean **52.26 FPS (+6.9%)**, med `17.43 ms
      (-1.04 ms)`, p99 `34.56 ms`, late `26.0% (-13.4 pp)`, `127.6 ms CPU/f (-3.6%)`, `w6` `14.15 ms CPU/f
      (-15.5%, 73.9% core)`.
  - **Car list interleaved (2 pairs `0a, 1a, 1b, 0b`, 60 s):** `59.75` vs `59.60 FPS` (both display-capped
    at 60 FPS with fresh PGO; `5.15 -> 5.10` cores, p99 `19.2 -> 19.55 ms`, late `0.55% -> 0.80%`).
  - **High Speed Ring (60 s):** `59.9 -> 59.9 FPS`, p99 `18.8 -> 18.9 ms`, late `0.2% -> 0.1%`,
    `4.72 -> 4.61` cores (`-2.3%` CPU).
  - **Rome (60 s):** `59.3 -> 59.8 FPS (+0.5 FPS)`, p99 `21.4 -> 19.4 ms (-2.0 ms)`, late `2.2% -> 0.7%`,
    `4.28 -> 4.27` cores.
  - **4 physical cores / 4 threads Monza (`GT5P_CPU_MASK=55`, 30 s):** `m85-4c4t-0` `36.0 FPS` (`1,725`
    draws/f) vs `m85-4c4t-1b` `23.5 FPS` (`1,925` draws/f, `5.66 ms` walker preemption). Follow-up on
    `631d5838` exe `A7D0F9E0B4E592CA` (`m87`): `s0a (0,0)` `22.4 FPS` (med `38.8 ms`, `s0b` missed
    `MusicDecode`) vs `s1a/s1b (1,1)` `22.5 / 29.5 FPS` (med `37.1 / 25.4 ms`), alongside `m86-4c4t-b0`
    `27.3 / 29.2 FPS` (`1,1`). Earlier low-core regression was not reproduced in this limited follow-up;
    low-core performance remains uncertain (`55` is oversubscribed/noisy with `3.76-3.82 / 4.00` cores
    pegged, and slow-motion on 4 threads remains an existing documented limitation; bounded 3-pair
    interleaved check owed on the final source-fit build).
  - **Combined CPU-efficiency bundle (`m86`, same exe `9A3D9FA42E582ACF`, warm DXC, `B0` = new defaults
    `0x23340`+`0x1105C` vs `B1` = `B0 + SPU_IB_DIRECT=1 + GT5P_CAR_BATCH=1 + GT5P_NATIVE_FILL=1`):**
    - Monza (`6c/12t`, 2 pairs): `B0` `48.3 / 51.8` (`6.69 / 6.62` cores) vs `B1` `51.8 / 51.8`
      (`6.58 / 6.62` cores) — flat.
    - HSR (`6c/12t`, 2 pairs, capped `59.9 FPS`): `B0` `4.615` cores (`77.0 ms CPU/f`) vs `B1` `4.560`
      cores (`76.1 ms CPU/f`, `-1.2%`, noise).
    - Car list (`6c/12t`, 1 pair, capped `59.8 FPS`): `B0` `5.14` cores vs `B1` `5.04` cores (`-1.9%`).
    - 4c/4t Monza (`GT5P_CPU_MASK=55`, 2 pairs; `SPU_IB_DIRECT` already auto-on in `B0`): `B0`
      `27.3 / 29.2` (`28.25 FPS`) vs `B1` `26.8 / 27.1` (`26.95 FPS`, `-1.3 FPS`).
    - **Decision:** Keep `SPU_IB_DIRECT` (desktop off / `<=4` CPUs on), `GT5P_CAR_BATCH=0`, and
      `GT5P_NATIVE_FILL=0` off by default for `0.3.4`; excluded unresolved-contract switches
      (`GT5P_NATIVE_IRQ_SERVICE`/`DEFER`, `GT5P_PPU_MEMMOVE`, `GT5P_NATIVE_SKIN`) remain off.
  - **Final-source build (`2f595bf` + runtime `631d5838`, `A7D0F9E0B4E592CA`):** `m87-monza-smoke`
    `50.4 FPS` (med `17.8 ms`, late `30.3%`, `6.61` cores); `2 function(s) the profile no longer fits`
    from `631d5838`'s cold IRQ-branch edit — refresh PGO once before final `0.3.4` release packaging.
  - **HUD game-clock check:** `PrintWindow` captured 221-byte blank PNGs while the session display was
    locked/asleep; explicit HUD timer-interval verification remains owed once the desktop is awake.
- **Older stale-PGO A/Bs (`m80`, `m81`, `m82`):** retained in `scratch/pv/` as pre-PGO evidence (`m80`
  `48.57 -> 49.86`, `m81` `47.08 -> 48.84`, `m82` carlist `55.5 -> 59.6` on stale PGO, `0F` 2c/4t SMT
  `13.5 -> 13.8`).
- **Diagnostics (not release claims):** `m78` framerec (`43.2 -> 47.7 / s`, SPU-ring idle waits `3.49 -> 1.75 ms/cyc`;
  note `framerec` forces native PUT fallback while armed, so it does not exactly match uninstrumented `m80`);
  `m79-skip-sdma1` (`RSX_VTX_SKIP=1`, `56.7/s`, `17.65 ms`, `6.63 ms/cyc` SPU-ring waits; cross-build vs `m70-vtxskip`
  `49.1/s`, diagnostic only).
- **Next paired opportunity (fresh-PGO walker exclusive profile, `m85-monza-both1.prof.txt`):** `draw_indexed`
  `7.20 ms/f` (`upload 2.76` incl. `vgpu_finish 2.07` + ~0.50 index decode, `constants 1.28`, `record 0.66`,
  `vs_lookup 0.53`, `tex_snap 0.53`), `replay 12.71 ms`, `gpu avg 4.66 ms/f`. Target in-place index
  decode/scan/rebase (`vgpu_finish`) or constant-bank staging now that `w6` (`14.15 ms`) and the walker
  (`12.50 ms`) are balanced.

### Still open

- A 4-thread PC races in slow motion (0.85) and once froze at the car list. Next: `-Cpu` on `55` to see
  which threads fill the CPUs (the vblank thread's spin, lanes, shader helpers), then whether
  `SPURS_LANE_PIN=0`, fewer shader workers or a lower `RSX_PSO_DEMAND_THREADS` gives the game thread
  room.
- The replay's remaining cost is D3D12 driver work per pipeline change (about 800 a frame); grouping
  draws by pipeline is the lever for draw packets. (The mid-frame submit is done, above.)
- PGO: refresh with `pgo.py play --routes hsr,rome,eiger,carlist,monza` before any 0.3.4 release.

## 0.3.4 first pass: profiling, cheaper constants and DMA setup, low-end options (`0.3.4`, 2026-11-29)

The non-architectural items from the 2026-11-28/29 review of Codex's suggestions, written while
0.3.3 was being deployed. **Nothing here has been built into a game or run yet**: the user asked
for no testing. Each changed file passed a syntax-only compile (`clang-cl /Zs`) with the 0.3.3
build's own flags, and the runtime patch applies forward and in reverse. Every new behaviour is
**off by default** until measured, so 0.3.4 as committed plays like 0.3.3 unless a switch is set.

**Runtime base.** The 0.3.3 builds compile against `../ps3recomp-v031-fix` (`PS3RECOMP_DIR` in
`build/` and `build_pgo_gen/`), not the manifest's `../ps3recomp-tourline5`, which is three days
older. 0.3.4 uses a private copy of the 0.3.3 runtime in `scratch/runtime` (a no-hardlinks clone at
`5244db9` with `ps3recomp-v031-fix`'s working tree copied over, untracked files included). Build
with `PS3RECOMP_DIR=<this worktree>/scratch/runtime`. Regenerating the tracked patch from the 0.3.3
runtime this way (copy the working tree into a fresh `5244db9` checkout, `git add -N` only the
untracked files, `git diff --binary HEAD`) reproduces the old `patches/ps3recomp-5244db9-local.patch`
byte for byte, so the new patch differs from it in exactly the seven files below.
`patches/incremental/`: `replay-profile-vcb-range.patch`, `spu-wrch-inline.patch`,
`cores-process-mask.patch`.

### Done

- **Monza benchmark (`scripts/test/gt5boot.ps1 -Monza`).** The full-field slow stretch after a Monza
  start: `-Route race -Tab 1 -Track 2 -Car 37 -FrameTest`, sampled from 2 s after `RaceStart` for 30 s
  (explicit values win), with `GT5P_PRESENT_PROF`, `RSX_DRAWPROF` and `RSX_REPLAYPROF` on. Beside the
  frame test it averages the profiler lines printed inside the window (taken by the error log's line
  count at the window's start and end) into `scratch\pv\<t>.prof.txt`. `pgo.py` has a `monza` route
  for `play --routes ...` and `ab --route monza`: no training route reached 3,000-4,000 draws a frame.
- **Replay profile (`RSX_REPLAYPROF=1`, runtime).** Every 5 s, the replay thread's draw loop in ms per
  frame by stage: target (retargeting, depth ownership), pipeline (lookup and SetPipelineState),
  state, textures (snapshots, resolves, transitions), bind (descriptors, constants, vertex/index
  views), draw, rest (after the draw, and draws left out). Also draws, pipeline changes and target
  switches per frame, and the draws in same-pipeline runs of 1, 2-3, 4-7, 8-15, 16-63 and 64+: how
  much an ExecuteIndirect batch could cover, since it cannot change the pipeline. TSC laps on the
  replay thread; unset, each probe is one branch. It answers the open item of 2026-11-26 ("per-draw CPU
  cost in ... replay") before any draw-packet design.
- **Vertex constants by range (`RSX_VCB_RANGE=1`, runtime).** A draw copied the whole 8 KB bank into
  its slot whenever the bank changed, which on a race frame is most draws (each car part has its own
  matrices; the `[present-thread]` line's "constant banks" counts them, and now their KiB). With the
  switch it copies only the registers its program can read, taken from the program's HLSL
  (`vp_hlsl_const_range`: literal `vp_c[n]` reads; any relative `vp_c[(n + a0.x) & 511u]` read, or an
  unknown form, keeps the whole bank). A later draw reuses a slot only when its own range lies inside
  the copied one. Exact by construction: a slot's other registers are never read by its program; the
  vertex interpreter runs the same program. Capture/constant diagnostics (`RSX_CAP*`, `VP_MVP`,
  `RSX_DBG_CB`, `RSX_VCB_DBG`, `VP_FIXPROJ`) read whole slots and turn it off. The range rides on the
  pending-shader table too, so warm runs (shaders from the memo) have it.
  - *Refined from the review.* The review proposed fragment-constant reuse. Reading the code, the
    fragment block (`vp_record_cb`'s b1) is only about 20 + 4k + 44 floats a draw, and render-target
    textures rewrite units 0-3 of a draw's own block after recording, so sharing it would need
    copy-on-write for a few hundred bytes. The vertex bank is the 8 KB copy, so that is what changed.
- **Inline MFC field writes (`SPU_WRCH_INLINE=1`, runtime, no re-lift).** `runtime/spu/spu_wrch_inline.h`,
  included at the end of `spu_helpers.h`, makes the lifted code's `spu_wrch()` a macro. The six
  channels that only latch a context field (LSA, EAH, EAL, Size, TagID, WrTagMask) store inline when the
  switch is on, as `mfc_context_write` already does inside `spu_wrch()` under `SPU_DMA_FAST`. Every
  other channel, and every write with the switch off, `SPU_DMA_FAST=0` or `SPU_CHHIST`, calls
  `spu_wrch()`. `spu_channels.c` and `spu_interp.c` define `SPU_WRCH_NO_MACRO`; the lifted files
  include their `spu_recomp.h` prototype first (checked for every file in `generated/` and `src/`).
  Preprocessing `b0165A700` shows its 14 field-write sites take the inline path. Lifted SPU code
  recompiles, so a PGO profile goes stale for those functions. No lane profile so far lists
  `spu_wrch` among workload 4's top runtime functions (4-8% each), so expect a small gain; measure with
  `GT5P_SAMPLE_WID=4` at Monza.
- **Frame rate cap (`performance.frame_cap = 30`, F1 SYSTEM > Frame rate cap, `GT5P_FLIP_INTERVAL=2`).**
  A requested flip completes only on every n-th vblank (`src/gt5p_present.cpp`, both the vblank thread
  and the fallback loop); the vblank clock and its handlers still tick every vblank. *Hypothesis:* GT5's
  races keep real time with every frame two vblanks long, as its 30 fps scenes do. Check with
  `race.ps1 -RaceShots` and the HUD timer before recommending it.
- **Low-end PC (`performance.low_end`, F1 SYSTEM > Low-end PC, `GT5P_LOW_END=1`).** `src/main.cpp`'s
  defaults table sets `RSX_PSO_RESIDENT_MAX=4096` (about 1.2 GB less heap at Monza, 2026-11-27, with 7
  hitches over 50 ms against 2), `RSX_RACE_PREWARM_THREADS=2`, `RSX_SHADER_WORKERS_RACE=1` and
  `RSX_SHADOW_SOFT=0`; each yields to its own variable, and it works under `GT5P_NO_SETTINGS=1`.
  Turning it on in F1 also sets 1280 x 720, MSAA off, 4x filtering, Smooth colour off and no frame
  generation once; the player can change them afterwards. `RSX_SHADOW_SOFT=0` changes shader text, so
  the first run after switching rebuilds shaders.
- **Placement inside the process mask (`PS3_CORES_PROCESS_MASK`, runtime, on; `=0` old) and
  `GT5P_CPU_MASK=<hex>` (src/main.cpp).** The PPU and lane core lists (`host_sched_mask`,
  `spurs_lane_cpu`) now leave out logical CPUs outside the process affinity mask; with the whole
  machine allowed nothing changes. `GT5P_CPU_MASK` sets that mask before any thread starts and
  defaults `RSX_SHADER_WORKERS`, `RSX_SHADER_WARMUP_THREADS` and `RSX_PSO_DEMAND_THREADS` to the
  mask's CPU count, so `GT5P_CPU_MASK=FF` (4 cores, 8 threads) or `=55` (4 cores, one thread each)
  approximates a smaller CPU on this i5-12400F for the potato-mode measurements. Cache sizes and
  clocks stay this machine's.

### Not done, and why

- **Off-thread vertex/index copies.** The upload stage interleaves index conversion, the cross-frame
  vertex cache and GPU-fetch setup; the copies' sources can be reused by the guest once the walker
  writes a label, semaphore or get pointer. A worker design needs a flush before each of those and
  must not break the readers of the copied data. Not attempted without being able to run it; decide
  after `-Monza` shows how upload compares with replay.
- **Smarter race packs.** Largely done in 0.3.3 (race sets from recorded sessions, member-wise
  packs); the remaining RAM lever is `RSX_PSO_RESIDENT_MAX`, now in Low-end PC.
- **FSR and SMAA.** Both need third-party source (FidelityFX SDK, SMAA's shaders and area/search
  textures), and this pass used only the local files from 0.3.3. FSR 3.1 has its plan in the
  `research/fsr3-xess` worktree (`docs/plan-fsr3-xess.md`, not merged).
- **Draw packets, the whole native car job, native geometry to draws, a SPURS task graph.**
  Architectural; they wait for the `-Monza` and `GT5P_SAMPLE_WID=4` profiles.

### Measurements owed (in order)

1. Build with the private runtime and run `gt5boot.ps1 -Monza` with nothing set: the baseline split.
2. `-Monza RSX_VCB_RANGE=1` and `-Monza SPU_WRCH_INLINE=1`, A/B against 1, and the "constant banks
   ... KiB" field. Then HSR/car list frame tests for regressions, and `RSX_CMD_CHECK=1`.
3. `race.ps1 -RaceShots` with `GT5P_FLIP_INTERVAL=2`: does the HUD timer keep real time?
4. `GT5P_CPU_MASK=FF` and `=55` HSR and Monza frame tests, with and without `GT5P_LOW_END=1`, and the
   race clock: does a 4-core CPU bring back Phase 102's slow motion?
5. Turn on by default only what measured faster and exact; refresh PGO with `--routes ...,monza`.

## Release 0.3.3 published (2026-11-29)

Tag `v0.3.3` = `341f187` (branch `perf/v0.3.3-field-gpu`): #79 (2.11), #94/#95/#99, #97, F1 player name,
full-field race fixes, race sessions/set and the member-matched, streamed race pack. CHANGELOG now also
has the 0.3.1 and 0.3.2 entries that those releases shipped without.

- **Profile:** fresh 4-route PGO (`hsr,rome,eiger,carlist`) from a re-lift of the tag in this checkout:
  `d5e6938ad16c`, **0** functions lost counts, 930 without a record. Two failed attempts first, both
  environment, not code: the checkout's `generated/`, `third_party/{ffmpeg,dxc,dlss}` were junctions into
  the removed `release-v0.2.0` worktree (re-lifted with the release steps; pinned copies from the clean
  build), and its rebuilt `input/` lacked `pkg` (virtual-install records need `input/pkg/USRDIR/GT.VOL`;
  Rome's loading re-opened `5W/KC` for ever). A profile trained without FFmpeg headers lost 4
  `codec_ffmpeg.c` functions; retrained with them.
- **2.11 engine:** clean engine-only build from the tag; its private inputs are the
  `feat-gt5-v211` worktree (2.11 job captures `j0B07CA3D`, `j18DE3719`, `jCB9BD024`, `jCF635263`,
  `t4C414F6C` are only there; with GT5-work's the lift changes `spu_workloads_bcus98114_v211.c`).
- **ZIP:** `project-tourline-5-v0.3.3-windows-x64.zip`, 134 files, no game data, SHA-256
  `eed3c0d2c7adaee6ecd6f69e575ab5e159166eb3735f429995ec85b789270332` (work folders on D:, paths in
  `AGENTS.local.md`).
- **Packaged 01.04 High Speed Ring 60 s frame test** (`RSX_CMD_CHECK=1`, 0 reports, 0 `PSO FAIL`):
  **59.9 FPS**, 0.6% late, median 16.6 ms, p99 19.2 ms, max 34.1 ms, walk 5.75 ms/frame. Two dips in
  frames per 5 s (190/159 and 151/150, then 300-301) during first-race pipeline builds on this cache.
- **Defender** (`MpCmdRun -Scan -ScanType 3`): 0 threats on the ZIP and the extracted folder.
- **VirusTotal:** ZIP 1/63, `gt5.exe` 1/65, `gt5_211.exe` 1/66 (`Webroot=W32.Malware.gen` only),
  `tourline5.exe` 1/68 (`APEX=Malicious` only), all DLLs 0 (the same single-engine heuristics as
  0.3.2; Bitdefender and Microsoft clean). Published as Latest with a note; `main` fast-forwarded to
  `a62c376`. Commented on #79, #94, #95, #97, #99 (left open for the reporters to confirm).
- **Not run:** a packaged 2.11 boot, and a 2.11 save over 2 MiB (#94/#95/#99 reporters asked to test).

## 2.11 Options hint clears on return to GT Mode (#79, 2026-11-28)

The 0.2.1 options-word check was still present in 0.3.2, but #79 reproduced on
unmodified 2.11: enter GT Mode, choose the sidebar gear > Options, then Circle
and confirm OK. The PC settings hint remained over GT Life. The 01.04 screen-file
fix in `c9f40569` did not cover 2.11.

`PAD_FILE_LOG=2` measured `9/B5/X4` as the first PDIPFS file read both on entering
GT Mode (60,953 ms in the baseline) and on returning from Options (202,453 ms).
`9/QA/B5` followed about 1.5 s later. Added `GTLife=9/B5/X4` to 2.11's `screen_files`
and `GTLife:screen` to `screen_roles`, through the same existing screen hook as
01.04. No 01.04 address or file marker was copied, and no runtime change is needed.
Rollback: override `PAD_MILESTONE_FILES` with the old 2.11 list without `GTLife`.

Private test root and logs are on D: (paths in this checkout's `AGENTS.local.md`).
It was made from a copy of the 01.04 install plus all 21 updates through 2.11 in
order, with a copied save; the original installation and save were preserved.
Baseline used the packaged 0.3.2 `gt5_211.exe`. Verification supplies the changed
config lists as `PAD_MILESTONE_FILES` and `GT5P_SCREEN_ROLES`, the same values
CMake compiles into `main.cpp`; a new engine build has not been made for this
configuration-only fix.

Live verification passed twice in one boot: Options still shows the hint, then
Circle > OK returns to GT Life without it. The production hook logged Options
at host tick 1379721500, GTLife at 1379764921, Options again at 1379792781,
and GTLife again at 1379805468. The second return matters because milestones
are printed once but screen hooks must fire on every read. Logs:
`D:/Tourline5-211-test/hint-enter.{out,err}` (baseline, hint stuck) and
`hint-fixed.{out,err}` (fixed). Config validation also confirms that only the
two intended 2.11 lists changed; every other target is identical to HEAD.

## Saves over 2 MiB load again (#94, #95, #99; runtime, 2026-11-28)

#94/#95/#99 (one reporter, 2.11 with Master Mod 2.0.0) quit at boot with `read error at 2025482` then
`cannot convert Bool to STType` (`UserProfile.ad:96`). The #98 report from the session before #99 shows why:
the save had grown to 2,097,336 bytes, and 2.11 wrote it as `GT5.0` (2,097,152) plus `GT5.1` (184). The
2.11 save code splits a save into 2 MiB parts named `<name>.<n>` (`0x008579AC`: parts = size >> 21, plus 1;
format `%s.%d` at `0x0148ED00`). The next boot (#99) read `GT5.0` only, and the script reader ran off the end.

Cause: the load's stat callback (`0x00855CF0`) finds `GT5.0` through `statGet->fileList`, but the part loop
(`0x008574BC`, lookup at `0x008577FC`) looks up `GT5.1`, `GT5.2`, ... in the game's own `setBuf->buf`
(request `+0x58`, count from `fileListNum` at `+0x5C`). On a console the system writes the file list into
that buffer; the runtime put it in its scratch region, so the lookup never matched and the load stopped
after part 0. `cellSaveData.c` now writes the list into `setBuf->buf` when it fits (GT5: 113 entries in
98,304 bytes; scratch otherwise; `PS3_SAVEDATA_LIST_IN_BUF=0` old). The reporter's "GT5.0 turns into a 1"
is the split; deleting `GT5.1` only let the game fall back to an older save.

Also fixed: GT5's save stat callback (`0x008560F0`) sets `reCreateMode = 2` (RECREATE_YES), which on a console
empties the save before writing. The runtime ignored it, so a save that shrank back under 2 MiB would leave
the old `GT5.1`, and the next load would read it after the new `GT5.0`. Files that existed before a
RECREATE_YES save and that it did not write are now removed, only after all its writes succeeded (a failed
save keeps the old files); each save logs `reCreateMode=<n>` (`PS3_SAVEDATA_RECREATE=0` old).

Test: `scripts/test/savedata_split.py` (production `cellSaveData.c`, a synthetic game callback that looks up
parts the way 2.11 does; 7 cases including both rollbacks; `=0` reproduces #99's GT5.0-only load). Live:
01.04 boot loads its 239 KB save and reaches the menu. Not run live: a 2.11 save over 2 MiB (none here).
Patch section `patches/incremental/savedata-split.patch`.

#98 (same reporter: Arcade, Special Stage Route 5, `Garage2.ad:75` `nil object cannot be used as HObject`
from `CarRoot.ad`) loaded a complete single-part save, so it is not this; it is the open #64/#73 garage
record class.

## F1 > GAME > Player name (2026-11-28)

The user asked for the PSN/player name (`game.player_name`, `PS3_USER_NAME`, #60) on the F1 page. The page had
only list and key-binding rows; an item can now be typed text (`Item::text`). Cross or Enter starts typing,
characters come from the game window's keyboard layout (`ToUnicodeEx` with Shift and Caps Lock read directly,
since the page's thread does not own the keyboard), Backspace deletes, Delete clears, Enter or Cross keeps it,
Escape or Circle cancels. Only the characters `game.player_name` accepts are taken, up to 16; empty is "User".
The name is saved to the settings file and takes effect after a restart (the game reads it at boot).
`GT5P_SETTINGS_UI_DBG=1` now also logs page switches and typing; a kept name always logs
`[settings-ui] player name "..."`. Checked with posted keys against a scratch settings file: typed
`mat d-5` saved, `;` ignored, Escape kept the saved name. A controller cannot type a name.

## Display scaling: real pixels at any Windows scale (#97, 2026-11-28)

#97: at 300% Windows scaling on a 3840x2160 screen the game looked far softer than at 100%. `gt5.exe` declared
no DPI awareness, so Windows reported the monitor as 1280x720: the borderless window, swap chain and output
pass were all 1280x720 and the desktop compositor stretched the picture 3x. `main()` now makes the process
per-monitor DPI aware (v2) before any window exists (`src/gt5p_dpi.h`; `SetProcessDPIAware` fallback, both
looked up at run time). The F3 profiler and the shader badges are laid out in fixed pixels; their threads are
made DPI-unaware, so Windows still scales them (mixed-mode DPI). The F1 page draws into the frame and maps the
mouse through the backend's output rectangle in the same (now physical) pixels. `GT5P_DPI_AWARE=0` restores
the old process.

Checked at 100% only (this machine): `[dpi] per-monitor DPI aware`, `[D3D12] output 3440x1440 borderless`,
menu renders as before. The 300% case still needs the reporter's confirmation.

Also looked at, not changed: #94/#95 (2.11 with Master Mod: the save `GT5.0` is read whole, 2 MiB, and the
game's own decoder runs out at stream byte 2,025,482, then 2,048,010 a session later; whether the file was
cut short on write or outgrew 2 MiB is not known without the file), #96 (Intel Arc B390, device removed
entering GT Mode at frame 3001; no graphics ZIP attached), #93 (Standard-car reflections still reported
after v0.3.2's cube-mip fix).

## Race sessions and the race set: prepare and pack what races draw (`perf/v0.3.3-field-gpu`, 2026-11-27)

The user asked for smarter race packs. The race index is one newest-first list over every track and car
(16,384 members). The loading gate prepared 4,200-8,500 of them, as many as fitted under the shared
preload cap after the menu pass, and the pack carried all 16,384 (400 MB).

**Track identity is not available at the gate.** File logs of Monza/car 37, Monza/car 0 and the default
track/car 37 open the same files from Transmission to RaceAssets; `FS_READLOG` shows only a stream
(0x780 bytes every 94 ms) on `GT.VOL` before the RaceLoad marker. Track data is read after the gate.
Naming the track there would need the game's selected-course variable, per executable.

**Race sessions** (runtime, `RSX_RACE_SESSIONS=0` off): each race's drawn race-scope pipelines, in
first-draw order with ms since the load, go to `warmup-v1/race-sessions/s-<time>.txt`. The file is
rewritten every 15 s while it grows and at the race's end, and the newest `RSX_RACE_SESSIONS_KEEP`
(32) are kept. Seven races (Monza car 37 twice, Monza car 0, default track cars 37 and 0, Rome, Eiger):

| | |
| --- | --- |
| pipelines per race | 600-700 (car 0), 1,600-1,800 (car 37) |
| car 37, same track twice | 96% shared |
| car 37, different tracks | ~70% shared |
| car 0 vs car 37 | 6-29% shared |
| all seven races | 3,284 distinct |
| earlier races cover a new one | 71-98% |

The car decides the set more than the track. A premium car brings ~1,100 pipelines of its own.

**Race set** (runtime, `RSX_RACE_SET=0` whole index as before): `warmup-v1/race-set-v1.txt` is derived from:
recorded races newest first in draw order, then the race index newest first, only race-index members, at
most `RSX_RACE_SET_MAX` (4096). It is rebuilt when the worker starts and after each race. The gate, the
pack and the startup pass's race phase use it; the race index stays the learning record. The startup
menu phase now stops when only the race set's room is left under the preload cap
(`RSX_RACE_SET_RESERVE=0` old). At Rome the menu pass had taken 9,581 slots and 1,386 race-set members
were turned away. With `RSX_RACE_SET_MAX=9000` the menu phase stopped at 3,288 (12,288 - 9,000).
`scripts/race_preload_pack.py` packs and checks `race-set-v1.txt` when it exists.

Monza and Rome, user settings:

| Run | Gate | Pack | Menu + race prepared | Heap busy |
| --- | ---: | --- | --- | ---: |
| set on, first (pack rewritten 402 -> 115 MB, 44 s) | 2.4 s | 16,384 -> 4,096 | 5,114 + 4,096 | 1,497 MB |
| set on, Monza | 0.9 s | 4,096, read 143-194 ms | 5,894-7,846 + 4,096 | 1,551-1,662 MB |
| set on, Rome, no reserve | 0.5 s | 4,096 | 9,581 + 2,710 (cap) | 1,601 MB |
| set on + reserve, Rome | 2.7 s | 4,096 | 4,540 + 4,096 | 1,495 MB |
| set off, Monza | 2.1 s | 16,384 | 8,903 + 3,388 (cap) | 1,725 MB |

Heap follows the total prepared, and the menu side (3,300-9,600, depending on how long the menus were
open) is now the larger part. Frames per 5 s match the earlier runs.

Hitches are not what the selection decides:
- `[pso-hitch]` logs any slow driver call on any thread and stops at 64. The Rome/Eiger "64" was the cap,
  mostly on the draw-miss builder threads.
- These calls are full builds with no blob. Rome's second visit still created 192 new blobs and Monza
  8-71 per race; car-0 races 0. Arcade opponents are random, so each race brings car shaders never
  built before. No learned set can hold them.
- The car list builds 7-11 pipelines without a blob in every run, before the race; a separate menu
  item.

Test: `race_prewarm.py` step 13 (sessions first in draw order, newest race first, index fill, the
limit, non-members left out, `RSX_RACE_SET=0`).

Next, if wanted: a menu set the same way (menu sessions, a menu budget). The menu pass prepares
3,300-9,600 pipelines, while a menu visit draws a few hundred to ~1,500. That is the remaining RAM
lever (~70 KB of driver heap per pipeline).

## The race pack matches member by member; full-cap and other-settings members cost nothing (`perf/v0.3.3-field-gpu`, 2026-11-27)

The pack was used only when its member list equalled the race index exactly. The index gains a few
pipelines every race (compaction keeps it newest-first at 16,384), so the pack missed on nearly every
load. The gate then prepared the set from per-file reads (48-60 s on four helpers here), and the pack was
rewritten in the race's first one to two minutes. Measured on the real cache: 16,384 members shared, 20
new in the index.

Changes (runtime, each with a switch):

- **Member-wise matching** (`RSX_RACE_PACK_MEMBERS`, `=0` whole-index as before). The pack's own record
  list must still match its checksum. Index members the pack lacks are prepared from their files; pack
  members the index dropped are skipped. The pack is rewritten only when either share passes
  `RSX_RACE_PACK_REFRESH_PCT` (default 10).
- **Room before reads** (`RSX_PSO_ROOM_FIRST`, `=0` old). Once the preload cap (12,288 with the 4,096
  reserve) is full, every later member was turned away only after reading its recipe file. The pack path
  even fell back to the files for it. A full cap now rejects without any read: 7,155-10,806 members per
  load here.
- **Recipes for other settings are not "stale"** (`RSX_RACE_PACK_DESC_STALE=1` old). 1,615 race recipes
  fail the description hash under the current root signature: they were recorded with other renderer
  settings. A rewrite copies the same files back, so counting them stale rewrote the pack after every
  load for nothing. They are now a plain rejection.
- **Unfinished pack files are removed** at worker start (`RSX_RACE_PACK_TMP_CLEAN=0` keeps them). A game
  closed during a rewrite left a `race-pack-v1.bin.<tid>.tmp` of up to 400 MB; two runs here left 152 and
  353 MB.
- The prep split line now gives stale reasons and `cap_full`; F8 has a "Race pack members" line.

Monza, user settings (1440p ultrawide, DLAA, 4x MSAA), same build otherwise:

| Run | Pack | Gate (helpers) | RaceLoad -> RaceAssets | Pack rewritten |
| --- | --- | ---: | ---: | --- |
| earlier runs today (mem1-3) | miss, files | 48-60 s | | yes |
| pm1 (member-wise only) | hit, 19 from files | 21.0 s | 36.7 s | started (stale 1,615) |
| pm2 (+ room first) | hit, 32 from files | 7.8 s | 23.5 s | started (stale 1,615) |
| pm3 (all) | hit, 109 from files | 2.3 s | 17.9 s | no |
| pm4 (all) | hit, 122 from files | 1.7 s | 17.5 s | no |

The pack read itself is 525-630 ms. Frames per 5 s in the race match the earlier runs (the full-field
drops to 120-190 are unchanged; that is the open GPU/CPU issue, not this). Test:
`scripts/test/race_prewarm.py` (new steps 6-6d: whole-index rollback, member-wise hit with files for the
rest, rewrite past the limit, dropped members skipped; leftover temp file removed).

Open, the user's "smarter race packs": most of a learned race set never becomes resident. The cap fills
after about 5,500-7,600 race members (the menu set and earlier preparation take the rest), so the
remaining ~9,000-10,800 pack members are read and never used. In the earlier report only ~1,700 of
12,288 preloaded pipelines were drawn. A per-track set, or one ordered by actual use, would fit in the
cap and shrink the pack.

## Where the RAM goes in a race; the race pack is written as it is built (`perf/v0.3.3-field-gpu`, 2026-11-27)

The user's 22:15 report: working set 4,327 MB (peak 4,764), 1,056 MB of 16 GB free, 5.9 M page faults.
Measured here at Monza (same settings, `-Tab 1 -Track 2 -Car 37`), by working-set pages per region and a
walk of the process heap (`GT5P_HEAP_LOG=<s>`, new; the F8 report now has the same three lines,
`GT5P_HEAP_REPORT=0` leaves them out):

| Part of a 3.2 GB race working set | MB |
|---|---|
| Process heap (malloc and the driver's own objects), 16 MB segments | ~1,600 |
| NVIDIA shader cache files mapped by the driver (`*.nvph`, file-backed, trimmable) | ~725 |
| Our D3D12 heaps/buffers in system memory (64 MB staging ring, 160/128/99/54 MB, ...) | ~550 |
| `gt5.exe` image | ~87 |
| Guest memory touched | ~117 |
| Thread stacks (129 threads) | 3 |

The heap is mostly pipelines. ~16,600 pipelines were alive (resident cap 12,288 plus race and demand
builds); the driver keeps about a dozen blocks per pipeline (13,728 B x2, 1,592 B x8, 5,944, 5,048, ...),
~60-100 KB each. With `RSX_PSO_RESIDENT_MAX=4096` the heap was 720 MB instead of 1,955 MB, frames per
5 s the same, but 7 pipeline hitches over 50 ms against 2: not free, left at the default. In the user's
report only 1,663 of the resident preloaded pipelines were drawn in that session.

**Race pack writes held up to 768 MB.** The race pack (`race-pack-v1.bin`, 400 MB, 16,384 members) was
built in memory and its buffer doubled to 512 MB; the last `realloc` needed 256 + 512 MB at once. Its
membership hash changes whenever a race learns a pipeline (the index is full at 16,384, so new members
replace old ones), so it almost never hits (`pack_hits=0` in the user's reports) and is rewritten after
nearly every race load, below normal priority during the first 50-120 s of the race. It is now written to
its file as it is built: version 2, payload after the header and tables at the end, checksum kept as it
goes (`RSX_RACE_PACK_STREAM=0` builds version 1 in memory as before; both are read). Monza: heap peak
1,643 MB during the store against 2,212 MB; 402 MB pack written in 121 s; same frames per 5 s.
`scripts/race_preload_pack.py` reads and builds both versions; `race_prewarm.py` (WARP) covers both,
and needed stubs for `s_device_lost` and `pso_wait_notify` (it had stopped compiling).

Open: a pack that matches by member instead of by whole-index hash would skip the per-file race prewarm
(82 s of blob reads across four helpers here) and the rewrite in most races.

## Full-field race frame drops: what is left after the copy fixes (`perf/v0.3.3-field-gpu`, 2026-11-26)

Fourth reports (`gt5p-debug-20261126-22150{2,4}-*-63984-*.zip`, build with the shared snapshots; MP4-12C
against a premium field, Monza): self copies now 161 MiB a frame with up to 28 snapshots shared (the
glass fix works). Still 134-208 frames per 5 s for ~25 s after the start: replay 15-25 ms a frame with
2,900-4,077 draws, walker waiting 5-8 ms for the GPU, fifo ~22 ms a frame; four SPU lanes at 93-95%.

Reproduced here with `gt5boot.ps1 -Route race -Tab 1 -Track 2 -Car 37` (a McLaren; the Arcade car list
is one car per Right, Fiat 500 first): 25-37 FPS for ~25 s after the start, then 60. Measured in that
stretch (`GT5P_PRESENT_PROF=1`): **GPU 7-9 ms a frame** (6.3 later), so the GPU is not the limit; the walk
takes ~18 ms of CPU a frame (8 later) and the replay 10-13 ms of CPU. The walker's "waited for the GPU" is
`rt_submit` waiting for the frame the replay just submitted: the whole frame was one command list sent at
the end, so GPU time followed replay time.

- **Tried, not kept:** submitting the replay's command list in pieces at render-target switches every
  300 draws (overlapping GPU with replay). The walker's GPU wait fell from 6-8 to 1-1.6 ms but the replay
  grew by the same amount and frames per 5 s in the stretch did not change (183 vs 187); removed.
- **Not the cost:** the lanes' 48% in `spurs_pool_lane` is the sampler counting blocked lanes (the
  samples sit after its `WaitForSingleObject`). First-race pipeline builds (`[pso-hitch]` 50-300 ms on the
  helpers) happen once per new field: 12 on this machine's first McLaren run, 0-1 on later ones.
- **Open:** per-draw CPU cost in recording (walker) and replay with the whole premium field near: the next
  step is a profile of those two threads alone in that stretch.
- **Test fix:** `Get-GT5RaceRoute` with large `-Car` values exceeded `PAD_HOLD`'s 256 timed presses and
  dropped the race-start presses; the track/car selection retries now stop 60 s after their screen.

## Full-field race frame drops: headlamp-glass snapshots shared per texture-cache invalidate (`perf/v0.3.3-field-gpu`, 2026-11-26)

Third set of reports (`gt5p-debug-20261126-2053{45,05,12}-*-51344-*.zip`, build with both fixes below; RTX 4060,
3440x1440 DLAA, MSAA 4 in settings, 451 MB of RAM free): Monza with premium cars close (MP4-12C, SLS), 114-210
frames per 5 s, the walker waiting **9-14 ms a frame for the GPU**, and `self copies` **61-81 a frame, 542-1307
MiB**. In light scenes the same field read 50 copies, 123 MiB.

- **Measured.** `RSX_SELF_TRACE=<n>` (new; logs self-read draws into targets of 1 Mpixel or more): almost all
  the large copies are three fragment programs (`0x062CC481`, `0x062CF001`, `0x062DC581`), each sampling the
  3440x1440 scene on unit 10 while drawing into it: three headlamp-glass layers per premium car, in the main
  view (scissor 1280x1080, the whole target) and again in the rear-view mirror pass (scissor 512x256). Each
  took a full 40 MB copy. A new per-draw count of texture-cache invalidates (`INVALIDATE_L2` bit 0, what
  `cellGcmSetInvalidateTextureCache` sends) shows the game invalidates **once** before the three layers.
- **Fix (`libs/video/rsx_d3d12_backend.c`, `rsx_commands.c`).** Draws into one target that were recorded
  with the same invalidate count, viewport and scissor share one snapshot within a replay: the RSX could not
  have shown a layer what the layer before it wrote either (`RSX_SELF_EPOCH=0` old). A different viewport
  (each level of a mip chain built in one surface) always copies again. Only the targets (A, MRT 1-3) that
  the program's sampled units alias are copied; it used to copy A and every MRT target
  (`RSX_SELF_READ_ONLY=0` old). A multisampled target is resolved straight into the snapshot, leaving `res`
  marked out of date (`RSX_SELF_RESOLVE=0` resolves and copies). `[present-thread]` reports `N resolved into
  the copy, M shared`.
- **Rejected as a default:** copying only the draw's viewport inside its scissor (`RSX_SELF_SCISSOR=1`,
  experiment). It took the steady 50 small copies from 123 to 2 MiB, but a mip-chain draw reads the level
  above its viewport, which that leaves stale.
- **Result** (Monza `-Tab 1 -Track 2 -Car 1`, user's settings, busiest 5 s window after the start, same build):
  large copies 394 -> 176 MiB a frame, 5.9-6.3 snapshots shared a frame. FPS over 52 s 57.7 (old) vs 56.9
  (new): this car's field has about 7 glass draws a frame against the report's ~31, so this machine's run was
  not limited by them. On the report's frames (~31 extra 40 MB copies) the expected saving is about 0.8 GB of
  copies a frame. Race shots unchanged.
- **Still open:** the 20-30 s slow stretch after the start (replay 12-16 ms, GPU wait 6-7 ms) is in both
  runs and is not the copies; the reports' first-race pipeline builds (`[pso-hitch]` 50-250 ms on the helper
  threads) and low free RAM. Tests: `scripts/test/self_read_share.py` (compiles the real rule),
  `scripts/test/rt_self_read.py` (its end marker had gone stale after the frame-generation change; fixed).

## Full-field race frame drops: walker no longer waits for the replay on guest copies (`perf/v0.3.3-field-gpu`, 2026-11-26)

Follow-up reports (`gt5p-debug-20261126-15131{0,5}-*-69908-*.zip`, frame generation paused by the guard below):
the same drop at Monza's start with the field in view. Frame history: FIFO walk 11-28 ms a frame (one CPU
thread, budget 16.7), GPU ~19.5 ms, 1 GB of RAM free. Route: `gt5boot.ps1 -Route race -Tab 1 -Track 2`
(World Circuits, third entry; `-Track 0` is a different circuit), 16 cars, we start last.

- **Measured.** `RSX_DRAWPROF=1`: at the start the recording stages are ~10 ms of a 17 ms walk (index/vertex
  upload ~3.5 ms, index finish + GPU vertex setup ~2.7 ms, constants ~2.5 ms). A sampled run (`/MAP` relink,
  `GT5P_SAMPLE=2 GT5P_SAMPLE_PRESENT=1`) put 5.8% of the walker's samples blocked inside
  `rsx_d3d12_before_guest_copy`: a guest copy (NV0039) into memory a texture of the frame *being replayed* binds
  made the walker spin up to 30 ms (`RSX_COPY_SNAP_WAIT_MS`) for that replay, serialising walker and replay.
  New `[present-thread]` field `copy waits N (M ms)`: 0.2-0.5 waits, **1.7-5 ms a frame** in the race.
- **Fix (`libs/video/rsx_d3d12_backend.c`, `RSX_COPY_SNAP_REPLAY=0` rollback):** keep the bytes for the
  replaying frame as for the recording one: append a snapshot to its table (`tex_src` reads it) instead of
  waiting. Append-only, published after the copy with a barrier; cubes, a full table (128) or a shorter
  existing copy still wait. `rt_submit` resets a frame set's table when it is taken for recording, so a copy
  kept after its `tex_snap_frame_done()` cannot serve a later frame.
- **Result** (Monza, user's settings, 51 s from the race start, one run each): **41.9 -> 46.6 FPS**, walk
  15.2 -> 11.6 ms a frame, late 68.9% -> 54.1%; copy waits 3-4 ms -> ~0.2 ms a frame. Race shots unchanged.
- **Still open:** draw recording itself (~10 ms at the start) and replay (10-14 ms) with 2,000-3,000 draws;
  premium cars add draws. Test: `scripts/test/copy_snap_replay.py` (source wiring).

## Full-field race frame drops: frame generation refresh guard (`perf/v0.3.3-field-gpu`, 2026-11-26)

User report (`gt5p-debug-20261126-135336-919-82284-1.zip`, v0.3.2, Monza with a full grid, premium cars worst):
3440x1440 21:9, DLAA, **frame generation 2x**, RTX 4060, 99-100 Hz display. In the race the game produced
92-168 frames per 5 s (18-33 FPS) with the walker waiting 17-29 ms per frame for the GPU; light scenes sat at
exactly 251 frames per 5 s (50 FPS, the 20 ms intervals of the report's frame history).

Measured on the same machine, High Speed Ring Arcade race, `gt5boot.ps1 -Route race -FrameTest -Settle 40`
at the user's settings (41-42 s windows):

| Configuration | FPS | late (>20 ms) |
| --- | ---: | ---: |
| DLAA + FG 2x (the report's) | 45.6 | 73.3% |
| DLAA + FG 2x, no self-read copies (`RT_NO_SELFCOPY=1`) | 47.9 | 67.4% |
| DLAA, FG off | 59.4 | 3.2% |
| MSAA 4x, no DLAA/FG | 59.6 | 2.4% |
| DLAA + FG 2x, refresh guard (new default) | 58.7-59.3 | 3.0-4.6% |
| the same, `RSX_FG_REFRESH_GUARD=0` | 46.2 | 73.8% |

- **Cause.** Every generated frame is a present; the swap chain has no tearing flag, so presents are held to the
  display's refresh. 2x on a 100 Hz display can show at most 50 real frames a second, below the game's 60, and
  the DLSS-G work and the HUD-less copy cost GPU time on top, which is where a full grid of premium cars drops
  further. DLAA itself costs about nothing here (59.4 vs MSAA 59.6).
- **Ruled out:** self-read snapshots (a draw sampling its own target, e.g. headlamp glass). The new
  `self copies N (M MiB) per frame` field on the `[present-thread]` line counted 68 copies, ~130 MiB a frame,
  i.e. small targets, not the 40 MB scene; removing them all gained ~1 ms (45.6 -> 47.9). Copying only the
  sampled target instead of target A plus every MRT changed nothing (no MRT copies happen) and was dropped.
- **Fix (`libs/video/rsx_d3d12_backend.c`, `RSX_FG_REFRESH_GUARD=0` rollback):** `fg_eval_frame()` generates at
  most `fg_fit_for_hz(Hz)` frames, `floor(Hz * 1.03 / 60) - 1` (2x from 117 Hz, 3x 175 Hz, 4x 234 Hz), reading
  the window's monitor rate every 2 s. With nothing to generate it returns before the FG feature is created
  (no VRAM spent) and the HUD-less copy stops; a later resume resets the FG history. Logged once per rate:
  `[fg] display 100 Hz: up to 0 generated frame(s) ... paused`. F1 and the settings file say so.
- **Not addressed:** the Monza scene itself was not driven here (no scripted route); its present-thread replay
  reached 10-23 ms a frame in the report, so a full premium grid may still dip below 60 without FG. The report
  also showed 2.1 GB of 16 GB RAM free and 52/58 GB commit.
- **Test:** `scripts/test/fg_refresh_guard.py` (compiles the real `fg_fit_for_hz` for 21 rates; checks the guard
  precedes FG init and the rollback exists).

## Release 0.3.2 built & verified (2026-11-26)

Tag `v0.3.2` = `c9d0eef` (branch `0.3.2`): fixes `#92` (Ford GT40 Mk.IV inverted in main view on 0.3.1 — no-cull bit 2 only on explicit CW `0x0900` mirror pass), `#93` (static cubemap full mip pyramid upload + `rsx_texture_layout()` DXT3/DXT5 face stride), `#89` (`RSX_TEX_WW_DENSE_DIRTY` dense check on write-watch-dirty held textures), `#91` (pre-create `rpcs3/log/` + log headless RPCS3 exit code in 2.11 PKG installer), and adds `#90` (Right-Stick-to-D-Pad RA mode + remappable controller/keyboard speed-toggle hotkeys in `F1 > CONTROLLERS`).
Built cleanly under `C:\pt5-release\0.3.2\final` (refreshed 4-route PGO `12e4484c7c4f`: `0` stale hash mismatches, `926` without a record; 2.11 engine built cleanly under `C:\pt5-release\0.3.2\v211`). Unified `01.04 + 02.11` ZIP `134` files, SHA-256 `667eefdfa8aefb6cc3e6a4c1487ccb8fac8ece76c2874f3f8b60058ec36c3466`.

Packaged 01.04 engine (`gt5.exe`), High Speed Ring 60 s frame test (`RSX_CMD_CHECK=1`, `0` reports / `0` `PSO FAIL`):
- **59.7 FPS** (`1.0%` late, median `16.6 ms`, p99 `20.0 ms`, max `27.3 ms`, `walk 6.14 ms/frame`; steady `300–301` frames/5 s on track).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on both the ZIP and extracted folder. VirusTotal (`C:\pt5-release\0.3.2\vt.log`): ZIP `1/64`, `gt5.exe` `1/61`, and `gt5_211.exe` `1/68` (`Webroot=W32.Malware.gen` only; `0` on Bitdefender, Microsoft Defender, and all other engines), `tourline5.exe` `2/68` (`APEX=Malicious`, `Trapmine=suspicious.low.ml.score` allowed; `0` on Bitdefender, Microsoft Defender, and all other engines), `pt5_upscale_dlss.dll` `0/68`, `nvngx_dlss.dll` `0/67`, `nvngx_dlssg.dll` `0/70`, all 9 other DLLs `0/63–72`.

## 0.3.2 fixes & controller features: #89-#93 (`0.3.2`, 2026-11-26)

- **#92 Ford GT40 Mk.IV inverted in main view on 0.3.1 (`libs/video/rsx_d3d12_backend.c`):**
  - `0.3.1`'s `#86` change preserved `front_face == 0x0901` (CCW -> `FrontCounterClockwise = TRUE`) when `cull_face_enable == 0`, which flipped `SV_IsFrontFace` in the normal CCW main view because `#30` had inverted `RSX_FP_FACING` against `FrontCounterClockwise = FALSE`. `rsx_cull_key()` now sets bit 2 for `cull_face_enable == 0` only when `front_face == 0x0900` (explicit CW, i.e. the horizontally mirrored rear-view mirror), so both the main view (`#92`) and rear-view mirror (`#86`) keep the right `FACING` sign with zero shader-cache invalidation.
- **#93 Harsh/banded car reflections on Standard & dealership cars (`libs/video/rsx_d3d12_backend.c`, `RSX_TEX_CUBE_MIPS=0` rollback):**
  - `vp_upload_tex_slot()` previously skipped mip levels `1..N-1` for all static cubemaps (`levels = 1`, `sv.TextureCube.MipLevels = 1`), clamping every rough metallic `SampleLevel`/`SampleBias` reflection lookup to razor-sharp mip 0. Its `_face_bytes` loop also checked `bpp == 8 ? 16u : 8u` when `bpp` is `1` for compressed formats, halving the face stride of DXT3/DXT5 cubemaps. `vp_upload_tex_slot()` now uploads the full cubemap mip pyramid (`6 * levels` subresources via `mip_fp[96]`, `sv.TextureCube.MipLevels = levels`) and computes `_face_bytes` via `rsx_texture_layout()`.
- **#89 Stale texture / `[tex-ww-miss]` in `RSX_TEX_WRITE_WATCH` (`libs/video/rsx_d3d12_backend.c`, `RSX_TEX_WW_DENSE_DIRTY=0` rollback):**
  - When `GetWriteWatch` reported that a held texture's pages were written (`!ww_clean`) but the 1024-sample sparse checksum `tex_csum` missed the change, `tex_slot_unchanged()` advanced `c->ww_gen = ww_now` without running `tex_dense_sum()`, swallowing the dirty signal for 128 frames (`[tex-ww-miss]`). `tex_slot_unchanged()` now sets `force_dense = 1` whenever `ww_now && c->ww_gen && !ww_clean` so write-watch-dirty textures are always densely verified before being stamped clean.
- **#90 Remappable speed-toggle hotkey (controller & keyboard) + Right-Stick RA Functions (`libs/input/cellPad.{h,c}`, `src/gt5p_settings.{h,cpp}`, `src/gt5p_settings_ui.cpp`):**
  - Added `[input] right_stick_dpad` (`PAD_RS_DPAD`, `off` / `in_race` / `always`, default `off`) via `cellPad_set_rs_dpad()` + `cellPad_set_in_race()`, mapping right-stick deflections (`< 64` / `> 192`) to D-Pad Up/Down/Left/Right and centering the right stick so players can adjust in-race RA functions without using the D-Pad.
  - Added `[input] speed_hotkey_pad` (`GT5P_SPEED_PAD`, default `off`, any PS3 button) and `[input] speed_hotkey_key` (`GT5P_SPEED_KEY`, default `F2`, or `Off` / any key name) to cycle game speed (`1x`/`2x`/`3x`) live from either controller or keyboard. All three options are exposed live in `F1 > CONTROLLERS`.
- **#91 Headless RPCS3 2.11 PKG installer `Log file open failed` (`launcher/launcher.cpp`):**
  - `managed_rpcs3()` now pre-creates `tools-v211/rpcs3/log/` (and `tools/rpcs3/log/`) on both fresh unpack and cached reuse so headless RPCS3 can open `log/RPCS3.log` before any GUI run. `install_package()` also appends the headless RPCS3 exit code and `package_installed` state to `logs/install-package.err` on failure.
- **Verification:** `scripts/test/issues_89_91.py`, production-flag `clang-cl` compile of `rsx_d3d12_backend.c`, `cellPad.c`, `gt5p_settings.cpp`, `gt5p_settings_ui.cpp`, and `launcher.cpp`, `setup_runtime.py --check`, and single-shot `git apply --check` on a fresh `5244db9` export.

## Release 0.3.1 built & verified (2026-11-26)

Tag `v0.3.1` = `d1b9a8f` (branch `0.3.1`): shader interpreter overhaul (dynamic 16-sampler table, parallel background variant & demand PSO workers, border-wrap support, `nodisc` prewarm parity, vertex interpreter & replay CPU opts), DLSS-G hudless color + real camera projection, per-object MV un-jittering, DLSS-scaled scene RT stutter fix (`rt_is_small_offscreen()`), post-race replay depth preservation, 01.04 GT Life Options hint fix, and fixes for `#85`, `#86`, `#87`, and `#88`.
Built cleanly under `C:\pt5-release\0.3.1\final` (refreshed 4-route PGO `664cecdb71c0`: `0` stale hash mismatches, `914` without a record). Unified `01.04 + 02.11` ZIP `134` files, SHA-256 `36aa1e7edad1e7799a139ecab78827e79c0e06fc4da0827b8a744374c0a63d6b`.

Packaged 01.04 engine (`gt5.exe`), High Speed Ring 60 s frame test (`RSX_CMD_CHECK=1`, `0` reports / `0` `PSO FAIL`):
- **59.9 FPS** (`0.1%` late, median `16.6 ms`, p99 `18.9 ms`, max `25.6 ms`, `walk 5.82 ms/frame`; steady `300–301` frames/5 s on track).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on both the ZIP and extracted folder. VirusTotal (`C:\pt5-release\0.3.1\vt.log`): ZIP `1/64` and `gt5.exe` `1/67` (`Webroot=W32.Malware.gen` only; `0` on Bitdefender, Microsoft Defender, and all other engines), `nvngx_dlss.dll` `0/70`, `nvngx_dlssg.dll` `0/70`, all 9 other DLLs `0/63–72`, `tourline5.exe`/`pt5_upscale_dlss.dll`/`gt5_211.exe` `0/0` (unscanned fresh hashes from ZIP).

## 0.3.1 bug fixes: #85, #86, #87, #88 (`0.3.1`, 2026-11-25)

- **#86 Rear-view mirror white/chrome streaks on two-sided cars (`libs/video/rsx_d3d12_backend.c`, `RSX_CULL_FRONT_FACE_ALWAYS=0` rollback):**
  - `rsx_cull_key()` previously returned `dc` early whenever `cull_face_enable == 0` (or `CULL_OFF_FP` matched), dropping bit 2 (`front_face == 0x0901`, CCW). Two-sided car shaders reading `FACING` (`SV_IsFrontFace`, e.g. Ford GT40 Mk.IV) kept `FrontCounterClockwise = FALSE` in the horizontally mirrored rear-view mirror, inverting their normals. `rsx_cull_key()` now preserves bit 2 even when culling is off.
- **#88 Missing car body panels in generated thumbnails (`libs/video/rsx_d3d12_backend.c`, `RSX_PSO_WAIT_OFFSCREEN_FRAME_MS=500` rollback):**
  - One-shot car thumbnail renders (`rt 0x1980000`, `384x216` -> `1536x864`) compile 10+ unseen shaders in one frame and previously exhausted the 500 ms per-frame `RSX_PSO_WAIT_OFFSCREEN_MS` cap, permanently omitting late draws (`still pending, left out`) from the saved PNG. Kept `RSX_PSO_WAIT_OFFSCREEN_MS` (default `500`) as the per-draw timeout and added `RSX_PSO_WAIT_OFFSCREEN_FRAME_MS` (default `4000`) as the per-frame budget; `gave_up[]` now records only draws that exhaust their own `wait_ms`.
- **#85 11 s freeze after changing settings in F1 menu (`libs/video/cellGcmSys.c`, `GCM_BAD_BRANCH_RETRY_MS=0` rollback):**
  - An unmapped `JUMP` (`io=0x012A8344`, `0x2C000000`) observed mid-DMA inside an SPU display list immediately called `gcm_fifo_resync_why("unmapped-JUMP", &s_fifo_getoff, put)`, jumping `get` to PPU `put` and dropping the rest of the SPU list and its backend label write, permanently stalling `gFKsE` at `0x00B95248`. Both `unmapped-JUMP` and `unmapped-CALL` now park and re-read for up to `GCM_BAD_BRANCH_RETRY_MS` (default `50` ms) before logging and resyncing.
- **#87 2.11 boot crash `ADHOC(read error at 2044938)` in `GlobalStatus.ad:155` (`scripts/guest_eh_patch.py`, `config/targets.json`):**
  - `func_009F67A4` (`bl 0x00A5CF54` at `0x009F683C`) has a real `catch (...) { return false; }` landing pad at `0x009F6850` that was not emitted in `func_009F67A4` because the lifter stopped at `b 0x009F6870`. Added optional `pad_body` support to `scripts/guest_eh_patch.py` (with `--check`/`--restore` round-trip) and registered `0x009F67A4` (`call: 0x009F683C`, `pad: 0x009F6850`) in `BCUS98114-v211`'s `guest_eh.catch_sites`. Re-run `guest_eh_patch.py` after any 2.11 re-lift.
- **Verification:** `scripts/test/issues_85_88.py` (all 4 fixes, including compiled `rsx_cull_key` default + rollback and real 2.11 `func_009F67A4` round-trip), `scripts/test/vp_fallback_pso.py` (WARP), production-flag `clang-cl` compile of `rsx_d3d12_backend.c` & `cellGcmSys.c`, `setup_runtime.py --check`, and single-shot `git apply --check` on a fresh `5244db9` export.

## 0.3.1 DLSS-G quality, DLSS stutter, replay depth & GT Life Options hint fixes (`0.3.1`, 2026-11-25)

- **DLSS-G Frame Generation hudless color & real camera projection (`src/pt5_upscale_dlss.cpp`, `libs/video/rsx_upscale_plugin.h`, `libs/video/rsx_d3d12_backend.c`; rollbacks `RSX_FG_HUDLESS=0`, `RSX_FG_REAL_PROJ=0`):**
  - Extended `Pt5FgEval` (backward-compatible) with `hudless` texture, `has_camera`, `view_to_clip[16]`, camera basis (`pos/up/right/fwd`), `near/far/fov/aspect`, and `pinhole`.
  - Captured the hudless backbuffer immediately after the scene/HUD boundary draw (`d == FR->mv.disp`, `cur_rt < 0`) and extracted real camera matrices/FOV/near/far from `FrameSet.mv.vp` (`fg_extract_camera()`), passing `pHudless` + `hudLessSubrectSize` and real `cameraViewToClip`/`clipToCameraView` to NGX DLSS-G. Verified on `3440x1440` `RSX_AA=dlss_q RSX_FG=2x`: crisp HUD text and clean background interpolation behind HUD, `0` NGX errors.
- **Per-object motion-vector un-jittering (`libs/video/rsx_d3d12_backend.c`, `RSX_MV_OBJ_UNJIT=0` rollback):**
  - Folded `-jit` into `rsx_mvt` (`T[0..11]`) on the CPU in `vp_record_cb()` (zero HLSL/PSO cache changes) via `jit_cur_px()`. Also verified `RSX_DLSS_JITTER_SIGN=+1.0f` objectively via 8-frame static MAE (`0.124` for `+1` vs `0.385` for `-1`, pre-DLSS `6.947`).
- **DLSS Quality / Car Select / 3D menu stutter fix (`libs/video/rsx_d3d12_backend.c`):**
  - Added `rt_is_small_offscreen(int rt)` so DLSS-scaled 3D scene targets (`dlss_is_scene_rt(r->off) || rs_host_scaled(r->w, r->h)`, e.g. `2292x960` on `3440x1440` DLSS-Q) are no longer misclassified as small offscreen RTs and no longer trigger the `500 ms` synchronous `RSX_PSO_WAIT_OFFSCREEN_MS` stall on new shaders.
- **Post-race replay depth preservation (`libs/video/rsx_d3d12_backend.c`, `RSX_DEPTH_KEEP_ZETA=0` rollback):**
  - Prevented depth-less full-screen passes (`!dr_wants_depth(dr)`) from clearing `dsv_main` or stealing `depth_owner_z`, and preserved depth across color-RT switches when `dr->zeta_off == depth_owner_z[depth_ms]`, fixing replay cars drawing over trackside walls/guardrails.
- **01.04 "PC settings" hint stuck after leaving Options to GT Life (`config/targets.json`):**
  - Added `GTLife=9/UC/F0` to `BCUS98114-v104`'s `screen_files` and `GTLife:screen` to `screen_roles` so returning from Options to GT Life clears `s_in_options` immediately when `9/UC/F0` is re-read.
- **Patch hygiene (`patches/ps3recomp-5244db9-local.patch`):**
  - Cleanly 3-way merged the above runtime edits with `0.3.1`'s shader interpreter overhaul (restoring all 25 new runtime files that were untracked in `db2505e`'s patch) and verified single-shot `git apply --check` on fresh `5244db9`.

## 0.3.1 shader interpreter overhaul (`0.3.1`, 2026-11-25)

Implemented all 8 shader-interpreter improvements in the isolated `0.3.1` runtime (`ps3recomp-v031`, folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`):

- **Dynamic 16-entry `SamplerState` descriptor table (`RSX_SHADER_INTERP_DYN_SAMP=0` rollback):** Replaced the 3×16-way static-sampler `switch (samp)` blocks in `scripts/test/gen_fp_interp_hlsl.py` with a shader-visible 16-sampler heap (`s_interp_samp_heap`, `SamplerState rsx_is[16] : register(s0)` bound at root parameter 9 via `rsx_set_desc_heaps()`).
- **Parallel background variant compilation (`RSX_SHADER_INTERP_BG_WORKERS`, default 2, max 4, `=1` old):** Thread-safe per-worker source buffer in `fp_interp_blob_v()`, prioritized `targets == 1` first, cutting cold 16-variant compile wall time from **`6,735 ms -> 2,250 ms` (`3.0x` faster, `-66.6%`)** with `0` draws dropped during variant startup.
- **Multi-threaded demand PSO workers (`RSX_SHADER_INTERP_PSO_WORKERS`, default 2, max 4, `=1` old) + `pso_wait_notify()`:** Scaled `interp_job_main` to 2 workers and signaled `s_pso_wait_cv` on interpreter PSO completion in both `interp_job_main` and `interp_prep_run`.
- **Border-addressed 2D texture support (`RSX_SHADER_INTERP_BORDER=0` rollback):** Passed `tex_border` and `tex_border_col[16]` in FP header words 12–13 so border-wrapped draws (including GT5's offscreen car-damage scratches) can use the interpreter instead of blocking.
- **`nodisc` prewarm parity (`INTERP_PREP_MAX` `1024 -> 2048`):** `interp_prewarm()` now prepares `nodisc=1` alongside base variants so non-discarding draws keep early-Z rejection without demand-compiling a new PSO.
- **Vertex interpreter HLSL overhaul (`scripts/test/vp_interp.hlsl`):** Switched to `Load4`, added identity-swizzle fast path (`0x1B`), guarded `VP_SRC` operand decoding, reused `C` for co-issued scalar ops, and replaced `if/else` chains with `switch (vec_op)` / `switch (sca_op)`.
- **Replay-thread CPU optimizations:** Persistent FP microcode encode cache (`RSX_SHADER_INTERP_ENC_CACHE=0` rollback), `VpSeen.input_mask` cached once in `vp_interp_see()`, `tex_mask`-filtered descriptor copies in `fp_interp_bind()` (`RSX_SHADER_INTERP_BIND_MASK=0` rollback), and O(1) open-addressed hash table (`s_interp_pso_ht[8192]`) for `s_interp_pso`.
- **Same-exe A/B verification (`BCUS98114-v104`, unprofiled `gt5.exe`, High Speed Ring):**
  - **Cold cache (brand-new empty cache, `RSX_CMD_CHECK=1`, `0` reports / `0` `PSO FAIL`):**
    - Variant compile wall time: **`6,735 ms -> 2,250 ms` (`-66.6%`)**; cold boot to `MusicDecode`: **`34.9 s -> 28.8 s` (`-6.1 s`)**.
    - Dropped draws (pop-in): **`33,957 -> 900` (`-97.3%`, `37.7x` fewer)** — `replay_fp` `25,866 -> 138` (`-99.5%`), `replay_vp` `8,091 -> 762` (`-90.6%`).
    - Interpreter fallbacks: **`5,406 -> 829` (`-84.7%`)**; PSO wait draws: **`5,572 -> 975` (`-82.5%`)**; interpreter PSO build time: **`7,874 ms (max 4,818 ms) -> 2,774 ms (max 606 ms)` (`-64.8%` total, `-87.4%` max)**.
  - **Forced interpreter (`RSX_SHADER_INTERP=f RSX_SHADER_INTERP_VP=f`, 100% interpreted draws):**
    - Race FPS: **`31.5 -> 37.3 FPS` (`+18.4%`)**; median `28.6 -> 26.1 ms`; **p99 `110.4 -> 43.8 ms` (`-60.3%`)**; **max hitch `682.9 -> 80.1 ms` (`-88.3%`)**.
    - FIFO walk CPU: **`10.71 -> 9.06 ms/frame` (`-15.4%`)**; per-draw `prepare` **`2.04 -> 1.29 us` (`-36.8%`)**, `encode` **`1.77 -> 1.02 us` (`-42.4%`)**, `bind` **`0.35 -> 0.28 us` (`-20.0%`)**.

## Release 0.3.0 built & verified (2026-11-25)

Tag `v0.3.0` = `5bb29d4` (branch `release/v0.3.0`): NVIDIA DLSS Super Resolution & DLAA (`pt5_upscale_dlss.dll` + `rel/nvngx_dlss.dll`, Preset K), direct-NGX NVIDIA DLSS Frame Generation (`Off/2x/3x/4x`, `rel/nvngx_dlssg.dll`, triple buffering, effective FG FPS in F3), Arcade menu / 2D vector font text fix (`#83`), compact 9-tab F1 PC Settings UI with dedicated **PATCHES** tab and live **Accurate Throttle Linearity** (`01.04` & `02.11`), F1 race-pause fix, and upstream `ps3recomp` v0.19.0/v0.20.0 runtime ports.
Built cleanly under `C:\pt5-release\0.3.0` (refreshed 4-route PGO `be2b822e5443`: `0` stale hash mismatches, `913` without a record). Unified `01.04 + 02.11` ZIP `134` files, SHA-256 `91ebe6ff365462af3325aafa282f2aeabc884e566170990f4ea5b4a7decfda33`.

Packaged 01.04 engine (`gt5.exe`), High Speed Ring 60 s frame test (`RSX_CMD_CHECK=1`):
- **58.5 FPS** (`5.9%` late, median `16.7 ms`, p99 `24.5 ms`, max `56.3 ms`, `walk 6.43 ms/frame`; steady `299–301` frames/5 s on track).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on the ZIP and extracted folder. VirusTotal (`C:\pt5-release\0.3.0\vt.log`): ZIP `1/63` and `gt5.exe` `1/68` (`Webroot=W32.Malware.gen` only; `0` on Bitdefender, Microsoft Defender, and all other engines), `nvngx_dlss.dll` `0/70`, `nvngx_dlssg.dll` `0/70`, all 9 other DLLs `0/63–72`, `tourline5.exe`/`pt5_upscale_dlss.dll`/`gt5_211.exe` `0/0` (unscanned fresh hashes from ZIP).

## 0.3.0 upstream `ps3recomp` v0.19.0 / v0.20.0 runtime cherry-picks (`release/v0.3.0`, 2026-11-25)

Ported selected stability, performance, and input improvements from `sp00nznet/ps3recomp` v0.19.0–v0.20.0 into the isolated `release/v0.3.0` runtime (`ps3recomp-dlss`, folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`):

- **Fair FIFO `lwmutex` handoff (`PR #822`, `runtime/ppu/ppu_sysprx.cpp`):** Replaced contended `WaitOnAddress` wakeup with a per-slot FIFO waiter queue (`LwmWaiter` + thread-local auto-reset event) that hands ownership directly to the oldest waiter on release without dropping `st` to `0`, preventing unlock/relock starvation while preserving `PS3_LWM_SLOT_FREE` slot reclamation (`lwm_release_slot`) and `PS3_LWM_FUTEX=0` semaphore rollback.
- **Slotted-VS FP PSO survives `vp_gen` bumps (`PR #774`, `libs/video/rsx_d3d12_backend.c`):** Keyed `VPFPEntry.gen` as `vs_idx < 0 ? s_d3d.vp_gen : 0` across hash lookup (`s_fpi`), `s_fp_pend`, `fplk_key`, linear fallback, `PSOMISSDBG`, and cache store so vertex-program recompiles no longer invalidate slotted-VS fragment pipelines.
- **GPU fence waits only give up on `DEVICE_REMOVED` (`PR #764`, `libs/video/rsx_gpu_wait.h`, `libs/video/rsx_d3d12_backend.c`):** Added `rsx_gpu_wait_alive()` and wired `fence_wait_alive()` in `wait_for_gpu()` and `move_to_next_frame()`, keeping slow-but-alive GPUs from resetting command allocators/rings prematurely while still invoking `renderer_fail()` immediately on TDR (`GetDeviceRemovedReason != S_OK`).
- **SSSE3 16-byte quadword LS load/store (`PR #637`, `runtime/spu/spu_context.h`):** Enabled `SPU_LS_VEC` (`_mm_loadu_si128`/`_mm_storeu_si128` + `pshufb` word-swap, `-DSPU_LS_VEC=0` rollback) in `spu_ls_read128`/`spu_ls_write128`, eliminating 4×32-bit store-forwarding stalls on lifted SPU `lqd`/`lqx`/`stqd`/`stqx`.
- **Windows timebase & system time from host boot (`PR #788`, `runtime/ppu/ppu_sysprx.cpp`, `runtime/syscalls/sys_timer.c`):** Removed per-process QPC anchors from `ps3_system_time_us()` and `ppu_timebase_now()` (overflow-safe split multiply), matching PS3 console-boot uptime and POSIX `CLOCK_MONOTONIC` so boot-time RNG seeds vary across launches.
- **Positional face buttons on Nintendo pads (`PR #810`, `libs/input/cellPad.c`):** Set `SDL_GAMECONTROLLER_USE_BUTTON_LABELS=0` before `SDL_INIT_GAMECONTROLLER` in both static SDL and dynamic `s_sdl` Windows init paths (`SDL_GAMECONTROLLER_USE_BUTTON_LABELS=1` env var still overrides).
- **Opt-in FP safe division (`PR #601`, `libs/video/rsx_fp_decompiler.c`):** Added `RSX_FP_SAFE_DIV=1` (default off) guarding `OP_RCP` and `OP_DIV` against zero-division NaNs.
- **Opt-in SPU `put`-word FIFO kick (`PR #816`, `libs/video/cellGcmSys.c`):** Added `PS3RECOMP_GCM_SPU_PUT_KICK=1` (default off) in `gcm_note_spu_put()` to wake the FIFO walker immediately on SPU DMA writes covering `GCM_CONTROL_GUEST_ADDR`.
- **Already covered / skipped:** `PR #672` (GT5's `spu_coherency.c` already uses the faster `s_coh_line[32]` mirror array), `PR #811` (unified `rsx_draw_engine.c` only), `PR #817` (requires PPU re-lift; GT5 already has `GCM_FIFO_BURST`/`GCM_WALK_WAKE`).
- **Verification:** `setup_runtime.py --check`, single-shot `git apply --check` on fresh `5244db9`, `scripts/test/sync_slots.py`, `scripts/test/spu_helpers_sse.py`, `scripts/test/tls_reuse.py`, clean `gt5.exe` + `tourline5.exe` build, and live 30 s HSR race smoke test (`v1920smoke`, unprofiled `gt5.exe`, `RSX_CMD_CHECK=1`: `52.8 FPS`, `1589` frames, `0` errors).

## 0.3.0 DLSS steps 5 & 6: DLAA, DLSS Super Resolution, mip-bias & F1 settings (`release/v0.3.0`, 2026-11-24)

- **Plug-in ABI & standalone NGX D3D12 plug-in (`libs/video/rsx_upscale_plugin.h`, `src/pt5_upscale_dlss.cpp`, `CMakeLists.txt`):**
  - Defined a pure-C versioned ABI (`PT5_UPSCALE_ABI_VERSION = 1`) loaded dynamically by `rsx_d3d12_backend.c` via `LoadLibraryW` (`pt5_upscale_dlss.dll`), keeping `gt5.exe` free of any compile-time or link-time dependency on NVIDIA's SDK.
  - Built `pt5_upscale_dlss.dll` (~54 KB) against NVIDIA DLSS SDK `v310.9.16` (`third_party/dlss`, gitignored) using `NVSDK_NGX_D3D12_Init_with_ProjectID` (`NGX_ENGINE_TYPE_CUSTOM`), capability/driver checks, `NGX_D3D12_CREATE_DLSS_EXT`, and `NGX_D3D12_EVALUATE_DLSS_EXT`.
  - Reviewed `NVIDIA/DLSS` `LICENSE.txt`: §1(c)/§2(a)/§2(c)/§4(e) forbid committing SDK files to an open-source repo; Option 1 (ship our small `pt5_upscale_dlss.dll` + notice, have the launcher fetch `nvngx_dlss.dll` on demand from pinned NVIDIA release with SHA-256 + Authenticode check, or user-supplied) is documented in [plan-dlss.md](plan-dlss.md).
- **Step 5 (DLAA, `RSX_AA=dlaa` / `RSX_DLAA=1`, off by default) & Step 6 (DLSS Super Resolution, `RSX_AA=dlss_q|dlss_b|dlss_p|dlss_u|dlss_c`, `RSX_DLSS_SCALE`, `RSX_DLSS_PRESET`, `RSX_DLSS_MIP_BIAS`):**
  - Auto-enables `RSX_MV=2`, Halton(2,3) jitter (`ceil(8 / scale^2)` phases: 8 for DLAA, 18 for Quality, 24 for Balanced, 32 for Perf, 72 for Ultra Perf), and single-sampled scene targets (`rsx_msaa_samples() = 1`) when active.
  - Evaluates NGX DLSS on scene color (`r->res`), captured depth (`s_depth_copy` or own-depth `s_mv_depth` for scaled DLSS targets), and per-object+camera motion vectors (`s_mv_tex`) at the scene/HUD boundary draw (`d == FR->mv.disp`), writing to a UAV output target (`s_dlss.out_res`) and substituting it into unit 0 so GT5's resolve/bloom/HUD composite runs at full native display resolution.
  - Applies `log2(render / output)` `MipLODBias` on filtered static samplers (`s8..s15`) when rendering below output size; restores `SetDescriptorHeaps`, root signature, and `D3D_SD_RESET()` after NGX evaluate.
  - Clean automatic fallback (`s_dlss_disabled = 1`) when `pt5_upscale_dlss.dll` or `nvngx_dlss.dll` is absent, GPU is non-RTX, driver is too old, or after 3 consecutive eval failures.
  - Exposed **NVIDIA DLSS / DLAA** in `F1 > VIDEO` (`src/gt5p_settings*`, `[video] dlss` in `gt5p_settings.toml`, off by default).
- **Live verification (`BCUS98114-v104`, RTX 4060, unprofiled non-PGO `gt5.exe`, `RSX_CMD_CHECK=1`):**
  - **720p Native (4x MSAA, 30 s HSR):** `55.3 FPS`, median `17.5 ms`, p99 `25.9 ms`, max `39.2 ms`, late `18.4%`.
  - **720p DLAA (`RSX_AA=dlaa`, 30 s HSR):** **`56.9 FPS`**, median `17.0 ms`, p99 `24.9 ms`, max `33.8 ms`, late `12.5%`, `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`. `RSX_CAP` backbuffers (`1280x720`) verified artifact-free with crisp HUD and rear mirror.
  - **1080p DLSS Quality (`GT5P_RESOLUTION=1080 RSX_AA=dlss_q`, `1280x720 -> 1920x1080`, 18 Halton phases, `-0.585` mip bias, 20 s HSR):** **`56.0 FPS`**, median `17.0 ms`, late `10.5%`, `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`. `RSX_CAP` backbuffer (`1920x1080`) verified crisp upscaled 3D scene and native 1080p HUD.

## Release 0.2.1 built & verified (2026-11-24)

Tag `v0.2.1` = `06bc587` (branch `fix/v0.2.1`): bug fixes (`#76` cockpit near-plane clipping, `#74` long-session PPU TLS recycling, `#70` 32K pipeline cache, `#80` Moza R3 256-button / aux USB shifter / button D-pad, `#79` 2.11 Options hint), RPCS3 game-patch support (`#77` live Looser Chase Camera on 01.04 & 02.11, `#53` live Unlock FPS on 02.11), and RSX/SPU fast paths (`GetWriteWatch`, `GCM_FIFO_BURST`, SSE2 `shlqbii`/`rotqbii`, `GCM_FAST_BLIT`, PSO reserve).
Built cleanly under `C:\pt5-release\0.2.1` (refreshed 4-route PGO `5b21057b164e`: `1` stale hash mismatch on `func_00546AF4`, `888` without a record). ZIP `129` files, SHA-256 `6dc060c266b1e6e0344c5ff9f1a17664185c06e824f8f9190817e0c4aae4f7f3`.

Packaged 01.04 engine (`gt5.exe`), High Speed Ring 60 s frame test (`RSX_CMD_CHECK=1`):
- **59.6 FPS** (`1.4%` late, median `16.6 ms`, p99 `20.6 ms`, max `48.5 ms`, `walk 6.21 ms/frame`).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on the ZIP and extracted folder. VirusTotal (`C:\pt5-release\0.2.1\vt.log`): ZIP `0/62`, `gt5.exe` `0/63`, `gt5_211.exe` `0/67`, all 9 DLLs `0/68–72`, `tourline5.exe` `2/70` (`APEX=Malicious` + allowed `Trapmine`; Microsoft Defender `0`, same unsigned launcher ML false positive as v0.2.0).

## v0.2.1 bug fixes (`fix/v0.2.1`, 2026-11-24)

- **Fixed: Cockpit / rear-of-car near-plane clipping & overdraw (#76; also affects #61/#33)** (`../ps3recomp-tourline5/libs/video/{rsx_commands.h,rsx_commands.c,rsx_d3d12_backend.c,rsx_fp_interp_backend.inc}`, folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`):
  - **Root cause:** In #76's debug screenshot (`game-window.bmp`, VW Kübelwagen cockpit view; reporter also saw it on the Lexus LFA interior/rear), rear-of-car geometry behind the cockpit camera drew *in front of* the dashboard/windshield. Both guest PSO builders (`vp_get_fp_pso` and `interp_get_pso`) zero-initialized `D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {0}` and left `DepthClipEnable = FALSE` (`0`), disabling near/far Z-clipping on every guest draw and clamping behind-near-plane geometry to `z = 0.0`. `NV4097_SET_ZMIN_MAX_CONTROL` (`0x1D78`) was also unimplemented.
  - **Fix:** Added `NV4097_SET_ZMIN_MAX_CONTROL` (`0x1D78`, reset default `1` = `cull_near_far_enable=1, zclamp_enable=0`) to `rsx_state` and `rsx_commands.c`, packed depth-clip-disable into `rsx_cull_key` bit 3 (`0 = DepthClipEnable TRUE` so all existing `rsx_interp_classes` match cleanly; rollback `RSX_DEPTH_CLIP=0`), and wired `pd.RasterizerState.DepthClipEnable = (cull & 8u) ? FALSE : TRUE;` in both `vp_get_fp_pso` and `interp_get_pso`.
  - **Verification:** HSR cockpit-camera race (`RSX_CMD_CHECK=1`, 30 s): `59.6 FPS` (`1.5%` late, `16.6 ms` median, `20.9 ms` p99, `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`, `0` underruns); `setup_runtime.py --check` and `vp_fallback_pso.py` pass.
- **Fixed: Pipeline cache overflow in long dealership/garage sessions (#70)** (`../ps3recomp-tourline5/libs/video/rsx_d3d12_backend.c`):
  - Confirmed in #70's `stderr.log` (`9,883` recorded pipelines hitting `[FP] pipeline cache full (8192): emptied at the next frame`, alongside the `VS_PENDING` `PSO FAIL` bug already fixed in 0.1.16). Raised `VP_FP_CACHE` `8192 -> 32768`, `FPI_N` `16384 -> 65536`, and `s_fp_orphan` `512 -> 2048` (4x headroom, ~3 MB RAM).
- **Fixed: PPU TLS window exhaustion in long sessions (#74)** (`../ps3recomp-tourline5/runtime/ppu/ppu_loader.cpp`, `runtime/syscalls/sys_ppu_thread.{h,c}`, folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`):
  - **Root cause:** In #74's 3.6-hour session (`freeze-20261122-213404.zip`, 775,665 presents, 714 thread creates / 666 exits, ~48 concurrent), `ppu_tls_new_block()` used a monotonic bump allocator over the 1 MB TLS window (`0x10F00000..0x11000000`) and never freed TLS slots when threads exited. After 248 creates it logged `[ppu] TLS window full: further threads share the main thread's TLS block (memsz 0x1FC, stride 0x1000)`, causing subsequent threads to corrupt main's TLS (`r13`) and hit stalls / `NULL` reads / `abort()`.
  - **Fix:** Added a lock-protected TLS free list (`ppu_tls_free_block(uint32_t tp)`, rollback `PS3_TLS_REUSE=0`) in `ppu_loader.cpp` and registered it on `g_ppu_tls_free_fn` so `sys_ppu_thread.c` recycles every exited thread's TLS block (both normal return and `sys_ppu_thread_exit` unwind), re-initializing the template on reuse and guarding against double-frees and main-TP frees.
  - **Verification:** `scripts/test/tls_reuse.py` (1,200 churn cycles at 48 concurrent threads with `PS3_TLS_REUSE=1`, plus `PS3_TLS_REUSE=0` confirming exhaustion at 248 slots), `setup_runtime.py --check`, single-shot `git apply --check` on fresh `5244db9`, and clean `gt5.exe` build.
- **Fixed: Moza R3 wheel buttons >32, secondary USB sequential shifters, and button-based D-pads (#80)** (`../ps3recomp-tourline5/libs/hardware/{wheel.h,wheel_host_win.c}`, `src/gt5p_settings_ui.cpp`):
  - **Root causes:** (1) `WheelRaw.buttons` was `u32` (only 32 buttons), clipping Moza R3's Start and upper rim buttons (>32) during `F1 > WHEEL MAP` capture even though DirectInput `DIJOYSTATE2` reads 128; (2) `wheel_host_win.c` only opened one DirectInput device, so separate USB sequential shifters/handbrakes were invisible; (3) on wheels with `dwPOVs == 0` (button-based D-pads), `js.rgdwPOV[0]` was `0` (not `0xFFFF`), locking `in.hat = 0` and preventing `s_map.dpad[0..3]` from ever running, and `F1 > WHEEL MAP` had no D-pad rows.
  - **Fix:** Extended `WheelRaw`/`WheelRawUi` to 256 buttons (`buttons` + `buttons_ext[7]`: `1..128` primary wheel, `129..256` up to 4 auxiliary DirectInput shifters/button boxes), gated POV decoding on `s_has_hat`, and added `D-Pad Up/Down/Left/Right` to `F1 > WHEEL MAP` (20 slots in 2x10 layout). Verified with `scripts/test/wheel_g27.py` and clean `gt5.exe` build.
- **Fixed: 2.11 "PC Settings" hint stuck after leaving Options to GT Mode (#79)** (`config/targets.json`, `CMakeLists.txt`, `src/main.cpp`, `src/gt5p_settings_ui.cpp`):
  - `BCUS98114-v211`'s `top_menu_word` (`0x017E3C88=16`) only fires at the Top Menu, so returning from Options to GT Mode left `s_in_options = 1`. Added `options_word` (`GT5P_OPTIONS_WORD=0x017E0D1C=1`) which clears only `s_in_options` once the word leaves `1` (without touching `s_in_race`).
- **Added: Live `Unlock FPS` toggle in F1 `GAME` for 2.11 (#53)** (`src/gt5p_patches.{h,cpp}`, `src/gt5p_settings*`):
  - Exposed the existing `BCUS98114-v211` RPCS3 `Unlock FPS` patch (`config/patches_bcus98114_v211.json`, `unlock_fps` in `[game]`, `GT5_PATCH_UNLOCK_FPS`, off by default) as a live F1 `GAME` toggle.
- **Triaged: #81 (`[0.2.0, 2.11]` `GlobalStatus.ad:393 read error at 4440074`)**:
  - Inspected `error-20261123-203808.zip`: `cellSaveData` loaded `GT5.0` (`2,097,152` bytes) cleanly and `cellSaveData.c` loops until `OK_LAST`; the EOF at byte `4,440,074` occurs inside `/dev_hdd1/tmp_save_work.dat` during `GlobalStatus` deserialization (truncated/incompatible/corrupt save file, not a 0.2.0 runtime regression).
- **PGTA-inspired runtime & tooling improvements (`fix/v0.2.1`, 2026-11-24)** (all runtime edits folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`, `setup_runtime.py --check` passing):
  - **SSE2 `spu_shlqbii` & `spu_rotqbii`** (`runtime/spu/spu_helpers.h`, `-DSPU_QBI_SCALAR` rollback): vectorized 128-bit quadword bit shift/rotate (`_mm_slli_epi32`/`_mm_srli_epi32` + lane shift/shuffle), verified bit-exact across 9,000,000 comparisons in `scripts/test/spu_helpers_sse.py` (`spu_shufb` was already swap-free).
  - **SPU stack-reset O(1) hint** (`runtime/spu/spu_channels.c`): `s_stack_reset_hint[1024]` skips the scan when `pc` has no registered stack-reset entry.
  - **NV3089 row-gathered blit** (`libs/video/cellGcmSys.c`, `GCM_FAST_BLIT=0` rollback): linear 1:1 blits use `memmove` per clipped row and scaled blits (`out_w <= 4096`) gather into a row buffer instead of per-pixel `vm_read`/`vm_write`.
  - **PSO runtime reserve** (`libs/video/rsx_d3d12_backend.c`, `RSX_PSO_RESERVE=0` rollback): raised `PSO_WARM_MAX` `8192 -> 16384` and reserved `4096` slots (`pso_startup_max()`) for live demand draws so startup/preload catalogs never fill the resident table.
  - **Windows `GetWriteWatch` 256 KB sub-block texture tracking** (`runtime/memory/vm.h`, `libs/video/rsx_d3d12_backend.c`, `RSX_TEX_WRITE_WATCH=0` rollback, `RSX_TEX_WW_CHECK=1` verification, `RSX_TEX_WW_STATS=1` telemetry): skips per-frame `tex_csum` and rolling `tex_dense_sum` for static textures (128-frame safety net, `0` misses across 500k+ live race checks and 80k+ Car List checks). Same-exe A/B:
    - **Rome** (`-Tab 2 -Settle 30`): texture checksums `447-504 -> 24-68 / frame` (`-90%`), checksum bytes `45.5 -> 2.0 MB/frame` (`-94%`), checksum cycles `4.40-4.68 -> 0.22-0.48 Mcyc/frame` (`-90%`), `present-replay` CPU **`50.3% -> 44.0%` core (`-12.6%`)**, total CPU `5.68 -> 5.64 cores`, `56.5 -> 56.4 FPS` (SPU-lane bound at `74-77%`), max `33.7 -> 33.0 ms`.
    - **Car List** (`-Settle 25`): texture checksums `99 -> 27-28 / frame` (`-72%`), checksum bytes `2.7 -> 0.3 MB/frame` (`-89%`), checksum cycles `0.64 -> 0.14 Mcyc/frame` (`-78%`), `58.8 -> 58.9 FPS`, median `16.8 -> 16.7 ms`, **p99 `23.5 -> 22.5 ms` (`-1.0 ms`)**, late `3.4% -> 3.2%`.
  - **RPCS3 `patch.yml` → runtime switches & Looser Chase Camera (#77)** (`../ps3recomp-tourline5/tools/ppu_lifter.py --insn-patches`, `scripts/rpcs3_patches.py`, `scripts/test/rpcs3_patches.py`, `scripts/release/clean_build.py`, `config/patches_bcus98114_v104.json`, `config/patches_bcus98114_v211.json`, `src/gt5p_patches.{h,cpp}`, `src/gt5p_settings*`):
    - `ppu_lifter.py --insn-patches <json>` verifies each `orig` instruction word against the ELF, emits `extern int g_gt5_patch_*;` in `ppu_recomp.h`, and wraps patched instructions in `if (__builtin_expect(!guard, 1))` (for `nop`) or `if (__builtin_expect(guard, 0)) { <patched> } else { <orig> }`, defaulting to `0` (vanilla) at zero cost when off.
    - `scripts/rpcs3_patches.py` parses RPCS3 `patch.yml` (including anchors and `Configurable Values:` defaults) and emits per-target instruction patch JSONs (`config/patches_bcus98114_v211.json` with 17 guarded instructions across 7 switches; `config/patches_bcus98114_v104.json` with all 8 ELF-verified `Looser Chase Camera` instructions).
    - **Looser Chase Camera (#77)** works on both `BCUS98114-v104` (BSS `0x019AFE70`, 8 instructions in `0x54657C`/`0x546AF4`/`0x547224`/`0x549BB0`) and `BCUS98114-v211` (BSS `0x017FDF40`, 8 instructions from RPCS3 `patch.yml`), with live F1 `GAME` menu controls (`Looser chase camera`, `Chase cam damper`, `Chase cam max angle`), `[game]` keys in `gt5p_settings.toml`, and `GT5_PATCH_LOOSER_CHASE_CAMERA` / `GT5_CHASE_CAM_DAMPER` / `GT5_CHASE_CAM_MAX_ANGLE` env overrides (off by default; toggling off restores vanilla damper `300` / max angle `30`).
    - Verified: `scripts/test/rpcs3_patches.py` (including end-to-end `ppu_lifter.py --insn-patches` synthetic ELF test), `setup_runtime.py --check`, single-shot `git apply --check` on fresh `5244db9`, and live 01.04 HSR race with `GT5_PATCH_LOOSER_CHASE_CAMERA=1` (`295 300` frames/5 s, clean boot & race).
  - **FIFO multi-header state burst & 4-lane `tex_dense_sum`** (`libs/video/cellGcmSys.c`, `libs/video/rsx_d3d12_backend.c`, `GCM_FIFO_BURST=0` rollback): `GCM_WALK_FAST` now consumes consecutive subchannel-0 3D method headers within the same 1 MB IO page up to `put` without returning through the outer FIFO control/diagnostic loop; `tex_dense_sum` unrolled to 4 independent 64-bit FNV lanes. Same-exe Rome A/B (`-Tab 2 -Settle 30`, pre-PGO-refresh, `RSX_CMD_CHECK=1` on burst run = `0` reports): `present` FIFO walker **`55.3% -> 52.0%` core (`-6.0%`)**, walk **`10.62 -> 10.10 ms/frame`** (`cpu 10.24 -> 9.74 ms/frame`, `-0.50 ms/frame`), `54.2 -> 54.7 FPS`, median `17.4 -> 17.2 ms`, late `22.5% -> 21.8%`.

## Release 0.2.0 published (2026-11-24)

Tag `v0.2.0` = `aeed7fa` (branch `release/v0.2.0`): two headline features — **steering wheel support with force feedback** (emulated Logitech G27 via DirectInput, `F1 > WHEEL` presets + `F1 > WHEEL MAP` interactive live binding, verified on Logitech G29) and the **near-locked 60 FPS & cold-cache performance overhaul** (native AVX2 vertex transforms `0xAD30`/`0xF970`, SSSE3 strip decompressor `0xA3C0`, SSE4.1/FMA RSX `CMP` normal packer `0xC440`, native weather volume culling `b016B5B00` `0xA220`, tightened Eiger `0x8298`, RSX O(1) texture cache hit + D3D12 state-diffing, and cold-cache worker affinity/CV wakeup/race cap).
Built cleanly under `C:\pt5-release\0.2.0` (`0` compiled functions lost PGO counts, `864` without a record). ZIP `129` files, SHA-256 `c98db89a3225524aaeebd77994ae9c8d101c0df7329362f6f18b01b50bda9794`.

Packaged 01.04 engine (`gt5.exe`), High Speed Ring 60 s frame test (`RSX_CMD_CHECK=1`):
- **59.6 FPS** (`1.2%` late, median `16.6 ms`, p99 `20.6 ms`, max `36.7 ms`, `0` `RSX_CMD_CHECK` reports, `0` `PSO FAIL`, `0` underruns).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on the ZIP and extracted folder. VirusTotal (`C:\pt5-release\0.2.0\vt.log`): ZIP `0/63`, `gt5.exe` `0/68`, `gt5_211.exe` `0/68`, all 9 DLLs `0/68–72`, `tourline5.exe` `2/67` (`APEX=Malicious` + allowed `Trapmine`; Microsoft Defender `0`, same unsigned launcher ML false positive as v0.1.16).

## Locked-60 SPU vertex stage, tightened Eiger & cold-cache stutter reduction (2026-11-23, `perf/v0.1.17-locked60`)

- **Native AVX2 vertex transform (`src/gt5p_native_cull.c`, `gt5p_cull_ad30`):**
  - Jump hook `b0196FF40` `0xAD30 -> 0xAEB4` (and byte-identical 2.11 `b017BD780`, hash `0x76FF30204F3B9A9E`, plus `ab00/af88/b210` for 2.11 parity in `config/targets.json`). Processes 8 vertices per step in AVX2 (with 4-vertex tail and per-lane scalar `fi` fallback for `e_est < 14`), rollback `GT5P_NATIVE_VTX=0`.
  - Updated `scripts/spu_regpromo.py` to preserve leading `/* spu_native_patch */` hooks so both `--check` scripts pass.
  - Verified bit-exact across 854 expanded captured states (`scripts/test/native_cull.py --expand`): **2.12x** through doubles (`7686.6 -> 3624.9 us`), **2.81x** fused (`5995.5 -> 2133.0 us`).
  - Live same-exe A/B on Car list (refreshed 4-route PGO): `57.8 -> 58.8 FPS`, late `4.5% -> 2.9%`, 5 s buckets `292 301 300 296 297 300 299`.
- **Tightened native Eiger grid pass (`src/gt5p_native_eiger.c`):**
  - Replaced 4-lane `spu_frest`/`spu_frsqest`/`spu_fi` inside `eg_frest_fi`/`eg_frsqest_fi` with 1-lane scalar bit-ops + LUTs, replaced per-cell `spu_shufb` unpack/pack with direct byte unpacking and pre-packed `q_packed` stores (guarded by `0x8E60`/`0x8E80` invariants), and deduplicated SSE/FMA bodies. Verified bit-exact on 200 randomized states for both SSE4.1 and FMA (`scripts/test/native_eiger.py`). Top `spurs-lane` on Eiger dropped `49.9% -> 42.7%` (`5.89 -> 5.54 cores`).
- **Cold-cache shader/pipeline stutter reduction (`../ps3recomp-tourline5/libs/video/rsx_d3d12_backend.c`, folded into `patches/ps3recomp-5244db9-local.patch`, single-shot `git apply --check` verified on fresh `5244db9`):**
  - `rsx_bg_affinity()` now defaults `RSX_SHADER_WORKER_AFFINITY` ON (`=0` rollback), keeping `shc_worker` DXC threads and `pso-worker` off `ppu_sched_mask()` CPUs (matching its comment and `pso_demand_affinity`).
  - `RSX_PSO_WAIT_CV` (default on, `=0` old `Sleep(1)`): condition-variable wakeup (`s_pso_wait_cv` + generation counter) in `RSX_PSO_WAIT_OFFSCREEN_MS`, signaled by `shc_worker` and `pso_job_build` when `s_frame_waiting != 0`.
  - `RSX_SHADER_WORKERS_RACE` (default `2`, `=0` unlimited): caps concurrent `shc_worker` DXC compiles during live races (`rsx_race_scope_now() && !s_frame_waiting`) to avoid L3/HT thrashing on SPU cores while keeping full concurrency during menus, loading, and offscreen waits.
  - 100% cold-cache HSR A/B (`RSX_SHADER_CACHE=scratch\cold-test`, zero files on disk -> menu -> carlist -> HSR race):
    - Old (`AFFINITY=0, CV=0, RACE_CAP=0`): `>35 ms` `130`, `>50 ms` `57`, `>100 ms` **`19`**, max **`282.6 ms`**, excess(>20 ms) `15,483 ms`.
    - New (`AFFINITY=1, CV=1, RACE_CAP=2`): `>35 ms` `127`, `>50 ms` **`39 (-32%)`**, `>100 ms` **`7 (-63%)`**, max **`171.3 ms (-39%)`**, excess(>20 ms) `14,630 ms`, cold 60 s race **59.1 FPS** (`2.6%` late, p99 `22.2 ms`), cold CarList menu bucket `191 -> 240` frames/5 s.
- **RSX replay fast paths & D3D12 state-diffing (`../ps3recomp-tourline5/libs/video/rsx_d3d12_backend.c`, folded into `patches/ps3recomp-5244db9-local.patch`, verified on fresh `5244db9`):**
  - `PERF=1` + `SPURS_JC_STATS=1` on Rome established that `spurs-jc` (`chain 0x40040000`) is already native C (`jc_execute` in `cellSpurs.c`) running GT5's audio DSP chain (`2,249 jobs/s`, `0.17 ms/job`, `38%` busy, off the render critical path), while `present-replay` spent ~73% of `render_frame` in the `srv` prepass (`7,076` `vp_upload_tex_slot` calls/frame, `~21k` unset texture units/frame, and `off_rt_find_in` divisions) plus unconditional per-draw D3D12 state binds.
  - Added 4-way O(1) `s_tex_hint[4096][4]` fast-hit at the top of `vp_upload_tex_slot` before `rsx_texture_layout` / mip loops (`RSX_TEX_FAST_HIT=0` rollback), `RSX_D3D_STATE_DIFF` (`=0` rollback) in `render_frame` (skipping unchanged PSO, stencil ref, viewport/scissor, root CBVs 0/2/4, constant per-frame SRV 3, descriptor table 1, and VB view, with conservative reset on root-sig switches, retargets, and capture helpers), range-guarded `off_rt_find_in` before integer division, deduplicated `off_rt_find` in the `srv` prepass, and fast-pathed unset texture units directly against `s_srvc`.
  - Same-exe Rome A/B (`-Settle 40`): `present-replay` `50.6% -> 46.6%`, `57.7 -> 58.2 FPS`, p99 `24.7 -> 23.3 ms`, late `8.1% -> 5.6%`. With `off_rt_find_in` + unset-unit fast paths (60 s Rome): `present-replay` **`42.5%`** (-16% vs off), `58.6 FPS`, `4.9%` late, max `30.3 ms`, 9 consecutive 5 s windows at `301` frames. `RSX_CMD_CHECK=1`: `0` reports across 3,000+ closes on both Rome and HSR.
- **Native `b0196FF40` `0xF970` vertex transform & `b016B5B00` `0xA220` weather volume test (`src/gt5p_native_cull.c`, `src/gt5p_native_eiger.c`, `scripts/spu_native_patch.py`):**
  - Added `"RET"` jump-hook target support in `scripts/spu_native_patch.py` (`if (fn(ctx, GT5P_HOOK_FUSED)) { SPU_RET(ctx); }`).
  - `gt5p_cull_f970` (`b0196FF40` / 2.11 `b017BD780` `0xF970 -> 0xFA78`, rollback `GT5P_NATIVE_F970=0`): 8-wide AVX2 signed `frest`+`fi`+NR vertex transform + epilogue (benefits all tracks, Car List, Garage, and replays on 01.04 and 2.11).
  - `gt5p_rain_a220` (`b016B5B00` `0xA220 -> RET`, rollback `GT5P_NATIVE_RAIN_VOL=0`): native bounding-sphere + 12-plane convex volume test replacing `0xA220`/`0xA128`/`0xA180` (benefits all rain/snow/weather tracks).
  - **Exactness:** `scripts/test/native_spu_extra.py` verifies 200 randomized `0xF970` states and 500 randomized `0xA220` states bit-exact across SSE4.1, FMA, and AVX2+FMA; `native_eiger.py` and `native_cull.py --expand` also pass.
  - **Same-exe A/B (`-Settle 40`, pre-PGO-refresh):**
    - Car list (`GT5P_NATIVE_F970=0 -> 1`): `57.9 -> 58.7 FPS`, late `6.6% -> 3.2%`, p99 `24.3 -> 22.2 ms`, max `64.5 -> 58.4 ms`.
    - Rome (`GT5P_NATIVE_F970=0 -> 1`): `58.4 -> 58.5 FPS`, p99 `23.5 -> 23.1 ms`, max `32.3 -> 27.5 ms`, top `spurs-lane` `60.6% -> 59.5%`, process `4.88 -> 4.82 cores`, final five 5 s buckets `301 301 301 301 301`.
    - Eiger heavy rain: both off `53.7 FPS` (`13.4%` late, p99 `49.9 ms`), `F970=1 / RAIN_VOL=0` `56.8 FPS` (`8.1%` late, p99 `35.6 ms`, top `spurs-lane` `48.3%`), both on **`58.5 / 59.3 FPS`** (`3.8% / 2.1%` late, median `16.8 / 16.7 ms`, p99 `23.4 / 21.1 ms`, top `spurs-lane` `43.8%`).
- **Native `b0196FF40` `0xA3C0` triangle-strip index decompressor (`src/gt5p_native_cull.c`, `gt5p_cull_a3c0`):**
  - Jump hook `b0196FF40` / 2.11 `b017BD780` `0xA3C0 -> RET` (rollback `GT5P_NATIVE_A3C0=0`), bypassing the #1 hottest function in `b0196FF40` (`0xA408`, 36.57B PGO block counts). Unpacks nibble-coded strip control bytes and big-endian 16-bit vertex indices directly in big-endian LS byte order via SSSE3 `palignr` + `pshufb` (no 128-bit bswaps or alignment shifts; benefits all tracks, Car List, Garage, and replays on 01.04 and 2.11).
  - **Exactness:** `scripts/test/native_spu_extra.py` verifies 500 randomized states (every unaligned `src` and `ctrl` offset 0..15) bit-exact across all 256 KB of LS for SSE4.1, FMA, and AVX2+FMA.
  - **Same-exe A/B (`-Settle 40`, pre-PGO-refresh):**
    - Car list (`GT5P_NATIVE_A3C0=0 -> 1`): `58.2 -> 59.1 FPS`, late `4.0% -> 2.4%` (-40%), median `16.8 ms`, p99 `22.9 -> 22.0 ms`, 5 s buckets `300 295 300 296 298 299 299`.
    - Rome (`GT5P_NATIVE_A3C0=0 -> 1`): `58.4 -> 58.4 FPS`, late `6.3% -> 5.4%`, max `30.2 -> 27.6 ms`, process `4.95 -> 4.81 cores`, final five 5 s buckets `301 301 301 301 301`.
- **Native `b0196FF40` `0xC440` (`0xC5E0`) RSX `CMP` normal/tangent vertex packer (`src/gt5p_native_cull.c`, `gt5p_cull_c440`):**
  - Jump hook `b0196FF40` / 2.11 `b017BD780` `0xC440 -> RET` (rollback `GT5P_NATIVE_C440=0`), bypassing `0xC440 -> 0xC4C0 -> 0xC5A0 -> 0xC5E0` (23.4B PGO block counts; benefits all tracks, Car List, Garage, and replays on 01.04 and 2.11). Replaces the 60-register multi-pass unaligned read-modify-write loop with a single SSE4.1/FMA pass per vertex (`pshufb` load -> `fma` -> `spu_cflts(..., 142)` -> 10_11_11 `CMP` pack -> 4-byte store).
  - **Exactness:** `scripts/test/native_spu_extra.py` verifies 300 randomized states (all 4-byte-aligned `dst` offsets `0,4,8,12`, strides `4..64`, counts `0..128`) bit-exact across all 256 KB of LS for SSE4.1, FMA, and AVX2+FMA.
  - **Same-exe A/B (`-Settle 40`, on refreshed 4-route PGO `c1ff88396753`):**
    - Car list (`GT5P_NATIVE_C440=0 -> 1`): `59.1 -> 59.4 FPS`, late `2.4% -> 1.8%` (-25%), median `16.7 ms`, p99 `21.9 -> 21.0 ms`, top 4 `spurs-lane` threads `80.0/78.8/75.9/74.3% -> 75.8/74.1/72.4/68.7%`, process `5.38 -> 5.23 cores`, 5 s buckets `301 299 301 300 302 299 302`.
    - Rome (`GT5P_NATIVE_C440=0 -> 1`): `57.9 -> 58.4 FPS`, late `6.8% -> 5.1%` (-25%), p99 `25.4 -> 23.6 ms`, max `46.6 -> 29.3 ms`, top `spurs-lane` `61.5% -> 60.5%`, process `4.77 -> 4.74 cores`, final five 5 s buckets `301 301 301 301 301`.
  - **60 s verification on `release/v0.2.0` (refreshed PGO `c1ff88396753` + `gt5p_cull_c440`):**
    - HSR: **`59.8 FPS`** (`0.5%` late, median `16.6 ms`, p99 `19.2 ms`, max `26.1 ms`, `4.71 cores`, 9 consecutive 5 s windows at `301`).
    - Eiger heavy rain: **`58.8 FPS`** (`4.3%` late, median `16.8 ms`, p99 `23.0 ms`, max `33.9 ms`, `5.20 cores`, final 6 consecutive 5 s windows at `301`).

- **Refreshed 4-route PGO `build/gt5.exe` (`3eb08955f45f`, 60 s `-FrameTest -Cpu`):**
  - HSR: **59.3 FPS** (`1.8%` late, median `16.7 ms`, p99 `21.4 ms`, `4.90 cores`).
  - Rome: **58.7 FPS** (`4.5%` late, median `16.7 ms`, p99 `23.7 ms`, `4.43 cores`, down from `5.08`).
  - Car list: **58.8 FPS** (`2.9%` late, median `16.8 ms`, p99 `21.8 ms`).
  - Eiger heavy rain: **57.6 FPS** (`5.7%` late, median `16.8 ms`, `5.54 cores`).

## Release 0.1.16 published (2026-11-23)

Tag `v0.1.16` = `a16a092` (branch `release/v0.1.16`): CPU/SPU performance
overhaul (PPU AltiVec shuffles, native sound mixer/EQ, SPU runtime fast paths,
branchless SSE4.1 SPU helpers, `func_00C350C0` spin-yield, `SPURS_SPU_KICK_WAKE`,
native Eiger `0x8298` grid pass, default-on coverage-table cull, 4-route mixed
PGO) plus the `#70`/`#71` DXC fallback VS & `VS_PENDING` PSO fix (`ec0c93d`).
Built cleanly under `C:\pt5-release\0.1.16` (`0` compiled functions lost PGO
counts, `785` without a record). ZIP `129` files, SHA-256
`f6f1319a4398937b0e46cd10e248f6e6fabb81cd47cc4bf6ba5d91f45ea527c0`.

Packaged engines, High Speed Ring frame test (`RSX_CMD_CHECK=1`):
- 01.04: **59.8 FPS** (median `16.6 ms`, p99 `19.5 ms`, max `24.9 ms`, `0.7%`
  late, `0` underruns, `0` `RSX_CMD_CHECK` reports across 9,000 closes).
- 2.11: reached race cleanly (up to 60 FPS between cold car-shader compiles,
  `0` `PSO FAIL`, `0` underruns, `0` `RSX_CMD_CHECK` reports across 7,200
  closes).

Antivirus: local Defender `MpCmdRun -Scan -ScanType 3` found `0` threats on
the ZIP and `tourline5.exe`. VirusTotal (`C:\pt5-release\0.1.16\vt.log`): ZIP
`0/64`, `gt5.exe` `0/69`, `gt5_211.exe` `0/0` (known), all 9 DLLs `0/68-72`,
`tourline5.exe` `2/71` (`APEX=Malicious` + allowed `Trapmine`; Microsoft
Defender `0`). Published as built at the user's choice, with the ML false
positive noted in the release notes.

## 0.1.16 bug triage & DXC fallback VS / VS_PENDING PSO fix (#70, #71, #74, #73/#64, #69; 2026-11-23)

- **Fixed: `[FP] PSO FAIL (..., 0x80070057) ... vs_idx=-1` in #71 (13 failures) and #70 (11 failures)** (`../ps3recomp-tourline5/libs/video/rsx_d3d12_backend.c`, folded into `patches/ps3recomp-5244db9-local.patch`):
  - **Root cause:** When `RSX_SHADER_INTERP_VP=1` is active and a draw's vertex shader is still compiling (`dr->vs_idx == VS_PENDING`, `-2`), `vp_interp_stage()` succeeds and the draw loop calls `vp_get_fp_pso(VS_PENDING, ...)` solely to populate `vp_ps_hold` with the compiled pixel shader bytecode for `vp_interp_pso()`. Inside `vp_get_fp_pso()`, `vs_idx < 0` fell back to `s_d3d.vp_vs_blob` (`vs_idx = -1`) and submitted a full graphics PSO build. Because `compile_vp()` compiled `s_d3d.vp_vs_blob` directly with FXC (`D3DCompile`, `vs_5_0` DXBC) while guest pixel shaders compile with DXC (`ps_6_0` DXIL), D3D12 rejected every mixed DXBC+DXIL PSO with `E_INVALIDARG` (`0x80070057`), incrementing `pso-queue`'s `failed=` count and caching failed `NULL` PSOs.
  - **Fix:**
    1. `vp_get_fp_pso()` now detects `vs_idx == VS_PENDING` when `vp_interp_cfg()` is active, stores `pb` in `vp_ps_hold` and returns `NULL` without building a bogus fallback PSO (`RSX_VP_PENDING_NO_PSO=0` rollback).
    2. `compile_vp()` now compiles `s_d3d.vp_vs_blob` via `d3d_compile_cached(..., "vs_5_0", ...)` so any genuine `vs_idx == -1` fallback matches the active guest shader compiler (DXC `vs_6_0` DXIL when DXC is on; `RSX_VP_FALLBACK_DXC=0` rollback).
  - **Verification:** `scripts/test/vp_fallback_pso.py` (WARP) reproduces `E_INVALIDARG` (`0x80070057`) for FXC `vs_5_0` + DXC `ps_6_0` and verifies `S_OK` for DXC `vs_6_0` + DXC `ps_6_0`. `shader_compiler.py`, `pso_async.py`, `setup_runtime.py --check`, and clean single-shot `git apply` on a fresh `5244db9` export all pass.
- **Triage notes on remaining open issues (still open, not guessed/hacked):**
  - **#74 (2.11, Master Mod 2.0.0):** The final exit (`code=1`) in `play.out` is a guest `abort()` via `__cxa_pure_virtual` (`0x00BE7238` -> `0x00BBF3BC` -> `0x00BCB9B0`) inside `func_00870DD0` (`vtable[9]` call) on thread `MEfYS` (`tid=31`, `0x0085DF64 -> 0x00847400 -> 0x00847EBC -> 0x0086864C -> 0x00188068 -> 0x00183568 -> 0x00836268 -> 0x00834734 -> 0x008327C4 -> 0x00832460`) right after leaving a license test, preceded by 11 s present stalls where `gFKsE` (`tid=30`) was at `0x00B98CE0` with all SPURS workloads idle. Needs live repro on 2.11 license teardown to isolate the object lifetime / stall race.
  - **#71 (2.11, Tuscany Night too dark):** The 13 `PSO FAIL (0x80070057)` entries were transient `VS_PENDING` interpreter draws (now fixed above). The missing headlight illumination on Toscana Night itself needs a live night-track RSX frame capture (`RSX_CAP`) to inspect the spotlight/headlight pass.
  - **#70 (2.11, menu text gone + flashing after buying many cars):** Session hit `[FP] pipeline cache full (8192): emptied at the next frame` (`vp_fp_cache_flush_if_full`) and `[RSX] vertex base offset = 0x40634D80` / `index = 0x201A00`, plus 11 `VS_PENDING` `PSO FAIL (0x80070057)` errors (fixed above). Static menu textures remained visible while dynamically rendered font text vanished; needs live repro with `RSX_PSO_CACHE_MAX` / dealership stress to confirm whether the text loss is separate from the PSO failures.
  - **#73 & #64 (2.11, `Garage2.ad:75` `nil object cannot be used as HObject`):** Reporter now sees 9+ standard cars hitting the same nil car record. `cellSaveData.c` (`AutoSave2`/`AutoLoad2`) writes/reads `GT5.0` cleanly in a single `off=0` op (`1769656` bytes in #73) and `cellFs.c` I/O looks sound; still needs live tracing of which native returns nil for `Garage2.ad:75` and why saving after a race on `issue64-save` widened the damage.
  - **#69 (2.11, 458 Italia bumper rainbow/white texture at 4K 8x MSAA on 8 GB RTX 4060 Ti):** Log contains stdout only (no stderr/debug export); needs a frame capture or stderr log with `RSX_IO_UNMAPPED` / `RSX_TEXUPSTAT` to isolate whether it is VRAM pressure, unmapped read, or damage/paint map staleness.

## Native Eiger 0x8298 grid pass & default-on coverage-table cull (2026-11-23)

- **Eiger Workload 0 serial grid pass (`src/gt5p_native_eiger.c`, `b01697100` `0x8298 -> 0x8934`):**
  - Jump hook in `config/targets.json` (`spu_native_hooks`, rollback `GT5P_NATIVE_EIGER=0`,
    hit stats `GT5P_NATIVE_EIGER_STATS=1`). Keeps the 4-word xorshift128 RNG state in scalar
    registers, uses direct big-endian row-pointer/cell loads instead of 128-bit swapped loads,
    and compiles separate SSE4.1 (double FMA) and FMA (`target("sse4.1,fma")`) kernels under
    `#pragma STDC FP_CONTRACT OFF`.
  - **Exactness:** `scripts/test/native_eiger.py` verifies 200 randomized states bit-exact across
    all 256 KB of Local Store and live-out `r53` for both `fused=0` and `fused=1`.
  - **Post-lift commutativity:** updated `scripts/spu_region.py` to skip `/* spu_native_patch */`
    lines inside region bodies and keep native hooks ahead of region redirects so `spu_region.py`
    and `spu_native_patch.py` both pass `--check`.
  - **Live Eiger result:** `2,555,904` hits, `0` bails; Workload 0 `0x8298` share fell from
    `42.8%` to `19.9%`; Eiger heavy rain jumped from `54.3 FPS` (`17.7%` late, median `18.2 ms`)
    to **`58.4 / 58.4 / 58.5 FPS`** (`4.6% / 5.4% / 5.2%` late, median `16.7-16.9 ms`).
- **Coverage-table cull default on (`src/gt5p_native_cull.c`, `GT5P_NATIVE_CULL_TABLE=0` rollback):**
  - After the SPU runtime fast paths cut Workload 4 runtime overhead from ~50% to `21.4%`,
    fresh `GT5P_SAMPLE_WID=4` profiling on Car list showed `b0196FF40` `0xB240` was `20.5%`
    of the entire workload.
  - Same-exe A/B on Car list (`culltbl-car-A1` vs `B1`): `55.5 FPS` (`10.0%` late, median `17.9 ms`)
    -> **`59.0 FPS`** (`2.9%` late, median `16.8 ms`, p99 `21.5 ms`).
  - `scripts/test/native_cull.py --table-only --expand`: 854 expanded states, 1,750 native
    table-cull calls, bit-identical in both double (`1.13x`) and FMA (`1.18x`) modes.
- **Selective ThinLTO tested & not kept:** `-flto=thin` across `ps3recomp_runtime` and lifted
  SPU images showed no speedup on the deterministic Car list (`55.1` vs `55.4 FPS`).
- **Refreshed 4-route PGO (`49bfcd9afda5`, 0 stale hashes on native files, `build/gt5.exe`):**
  - **HSR (`final-hsr-2`):** `59.1 FPS`, median `16.7 ms`, p99 `22.4 ms`, late `2.2%`.
  - **Car list (`final-carlist-2`):** `58.5 FPS`, median `16.9 ms`, p99 `21.4 ms`, late `3.2%`.
  - **Eiger (`final-eiger`):** `58.5 FPS`, median `16.7 ms`, p99 `25.9 ms`, late `5.2%`.
  - **Rome (`culltbl-rome-B1` / `final-rome`):** `58.4 / 57.7 FPS`, median `16.8 ms`,
    p99 `23.8 / 26.0 ms`, late `6.0% / 8.1%` (`0.0%` late after opening pack spreads).

## SSE4.1 SPU estimate/convert/mask helpers + refreshed PGO (2026-11-23)

- **Branchless SSE4.1 SPU helpers** (`../ps3recomp-tourline5/runtime/spu/spu_helpers.h`,
  folded into `patches/ps3recomp-5244db9-local.patch`, verified clean apply on fresh `5244db9`
  export; `-DSPU_FLOAT_SCALAR` rollback):
  - `spu_frest` (~105 insns + 4 branches -> ~18 branchless SSE4.1 insns) and `spu_frsqest`
    (~90 insns + 4 branches -> ~16 branchless SSE4.1 insns), which `region_00008298` calls
    7 times per cell on Eiger rain.
  - `spu_csflt`, `spu_cuflt`, `spu_cflts` (SSE4.1 float conversions instead of double loops),
    `spu_gb` (`movmskps` + 16-byte bit-reverse LUT), and `spu_fsm` (16-entry aligned LUT load).
  - **Exactness**: `scripts/test/spu_helpers_sse.py` (7M random + edge-case comparisons against
    `-DSPU_FLOAT_SCALAR`), `scripts/test/spu_float_sse.py`, `scripts/test/audio_math.py`, and
    `scripts/test/audio_extended.py` all pass with 0 differences.
- **Refreshed 4-route PGO** (`hsr,rome,eiger,carlist` merged into `scratch/pgo/gt5.profdata`,
  rebuilt `build/gt5.exe` with 0 stale hash mismatches):
  - **HSR:** `59.5 FPS`, median `16.6 ms`, p99 `20.6 ms`, late `1.3%`, `5.53 cores`.
  - **Rome:** `58.1 FPS`, median `16.8 ms`, p99 `24.1 ms`, late `6.5%`, `4.97 cores`.
  - **Eiger rain (heavy rain, top lane 87%):** `54.3 FPS` (vs `51.7 FPS` prior heavy-rain run,
    +5.0%), median `18.2 ms` (-1.0 ms), p99 `23.8 ms`, late `17.7%` (vs `32.2%`), `4.89 cores`.
  - **Car list:** `55.4 FPS` (vs `52.9 FPS` prior, `50.3 FPS` pre-Stage 1: +10.1% total),
    median `17.9 ms`, p99 `24.0 ms`, late `10.4%`, `5.52 cores`.

## SPU runtime fast paths, PPU `func_00C350C0` spin-yield, and SPU kick wake (2026-11-23)

- **SPU runtime fast paths** (`../ps3recomp-tourline5/runtime/spu/spu_channels.c`, folded into
  `patches/ps3recomp-5244db9-local.patch`, verified clean single-shot apply on fresh `5244db9`
  export):
  - `SPU_OVL_FAST` (default on, `=0` linear scan): O(1) EA range+hash table and 64-bit
    signature bloom+hash in `spu_overlay_note_get` plus cached `SPU_DUMP_OVL` gate (replaces
    ~13B loop iterations scanning `s_ovl_src[]` on data DMA GETs).
  - `SPU_FLAT_DISPATCH` (default on, `=0` TLS hash memo): lazy per-image flat 64K-entry
    `spu_fn*` table indexed by `(pc >> 2)` in `spu_lookup_fast`.
  - `SPU_IRQ_FAST` (default on, `=0` old): keeps `spu_indirect_branch` on `SPU_FAST` while
    inside an IRQ handler (`ctx->irq_saved && !ctx->int_enable`).
  - `SPU_TSC_CLOCK` (default on, `=0` QPC): invariant `__rdtsc()` calibrated once against QPC
    in `spu_host_ns()` (avoids ~26.7M `QueryPerformanceCounter` calls during SPU decrementer
    polls).
  - **Same-exe A/B** (switches off vs on, before PGO refresh):
    - **Car list (2 pairs, A/B/B/A):** `49.1 / 51.5 FPS` off -> **`52.8 / 53.8 FPS`** on
      (**+6.0% mean FPS**), late frames `48.8% / 21.7%` -> **`20.0% / 15.9%`**, median
      `19.9 / 18.8 ms` -> **`18.4 / 18.4 ms`**, p99 `27.8 / 60.8 ms` -> **`26.6 / 22.8 ms`**.
    - **Rome (1 pair):** `57.4 FPS` off -> **`58.1 FPS`** on, late `9.9%` -> **`6.8%`**,
      p99 `25.8 ms` -> **`23.2 ms`**, max `38.5 ms` -> **`27.7 ms`**.
- **PPU completion-poll spin yield** (`config/targets.json` `BCUS98114-v104` `spin_waits`):
  added `["0x00C350C0", "0x00C350C0"]` (`scripts/spin_patch.py`; rollback `GT5P_SPIN_YIELD=0`).
  On Eiger rain, top PPU thread (`gFKsE`) fell **`70.1% -> 43.1%`** of a core and total
  process CPU fell **`5.75 -> 5.41 cores`** (-5.9%) at identical 17.9 ms median.
- **SPU kick wake** (`src/main.cpp`): enabled `SPURS_SPU_KICK_WAKE=1` by default for GT5
  (rollback `SPURS_SPU_KICK_WAKE=0`). On Eiger rain (on top of spin-yield): `53.6 -> 55.6 FPS`,
  median `17.9 -> 17.0 ms` (-0.9 ms), late frames `30.0% -> 20.0%`.
- **RSX `present`/`present-replay` sampling** (`s4-hsr-prof`, `RSX_DRAWPROF=1 GT5P_SAMPLE=4`):
  `present-replay` is ~83.7% inside D3D12 driver/wait DLL calls (`DrawIndexedInstanced` /
  `ExecuteCommandLists` / `Present`), ~9.8 ms/frame in pack, `walker waited 0.00-1.51 ms` for GPU.
- **Refreshed 4-route PGO** (`hsr,rome,eiger,carlist` merged into `scratch/pgo/gt5.profdata`,
  rebuilt `build/gt5.exe` with **0 stale hash mismatches**):
  - HSR: `58.9 FPS`, median `16.7 ms`, p99 `22.9 ms`, late `3.5%`, `5.55 cores`.
  - Rome: `57.8 FPS`, median `16.8 ms`, p99 `25.3 ms`, max `31.3 ms`, late `8.6%`, `4.98 cores`.
  - Eiger rain: `51.7 FPS` (bimodal weather, top SPU lane 89.3% on wid0 `region_00008298`),
    median `19.2 ms`, p99 `25.0 ms`, **`4.84 cores`** (top PPU thread `38.1%`).
  - Car list: `52.9 FPS`, median `18.5 ms`, p99 `24.5 ms`, late `21.7%`, `5.51 cores`.

## Mixed-route PGO selected as the default (2026-11-22)

The user accepted the measured Eiger pacing tradeoff below and selected the refreshed
profile as the default. `cmake/LocalPGO.cmake` enables `GT5P_PGO_AUTO` for ordinary
01.04 builds: when `scratch/pgo/gt5.profdata` exists, both compiler launchers use its
content-addressed copy. `scripts/build.cmd` restores AUTO on each normal invocation;
`-DGT5P_PGO_AUTO=OFF` opts out, and `pgo.py ab` supplies it for its baseline.
Explicit instrumentation/release launchers take precedence. No profile means an
unprofiled build; 2.11 never receives the 01.04 profile. Native fill/table-cull switches
remain off. The standard `build/gt5.exe` is rebuilt with the accepted profile, so the
usual launcher uses it without a different executable path.

Clean 01.04 releases now default to the private checkout's merged profile when present,
with `--profile` to select another and `--no-profile` to opt out. Existing source-fit
checks, provenance and main.cpp antivirus layout remain in place. No release is made
by this change. `cmake -P scripts/test/pgo_default.cmake` checks missing input, opt-out,
target isolation, explicit launchers and a changed profile forcing a new command.
Validation: the ordinary build completed with zero lost profile counts and refreshed
the staged launcher engine hash. `gt5boot.ps1 -Tag pgo-default-smoke -Settle 5 -Gap 5`
used its default `build/gt5.exe`, reached MusicDecode/the main menu and exited normally;
the game-window capture was checked. Python syntax and the staged-file checks passed.

## Native bulk fills, coverage-table culling and mixed-route PGO (2026-11-22)

- **Bulk fill**: v104 b01697100 LS 0x5BA8 (`gt5p_spu_fill_lines`, plain post-lift hook),
  repeated 16-byte values, all but the last iteration batched. The lifted final iteration
  supplies the original scratch registers and successor. It preserves quadword alignment,
  LS wrap and uint32 register wrap; fewer than four lines, spans over one LS, malformed
  spans, pending enabled interrupts, diagnostics and the special image-2 policy context
  stay lifted. Ordinary GT5 bodies retain `policy_mode=1` with image 1 and are eligible.
  `GT5P_NATIVE_FILL=1` opts in, `0`/default stays lifted; global `GT5P_SPU_NATIVE=0|2` also
  leaves it lifted. Inspired by gt5-recomp's integer fill (MIT).
- **Fill tests**: `scripts/test/spu_fill.py` extracts the real lifted loop into scratch and
  compares every register and every LS byte on 2,400 random cases, with positive advancement
  assertions, both wraps, unaligned addresses, zero/pattern fills, diagnostic/interrupt and
  rollback cases. It also times bounded fills. Larger fills are substantially cheaper in
  the standalone benchmark; this is not a whole-game CPU claim. `GT5P_SPU_NATIVE_STATS=1`
  reports advanced fills/bytes. An Eiger race with both candidates enabled completed and
  confirmed thousands of fills per interval (`scratch/natives-livecheck.log`). Initial
  `fill-*` timings used an overbroad policy guard and are discarded; `fill2-*` uses the
  corrected implementation.
- **Coverage-table cull**: v104 b0196FF40 LS 0xB210 -> 0xB4E0, the other triangle loop
  (`gt5p_cull_b210`). It reuses the native geometry decisions, quantizes bounds in eighths,
  indexes the guest's actual 512-byte table by Y span and Y/X phases, and compares its
  threshold against X span. Packing uses this variant's initial quadword and fill batches.
  Only captured pattern 5 is eligible; overlapping inputs, unknown constants and other
  shapes stay lifted. `GT5P_NATIVE_CULL_TABLE=1` opts in, `0`/default stays lifted;
  `GT5P_NATIVE_CULL=0` disables both cull natives.
- **Cull tests**: `native_cull.py --table-only --expand --reps 3` compares with the existing
  native cull on both sides. It varies batch sizes (including short/tail batches) and both
  facing signs: 854 cases, default and fused builds, identical LS, return PC and registers
  except ABI-volatile r2-r79. Each build reports 1,050 successful table-native calls and
  requires a nonzero count rather than accepting a fallback-only pass. The final full
  comparison against the lifted cull also matched all 854 cases in both arithmetic builds
  (routine replay 1.20x / 1.36x; `scratch/cull-full-final.log`). `BENCH_STATE_DIR` can dump
  private replay outputs for mismatches. Captures and dumps stay under scratch. 2.11 has
  no new hooks.
- **PGO tooling**: `pgo.py play --routes hsr,rome,eiger,carlist` trains all four paths;
  `ab --route ...` records CPU cores and aggregate CPU ms/frame alongside FPS/p99/late
  frames. Failed routes cannot reuse an old frame summary. Older raw profiles and merged
  data were preserved in `scratch/pgo/pre-native-20261122-180405` before fresh training.

**Live decision: both remain opt-in.** Same exe, independent switches, verbose logging off,
warm caches, 40-second samples after a 20-second delay, no compiler during these windows:

| Scene / switch | Run | FPS | CPU ms/frame | CPU cores | p99 ms | Late >20 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| HSR / fill off | A1 | 58.92 | 94.43 | 5.562 | 21.67 | 3.19% |
| HSR / fill on | B1 | 58.93 | 94.94 | 5.592 | 21.36 | 2.73% |
| Fiat car list / table off | A1 | 55.20 | 103.62 | 5.718 | 23.29 | 7.29% |
| Fiat car list / table on | B1 | 54.05 | 108.61 | 5.868 | 23.10 | 23.26% |
| Fiat car list / table on | B2 | 59.29 | 96.97 | 5.747 | 20.00 | 0.96% |
| Fiat car list / table off | A2 | 54.31 | 104.92 | 5.697 | 21.54 | 8.32% |
| Rome / table off | A1 | 57.27 | 85.93 | 4.918 | 25.62 | 11.36% |
| Rome / table on | B1 | 56.95 | 87.52 | 4.980 | 25.72 | 12.09% |

The fill's whole-process result is unchanged within noise. The table cull is variable at
the car list, with one worse late-frame run, and offers no Rome CPU saving. Exact local
replay speedups alone do not justify enabling either. Evidence: `scratch/native-ab.log`,
`scratch/pv/fill2-*`, `table2-*`, `table-rome-*`. Baseline/enabled game-window captures were
checked; the car-list route is the Fiat 500, not the older Zonda R route.

**Fresh mixed-route PGO:** trained the final sources with both new natives off, one
40-second sample each at HSR, Rome, Eiger and the Fiat car list. Four fresh raw profiles
merged into SHA-256 `d37c395116c50a44c1ff7ad19d70ec1749c9db4b4df431ec22a9234c41534a27`.
`gen --jobs 2` and `use --jobs 3` completed. The use build reports zero function hash
mismatches and 21 functions without a record. LLVM also warns about absent indirect-call
value sites: the existing continuous-mode instrumentation deliberately disables value
profiles (`pgocc.py`, `-disable-vp=true`); branch counts remain available.
The private engine is `build_pgo_use/gt5.exe`. This is an 01.04 development build, not a
release or a 2.11 profile. Comparisons use the same-source **unprofiled** build, so these
are not gains over an older PGO release. HSR and Eiger ran A/B/B/A; each sample is 40 seconds after
the race delay, with no compilation during sampling.

| Scene | Rounds | FPS normal / PGO | CPU ms/frame normal / PGO | CPU cores normal / PGO | p99 ms normal / PGO | Late normal / PGO |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| HSR | 2 | 58.90 / 59.80 | 97.08 / 88.32 (-9.0%) | 5.71 / 5.28 (-7.6%) | 21.80 / 19.40 | 3.30% / 0.55% |
| Fiat car list | 1 | 56.00 / 58.20 | 101.99 / 97.06 (-4.8%) | 5.71 / 5.64 (-1.1%) | 21.40 / 21.10 | 6.20% / 2.30% |
| Eiger rain | 2 | 58.70 / 57.20 | 110.02 / 99.93 (-9.2%) | 6.46 / 5.71 (-11.5%) | 22.70 / 26.65 | 4.15% / 8.00% |

Both HSR pairs favor PGO on CPU per frame, CPU per second, FPS, p99 and late frames.
The single car-list pair favors PGO too, mostly in efficiency and FPS rather than CPU
per second; it has less repeat evidence than HSR. Eiger saves CPU in both pairs but has
worse p99 in both: normal FPS 58.6/58.8 versus PGO 55.6/58.8; late frames 4.8%/3.5%
versus 13.1%/2.9%. Thus **the fresh profile remains a development candidate, not a general
default or release replacement**. Lower CPU alone does not meet the request to preserve
performance. Normal `build/gt5.exe` and release selection remain unchanged.
Game-window captures were checked at HSR, the Fiat list and Eiger rain. No obvious rendering
difference was seen; this does not establish behavior parity in untested scenes.
Evidence: `scratch/pgo/ab-hsr.txt`, `ab-carlist.txt`, `ab-native-eiger.log`,
`ab-native-eiger-repeat.log`, `native-mixed-results.json`, `scratch/pv/pgoab-*`.

## Indirect SPU chaining: return-boundary repair, kept experimental (2026-11-22)

The unfinished `SPU_CHAIN_IB` experiment tail-called `spu_indirect_branch` from lifted job
blocks. Its enabled Rome runs froze after the menu: a computed return could execute a lifted
entry at the return address instead of letting the drain return to its suspended host caller.
The drain normally intercepts that address, but the new tail call bypassed it.

- `scripts/lift_spu_jobs.py` now saves and arms `drain_ret_pc` before each lifted call, then
  restores the enclosing boundary after its drain. Indirect branches at that boundary keep
  the trampoline. Unarmed boundaries, LS zero, pending interrupts, stack resets, slow/lockstep
  mode and disabled backward chaining also keep the dispatcher. Unknown call syntax fails
  the transform instead of silently omitting a boundary.
- `scripts/test/spu_chain.py` compiles the actual transform on synthetic nested direct and
  indirect calls, with return PCs that are also lifted entries. It checks restored outer
  boundaries, LS-zero exits, unarmed entry, rollback and the guards, and rejects the original
  missing-return-check failure. It needs no game inputs. The captured cull regression also
  matched all 37 states in both arithmetic builds (`native_cull.py --reps 3`, with chaining
  off and on). `spu_loop_bench.py --chain-ab` additionally compares all registers and local
  store with chaining off/on in the same replay exe: 37 cull states identical, both default
  and `--variant fused=-mfma` builds. Use `--image b0196FF40 --states <private captures>`.
- **Rome: no convincing gain**, same experimental exe, `gt5boot.ps1 -Route race -Tab 2
  -FrameTest -Cpu -Settle 40`, `PS3_VERBOSE=0`, order off/on/on/off:

  | Run | FPS | p99 ms | Late >20 ms | CPU cores |
  | --- | ---: | ---: | ---: | ---: |
  | off A1 | 57.1 | 25.5 | 12.0% | 4.98 |
  | on B1 | 57.3 | 25.5 | 11.6% | 5.05 |
  | on B2 | 57.2 | 24.8 | 11.6% | 4.95 |
  | off A2 | 56.8 | 26.8 | 13.0% | 4.94 |

  Mean 56.95 -> 57.25 FPS (+0.5%), insufficient evidence for a default change. An earlier
  enabled race completed at 55.0 FPS; all three enabled races finished without the menu
  freeze. Private evidence: `scratch/ab-ibfix.log`, `scratch/pv/ibfix-{A1,B1,B2,A2}.*`.
  The final generator additionally refuses unarmed boundaries and respects disabled backward
  chaining; those conservative guards are covered by the synthetic test, not these timings.
- **Off by default at both stages**: opt in with `SPU_CHAIN_IB=1` for a full SPU lift and
  `GT5P_SPU_CHAIN_IB=1` at run time. Run the three SPU post-lift steps and rebuild. Restore by
  lifting without `SPU_CHAIN_IB`; changing the environment alone cannot undo generated call
  bookkeeping. No runtime compatibility patch change is needed. 2.11 is untested.
- Final default verification: full SPU lift, all three post-lift steps and `scripts/build.cmd`
  passed; no `_chain_ret`/`g_gt5p_chain_ib` references remain in the lifted files. The rebuilt
  engine completed a headless Arcade -> track list -> car list smoke run
  (`scratch/default-final-smoke.log`); this was a boot check, not an FPS measurement.

## Car render job: native triangle loop, and where the cull's time really is (2026-11-22)

- **Native 0xAF88 loop** (`src/gt5p_native_cull.c`, from gt5-recomp's exact `nx_decide`/`nx_pack`,
  MIT): a new jump-hook form in `spu_native_patch.py` (`[image, block, fn, target]`: `fn(ctx, fused)`
  returns 1 and the lifted code goes on at the target) at b0196FF40 0xAF88 -> 0xB4E0, plus a plain
  hook at 0xAB00 that records the batch's sample pattern (1 and 5 stay lifted). Our SPU float runs in
  the thread's MXCSR mode, so no round-toward-zero requirement; `fused` (from the copy's build:
  `GT5P_HOOK_FUSED`) picks fused fma/fnms or the doubles of `SPU__FMAF`. AVX2/FMA chosen at run time
  (`__cpuid`). `GT5P_NATIVE_CULL=0` off.
- **Exact**: `scripts/test/native_cull.py` runs 37 captured cull calls (entry 0xAB00, Rome race and
  car list) to their return in both builds: local store, return pc and every register but the
  volatile r2-r79 identical, for both the doubles and the fused (-mfma) build; whole cull call 1.31x /
  1.49x. r2 differs (a loop temporary): no path from the two call sites (0x79B0, 0x7AB0 -> 0x7A18)
  reads r2 or r3 before writing it. `spu_loop_bench.c` gains `BENCH_IGNORE_REGS=lo-hi`; BENCH_CHAIN
  takes 16 addresses.
- **In game, no FPS change** (Rome, same exe, switch alternated, 2 pairs: 56.8/56.9 off, 55.6/57.1
  on; workload 4 race-window runs 3.6-4.7 ms either way). The profile says why: 0xAF14 picks one of
  two triangle loops per batch by an indirect branch (r56): 0xAF88 (native now; 0xAFC0 fell out of
  the profile) or 0xB210 -> 0xB240, a variant that also looks up a coverage table by sample bits.
  At Rome 0xB240 is 8.1% of workload 4 and the vertex stage 0xAD30 5.2%; the native loop covered
  about 4%. gt5-recomp has no native for 0xB240 or 0xAD30: next would be our own exact versions,
  derived from the SPU code.

## SPU float helpers as SSE; reverb natives tried (2026-11-22)

- **SPU single-precision helpers as SSE** (runtime `spu_helpers.h`: `fa fs fm fceq fcgt`, and
  `fma fms fnms` where FMA is built in; `-DSPU_FLOAT_SCALAR` for the loops). The per-lane loops
  vectorised alone, but in chains clang split them into even/odd lane halves with shuffles
  (`t_chain` 30 -> 10 instructions). Same bits: `scripts/test/spu_float_sse.py` (8 M vectors per
  op, NaN payloads, FTZ/DAZ off and on, with and without FMA). Measured: no change at Rome (57.0
  FPS both, 2 rounds); Eiger runs were bimodal within each build (46.6/58.7 base, 59.0/48.9 new:
  the scene differs run to run), so no reading there. Kept: exact and cheaper code.
- **Reverb natives** (gt5-recomp's `jFE031AF6`, ported like the EQ, the image added to the FMA
  audio images): 175 captured states identical, 2.8x on the functions, but the sound chain stayed
  at 39% busy with them on or off (2 pairs), and above the 36-37% of the EQ runs. Not kept.
- Runtime patch note: a second section for the same file in one patch did not apply in one
  `git apply` run here (it did in two). Fold changes into the file's existing section, and check a
  fresh export OUTSIDE any git work tree: inside one, `git apply` skips every path ("Skipped
  patch") and reports success.

## Rome, and where Eiger and the car render pass spend their time (2026-11-22)

Players report Rome as heavy. `gt5boot.ps1 -Route race -Tab 2` now drives there (track
list: Up to the tabs, Right x2 = City, Cross; Rome is City's first track; `-Tab` combines with
`-Track`). All runs on `perf/gt5recomp-natives` (PPU shuffles, native mixer/EQ), 1080p, the
scripted car stuck against the first wall, so the field drives away from the camera.

- **Rome**: 56-57 FPS mean, 11-14% of frames late, but 48-53 FPS for the ~25 s the field is
  bunched in view after the start (60 again once it has gone). `SPURS_LANE_CYC=1` against the
  frame log: in those windows workload 4's lane runs grow from 0.66 ms to 3.3-4.8 ms (about 400
  a second) and workload 6's to 2-6 ms. Workload 4 is the car render pass, body `b0196FF40`
  (gt5-recomp's `w018CAD00`, byte-identical); the car list's 39 FPS is the same workload at
  ~23 ms a run. So Rome's cost is many cars in view, not the city scenery.
- **Workload 4 profile at Rome** (`GT5P_SAMPLE_WID=4`, `scripts/diag/widprof.py`): job code
  48%, runtime 50%. Top job functions 0xB240 (9.8%), 0xAD30 (6.5%), 0xAFC0 (4.4%) are the
  triangle cull (0xAB00-0xB4E0); runtime: `mfc_do_transfer` 8.3%, `spu_indirect_branch` 7.0%,
  `spu_drain_call_impl` 6.1%, `spu_lookup_fast` 5.0%, `spu_irq_regs_maybe_restore` 4.0%.
- **Interpreter**: `SPU_INTERP_STATS=1` (new, runtime: interpreter handoffs per image every
  5 s) printed nothing in a Rome race: the eight `[spu-smc] ... handing to the interpreter`
  lines are a one-off at boot (image 15). gt5-recomp's interpreted copy at 0x8F40 does not
  happen here.
- **Eiger** (`-Track 6`, 53.2 FPS, 27.8% late): in workload 0, `region_00008298` is 42.8% and
  `region_00007E58` 9.0% of samples (widprof lists the static region functions under
  "runtime/other"), the fill loop 0x5BA4 1.9%. That is the grid-pass loop gt5-recomp replaced
  natively (0x8038-0x8948): about half of the workload that gates Eiger's frame (Phase 45).
- **Busy waits**: at High Speed Ring (`GT5P_SAMPLE=6`) the present, present-replay, lane, job
  chain and PPU threads spend 50-68% of their samples blocked in OS waits
  (`present_thread`, `rt_main`, `spurs_pool_lane`, `sys_lwcond_wait`, `jc_thread`); none
  spins. gt5-recomp's spin-to-sleep change has nothing to remove here.

## Ideas from gt5-recomp: PPU shuffles, native sound mixer and EQ (2026-11-22)

Branch `perf/gt5recomp-natives`. [gt5-recomp](https://github.com/MormonFTP-hub/gt5-recomp)
(MIT) is built from the 01.00 disc executable. Its SPU job bodies `w01606C00` and `w018CAD00`
are byte-identical to our 01.04 `b01697100` (Eiger) and `b0196FF40` (car list), and its mixer
and EQ images have our fingerprints (`jD58063CD`, `jEB79FDFC`). Measured at High Speed Ring,
4 or 2 interleaved rounds, 40 s frame-test windows, `-Cpu`:

| Change | Switch | Exact check | Result |
|---|---|---|---|
| PPU `vperm`, `lvlx`, `lvrx`, `lvsl`/`lvsr` as byte shuffles (`runtime/ppu/ppu_vshuf.h`), PPU chunks built with `-msse4.1` | `PPU_VSHUF=0` at lift, `-DGT5P_PPU_SSE41=OFF` | `scripts/test/ppu_vshuf.py`: 48 M cases | process CPU 6.05 -> 5.85 cores (every run below every baseline run); the two busiest PPU threads 57 -> 52% and 55 -> 48% of a core; FPS 58.6 both |
| Native mixer fast blocks (`src/gt5p_native_mixer.c`): biquads 0x4720/0x4C80, resampler 0x44CC, bus mix 0x4E58, ADPCM 0x1908 | `GT5P_NATIVE_MIXER=0` | `scripts/test/native_audio.py`: 200 captured states, all registers and LS identical, 3.7x | sound chain busy 59-60% -> 37-38%, job 0.27 -> 0.17 ms, longest 3.0 -> 1.4 ms; process CPU 5.89 -> 5.67 |
| Native EQ FFT fast blocks (`src/gt5p_native_eq.c`): 0x3C6C, 0x3ADC, 0x4158, 0x4008, 0x3D80, 0x43C0 | `GT5P_NATIVE_EQ=0` | 180 captured states identical, 3.7x | sound chain busy 38-39% -> 36-37%, job 0.17 -> 0.16 ms |

FPS, underruns (1 per run) and frame times were unchanged by all three on this 12-thread CPU:
the gains are CPU, mostly for 4- and 6-core PCs, where the sound chain thread runs out first.

- **Wiring of the natives**: only the FMA copy of an audio image (`audio_native_images`) is
  hooked. CMake compiles it from a copy of the lifted file with the listed definitions renamed
  `_orig` (`audio_native_hooks` in `config/targets.json`); the native file defines the original
  names and finishes through `_orig`. `-DGT5P_NATIVE_SPU_HOOKS=OFF` builds none.
- **Float rules**: gt5-recomp's runtime is SPU-exact (round toward zero, -0 flushed, extended
  range); ours runs plain host float. The fast blocks do the lifted operations in the same order
  and stop before any non-finite value, so they match our lift on finite data; the EQ's -0 flush
  was removed for that (`NS_KEEP`). Fused double FMA matched our `spu_dfma` in this build.
- **Bench**: `spu_loop_bench.c` gains `BENCH_CHAIN=a,b` (follow a loop over several lifted
  functions in block mode; the ADPCM decoder is 0x1908 <-> 0x1A2C) and a `spu_rchcnt` stub.
- **Not ported: the grid pass** (`w01606C00` 0x8038, inside the Eiger loop). It reruns
  statements cut from gt5-recomp's own lift (one function 0x8038-0x8948, registers in locals,
  their LS helpers) and replays per-cell logs to rebuild registers; our lift splits that range
  into separate functions and `spu_region.py` merges part of it. A port means rebuilding the
  extraction for our lift. Their own measurement at High Speed Ring was ~3% of SPU worker CPU;
  at Eiger, where that loop gates the frame (Phase 45), it could be more: unmeasured.
- **Not ported: the reverb** (`jFE031AF6`): not one of our FMA audio images yet.
- Licence: `third_party_notices/gt5-recomp-LICENSE.txt`, shipped in the player ZIP.

## #40 B-Spec interface and #46 weight-reduction freeze, checked on 0.1.15 (2026-11-22)

**#40** (0.1.10 debug export, 2.11 + Master Mod, Daytona B-Spec, about 45 min
into the session): course map, tyre and fuel bars, driver strength bars and
standings icons were blank. Its stderr has `texture slots full (1024)` 222
times, ending at about 442,000 binds left unbound: the #49/#52 slot overflow
that 0.1.12 fixed (2048-entry table, `RSX_TEX_SLOTS_SOFT`). The 0.1.15 2.11
engine with the smoke save (B-Spec level 34) and Master Mod overlay, Sunday Cup
at Autumn Ring Mini, B-Spec race for 60 s: every HUD element drawn, 0 slot
lines. The test is shorter than the reporter's session.

**#46** (no log, pre-0.1.12, "freezes about 5 times in a row" in weight
reduction): the same setup reaches Tuning Shop > Body/Chassis. Weight
reduction cannot be fitted to the save's current car (Camaro SS RM, a race
car), so the route first changes to the Camaro Z28 '69. Stages 1 and 2 were
bought and installed in one session: the "Purchase Complete", "install now?" and
"Installation complete" dialogs all appeared, and frames stayed at 301 per 5 s
throughout. No freeze. The 0.1.12 flag-kick fix (car screens) is the likely
earlier cause. Both issues are commented and left open for the reporter.

Routes (in the ignored `scratch/routes/`, for `r64.sh` with the smoke storage;
restore the save from `C:\pt5-release\0.1.13\issue64-save` after a run that
buys or changes cars):
- `hbspec.txt`: B-Spec, Beginner, Sunday Cup race 1.
- `hchg.txt`: Garage, Camaro Z28 (row 2), Change Car, back to My Home. Back
  out with Circle held 1.5 s, three times.
- `hwr3.txt`: `hchg.txt` plus the weight-reduction purchases. Stage 3 needs
  later presses.

The garage list and My Home use a pointer-style cursor. Short Circle presses
did not back out, and the list starts on row 1 (the current car). A car
change is saved only on return to My Home.

## Release 0.1.15 published (2026-11-22)

Tag `v0.1.15` = `bc00f98`: the #30 FACING fix. Built under
`C:\pt5-release\0.1.15` like 0.1.14 (High Speed Ring profile on the
instrumented build, 28.4 FPS; 0 functions lost counts, 785 without a record).
ZIP 128 files, SHA-256
`0b41c2f05bc2803002f567ed9fedbbe2d770d11cc12dee88f7bb1b52a21396aa`; uploaded
digest matches. Packaged engines, High Speed Ring frame test: 01.04 59.6 FPS
(median 16.7 ms, p99 21.0 ms, 10 underruns), 2.11 57.5 FPS (p99 28.2 ms, 0
underruns); 0 `RSX_CMD_CHECK` reports.

VirusTotal: ZIP 0/65, `gt5.exe` 0/69, `gt5_211.exe` 0/68 (first "known, 0/0";
`--rescan` of the two exes did not finish in 30 min, a plain lookup later
gave the result). `tourline5.exe` 2/71: Trapmine (allowed) plus **Microsoft
`Trojan:Win32/Wacatac.B!ml`**, new. 0.1.13's and 0.1.14's launchers still
show only Trapmine (their stored analyses; a rescan did not finish). Local
`MpCmdRun -Scan -ScanType 3` of the launcher and the ZIP: no threats. The
launcher source differs from 0.1.14 only in its version, but the PGO binary
differs throughout (compiled with the engine profile, which has no launcher
records; 512 bytes smaller). Fresh uploads of candidates, all flagged by some
ML engine:

| Launcher candidate | Result |
| --- | --- |
| + CompanyName, InternalName, LegalCopyright | Microsoft Wacatac + Trapmine |
| first half of `.text` int3 | APEX, Trapmine `malicious.moderate` |
| second half of `.text` int3 | Trapmine `malicious.moderate` |
| not profile-guided (the 2.11 tree's build) | APEX `Malicious` |
| not profile-guided + version fields | APEX `Malicious` |

Published as built at the user's choice, with the label explained in the
release notes; the user submits it to Microsoft as a false positive. Uploads
of fresh files finish in minutes; `--rescan` of known files can queue for
over 25 minutes.

## Release 0.1.13 published (2026-11-20)

Tag `v0.1.13` = `dc3143e`: 0.1.12 plus the script-error log
(`script_error_patch.py`, both lifts patched: 01.04 `0x00B3FE1C`, 2.11
`0x009C3048`) and the report-name fix. Built like 0.1.12 under
`C:\pt5-release\0.1.13` (engine-only clean builds, `pgo.py gen`, a High Speed
Ring profile at 16.8 FPS instrumented, profile-guided dual-engine package):
0 functions lost counts, 775 without a record. ZIP 128 files, SHA-256
`9c7e227fcb21e017986458cf0aa526063b8756bec2d983931520e5d2662f787d`; uploaded
digest matches. VirusTotal: ZIP 0/64, `gt5.exe` 0/69, `gt5_211.exe` 0/69,
`tourline5.exe` 1/71 Trapmine (allowed). The launcher first came back
"known, 0/0" (analysis not finished); a `--rescan` waited 30 min without a
result, and a plain lookup afterwards gave the 1/71.

Packaged engines, High Speed Ring frame test: 01.04 58.6 FPS (median 16.8 ms,
p99 23.5 ms, 3 underruns); 2.11 44.5 then 45.7 FPS (1 underrun each). 0
`RSX_CMD_CHECK` reports, no invalid audio, no stalls or null calls.

Issues #55-#58 commented (same crash; send the 0.1.13 report; #58's Sharpen
route is the lead), left open.

## Exit code 1 reports #55/#56/#57: an uncaught game script error (2026-11-20)

Three reports, all 2.11 with no other message: #55 (0.1.12, after a race,
in settings), #56 (0.1.11, about 15 s into a boot, Skip opening movie on),
#57 (0.1.12, about 10 s into a boot, Skip opening movie on, 3x, Master Mod).

**Same path in all three**, on script thread tid 35 `n3FKY`:

- the script engine raises `FatalError` from `m_adhoc.cpp` line 864 (0x360)
  with "nil object cannot be used as %s." (`0x009C2D6C` formats it,
  `0x009C3048` reports it). Each report reaches it from a different script
  operation;
- `0x009C3048` reads its mode (`0x017B3330`); mode 2 allocates a guest
  exception and throws it;
- the throw finds no handler (its personality check is `GNUCC++\0`) and
  calls terminate (`0x00BBF3BC` -> `0x00BBF438`), exit code 1. The NULL
  reads/writes by `0x0009AC64` and the `[tty] suspicious len` line come
  after this, from the exit path.

The port cannot deliver guest C++ exceptions: the libgcc
`__builtin_eh_return` exits are lifted as plain returns (Phase 6 note). That
an error which a console would catch ends the game here is a hypothesis; the
reports cannot show which script failed or why its value was nil.

**Logging (required post-lift step).** `scripts/script_error_patch.py`
calls `gt5p_script_error` (`src/gt5p_script_error.cpp`) at the entry of
`script_error_func` (2.11 `0x009C3048`; 01.04 `0x00B3FE1C`, found by its
`li r5,0x360` caller `0x00B79FC8` and the same mode/throw shape; 01.04
loads these strings from a constant pool, not by `lis`/`addi`). It prints
r3 kind, r4 file, r5 line, r6 context and the message that r7's string
points at: `[script-error] FatalError m_adhoc.cpp:864: ...`, at most 64 a
run, `GT5P_SCRIPT_ERROR_LOG=0` off. The launcher's report titles such an
exit "stopped on a game script error (<message>)" and puts the line first.
Report ZIPs made within one second no longer overwrite each other (found
by the new `player_setup.py` case). Patch/restore/patch is byte-identical.

**Reproduction, not reproduced.** 10 boots of the dev 2.11 engine with the
hook (`PAD_SKIP_MOVIE=OpeningMovie`, the movie playing from the disc, every
second boot at 3x from `installed00.dat` via `GT5P_GAME_SPEED_AT`): all
reached the menu, no `[script-error]`, no exit. Then 10 more the same way
with GT5 Master Mod 2.0.0 (US) as `PS3_FS_OVERLAY` (its top-level `PDIPFS`
only, no add-on; `[fs-overlay]` confirmed its files were read), as in #57:
all reached the menu, no script error. The #55 route (race, then settings)
was not tried. Next: get the message from a player
on a build with the hook; then guest exception delivery (landing pads).

**First named report: #64 (0.1.13, 2.11, Master Mod 2.0.0, 2026-11-21).**
`[script-error] FatalError m_adhoc.cpp:864: nil object cannot be used as
HObject.` The player was rebuilding the garage thumbnails of all their cars
(250+). `play.out` shows the loop: per car, `car/M/1/<id>.png` and
`car/L/1/<id>.png` are written (open flags 0x241) under `USRDIR/car`, ids
descending `fa f9 f8 de da d3 d2 d1 b8`; the error came on the car after
`b8`, 9 cars in. Same throw path as #55-#57 (script thread tid 35; native
callers `0x00A4E9F8+0x278` <- `0x005854B8+0x66C`). 3x game speed was turned
on about 10-15 s before it, but #55/#56 had no speed change, so speed is not
required. Next reproduction: 2.11 garage, the thumbnail update over many
cars (the test save needs more cars).

The reporter attached their save (kept privately under
`C:\pt5-release\0.1.13\issue64-save`). With it in the smoke storage (the
previous save backed up to `C:\pt5-release\0.1.9\savedata-211-before-64-20261121`),
the 0.1.13 2.11 engine and Master Mod as `PS3_FS_OVERLAY`, the menu and the
garage load (56 Premium cars). Master Mod's screen files differ, so the
`GTLife` milestone never fires: time presses from `MusicDecode` instead.
Route: Cross at +6 s and +9 s (GT Life), three Downs from +22 s land on the
garage icon, Cross at +25.5 s opens it. Car pictures live in `USRDIR/car`,
not in the save, so the garage only stats them. The menu path to the
"update all pictures" action was not found yet.

**#64 reproduced (first try).** Garage, then Right x3 (the pointer reaches the
first car), Triangle opens the car's menu (Open, Change Car, Tuning, Create
Thumbnail, Create Thumbnails for All Cars, ...); Down x4 and Cross start "for
All Cars" (a "Please wait / Uploading..." dialog). Run `r64k`: 20 cars got
`M` and `L` pictures, ids `11c` down to `112`, then `fa f9 f8 de da d3 d2 d1
b8`, the same tail as the reporter's log. Right after `L/1/000000b8.png` the
game stats `/dev_hdd1/grim2/cache/header/<md5>` (its online file cache; the
port reports NP offline and cellNetCtl not initialised), and the script error
follows with the same native chain (`0x00A4EC70`, `0x00585B24`). So it fails
at the step after the first batch of 20 pictures, an online "upload" step,
not on one car. Single-car Create Thumbnail (`r64l`, Down x3) writes the two
pictures, makes no grim2 lookup and has no error: a workaround for players.
Open: which object the script expects there (likely one that exists only when
signed in), and what a console does offline.

**#64 cause found; guest exceptions delivered (2026-11-21).** Corrections to the
paragraph above: the "upload" reading and the single-car workaround were wrong.

- *Script position.* The error routine composes its full text (2.11
  `0x009C2E60`: message plus the script engine's frames, `name:line;`), which
  is now logged too (`script_error_compose_ret` 0x009C3098 in
  config/targets.json; `script_error_patch.py`). #64:
  `scripts/gt5/global_status/Garage2.ad:122; scripts/gt5/ThumbnailUtil.ad:156;
  projects/gt5/gtmode/GarageFunction.ad:435`.
- *The car.* The 21st car of the loop is the save's Volkswagen Kubelwagen
  typ82 '44, shown with a "!" badge in the garage. Triangle on it alone fails
  the same way (`GaragePopup.ad:1544 <- :1679 <- SequenceUtil.ad:424 <-
  GaragePopup.ad:250 <- GTModeRoot.ad:1827`), with or without Master Mod (run
  `r64r`, overlay off). It is a base-game car, not DLC. The grim2 stat before
  the error is md5(`/log//`), the online log path with an empty user, found by
  logging the three MD5 updates (`0x007B4D88`, `0x007B5C00`, `0x0081C1F4`); it
  is not the car's data. Why this car's data is nil is open; the save's
  garage (`dev_hdd1/game249.db`) is encrypted.
- *A console exits too.* Exception tables (`.eh_frame` 0x00FA63A0, one
  personality): the error (`HException`, an `HObject`) is caught by the script
  engine's native-call wrapper 0x009DA95C (try around the call at 0x009DAC90,
  pad 0x009DAC9C, selector 4 = catch(HObject)); every branch hands it to the
  script (0x009D50DC) and rethrows when no script code catches it. The rethrow's
  search ends in a terminate region (0x00A3A984 here, 0x00A11958 from the
  popup). So with this car a console also ends; there is no hardware path
  that continues.
- *Delivery (new, `guest_eh` in config/targets.json, required post-lift step
  `scripts/guest_eh_patch.py`, `src/gt5p_guest_eh.cpp`, `GT5P_GUEST_EH=0`
  old).* At `_Unwind_RaiseException` (0x00BE414C) the port runs the search
  phase over the game's tables; when the handler is an armed catch site (an
  armed host setjmp around the try call, with the callee-saved registers) it
  fills the exception header and lands in the pad with r3/r4. Verified: `[guest-eh]
  10HException caught by 0x009DA95C at pad 0x009DAC9C (selector 4, ...)`.
  Cleanups in the frames between are skipped (leaks; counted in the log).
  Throws a console would not survive still end as before (`not delivered`
  line). This only changes errors a script catches, which used to exit.
- *Rejected:* clearing the "not caught" result (so only the script call
  ends) left the "Please wait / Uploading..." dialog up for good (`r64u`).
- *Separate bug:* the pictures the port writes for Create Thumbnail(s) are
  noise (garage list after `r64k`), so single-car Create Thumbnail is not a
  workaround: it overwrites a picture with noise.
- Regression: Arcade race on 2.11 with delivery on, frame test 55.8 FPS, no
  delivery lines.

**Garage thumbnails fixed (runtime, 2026-11-21).** Every port thumbnail was
the same noise (identical files; the game encrypts them with a fixed
keystream, so the bytes were checked in guest memory instead,
`RSX_BLIT_READBACK_DUMP=<dir>` writes each readback as a `.ppm`). How 2.11
makes one: the car scene is drawn into `0x06C63600` (768x432 for M, 1280x720
for L), post-process `0x0581FA81` reads it into `0x03780000`, the composite
`0x0581FC81` writes it back into `0x06C63600` 1920 wide, and two 1:1 NV3089
blits per pass (192x54 / 384x108 halves, colour pass then mask pass) copy it
into main memory, where the PPU encodes the PNG. Three faults, all fixed:

1. *Large blits read stale memory.* Readback existed only up to 64x64.
   1:1 32-bit blits of a GPU-only surface of any size now get a readback
   buffer of their own (`rsx_d3d12_note_blit_copy`, `RSX_BLIT_READBACK_LARGE=0`
   off).
2. *Too late for the guest.* The guest reads the destination once the GPU
   passes a label after the blit, which the walker writes long before the
   next frame. Such a blit now cuts the frame (an offscreen batch, no
   present), waits for it and writes the pixels into the source surface and
   the destination before the blit's own copy (`RSX_BLIT_READBACK_SYNC=0`:
   next frame start). The second half's blit finds no draw in the cut frame,
   so the last noted surface is reused.
3. *A growing target lost its picture.* The M composite widened `0x06C63600`
   from 768x432 to 1920x432 in the frame after the scene was drawn; a remade
   target is filled from guest memory, which never holds GPU pictures, so
   the post-process read old video memory (the pink/green stripes). A target
   that grows now copies its old picture into the new resource
   (`RSX_RT_GROW_KEEP=0` old). L worked only because its growth came in the
   scene's frame.

Also: a texture whose address is one of our targets now binds the target
before the sub-viewport capture heuristic (`RSX_SUBVP_RT_FIRST=0` old); it
was taking the composite's source, though fixing it alone changed nothing
here. Diagnostics: `RSX_BLIT_READBACK_DBG=1|2`, `RSX_BLIT_READBACK_SRC=<levels>`,
`RT_TEXDBG_RAW=<hex>` with `RT_TEXDBG_FP=<hex>`. Verified: the Camaro SS RM
'10's thumbnail shows correctly in the garage after a fresh boot (runs
`th27`-`th30`); Arcade race frame test 57.5 FPS, no large-blit cuts in the
race. Thumbnails made by earlier builds stay noise until remade. Runtime
patch section: `patches/incremental/gt5-thumbnail-readback.patch`.

**Kubelwagen (#64), still open.** Base-game car, "!" in the garage. Player
reports tie the yellow "!" to cars won in special events and to DLC needing a
reinstall; unconfirmed. No game-data file fails to open around it. The
garage database (`dev_hdd1/game249.db`) is encrypted. Next: which native
returns nil before `Garage2.ad:122` / `GaragePopup.ad:1544`.

**Kubelwagen: the save's own record (2026-11-21).** On the reporter's save
(Master Mod on), a Kubelwagen bought new at the Volkswagen dealership
(245,000 Cr) loads, renders in the dealer and delivery scenes, and its Create
Thumbnail works (garage id `0x11f`, M and L written, no script error, run
`dl12`). So the port handles the car; only the save's existing Kubelwagen
(with its "!") fails. Its record is the problem: how it was obtained (the
wiki lists it as the A-Spec European Classic Car Championship prize too) or
something that changed the record (save editor, mod menu). Route used:
GT Life, Right, Right, Down, Right (Dealerships), Cross; 26 Rights then 5
Lefts and Down (Volkswagen); Right (Kubelwagen), Cross, Cross, Cross; Cross
(skip delivery), Cross (use now: Yes); 4 Lefts (Garage), Cross; the new car
is first. The test copy autosaved three new cars; it was restored from
`C:\pt5-release\0.1.13\issue64-save`.

## #30: Ford Mark IV paint and lighting, FACING was zero (2026-11-21)

The Mark IV Race Car '67 has one colour, Mark IV Red. The port drew it white
in the dealership list and a dull maroon in its close-up; RPCS3 (user's
screenshot) shows a bright glossy orange-red. No error of any kind differed
between it and the Ford GT (`errgt`/`errmk4`, `RSX_CMD_CHECK`, `D3D12_DBG`,
`D3D12_IQ`), and a switch sweep (remaps, sRGB, expansion, mips, interpreter,
16-bit colour) left it white.

A frame capture (`RSX_CAP`, plus the new `RSX_CAP_SMALLTEX=1`, which writes
each small texture a frame binds as raw guest bytes) found the body program
(`0x0694DE81` in that boot) and its 64x4 paint table (remap `0xAA1B`: the red,
correct). The program's HLSL (`FP_DUMP_DIR`, empty shader cache) multiplies
the normal by `float4(0,0,0,0)`: the decompiler returned 0 for the RSX FACING
input (0xE, "FACING not plumbed"). With a zero normal the lighting, the paint
lookup and the reflection were all wrong. The Mustang's body program does not
read FACING, so most cars were fine.

Fix (runtime, `rsx_fp_decompiler.c`): FACING reads `SV_IsFrontFace`, declared
only by programs that use it. The port's front is the reverse of the RSX's
(its viewport flips the picture): `front ? +1 : -1` gave chrome-like white
streaks, `front ? -1 : +1` matches RPCS3, so that is the default. The
interpreter computed `face` the same uninverted way and now takes the same
sign (`RSX_INTERP_FACE_SIGN`). `RSX_FP_FACING=0` restores the zero, `=3` the
uninverted sign. Checked: Mark IV red on all four backdrops (`face3`), Ford
GT '06 unchanged (`facegt2`), 2.11 race 57.4 FPS, no pipeline failures. Patch
section `patches/incremental/fp-facing.patch`.

Also seen: after a race with the #64 reporter's save the game wrote its save,
and the next boot quit with the same `Garage2.ad:122` error, now from the top
menu (`GTTopRoot.ad:672`); restoring the original save boots again. That save
should be treated as damaged.

## Release 0.1.14 published (2026-11-21)

Tag `v0.1.14` = `6feca45`: the garage thumbnail fixes (large blit readback,
synchronous at the blit, growing targets keep their picture, sub-viewport
order), guest exception delivery on 2.11, script frames in the error log, and
`game.player_name` (#60). Built under `C:\pt5-release\0.1.14` (private inputs
reused from 0.1.13): engine-only 01.04 and 2.11 clean builds at the commit,
`pgo.py gen` in the 01.04 tree, a High Speed Ring profile on the
instrumented build (28.0 FPS), profile-guided dual-engine package: 0
functions lost counts, 785 without a record. ZIP 128 files, SHA-256
`313e297dd2f77cfebee4894e16afa7d5d39d75783ae72f5e3c2f4e86c9817cff`; uploaded
digest matches. VirusTotal: ZIP 0/62, `gt5.exe` 0/60, `gt5_211.exe` 0/69
(first "known, 0/0", a lookup minutes later gave 0/69), `tourline5.exe` 1/71
Trapmine (allowed). The VT key is not stored on this machine: request it.

Packaged engines, High Speed Ring frame test: 01.04 57.4 FPS (13
underruns), then 59.5 FPS (median 16.7 ms, p99 20.8 ms, 5 underruns); 2.11
56.5 FPS, 0 underruns. 0 `RSX_CMD_CHECK` reports, no invalid audio; no
large-blit cuts in either race. The clean 2.11 engine's thumbnail readback
dump shows the car.

Issues: #60 and #62 closed (fixed); #55-#59, #61, #63-#68 commented, open.

## Issue triage for 0.1.14 (2026-11-21)

- **#60 player name:** `game.player_name` / `PS3_USER_NAME` (runtime
  cellSysutil current user name and cellUserInfoGetStat). Checked: GT Life
  shows "Test Driver" with `PS3_USER_NAME=Test Driver`.
- **#62 glitched car images:** the garage thumbnail noise, fixed (above).
- **#68 (0.1.13, 2.11, exit 1 after a NASCAR special event race, no
  script-error line):** the abort chain runs through `0x00BE7238`, which is
  `__cxa_pure_virtual` (its descriptor `0x0176A180` sits in 5,491 vtable
  slots). Caller `0x00870DD0` loops over two sub-objects at
  `obj+0x70+i*0x28+0x10` and calls vtable slot 9 (`+0x24`); called from
  `0x0083245C` (the loop at `0x0083244C`). One sub-object was mid-destruction
  at race end. Not reproduced (needs a finished NASCAR event); asked whether
  it repeats.
- **#67 (0.1.13, 2.11, 4K, 2x MSAA, interpreter on, Master Mod):** the
  dealership's Night backdrop showed blue horizontal stripes. Not reproduced:
  Kubelwagen, Night backdrop, at 720p (`bd1`), 4K (`bd2`) and 4K 2x MSAA with
  the interpreter (`bd3`) shows the city. Their session ran 11 minutes;
  likely stale texture data later in a session. Route: Volkswagen dealer
  (above), Right, Cross, Down x3 (Daytime, Sunset, Night).
- **#61 (0.1.12, driver rendering):** the B-Spec new-driver dialog renders
  correctly on 0.1.13 and this build at 720p and at 4K 2x MSAA with the
  interpreter (`bs3`-`bs5`). Route: GT Life to Dealerships (above), 4 Lefts
  (Garage), Down (My Drivers), Cross; Right x3, Cross (new driver slot).
- **#59** (resolution question), **#65** (Rome lag, 01.04, no logs) and
  **#55-#58** (need 0.1.14's script frames) answered or asked for more.

## 0.1.13 crash reports #63, #66: native faults on AMD GPUs (2026-11-21)

**#66** (01.04, RX 6950 XT, A-10 licence test): `present` thread reads host
0x8. Relinking the 0.1.13 objects with `/MAP` (bytes at the RVAs match the
release) names `render_frame+0x800` <- `rsx_d3d12_backend_present+0x1aa` <-
`present_thread`. The instruction is `call [rax+8]` (`AddRef`) on a shader
blob in the shader pack table: `spack_checkpoint`, inlined, which every 10 s
without a new shader snapshots the table (`AddRef` on each blob, under
`s_spack_lk`). One blob's vtable was 0: the table held a blob that had been
freed, so some holder released it once too often. The pack's own
add/get/end/checkpoint/write paths and the guest VP/FP compile paths
(`vp_ps_hold_*`, `memo_pb`, `vp_fp` flush) balance on reading; the extra
release is not found. The log shows 91 failed pipeline builds in that session.
**#63** (01.04, RX 9070 XT, no ZIP): read at host 0x44 on an unnamed thread
whose whole host chain is outside `gt5.exe`, so a thread the port did not
create (likely the driver's). The guest registers in both reports are the
same stale values (`LR=0x00C45390`), not the faulting code.

## Release 0.1.12 published (2026-11-20)

Tag `v0.1.12` = `1c98718` (version bump and dated changelog on top of
`8df8cdf`). Built like 0.1.11 under `C:\pt5-release\0.1.12`: engine-only 01.04
and 2.11 clean builds at the tag commit, `pgo.py gen` in the 01.04 tree, a
High Speed Ring profile from it, then the profile-guided dual-engine package:
0 functions lost counts, 771 without a record. ZIP 128 files, SHA-256
`b86f10ffb29fae364f7741865c866b1a541d2229e1591242a449ec095cf851ca`; uploaded
digest matches. VirusTotal (`vt.py scan` after packaging; the earlier key file
was one-use, so `--vt-key-file` was not passed to the build): ZIP 0/64,
`gt5.exe` 0/69, `gt5_211.exe` 0/69, `tourline5.exe` Trapmine only (allowed).

Packaged engines on the smoke storage, High Speed Ring frame test, two runs
each: 01.04 57.5 / 57.5 FPS (median 16.9 ms, p99 26.4 / 25.6 ms; 0.1.11: 58.2);
2.11 38.4 then 44.1 FPS (0.1.11: 22.9 then 43.4; a new 2.11 build's first run
is always slow), 24 then 4 underruns (0.1.11's test: 517). 0 `RSX_CMD_CHECK`
reports, no invalid audio, no null calls. The 01.04 runs took 55 s from
RaceLoad to RaceAssets: the dev cache's learned race set changed by two
entries between runs (8194/8192), so the race pack was rebuilt each time
(`pack stored`); the pack code is unchanged since 0.1.11, whose own first run
took the same. The first profiling attempt reported no FrameTest line (the
`grep` saw nothing); the rerun's profile was used.

Issues: closed as fixed #28, #38, #39, #47, #51 (2.11 freeze) and #42 (damage
streaks). Commented, left open: #36 (freeze fixed; noisy thumbnail open),
#49/#52 (slot fix likely, unconfirmed), #48 (ring-space freeze at 3x, not
reproduced), #46 (tuning-shop freeze, likely the fixed one, no log).

## 0.1.12: issues #48-#54 triage; texture slots and stale textures (2026-11-20)

**#51** (2.11, 0.1.11, used dealership, freeze): workload 4 `busy=0 ready=0`,
row `006D 006D FFFF...` (progress = head), `gFKsE` polling `0x00B95248`: the
lost flag kick of #47, fixed by `SPURS_FLAG_KICK_KEEP=2` (not in 0.1.11).

**#48** (2.11, 0.1.11, dealership with F2 at 3x, freeze): another shape.
Workload 4 `busy=1`, four lanes at SPU pc `0x04600` (lr `0x1040C`) waiting on
labels 0x48-0x4B; each lane's 1 MB output ring (`0x40232000` + n x 1 MB) is
written round to just behind the label (lane 0 head `0x40320D00`, label
`0x40322100`; lane 1 0x380 bytes short). FIFO get = put (`0x10080`), so the
GPU has read everything linked; `gFKsE` waits on workload 4's row (head
0x328, lowest lane 0x28C). The rings fill within one pass and nothing links
them until the pass ends: the ring-space circle of Phase 22 (`inf1`).
Hypothesis: 3x vblanks (`g_gt5p_game_speed`) let a menu pass carry more
work than a ring holds. Not reproduced: 2.11 car list at 3x with Right every
3 s (`GT5P_GAME_SPEED_AT=CarList+10000:3`, pkg-A211), 10 min, no freeze.

**#49 / #52** (track map gone until a restart; 2.11 B-Spec and 01.04
B-Spec): both debug reports log `[TEX] texture slots full (1024)` around
race loading, 8,000-24,000 binds left unbound in short bursts. Not yet tied
to the map's draw. Locally only one of 695 runs (`mm3`) ever logged it.
The table is now 2048 (`VP_TEX_SLOTS`); slots past `RSX_TEX_SLOTS_SOFT`
(1024) are taken only when no slot is free that frame, so resident textures
are as before. `RSX_TEX_SLOTS=1024` old.

**Stale held textures (found while testing the map).** A held texture is
re-uploaded only if its sparse checksum (1024 words, all words up to 4 KB)
changes. `RSX_TEX_CSUM_CHECK` (a temporary check, every slot hashed in full
every 30 frames) in a High Speed Ring race found 18 misses: 8x8 half-float
cubes (fmt 0x9A, 12 KB; several cars' lighting) and the player's 256x512
damage map at `0xC6A99100`. Fix: up to 16 KB is hashed word by word
(`RSX_TEX_CSUM_DENSE_MAX`), and each frame up to `RSX_TEX_CSUM_ROLL` KB
(default 1024; 0 off) of held textures not checked for 8 frames are hashed
in full; a change re-uploads (`[tex-stale]`, first 16). Frame test, 0.1.11
01.04 relinked with the backend (`pkg-tex104`) against `pkg-border104`,
alternating: 59.9 / 59.6 FPS against 59.8 / 59.7, walk 5.86 against
5.87-5.92 ms; 2-3 re-uploads a race (cubes, damage map). Sixth section of
the runtime patch, `patches/incremental/texture-slots-stale.patch`.

Not bugs: #50 (languages), #53 (frame-rate options), #54 (another project).

## 0.1.12: car damage streaks are border addressing clamped (2026-11-18)

User report (0.1.11, 01.04, 21:9, 8x MSAA): the player's car shows wavy
stripes over its body once it has taken damage, strongest on dark cars
(#42/#47). Reproduced on High Speed Ring with the Fiat 500 and Cross held
from the start (`gt5boot.ps1 -Route race -FrameTest`): the car scrapes the
walls and the stripes build up shot by shot. RPCS3 (user's check) shows local
scuffs and dents instead.

- The body program samples unit 8, a 256x512 A8R8G8B8 map in the car's paint
  UV layout (`0x06A99100` for the player's car in these runs); its colour
  multiplies reflections, its alpha the specular. Guest memory there holds
  black, alpha 1 (the load-time clear); the content is drawn on the GPU.
- On each impact GT5 draws the car mesh into that map (`vp=256x512`, blend
  SRC_ALPHA/INV_SRC_ALPHA, no depth), fp `0x06A41401` (8 instructions:
  scratch texture on unit 1 at `tc0.xy`, alpha faded by `|c0.x - tc0.z|`),
  vertex program projecting the body onto the impact plane (`tc0.xy` =
  `dot(pos, c48/c49)`, `tc0.z` = `dot(pos, c50)`).
- Unit 1 is the scratch texture (256x256 DXT45) with address `0x10040404`:
  wrap mode 4, BORDER, on both axes. The sampler bank has only wrap and
  clamp, so it was clamped, and the projection's coordinates run far outside
  0..1 over the rest of the body: the texture's edge texels became long
  streaks over every panel, accumulating with each hit.
- Fix (runtime, fifth patch section, `patches/incremental/car-damage-border.patch`):
  units with wrap 4 or 7 on an axis are recorded per draw with their border
  colours; the pipeline key carries the mask and a colour hash (border-free
  keys, and the fast-lookup table, are unchanged); every Sample-family call
  of such a unit becomes `rsx_bd<u>(call, coords)`, which returns the border
  colour outside 0..1 (after the texel-scale rewrites). Cubes, volumes and
  SampleCmp are left alone. Draws with a border unit do not use the shader
  interpreter while their pipeline compiles (it would sample clamped into an
  accumulating target); they wait for it like other offscreen draws (31 ms
  for the damage pass). `RSX_TEX_BORDER_ADDR=0` restores the old addressing.
- Result: the damage map now holds marks only along the front and sides that
  touched the wall (`RSX_CAP_RT=6A99100` captures, before/after). The race's
  shadow map (unit 13) is also border-addressed; scenery looked the same in
  the before/after shots. FrameTest 57.3 FPS, as before.
- Only units whose SET_TEXTURE_FORMAT bit 3 is set (border colour) take the
  colour; a border texture (bit 3 clear: edge texels stored in the data, which
  the runtime decodes for cubes under the older, separate `RSX_TEX_BORDER`)
  keeps the old addressing. The scratch texture has bit 3 set (rechecked).
  gt5-recomp (MormonFTP-hub, MIT) fixed "rainbow car paint" from bordered
  texture layout on 3 Nov; that is the bit-3-clear case, not this one.
- Tools found on the way: `RSX_RDOC=2 RSX_CAP_RT=<surface>` captures the
  frame after the first one that draws there (it missed the bake);
  `RSX_CAP=1:<n>:1 RSX_CAP_RT=<surface>` writes a manifest and the target for
  each frame that draws there, which is what found the damage pass.
- The pipeline failures in the same reports (`PSO FAIL 0x80070057`,
  `rtfmt=11`) also happen at 2x MSAA and did not reproduce under the debug
  layer; not the cause.

## 0.2.0 DLSS step 4: camera jitter (2026-11-20)

`RSX_JITTER=<n>` (runtime, off by default): scene draws are shifted by a
Halton(2,3) offset of `n` phases, in host pixels in [-0.5, 0.5), one phase
per frame judged a scene. Scene draws are those that test depth (or stencil)
into the last judged scene target, or into its zeta, depth-only passes
included (they record `rt_off` 0, so they are matched by zeta; a prepass left
unshifted would z-fight). The shift is added to `vp_posoffset.xy` (a clip
offset times w) in `vp_record_cb`, per viewport, so the rear mirror moves by
the same pixels; it is part of the constant-slot reuse key, so a scene draw
never takes an unshifted slot from the draw before it. The offset each frame
used is handed to the replay (`FrameSet.mv.jit`, `jit_i`) for DLSS. Motion
vectors stay unjittered (they come from the guest's matrices). Switches:
`RSX_JITTER_FIXED=x,y[;x,y...]` constant offsets in host pixels, cycled every
`RSX_JITTER_FIXED_FRAMES` judged frames (tests); `RSX_JITTER_LOG=1`.

Check (01.04 HSR, 720p, race paused with Start, a fixed camera that keeps
drawing the scene, 348 draws a frame): offsets (0,0), (40,24), (-20,0) cycled
every 150 frames, a window shot a second, each shot matched against one in
state (40,24) by the integer shift with the least mean grey difference
(`scratch/dlss-build/shift.ps1`). The shots fall into three groups at
(0,0), (-40,-24) and (-60,-24), error 0.00, 1.47 and 2.17 against 55 unshifted:
exactly {(0,0), (-20,0)} - (40,24). So +x moves the picture right, +y down,
by the stated pixels; the reflected reading cannot give that pattern (a
triangle has no point symmetry). The first attempt (a band of clear colour at
the edge from a big offset) showed nothing: GT5 culls loosely, so geometry
just past the edge slides in. With `RSX_JITTER=8 RSX_MV=2`, paused shots
differ by 2.2-3.9 grey levels (0.00 without jitter), and no z-fighting.

Not done: the texture LOD bias. DLAA draws at output size and needs none; it
moves to step 6 (render below output size), where the scene's samplers need
`log2(render / output)`.

## 0.2.0 DLSS step 3: per-object motion vectors (2026-11-18)

`RSX_MV=2` (runtime, off by default; `=1` stays camera only). Every draw
into the scene target uses a pipeline variant (bits `0x100`/`0x200` in the
colour-mask key `cmask`, so every cache, recipe and pack keeps it apart) that
has one more render target, `R16G16_FLOAT` at the scene's sample count,
cleared to the sentinel 30000 when the scene target is first bound in a
frame. A wrapper around the generated fragment shader (`mv_wrap_hlsl`)
writes the draw's vector from the pixel's own position and depth through a
per-draw matrix T (`rsx_mvt`, 256 more bytes in the b1 slot only with
`RSX_MV=2`); opaque, depth-writing draws write it, others are masked. The
walker builds T per object (distinct `c[0..3]`): `P_prev * C_prev *
inverse(C_now) * A_now`, C_prev from the object of the frame before with the
nearest world matrix and object-to-clip in the same viewport, else the
viewport's camera motion. The camera pass (step 2) fills only the pixels no
draw wrote. Vertex shaders are unchanged.

01.04 High Speed Ring race, 720p, check view at amp 4, read back every 15
frames in game (`[mv] check`, compensated / uncompensated over the main view):

| Mode | samples | median | frames over 1 |
| --- | --- | --- | --- |
| camera only from depth (`RSX_MV=1`), window shots | 17 | 0.50 | 0 |
| per object, first version | 150 | about 0.45 when right | about 45% |
| per object with every object given the camera's motion (`RSX_MV_OBJ_MATCH=0`) | 105 | 0.38 | 0 |
| per object, fixed matching | 122 | 0.41 | 0 |

The bad frames were the matching: the track's world matrix is the identity
give or take 1e-4 from frame to frame, and camera-space objects (6 draws,
object-to-clip constant) are exactly the identity, so they won and the
track's vectors were thousands of pixels off in about half the frames
(`RSX_MV_LOG=4` listed the matches). The object-to-clip distance now weighs
in the match (`RSX_MV_MATCH_DC`, 0.01): about 0.2-0.8 for the same object a
frame later, hundreds for another. In the vector view cars ahead now read
near zero (they move with us), wheels show their spin, and the mirror has a
flow field of its own.

Frame test (`gt5boot.ps1 -Route race -FrameTest -Settle 40`, same engine):
off 55.2 FPS, p99 34.0 ms, 15.2% late; `RSX_MV=2` 55.2 FPS, p99 29.7 ms,
17.6% late. No measurable cost.

Diagnostics: `RSX_MV_VIEW=d<amp>` (difference between a draw's vector and the
camera's, blue where a draw wrote), `RSX_MV_OBJ_READ=0` (draws write vectors,
the camera pass ignores them), `RSX_MV_OBJ_MATCH=0`, `RSX_MV_LOG=2` (still
objects that move unlike the camera), `=3` (most-drawn object's T every
frame), `=4` (every object's match). Open: the sky reads zero while
turning; the mirror cannot be measured with the check view (its frame tints
it); draws that run without the variant while it compiles (interpreter or
fallback pipeline) leave the sentinel, filled by the camera pass.

## 0.2.0 DLSS step 2: camera motion vectors (2026-11-18)

`RSX_MV=1` (runtime, off by default). Walker: every scene draw's distinct
`c[0..3]` becomes an object with view-projection `C * inverse(c[4..6])`;
each viewport takes its most-drawn object's; with the frame before's, each
viewport gets `R = VP_prev * inverse(VP_now)` (`scene_mv_frame`). Replay:
when the replay leaves the scene target after its last depth-tested draw,
`mv_pass` copies the scene depth (`depth_copy_capture`, resolving the
multisampled one) and draws one full-screen pass writing `R16G16_FLOAT`
vectors in host pixels (current + vector = previous) at the scene target's
size. Views: `RSX_MV_VIEW=<px>` shows the vectors as colour in place of the
scene (hue direction), `RSX_MV_VIEW=c<amp>` the check view (red: change
since the frame before at the same pixel; green: change left after taking
last frame's colour, bilinear, from where the vector points), both by
swapping the boundary draw's scene SRV, which is also how DLSS output will go
in. `RSX_MV_LOG=1|2` logs viewports, matrices and objects.

01.04 High Speed Ring race, 720p, check view at amp 4, mean over the main
view (x 0-1040, y 170-540 of four window shots per run, HUD list excluded):

| Vector scale (`RSX_MV_CHECK_SCALE`) | compensated / uncompensated error |
| --- | --- |
| 0.7 | 0.71-0.83 |
| 1.0 | 0.44-0.53 |
| 1.3 | 0.71-0.83 |

So the vectors have the right direction and size: the error is smallest at
1.0 and grows the same either side. What is left at 1.0: the other cars
(camera vectors only), thin high-contrast edges, and bloom, which the
boundary adds on top of the view. The hue view shows the expected forward
flow (vectors back toward the vanishing point, large on the near road,
near zero on sky and distance).

**Rear mirror: open.** Both viewports are found and matched every frame, and
the mirror's `R` is plausible (the reverse of the main camera's forward
motion), but its camera vectors made the error larger (1.2x). Hypothesis,
untested: GT5 protects the mirror's pixels from the main view with a
depth-zero clear (as Prologue does, Phase 95), so the depth left there is not
the mirror's. Its vectors are zero for now (`RSX_MV_MIRROR=1` keeps them);
per-object vectors (step 3), written by the draws, do not need that depth.
The check view cannot measure the mirror: with zero vectors red and green
should match there but read 1.2x apart, so the HUD's mirror frame or bloom
tints it.

Not handled yet: a scene target with its own depth buffer (neither
multisampled nor window-sized; logged once), 1080p, 21:9, 2.11.

## 0.2.0 DLSS step 2 groundwork: how scene draws form positions (2026-11-18)

`RSX_SCENE_CONSTS=<file>` (runtime, off by default; `RSX_SCENE_CONSTS_AT`
scene frames to wait, default 300, `RSX_SCENE_CONSTS_FRAMES`, default 2)
writes one CSV row per depth-tested draw into the scene target with its
viewport and `c[0..7]`; `scripts/diag/scene_consts.py` reads it. Three
consecutive 01.04 High Speed Ring race frames at 720p (about 580 scene draws
and 48 distinct `c[0..3]` a frame):

- **One view-projection per viewport.** Reading `c[0..3]` as the rows of
  object-to-clip C and `c[4..6]` as the rows of object-to-world M, `C *
  inverse(M)` agrees to 1e-4 for 554-557 of 570-576 draws. Read as columns:
  292. So the other port's measurement holds on our build.
- **Two viewports draw into the scene:** the main one (1280x720) and the rear
  mirror (416,42 448x86), each with its own camera. Motion vectors must be
  made per viewport.
- **Exceptions:** 8-11 objects a frame have a singular `c[4..6]` (not world
  geometry: sky, screen-space work), and a few 6-vertex quads and two
  programs (`0xA6C8281` in the mirror, `0xA262581`, 6 draws/264 vertices)
  have another view-projection: candidates for billboards or a camera-attached
  object. They need the camera-only fallback or their own handling.
- **World space, not camera-relative:** the track's world matrix is the same
  every frame (identity); other cars' world matrices move about 0.5 units a
  frame along the straight. Every object of a frame has one in the frame
  before within 4 units, so matching by world matrix is workable; cars are
  about 33 units apart, far more than they move in a frame.

The scene-on check read only `RSX_SCENE_LOG` when it was set (short-circuit),
so the first two capture runs wrote nothing; fixed before this run.

## 0.2.0 DLSS step 1: the scene/HUD boundary (2026-11-18)

Plan: [plan-dlss.md](plan-dlss.md). `RSX_SCENE_LOG=1` (runtime,
`rsx_d3d12_backend.c`, `scene_frame_scan`, off by default) judges every
rendered frame: the first draw into a display buffer, with depth test and
blending off, that samples (among the units its fragment program reads) a
target drawn with depth testing earlier in the frame. `=2` adds the frame's
depth-tested targets and the boundary's units every 120 frames. Nothing
drawn changes.

Measured on 01.04 (0.1.11 release objects relinked with the change, High
Speed Ring Arcade race, `gt5boot.ps1 -Route race`):

| | 720p | 1080p |
| --- | --- | --- |
| Scene target | `0x1980000`, clip 1280x720, format `0x5148` (sampled as 2560x1440: 4 samples) | `0x1980000`, clip 1280x1080, format `0x3148` (sampled as 2560x1080: 2 samples across) |
| Scene zeta | `0x2880000` | `0x2420000` |
| Boundary | fp `0x581D681`, about 110 records before the frame ends (the HUD) | fp `0x581E641`, likewise |
| Boundary units | 0 the scene, 1-3 the bloom chain (512x256, 256x128, 128x64) | the same |

So GT5's boundary draw is its own resolve: it averages the scene's samples,
adds bloom and, at 1080p, widens 1280 to 1920. Every race frame is judged
`scene`; the grid preview too. Menus and the car list are `bypass` (first
display draw blended, or sampling no depth-tested target); a still 3D picture
behind a menu is `held`. Other depth-tested targets in a race frame: six
256x256 and one 256x128 (reflection/env passes) and the 512x128 mirror.
The first run judged a menu frame `held` from a unit its program never reads;
only units in `rsx_fp_texture_mask` count now. Not yet checked: 2.11,
cockpit view, replays, Photo Mode, 21:9.

## 0.1.12: the 2.11 picture freeze is a lost workload-flag kick (2026-11-18)

Issues #28, #36, #38, #39, #47 (and probably #46): 2.11's picture stops while
the game runs; thread `gFKsE` polls `0x00B95248` on the GPUSyncArray
`0x01913300` (workload 4's WWS job list: queue pointers +0x30, rows +0x40) for
jobs nobody runs. Reproduced locally: 0.1.11's 2.11 engine (relinked with
`cellSpurs.c` only), Arcade car list, Right every 3 s
(`gt5boot.ps1 -Route carlist -ExtraHold`, 2.11's `PAD_MILESTONE_FILES`): froze
about 8 minutes into the car list with the field signature (ready 0, both
queues holding nonzero jobs at their heads, progress = head). A 10-minute
race and 10 minutes on one car did not freeze.

The game's side (2.11): `0x00B9A3F0` appends an 8-byte job with
`ldarx`/`stdcx.`; `0x00B9513C` kicks with `cellSpursReadyCountStore`
(`0x00B99DC8` dependency counter, `0x00B98CE0`), and 2.11 also kicks through
the workload flag (`cellSpursGetWorkloadFlag`).

New event log (`SPURS_KEVLOG=<wid>`, now default 4 for GT5, `=-1` off; 256
events, printed in every stall dump with each queue's job entries around its
head): P pass start, L lane left (ready, spu, us), J join sent, j kick taken by
running lanes, n kick refused (pass ending), E pass end, S store, K kept. The
freeze's last events: `P 0 4` (a pass started by the flag), `j` x10, four
`L`, `n 0 4`, `E 0 0`, and nothing after. No store preceded the `n`: it was a
flag kick. The kernel's busy path cleared the flag word, then asked the
running pass to join; the pass was ending, the join refused, and the flag was
gone: the appended jobs were never run.

A second freeze of the unfixed build (control run, 160 s into the car list)
had another shape: a pass started by the flag, 23 `j` (kicks met while all
four lanes were inside, counted as taken), the four `L` after 2-5.6 ms of
work, `E 0 0`, jobs left at both heads. Lanes past their last look at the
list leave without the new jobs, so a kick absorbed by a running pass is no
safer than one refused. On hardware the kernel consumes the flag only when
it selects the workload, so a kick during a pass always gets another run.

Fix (runtime, `libs/spurs/cellSpurs.c`, fourth patch section,
`patches/incremental/v211-freeze-flag-kick.patch`;
`SPURS_FLAG_KICK_KEEP`): =2 (default) a flag kick met during a pass is marked
pending on the group (set before the join), sends back lanes that already
left as before, and at the pass's end sets the flag again (`K 1`), so the
next dispatch runs the workload once more; a refused join restores it at once
(`K 0`). The game only writes 0 to kick, so writing 0 back restores a kick,
never invents one. Leaving the flag set during the pass instead would send
every leaving lane straight back, and the pass would never end. =1 keeps it
only when refused (caught the first shape, not the second), =0 the old way.
Ready-count kicks need nothing: a join does not consume the count.
`spurs_group_join` now returns whether the pass took the kick.

First fix (=1) on the scrolling route: 0 freezes in 3 x 10 min; the second
shape shows that was not proof. Unfixed: 2 of 2 runs froze (8 min, 160 s).
Final fix (=2), same route and relink of 0.1.11's 2.11 objects: 0 freezes in
3 x 11.3 min (34 min). Car list parked on the Zonda R, 90 s windows,
alternating: old 32.0 / 32.2 FPS, fixed 30.3 / 32.8: no measurable cost.

## Release 0.1.11 published (2026-11-18)

Tag `v0.1.11` = `6d66309` (the RC's `320cb04` plus release notes, docs and
the VirusTotal allowlist; no engine source changed). Packaged by
`clean_build.py --ref v0.1.11` with the RC's profile and its 2.11 engine
build, `--vt-key-file` on: 0 functions lost counts, ZIP 128 files, SHA-256
`3c3718689df3eb8fa13f5cd7c239e2d961f04ef58eb72bb7d055f0b66579fb60`;
VirusTotal ZIP 0/62, `gt5.exe` 0/69, `gt5_211.exe` 0/69, `tourline5.exe`
Trapmine only (allowed). `--check` passes from the extracted ZIP. Published
as a full release; uploaded digest matches. Closed as fixed, milestone 0.1.X:
#13, #34, #41, #43, #44, #45 (#37 already closed). Open: #28/#36/#38/#47
(GPUSyncArray freeze), #42/#47 (noisy car texture), #40.

## 0.1.11 release candidate (2026-11-18)

Commit `320cb04`, built like 0.1.10 under `C:\pt5-release\0.1.11` (engine-only
01.04 and 2.11, `pgo.py gen`, High Speed Ring profile, profile-guided package):
0 functions lost counts, 771 without a record. ZIP 128 files, SHA-256
`6f08e4b8631b229c7cf31e9e5af3c6e228f918cdcdae27d2a5f64705272cb61d`. VirusTotal:
ZIP 0/65, `gt5.exe` 0/69 (the PGO layout fix holds in a clean build),
`gt5_211.exe` 0/69, `tourline5.exe` 1/71 (Trapmine `suspicious.low.ml.score`,
as in 0.1.10). `tourline5.exe --check` passes from the extracted ZIP. The
user tested the RC and reported it fine.

Packaged engines on the smoke storage, High Speed Ring frame test: 01.04 58.2
FPS, median 16.8 ms, p99 25.1 ms (0.1.10 packaged: 58.6); 2.11 43.4 FPS
(0.1.10: 42.4). Both: no invalid audio, 0 `RSX_CMD_CHECK` reports, no null
calls; lwmutex slots about 1024 live, 1765-1885 ever used. F2 pressed for
real (game window focused, `keybd_event`) during the 01.04 race: `[game-speed]`
2x, 3x, 1x. Not tested: a session long enough to have filled the old lwcond
table (the unit test reproduces that).

## Issue #47: the 2.11 GPUSyncArray freeze, with the report ring (2026-11-18)

Another player (2.11, no mod, Windows 10, 0.1.10) froze in the button
assignment settings: no present for 11 s, main in `sys_lwcond_wait`, thread
`gFKsE` (tid 30) polling `0x00B95248` on `0x01913300`: the same freeze as
#28, #36, #38. It is the first freeze dump with 0.1.10's report ring:

- **Not a missing report.** 61098 GET_REPORTs processed, every listed one
  `written=1`; FIFO get = put (`0x00012080`), user commands raised and
  delivered 7298/7298. The GPU side was idle and caught up.
- **Workload 4 ended its pass with commands left.** The poll `0x00B99444`
  takes buffer `idx`'s head (`+0x40 + 16*idx`), counts the queued 8-byte
  commands from there (list at `*(+0x30 + 4*idx)`, nonzero halfword at +2),
  and waits until the lowest lane progress (`+0x42..+0x4E`, FFFF unused)
  reaches head + count. Dump: buffer 0 head 7, lane progress 7, so commands
  were queued after 7; workload 4 `busy=0 remaining=0 ready=0`, lanes parked
  normally. Nothing will run them: a lost kick.
- **Suspect: a kick into a running pass.** `spurs_group_join` (2.11 only,
  `SPURS_LANE_JOIN`) sends back lanes that already left; if every lane is
  still inside the pass, the kick does nothing, and a lane past its last
  list check then ends the pass with the appended commands unread. Not
  verified: needs the queued commands and the ready count over time
  (reproduce, then trace kicks and pass ends for workload 4). `SPURS_LANE_JOIN=0`
  is the experiment to compare (15 -> 32-35 FPS car list came from it).

The same report shows the noisy car body texture of #42 (SLS AMG '10 in the
Arcade car list, no mod), so #42 is a 2.11 rendering bug, not the mod or the
slot-table bug. The 0.1.10 notes already have an unconfirmed noisy car
photo on 2.11; it needs a capture of the car's draw.

## Loader-request crashes and hangs: sync slot tables ran out (2026-11-18)

**Issues #41, #43, #44, #45 (and #34, #37) are one runtime bug.** All show a
loader worker (`ksF3`) finishing a task that lives on a thread stack whose
owner has already returned: #43 (01.04, no mod, abort while a bought car's
delivery cutscene played) calls vfunc 0x20 of a task at `0xD00E9450` whose
vtable reads 0 (`0x00BF77DC` <- `0x00BF819C`); #45 (2.11, menu stuck after a
B-Spec race) and #41 (2.11, stack overflow after buying a car) do the same in
2.11's `0x00A6F4B4`; #44 (2.11, B-Spec race never finished) has its workers
marking NULL tasks done (writes to NULL+0xAC/+0xF0/+0xB0 from `0x00A6FD50`,
`0x00A6BDF4`). #40 and #42 (blank HUD parts, garbage car texture) come from
the same player's long sessions but show no null calls: not attributed.

**Why the requester returns early.** 01.04's task wait `0x00BF3D44` is
`lock(task+8); if (task->state(+0xAC) != 3) wait(cond); unlock` (wrapper
`0x00C45350`, `sys_lwcond_wait` with no timeout): one wait, no loop, so it
relies on lv2 never waking it without a signal. The runtime's real lwcond
wait loops on its own `signaled` flag, but finds its waiter list in a
1024-slot table keyed by lwcond address that never freed a slot, and signals
claimed slots too. When the table was full, `lwc_slot` returned nullptr and
the wait returned 0 at once. Measured with `PS3_LWCOND_TRACE=1` on the 0.1.10
01.04 engine (boot, menu, High Speed Ring race): 65 addresses at 15 s, 279
after the menu load, 510 after the race load, 531 total, none new while
racing; half on thread stacks, half on the heap. A few menu/race loads fill
the table; the reports' sessions ran 25-70 minutes of B-Spec and dealerships.

The lwmutex table (65536 slots, each with a semaphore handle) also never
freed: over 2048 addresses in the same boot and race. A full table makes
every new lwmutex a no-op.

**Fix (runtime, third section of the patch,
`patches/incremental/issue43-sync-slot-free.patch`):**
- lwcond: a slot is claimed only by a waiter and freed when its last waiter
  leaves; a signal never claims one (`PS3_LWCOND_SLOT_FREE=0` old). Freed
  slots are tombstones; at a quarter of the table they are cleared by
  reinserting the live slots, and waiters look their slot up again after
  waking. A full table now logs `[lwc] slot table full`.
- lwmutex: `sys_lwmutex_destroy` frees the slot of an unlocked, unwaited
  mutex (futex state only) as a tombstone that a new address reuses with its
  semaphore; inserts recheck under the table lock (`PS3_LWM_SLOT_FREE=0`
  old). `[lwm] slots: N live, M of 65536 ever used` at half and 90%
  (`LWM_COUNT=1`: every 1024 live).

`scripts/test/sync_slots.py` builds the real handlers: with both switches 0
it reproduces both failures (after 1024 lwcond addresses a wait on a new one
returns 0 in 0 ms; after 65536 mutexes a new one lets a second thread in);
by default the wait times out after 313 ms and the mutex excludes.
`lwmutex_host_state.py` still passes; a fresh `setup_runtime.py` tree equals
the edited runtime. Relinked 0.1.10 01.04 engine with the fix, High Speed
Ring frame test: 58.4 FPS (unchanged); lwmutex slots ever used 1872, with
about 1024 live, against over 2048 and rising before.

## Antivirus: PGO layout tripped Bitdefender again (2026-11-18)

Every PGO 01.04 `gt5.exe` since 0.1.4 was `Gen:Variant.Lazy.746136`
(Bitdefender and six OEM engines); non-PGO engines were clean. Bisected with
int3-filled copies to the first 16 KB of `.text`, which lld's call-graph sort
filled with hot functions while the cold `main()` moved away. Fixed by linking
without the sort and compiling `main.cpp` unprofiled: 0/69, HSR frame test
unchanged (58.2 vs 58.4 FPS back to back). Details, rollbacks and the new
pre-publish scan (`scripts/release/vt.py`, `clean_build.py --vt-key-file`):
[release-av.md](release-av.md).

The v0.1.10 release ZIP was replaced the same day (tag unchanged): the
0.1.10 objects relinked with both changes (the frame-tested exe), packaged by
0.1.10's own `package_player.py` with the original arguments. Only `gt5.exe`
and its hash in `release.ini`/`pt5-release.ini` differ. New ZIP SHA-256
`18e297adfeb91bdd022151a12860f45a5db6311c82e672bf78a58b38fdae04ec`: VirusTotal
0/64, `gt5.exe` 0/69; `tourline5.exe` keeps one Trapmine
`suspicious.low.ml.score` (unchanged file, as in the original ZIP).
`tourline5.exe --check` passes from the extracted package.

## 0.1.11 work (2026-11-18): game speed, installed-data pass, loader-request bug

**Game speed (#13).** `g_gt5p_game_speed` (1-3, `gt5p_present.cpp`) divides
the vblank period each tick; F2 in the game window cycles it
(`gt5p_settings_ui.cpp`, `GT5P_GAME_SPEED=0` key off,
`GT5P_GAME_SPEED_AT=<milestone>+<ms>:<n>` for scripted runs) and a top-right
badge shows 2x/3x (`gt5p_shaderbusy.cpp`). Measured on the dev 2.11 engine,
High Speed Ring route, switched at RaceStart+15 s: the HUD Total Time ran
8.517 s per 5.10 s of real time (1.67x) at 2x, with the game at about 42 FPS.
Menus speed up too: a 119.88 Hz boot sent the timed presses to GT Life.

**#34 is #37's loader-request bug.** #34's abort: worker `ksF3` (tid 9) in
`0x00A6F4B4` (task notify, vfunc 0x20) on a task at `0xD01061A0`, a
thread-stack address whose vtable reads 0: bctr to NULL, then the stuck-call
abort. #37 hung in `0x00A6BDF4` on the same kind of request. The worker's
sequence for a finished task: `0x00A6FC0C` (state +0xAC = 0 under the manager
and task locks), `0x00A6F4B4` (lock, vfunc 0x20, unlock), `0x00A6BDF4`
(lock, busy +0xF0 = 0, unlock), then vfunc 0x24. The requester has already
returned and reused its frame in both. Workers run at PS3 priority 2624 and
requesters at 256-896 (#28's boot log), so a priority argument does not
explain it; the game calls lwcond signal/signal_all (wrappers `0x00AB9FF8`,
`0x00AB9F98`, `0x00ABA340`), not signal_to. Why the requester wakes before
vfunc 0x24 is open; a trace of the requester's wait (`PS3_LWCOND_TRACE=1`
around a loader burst) is the next step.

**2.11 GPUSyncArray freeze (#28, #36, #38).** The poll `0x00B95248` ->
`0x00B99444` waits until every lane's progress halfword (+0x42..+0x4E)
reaches the other buffer's head (+0x40) plus its queued 8-byte commands;
`0x00B96268` then closes the current buffer and kicks workload 4
(`0x00B9513C`: dependency counter `0x00B99DC8`, then `0x00B98CE0`). In #38 the
lanes last read report slot `0x40101200` and parked with the workload idle,
so a report wait that needs a kick nobody sends is the leading hypothesis.
The 0.1.10 report ring in a freeze dump should confirm it.

## Release 0.1.10 published (2026-11-17)

Tag `v0.1.10` = `7b98f0c`. Built like 0.1.9: clean engine-only 01.04 and
2.11 builds, `pgo.py gen` in the 01.04 tree, a High Speed Ring profile from
it, then the profile-guided dual-engine package (0 functions lost counts,
767 without a record). ZIP 128 files, SHA-256
`56d614d3ed537aa3f705a1fb24732cb2e7aeb81d3c5125368194e7bca35062ce`.

Play-tested on the isolated smoke storage. Plain release engines: 01.04
High Speed Ring 56.6 FPS, 2.11 the same race at 42.4 FPS, both with 0
`RSX_CMD_CHECK` reports and no silent audio; stderr 311 KB and 388 KB (the
log caps hold). Packaged 01.04 engine: 58.6 FPS, median 16.8 ms, p99
23.4 ms, 3 underruns. Launcher from the package on that storage: first
start 39.7 s (disc check 12.9 s reading 18.44 GiB, verified; installed-data
pass 25.6 s converting nothing), next start 0.9 s.

That installed-data pass is the likely cause of the "nothing for a minute
after an update" report: it reruns whenever the installed files' signature
changes (here because test runs outside the launcher wrote to them), 0.1.8
introduced it and 0.1.9 migrated its signature by opening every file once
(67 s cold). 0.1.10's status window now covers it; making the pass skip
unchanged files is the next improvement. #28 (dealership colour select)
is the same 2.11 GPUSyncArray report wait as #36 and #38. Problem reports
copy the top-level setup.ini even when 2.11 was running (fix pending).

## 0.1.10 (2026-11-17): issues #37 and #36, freezes on 2.11

Both reports come from one player on 2.11, v0.1.9, 4K, Master Mod overlay
(seen in #36's log). Evidence is private under `scratch/issue36` and
`scratch/issue37`. Not yet built into a game executable or checked in play.

**#37, logo never leaves while loading the main menu: fixed in the runtime.**
The logo keeps presenting; a loader worker (`ksF3`, tid 9) sat in
`sys_lwmutex_lock(0xD0316B58)` with identical registers from the first hitch
sample (1306 s) to the export (1913 s). That lwmutex is at +8 of a loader
request on thread 42's stack (`D0313000+4000`), below thread 42's current
stack pointer: the requester had already returned. The worker was finishing
the request: `0x00A6FCA4` marks it done (`0x00A6FC0C` sets state +0xAC = 0),
notifies under the request's lock (`0x00A6F4B4`), then locks it again to
clear the busy byte +0xF0 (`0x00A6BDF4`, where it hung). No thread held the
lock. The runtime's lock state lives in a host slot, but unlock took the
recursion count from the guest word: with the dead frame reused, a count
above 1 is only counted down, so the slot was never released. lv2 keeps no
state outside those words, so there a stale lock fails or passes.
Owner and count now live in the slot (`PS3_LWM_HOST_STATE=0` old); the guest
words are written as copies. Reproduced and passed by
`scripts/test/lwmutex_host_state.py` (real handlers; the old mode times out
on the second lock). Which value the dead frame held is inferred, not read:
the dump has no guest memory there.

**#37, 14.8 GB of stderr in 32 minutes: fixed.** The policy-module DMA
trace (`runtime/spu/spu_dma.h`, upstream code) counted every transfer in a
signed int. After 2^31 transfers it wrapped negative, `< 96` held again, and
every SPU transfer printed from then on. The counter now stops at its cap.
The same `n++ < N` cap is used about 340 times; in the files the GT5 build
compiles it is now `(n < N && ++n)`, and caps that also print every Nth time
compare unsigned. `sys_event.c` keeps the old form: its patch block cannot
be regenerated, and its caps are env-gated or far from 2^31.

**#36, garage reward screen freeze: diagnosed further, not fixed.** The frame
thread polls GPUSyncArray `0x01913300` (`0x00B95248`), the FIFO is drained,
and workload 4's lane 0 last moved 16 bytes at `0x40101010`: MAIN report
slot 0x101, the report family of the logo stall
(docs/gt5-v211-menu-stall.md). Nothing shows whether that GET_REPORT was
never processed or its completion word was set pending again afterwards.
The stall dump and debug export now list the last 32 GET_REPORTs with each
completion word as it is now (`GCM_REPORT_RING=0` off; covered by
`scripts/test/gcm_report_memory.py`). The next report of this freeze should
decide between the two. The noisy car photo on the same screen is unchanged:
the earlier reading (a resized target filled from tiled memory without its
pitch) was not confirmed and needs a capture of the photo's draw.

Runtime patch: the 99 original file sections are unchanged; this work is a
second section appended at the end, also in
`patches/incremental/issue37-lwmutex-host-state-log-caps-report-ring.patch`.
A fresh `setup_runtime.py` gives a tree identical to the edited runtime, and
all 159 runtime sources of the build pass a syntax-only compile.

## Release 0.1.9 published (2026-11-16)

Tag `v0.1.9` = `f5732a8`. The 2.11 engine and an instrumented 01.04 engine
were built from that commit, a fresh High Speed Ring profile was taken from
the instrumented engine, and 01.04 was rebuilt with it. The profile check
lost 0 function counts; 701 compiled functions had no record. 2.11 is not
profile-guided. ZIP 127 files, SHA-256
`d2c3be199d9009131b7b4c5253fc861966e95adcdc1584c792eee49bd9979475`.

Packaged smoke used the engines inside the ZIP and isolated storage.
01.04 High Speed Ring: 58.7 FPS, median 16.8 ms, p99 23.9 ms; audio 2
underruns and 0% silent at the end; `RSX_CMD_CHECK=1` 0 reports over
853,574 copies. 2.11 reached the same race. A cold shader cache averaged
36.5 FPS (max interval 456 ms). The warm rerun averaged 46.1 FPS, median
19.3 ms, p99 40.0 ms, with 478 audio underruns and 35% silent blocks: the
same 2.11 stutter as 0.1.8. `RSX_CMD_CHECK=1` 0 reports over 550,137 copies.

## 0.1.9 (2026-11-16): black headlamp covers

The user's 0.1.8 report and RenderDoc frame reproduce both black headlamp
covers on the Ferrari California '08 in the dealership, on 01.04 at
2560x1080, DXC, 8x MSAA. The glass draw reads the scene through texture unit
10 while writing that same scene. Its bound single-sample texture is black
at the draw; the scene is still in its multisample twin. Pixel history shows
the right lamp's inner material at 0.319 grey, then its cover replaces it
with 0.022. This is a material input fault, not absent bulb geometry.

Two runtime changes are needed:

- Exact render-target aliases on upper texture units now use the existing
  self-read snapshot path. `tex_self` is 16 bits. Snapshotting resolves
  MSAA first; each subsequent draw marks the multisample twin dirty again.
  Only texture units referenced by the fragment program trigger a snapshot:
  stale bindings otherwise caused hundreds of unnecessary copies/resolves.
  `RT_NO_SELFCOPY=1` retains the old copy behaviour.
- Decode `NV4097_SET_SHADER_WINDOW` (0x1D88). GT5 requests `0x1438` in this
  scene: height 1080, bottom origin, half-pixel centres. The port previously
  supplied D3D's top-origin position. The glass multiplies Y by -1/1080 and
  uses repeat addressing in V (`t10_address=0x60710103`); it needs the guest
  position 1080-Y. Supplying the scene copy alone therefore exposed wrong
  rows, seen as white covers or stretched background colours. Compiled and
  interpreted fragments now apply the programmed origin and pixel centre
  after host-to-guest resolution scaling. `RSX_SHADER_WINDOW=0` retains the
  old coordinates. `RSX_SHADER_WINDOW_LOG=1` logs the window register and
  unit 10 address state on scene aliases, once per program (up to 32).

The 17-bit window register occupies the unused high bits of expansion mask
0 in the existing fragment constant slot. The four expansion bits retain
their meaning; the packed 21-bit integer is exactly representable as a
float. No game address or per-car shader override is involved. The WPOS
semantics were checked against RPCS3's
[fragment context calculation](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/RSX/Core/RSXDrawCommands.cpp)
and [shader-window decoder](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/RSX/rsx_decode.h).

Validation: a private 01.04 test engine relinks the 0.1.8 objects with the
changed renderer, command decoder and `cellGcmSys` (the latter owns the
expanded state structure). It uses a copied install/save. The user confirmed
the California bulbs are fixed and then confirmed headlights, windows and
paint on another affected car. The final dealership run sustains the menu's
30 FPS; this was not a controlled performance comparison. The final run's
command checker reports zero violations. Two pipeline creation failures for
another program (`0x06274A01`, `vs_idx=-1`, cull 1/5) appear later in the run;
their cause and baseline behaviour have not been established. No shader
compile error was logged. This check does not establish release-wide
renderer acceptance. The installed release and
original save were not replaced. 2.11 has not had this change checked live.

`scripts/test/rt_self_read.py` runs extracted production binding code for
all 16 units, primary/MRT aliases, mask passes, allocation failure and dirty
state after a resolve, with the rollback too. `shader_window.py` checks the
production command decoder and executes the compiled/interpreted coordinate
code on WARP: both origins, both pixel centres, three heights, and expansion
bits preserved. Both pass, as does `scissored_clear.py`. The complete pinned
runtime patch applies cleanly and reproduces the changed runtime sources.

## 0.1.9 (2026-11-16): issue #23 crash after guest return

The 0.1.8 report `crash-20261116-000603.zip` passes the #12/#15 queue teardown:
`MEfYS` and `gFKsE` both exit and main joins the remaining guest workers.
The guest then returns, before any menu/movie milestone. Native thread
`present` faults reading host `0x20C03002000` with VM base `0x20C00000000`:
guest `0x03002000`, the GCM control word. Relinking the release's original
objects with `/MAP` names RVAs `3660BB6` (FIFO walker), `3660501` (present's
walk lambda), `365F0CD` (present thread). Instruction windows at all three
addresses match the original release binary. The old main path called
`vm_shutdown()` while the presentation loop and other host workers remained
live. The report's guest-PC chain does not name the native faulting code.

**Fix:** after guest return, use the same process-exit path as closing the
window: flush logs, finish the debug-log forwarding, then `ExitProcess`.
Guest VM remains mapped until the OS terminates the process and its threads.
Stopping/joining only the present thread would not cover vblank, UI, audio,
SPURS and diagnostic readers, so no partial shutdown sequence was added.
Pre-worker ELF/entry validation failures can still release VM explicitly.
`[guest-exit]` records the final guest registers. Runtime `ppu_hle.cpp` also
logs the caller and raw r3-r10 for `sys_prx_exitspawn_with_level` (A2C7BA64),
without dereferencing guest pointers or changing the existing no-op handler.

Validation: changed main and runtime HLE translation units compile using the
configured 2.11 build commands, with output objects isolated in `scratch/`.
The complete compatibility patch applies to pinned 5244db9 in a temporary
index and reproduces the updated HLE source; unrelated patch sections retain
their raw bytes. No full engine link, test execution or game run was performed
under the user's test hold. Early guest-return, ordinary window close, debug
export enabled/disabled and both engine targets still need live checks.
This prevents the secondary native memory fault; the initiating black-screen
startup exit remains unexplained. It is separate from Windows 10 cube-upload
Close failures and does not invalidate the 0.1.8 event-queue wakeup fix.

## 0.1.9 (2026-11-16): slow starts from the launcher

**Symptom (user).** Started from RecompLauncher, the game sometimes shows
nothing for about 20 s before its window appears.

**Measured** (the user's storage, NVMe, read-only):

- `link_installed_data` runs before every start. Its `volmap::signature`
  opened every installed `PDIPFS` file to tell records apart: 16,666 files
  (12,414 records) took **66.8 s** on the first walk and 1.3 s right after
  (Python walk doing the same opens). Cold opens of many small files are what
  was slow (most likely Windows Defender scanning each open; not separated
  from file-system caching).
- `--check` (one engine and one executable hashed) takes 1.0 s. A start
  hashes the selected engine about four times, the other engine twice and
  executables three times: about 1.4 GB of SHA-256, roughly 3-4 s.

**Change** (launcher).

- The signature now comes from the directory listing only (all files,
  their bytes, newest write time; `v2:` prefix). A listing walk of the same
  data takes 0.05 s. A stored old-format signature is compared the old way
  once, then replaced, so data written under an old launcher is still
  converted. `PT5_VOLMAP_SIG=1` keeps the old walk.
- `hash()` remembers each file's SHA-256 for the launcher run, keyed by path,
  size and write time (`PT5_HASH_MEMO=0` off).

**Tests.** `player_setup.py` passes, with a new section: the listing-only
signature is written, an old one is replaced once without a new pass, and a
file the game adds changes it. Not measured: a whole start from RecompLauncher
on the user's machine after the change, and how long Windows takes to scan the
engine itself the first time it starts (outside the launcher's control).

## 0.1.9 (2026-11-16): mods in the launcher and F1

Players install, remove and pick data mods without touching their install
(design and interfaces: setup-v211.md, "Mods"; code `launcher/mods.h`, the
F1 GAME page's Mod row and Mods button, `pt5_restart::mods_manage` and
`mod_select`).

- **Synthetic (player_setup.py, new section, passes with the rest):**
  - install keeps only `PDIPFS` trees (an add-on folder too, no readme, no
    `PDIPFS_ORIGINAL`) and leaves the installed data unchanged;
  - refused, leaving nothing behind: a mod whose `PDIPFS_ORIGINAL` differs,
    a ZIP with no `PDIPFS`, a ZIP with a `../` entry (nothing written
    outside), and a second install of the same ZIP;
  - turning a mod on from Off copies the save, and switching between mods
    copies nothing;
  - the fixture engine sees the choices, the index and the overlay (the
    add-on first); its exit code for choice 2 is kept for the next start;
  - `PT5_MODS=0` gives no overlay and no choices, and a developer's
    `PS3_FS_OVERLAY` wins;
  - 01.04 sees only Off;
  - `--remove-mod` deletes the mod and selects Off.
- **Real, with the user's Master Mod 2.0.0a ZIP** and a throwaway launcher
  storage whose 2.11 data was the worktree's test install:
  - `--install-mod` took 2 s. The base check passed (the install's `K/4D` and
    `9/EZ/E6` match), the 697 `PDIPFS` files are identical to the ZIP's, the
    Debug Cam add-on went to `addons/Debug_Cam_Addon`, and the save was
    copied.
  - The launcher started the engine with the overlay, and the game read
    `K/4D` from it.
  - F1 > Game showed Mod "Master Mod 2.0.0" and a Mods button. Choosing
    "Master Mod + Debug Cam", then Restart, saved the choice, and the
    restarted engine read the add-on layer before the mod's.
  - With both layers the game reached its modded menu (the add-on's own
    `K/4D` and `9/UO/9D`, the rest from the mod).
  - The mod manager shows the installed mods and the active choice.
- Add-on labels drop the mod's version when the pair would not fit the value
  box ("Master Mod + Debug Cam"); longer values end in an ellipsis.

The test storage was removed (its junction to the test install as a link
only) and the test save restored.

## 0.1.9 (2026-11-16): the settings-page features on 2.11

Phase 38's four GT5 features had no 2.11 values. Each was measured on the
2.11 engine (720p, test save) and is now in `config/targets.json`.

- **F1 race pause: `menu_listbox_vtable` = `0x016F4198`.** GT5 ships Itanium
  RTTI: 01.04's vtable `0x01870B78` is preceded by offset 0 and a typeinfo
  whose name is `8mListBox`. In 2.11 that string is at `0x0146BD18`, its
  typeinfo at `0x016F4418`, and two vtables point at it: `0x016F4198`
  (offset 0, the primary) and `0x016F4400` (offset -0x2C), the same pair as
  01.04. `menu_listbox_range` stays 0x40000000-0x50000000. Live: F1 15 s into
  an HSR race logged "race menus: 0 shown, 1 hidden" and "Start pressed to
  pause it"; after F1 closed the pause bar was up and the timer stopped.
- **Options: `9/JW/EG`**, first read 11.2 s after the menu when Options
  opens (`PAD_FILE_LOG=1`); not read in a full Arcade race route. With it the
  "PC settings" tag shows on Options (role `Options:options`).
- **`top_menu_word` = `0x017E3C88=16`.** Snapshots at the top menu and in
  Options first gave `0x017E0D1C` (2 at the top menu, 1 in Options, as
  01.04's word), but `GT5P_WATCH` showed it back at 2 from the race grid
  on, so the page took a race for the top menu and F1 pressed nothing.
  Snapshots at the top menu (two boots) against Options, the Arcade menu and
  a race left one small-value word: `0x017E3C88`, which counts 2, 3, 4 ...
  0x16 as the top menu loads and is 0 in Options and races (it reached 8, not
  0x16, around the car list). Leaving Options (Circle, then OK on "Exit the
  Options menu?") brought it back to 0x16 and the tag went away.
- **Skip opening movie: `movie_screen` = `OpeningMovie`** (2.11 plays the
  same file). With no presses, `PAD_SKIP_MOVIE=OpeningMovie` reached
  `MusicDecode` 3.3 s after the movie started; without it, no menu within
  50 s.
- **Button prompts:** nothing to change. With `GT5P_GLYPHS=xbox` the car
  list shows A/Y/B, and the keyboard art (Z) shows in Options.

The rebuilt engine was checked on its built-in values (no overrides): F1 in
the race paused it. Snapshots were deleted after use.

## 0.1.9 (2026-11-16): GT5 Master Mod 2.0.0a runs on 2.11

The user's archive is `GT5_2.11_Master_Mod_2.0.0_(US-BCUS98114).zip`
(408,640,237 bytes, kept outside the repo). Inspected before any run:

- **Data only.** 704 files: `PDIPFS/` (697: `K/4D`, the 160-byte volume
  header, plus 696 under `PDIPFS/9`), `Debug_Cam_Addon/PDIPFS/` (3, optional),
  `PDIPFS_ORIGINAL/` (the unmodded `K/4D` and `9/EZ/E6`, for uninstalling),
  `readme_instructions_misc.txt` and `log.txt`. No EBOOT, SPRX or patch.
- **How it changes the game.** Its packing log: the original TOC (entry
  59283, `9/EZ/E6`) is extended with 695 files (new cars, tracks, scripts) and
  saved as a new TOC (entry 60001, `9/57/QB`); the new `K/4D` points at it.
- **Base check.** The 2.11 test install's `K/4D` and `9/EZ/E6` are
  byte-identical to the archive's `PDIPFS_ORIGINAL` copies. Of the mod's 697
  `PDIPFS` files only `K/4D` exists in the install; the rest are new names.

**Runtime overlay (`PS3_FS_OVERLAY`, off unless set).** `cellFs.c`: a
read-only open or a stat of `/dev_hdd0/game/<id>/USRDIR/<rest>` uses
`<dir>/<rest>` when that file exists; `;` separates several directories, the
first wins (so `Debug_Cam_Addon` can be listed before the mod). Writes,
creates and truncates still go to the install. Logs `[fs-overlay]` (the
layers, the first 16 reads, then powers of two). The install and volume-range
records are untouched; unset, the game is unmodded.

**In game** (2.11 engine, 720p, the mod's `PDIPFS` extracted to
`scratch/mods/mm200`):

- The game reads `K/4D` and `9/57/QB` from the overlay, then mod files
  throughout (128+ reads by the menu).
- Main menu: the mod's banner ("GT5 Master Mod by Nenkai and ddm - 2.0.0 ...
  Press SELECT for the debug menu") and its news list.
- Select opens the debug menu (Remove Save Data, Display Language, Debug
  Game Text, DLC, Patch 2.11, Patch 2.10, ...). The frame rate stays at 60.
- Arcade: `gt5boot.ps1 -Route race` reached a race. The mod's track list
  is ordered differently, so the route's Rights picked Kart Space, not High
  Speed Ring. The race ran with the HUD and timer advancing.
- Screen markers: `Arcade`, `CarList`, `RaceLoad` and `RaceGrid` never
  fired, because the mod replaces those screen files with new
  `PDIPFS` names. `TrackList`, `Transmission`, `RaceAssets` and `RaceStart`
  did fire. Race scope and the route timings need markers measured with the
  mod (`PAD_FILE_LOG=2`) before the race pack and F1 race pause can be relied
  on with it.
- The run rewrote the test install's `BCUS98114-BKUP` as every 2.11 boot
  does; it was restored from a copy. `BCUS98114-GAME` was unchanged.

Not done: launcher/F1 support (an import of the ZIP into
`<storage>\mods\<name>`, an on/off setting that sets `PS3_FS_OVERLAY`), LAN
mode, a full GT Mode check, and the new cars and PS2 tracks in a race.

## 0.1.9 (2026-11-16): 21:9 and resolutions on 2.11

2.11 had no aspect constants, so `video.aspect = "21:9"` did nothing there.

- **Finding them.** 2.11 has seventeen 16/9 floats, all in the read-only
  part of the text segment, and one TOC (`0x017727C8`); no `d(r2)` load
  reaches any of them (Phase 41's recipe finds nothing). Its code builds the
  address with `lis` and loads `lfs lo(rX)` (lifted as
  `gpr[r] = (uint32_t)0x149 << 16` then `vm_read32(gpr[r] + lo)`). Searching
  the 2.11 lift for that pair gave each constant's readers. Instruction
  windows of the 01.04 readers do not match 2.11 at all (compiled differently).
  - `aspect_16_9_float` = **`0x0148EF40`**: its reader `func_0085BE08` loads
    16/9, 1.0 and 4/3 from `0x0148EF40/44/48` and calls two setters, as
    01.04's `func_009AC638` does. The neighbouring data matches 01.04's table.
  - `ui_aspect_16_9_float` = **`0x014941CC` and `0x014941D0`** (4/3 just
    before, as in 01.04): two copies, read twice by `func_008B3350` and once
    by `func_008B37D8`, 01.04's three reads in two functions.
  - `scene_camera_aspect_16_9_float` = **`0x014196C8` and `0x014196F4`**: one
    read each in `func_001E8C10`/`func_001EACD4`, 01.04's two sites in
    `func_001F2FAC`.
  `main.cpp` now takes a comma-separated list for each key.
- **Checked live** (worktree build, `input/v211/root`, disc game dir):
  1080p 21:9 car list (centred UI, backdrop to the edges, Zonda R not
  stretched), High Speed Ring race at 1080p, 1440p and 4K 21:9 (wider view,
  HUD centred 16:9) and 1440p 16:9; GT Life's first popup at 21:9 on a fresh
  save, whole (the `ui_mask_sites` fix below). At 1440p a dark lower screen
  at 0:05 looked like a fault; it is the start straight's grandstand shadow,
  and the 0.1.8 release 2.11 engine shows the same. At 0:15 all runs draw
  the road to the bottom. 01.04 at 1440p was rerun for comparison: fine.
- The fresh-save run rewrote the 2.11 test root's `BCUS98114-BKUP`; it was
  copied back from the restored `BCUS98114-GAME`.
- Not checked on 2.11: the opening movie at 21:9, dealers, photo mode,
  replays, pause menus, anamorphic mode.

## 0.1.9 (2026-11-16): 21:9 popup text cut off

User report: entering GT Mode's Dealerships for the first time at 2560x1080,
the "Information" popup's text stops mid-line at about x=1380.

- **Reproduction.** The popup shows once per save. A fresh save (the save
  folder moved aside) shows GT Life's "This is your My Home" popup on the
  first Cross into GT Life (`$GT5BootHold,@MusicDecode+7000-7200:CROSS`),
  cut off the same way with the 0.1.8 engine at `GT5P_ULTRAWIDE=1`.
- **Not the scissor.** An `RSX_CAP` frame has the popup's scissors
  (`628,263,664x554`, text `637,313,645x382`) exactly on the drawn box once
  scaled by 4/3. The text draws (fp `0x0581FD41`, VS slot 3) multiply alpha
  by `saturate(tc2) * saturate(tc3)` ramps; tc2 is
  `(ndc.xxyy - c[133]) * c[134]` in screen space (tc3 the same in layout
  space, c[128]/c[129]; the label mask is c[131]).
- **The code.** `func_00A5D384` (second entry `0x00A5D394`) builds them
  from the box rectangle: x edges `x / (W/2) - 1` (stored at +0x190/+0x194,
  c[133]) and the label mask origin (+0x170, c[131]), with W, H from
  `[r30+8]`/`[r30+0xC]` halved into fpr[31]/fpr[29] and 1.0 in fpr[30].
  That is Prologue's `func_00768340` bug: with the UI laid out 16:9 and
  centred in a 2560-wide screen, the offset is 0.75, not 1, so the clip edge
  sat 320 px left of the box's right edge. Found with
  a shape search (two `rect/(W/2)` quotients minus one shared register, and a
  `one - y/(H/2)`); the earlier offset-based searches missed it.
  2.11 has the same function at `0x008F53B8`, same registers.
- **Fix.** `ui_mask_patch.py` takes `ui_mask_sites` (function, x registers,
  one/w/h registers) and now preserves CRLF lifts byte for byte; patch, check
  and restore round-trip exactly on 01.04, 2.11 and Prologue lifts (Prologue
  output unchanged). A 0.1.8 engine relinked with the two patched chunks
  shows the whole message at 21:9.
  `GT5P_UI_MASK_FIX=0` restores the cut.

## Release 0.1.8 published (2026-11-16)

Tag `v0.1.8` = `1258f29`. Both engines built at once for the first time
(`clean_build.py --wait-211 90`; 2.11 with `--jobs 2`, 01.04 with 4): 21
minutes from clone to ZIP, against 26 for 0.1.7 built one after the other.
Free memory (excluding the file cache) hovered at 0.2-1 GB for about 10
minutes, lowest 0.05 GB: workable on this 16 GB machine, not much headroom.
The 0.1.6 profile was reused (`--profile-max-stale 5000`): 20 functions lost
counts, all in changed code (`sys_event.c` 12, `sys_timer.c` 1, audio image
`j9804ABA8` 5, the D3D12 backend 2); 625 had no record. The lift was
byte-identical to 0.1.7's. ZIP 126 files, SHA-256 `6f19d96e...c5da`.

Packaged smoke: 01.04 High Speed Ring 58.4 FPS, p99 23.7 ms; audio chain
2,250 jobs/s at 0.37-0.39 ms (83-87% busy), 6 underruns; `RSX_CMD_CHECK=1`
0 reports over about 757,000 copies. 2.11 (private root
`input/v211/root`, `scratch/release016-live/run-route-exe.ps1`): race at
60 FPS, 1:40 in; audio 1,383 jobs/s at 0.71 ms, 98% busy, ~650 underruns,
as before (it keeps the extended-range check). A 2.11 run with
`GT5P_ROOT` set to the worktree has no 2.11 game data and faults on the
present thread within 15 s; that is the wrong root, not a release defect.
The ZIP's own CHANGELOG still says "unreleased" (notes were finished after
the build); the GitHub release has the final notes.

## 0.1.8 preparation (2026-11-16): Windows 10 Close failure, 01.04 race audio

**Windows 10 Close failure (#16, #18, #19).** All three reports are Windows
10 build 19045; every working machine is Windows 11, including a local
debug-layer run at the reporter's settings. Close's `E_INVALIDARG` therefore
pointed at a command Windows 11's runtime accepts and Windows 10's rejects.
The new `RSX_CMD_CHECK=1` (renderer-errors.md) found one, in the first race
frame: a 1x1 RGBA8 cube's faces 1/3/5 copied from 256-byte offsets. Fixed by
512-aligned face slots (`RSX_TEX_CUBE_ALIGN=0` old; it brings the reports
back). Clean over a race and the car list; not run on Windows 10.

Method: a test engine is the 0.1.7 release build's objects relinked with
changed objects compiled by the release build's own commands
(`ninja -t commands <obj>`; the link's response file is deleted after the
build, so rebuild it from `build.ninja`'s inputs and `LINK_LIBRARIES`).
`/MAP` on such a relink also names crash addresses in a shipped engine.

**01.04 race audio stutter (0.1.6 regression).** Heard in these test runs.
0.1.5: 6 underruns, 0% silent; 0.1.7: ~360 and ~30%. The audio job chain
went from 0.38 to 0.67 ms a job (98% busy). Lifted audio code is identical;
the cause is the 2.11 extended-range check in `gt5p_spu_audio_math.h`,
compiled into 01.04's audio images too. Now built only for targets with
`audio_extended_range` (2.11): 11 underruns, 0% silent, 0.36 ms a job.
Details in audio.md.

The patch's backend block was updated by splicing the edits into its
existing hunks (three new hunks where the edits touch unmodified base code);
it reverse-applies to the private runtime, and forward-applied to a clean
5244db9 export it reproduces all 98 files (CR-stripped compare).

## 0.1.8 preparation (2026-11-16): issue #12 queue teardown

Branch `release/v0.1.8`, based on the recorded 0.1.7 release. Issue #12's
0.1.5 report shows guest shutdown: main joins thread 27 (`gFKsE`), which
joins thread 28 (`MEfYS`); the latter is blocked indefinitely receiving on
event queue 8. The matching **v104** guest destructor `009AC8AC` clears the
worker's run byte, force-destroys its queue, then joins it. The worker
`009ADECC` checks that byte only between receives. The runtime's old destroy
deleted the lock without waking the condition variable. This is a strong
explanation for the terminal hang; the reason setup entered shutdown remains
unknown. There was no recorded D3D12 failure, active SPURS workload or FIFO
backlog. This is separate from issue #16.

Runtime `sys_event.c` now honors normal/force destruction: normal returns
`CELL_EBUSY` for blocked receivers, force wakes all receivers with
`CELL_ECANCELED`, and invalid modes return `CELL_EINVAL`. Queue operations
retain their slot through completion; destruction and slot reuse wait for
the last user before disposing of synchronization primitives. Port connections
are severed during destruction. Timer delivery (`sys_timer.c`) uses the same
protected push API. Table-lock initialization is now thread-safe. No guest
addresses or title-specific wakeups were added to the runtime.

Validation so far: production queue/timer sources and synthetic worker harness
**compile/link only** (`python scripts/test/event_queue_destroy.py --build-only`).
No test executable or game was run, preserving the user's test hold while
they reproduce #16. The harness covers multiple infinite/timed receivers,
normal/force modes, retained dead slots, delivery after recreation and repeated
destroy/recreate. Its execution and a full engine build/live check are still
owed; this does not establish that issue #12 is resolved end to end.
Only the three affected file sections in the saved compatibility patch were
refreshed, preserving all other bytes. The complete patch applies to the
pinned 5244db9 tree in a temporary Git index, and its three resulting files
match the working runtime. Existing CRLF whitespace warnings in unrelated
patch sections and the existing nested-comment warning in `sys_event.c`
remain. CMake version is 0.1.8; no release package has been built or published.
`setup_runtime.py --check` still fails on this machine's existing runtime:
unrelated files differ from the branch patch and `volmap.c/.h` are absent.
Those mismatches also occur with the saved pre-fix patch; they were not
overwritten. Use the clean release-build runtime for full engine validation.

## Release 0.1.7 published (2026-11-16): F1 DEBUG page crash

Two crash reports (the user's, and issue #17) had the same chain: access
violation reading host 0x0 after L1 in the F1 settings page. The reports' guest
chain is stale; relinking the shipped 0.1.6 engine with `/MAP` (objects from
`C:/pt5-release/0.1.6/final/src/build`, response file rebuilt from
`build.ninja`, since ninja deletes it) put the host frames in
`gt5p_settings_ui.cpp`: `rows()` <- `paint` <- `render_overlay` <- `ui_thread`.
`rows()` (and `set_value`, `paint`) compared `Item::env` with
`GT5P_GAME_VERSION` by `strcmp`, and "Debug export" has no variable. Pages wrap,
so L1 on the first page shows DEBUG. Reproduced on the 0.1.6 engine (one Page
Up posted to the page: 0xC0000005); fixed with a null-safe `env_is()` (6291e6a).

Release: tag `v0.1.7` (2d6439c), clean builds as for 0.1.6, reusing the 0.1.6
profile: the lift was identical to 0.1.6's (`--compare-generated`), 0 functions
lost counts, 596 had no record. ZIP 126 files, SHA-256 `cbcd9e89...0b20`. Both
packaged engines survived Page Up twice and Page Down twice on the page; packaged
01.04 High Speed Ring frame test 56.6 FPS, p99 28.1 ms, 12.6% late (0.1.6: 58.7,
23.2 ms, 5.1%; same lift and profile, so run-to-run spread), the same 8 known
`spu-smc` lines, no faults. The packaged 2.11 engine was not raced this time.

## Release 0.1.6 published (2026-11-16)

Tag `v0.1.6` (commit `48fbb76`), merged into main. First release with the
experimental 2.11 engine beside 01.04 in one ZIP.

Two repository fixes came out of the clean builds: the tracked HLE NID table
lacked `cellGcmProcessReportMethod` (exported by the runtime patch; dev
builds had run with the stale table), and the 2.11 seeds file is rewritten by
the lift without a final newline. Both made `clean_build.py` refuse the tag.

01.04 regression (clean non-PGO build of `3367fa6`, same runtime as the
release): 3 of 3 boots reached MusicDecode at 28.3 s; High Speed Ring frame
test 56.7 FPS; rainy Eiger 57.7 FPS at 720p; car list renders; no fatal,
crash or watchdog line. The clean 01.04 lift differs from the dev
checkout's `generated/` (0.1.5 lift), so the profile was made from the clean
lift: instrumented build in its `src/`, `gt5boot.ps1 -Route race -FrameTest
-Exe <instrumented> GT5P_ROOT=<dev checkout>` with `LLVM_PROFILE_FILE`
(reached RaceStart, raced 60 s), merged: SHA-256 `f4e47d47...3267`.
`clean_build.py --profile --build-211 --elf-211` from `48fbb76`: lift
identical to the profiled one, 0 functions lost counts, 596 without a
record. The 2.11 engine is a clean non-PGO build of the same commit
(`pgo.py` handles 01.04 only). Player ZIP
`project-tourline-5-v0.1.6-windows-x64.zip`, 126 files, SHA-256
`391c94105601732dd4cd7a18bcdc2bbf5dc8f3c41b2e7baf6b111d0cc58beed9`.

Packaged smoke: `gt5.exe` (`r016-pkg-smoke`) RaceStart, 58.7 FPS, median
16.8 ms, p99 23.2 ms, 5.1% over 20 ms (0.1.5: 57.5, p99 30.1; one run each);
16 `[spu-smc]` lines as before, no fault lines. `gt5_211.exe` (`run-fix.ps1`,
private 2.11 root) raced to 230 s at 60 FPS with the lap clock running. The
packaged launcher's `--check` accepts the 2.11 setup with the packaged engine
hash. Renderer failure paths were validated on 2.11 the same day
(renderer-errors.md). 2.11 ships labelled experimental (launcher, F1,
START-HERE, changelog); master mod support is announced as coming.

## Fatal renderer errors: explicit exit, report and restart (2026-11-15)

Issue #7's logs report device loss with INVALID_CALL as scene rendering begins,
then keep advancing the guest/audio behind the stale loading picture. The
runtime now latches the first fatal frame/upload Close, Present or detected
removal error, cancels queued builders without joining driver calls, stops
submission and publishes diagnostics. The engine exits with a renderer-specific
status; the launcher offers a graphics report and report-before-restart.
Visible-picture stall detection counts successful non-occluded Present returns,
with minimized/occluded windows exempt. Freeze excerpts select the longest/latest
snapshot. Existing reporting privacy/off/silent behavior is retained.

Built and smoke-tested on 2026-11-15 (2.11 engine and launcher; a 230 s HSR race
at 60 FPS without a renderer-failure message). The failure paths and launcher dialogs were
validated with injected failures on 2026-11-16 (`RSX_FAIL_TEST`).
The invalid rendering operation behind #7 is still unproven. Design, diagnostics
and the deferred validation checklist: [renderer-errors.md](renderer-errors.md).

## Release 0.1.5 published (2026-11-14)

Tag `v0.1.5` (commit `5b13226`), main fast-forwarded to it. A new PGO
profile was made from the tag's sources (`pgo.py gen`/`play`/`merge`; the
instrumented route reached RaceStart and raced 60 s), SHA-256
`af85a90f...d0ab`. `clean_build.py --profile` from a fresh clone of the tag:
0 functions lost counts, 501 without a record. Player ZIP
`project-tourline-5-v0.1.5-windows-x64.zip`, 125 files, SHA-256
`aaa78fc1f7951bc6a3110d66e8e28498b399f12fb1590baaa8bab3a996b8435c`.

Packaged `gt5.exe` smoke (`release015-pkg-smoke`, `gt5boot.ps1 -Route race
-FrameTest`): RaceStart, 60.6 s window at 57.5 FPS, median 16.8 ms, p99
30.1 ms, 9.5% over 20 ms. 0.1.4's packaged build measured 55.1-55.7 in its
own session; this is one run, not a controlled comparison. The same 16
`[spu-smc]` microstep lines as the merged-build smoke; no crash, watchdog or
device-loss line. The final capture shows road, HUD, mirror and lap timer.
Published as a full (not pre-) release with the 0.1.5 changelog section.
Known issue carried: Course Maker at 21:9 (misplaced map, clipped labels).

## Completed work integrated into release/v0.1.5 (2026-11-14)

Merged the completed Course Maker scissored-clear correction, integer SPU
helpers and experiment tooling from `feat/pgo-build`, retaining the release
branch's newer renderer, thread-priority and lane-recall fixes. The runtime
was merged as actual source files and its cumulative patch regenerated, rather
than choosing either overlapping patch wholesale. Clean application to pinned
5244db9 reproduces all merged sources. Both isolated installed runtimes pass
`setup_runtime.py --check`; fresh optional experiment preparation also passes.

The combined Release build, 3.8 million helper cases, scissored-clear/rollback,
audio extended/coefficient and debug-export checks pass. All 16 captured
car-list states match between original and helper code using the merged
benchmark driver. The merged-build game smoke was deferred while the user's
game ran, then completed after they released the slot. `release015-merged-smoke`
reached HSR RaceStart and completed a 40-second window at 720p/2x MSAA, DXC,
VSync off. Both inspected captures show road, cars, HUD and rear-view; audio
remained finite/nonzero with scrubbing off. No crash, watchdog, assertion or
device-loss report was found. The runner stopped only its own child. This is
a short smoke check, not a full race or controlled performance comparison.
Evidence is under `scratch/pv/release015-merged-smoke.*`; settings/executable
SHA256 are in `scratch/spu-codegen/live/release015-merged-smoke.json`.

## SPU reference review: integer helpers win, whole-image locals do not (2026-11-14)

Live tests started after the user released the protected test slot. Matching
non-PGO Release, 720p/2x MSAA/DXC/VSync-off alternating repeats found integer
SIMD helper medians of 56.05 versus 54.07 FPS at HSR (+3.7%), 54.56 versus
51.67 at rainy Eiger (+5.6%), and 50.30 versus 49.13 in the car list (+2.4%,
overlapping runs). CPU/frame and late-frame share fell in all three; Eiger
p99 rose slightly. Two runs each are short-route evidence, not a full-game
or completed-race validation.

Only integer bitwise/control-mask/shift helpers are adopted, default ON with
CMake `GT5P_SPU_CODEGEN_HELPERS=OFF` rollback. Float/audio policy and existing
Eiger regions are unchanged. Lazy locals and System V, separately and together,
did not improve HSR. A fuller cached-LS/local/ABI/helper/OR package also lost
(52.82 versus 54.51 FPS). Larger fingerprint caches offer no benefit on the
traced route: its 14 keys already fit the existing 16 entries. Context reuse
and the major shuffle optimization were already implemented.

Installed helpers pass 3.8 million exact comparisons; real captured Eiger and
car-list states match. Audio regressions and the normal Release build pass.
The rebuilt normal executable also passed a 40-second HSR smoke with an
inspected race image and finite/nonzero audio, scrubbing off.
The isolated runtime patch was refreshed preserving existing compatibility
changes, clean-apply checked and verified with `setup_runtime.py --check`.
Private experiments remain reproducible through an optional patch and ignored
scratch builds. Details, limitations and raw evidence: [SPU review](spu-codegen.md).

## Course Maker flicker: a panel clear presented half a frame (2026-11-14)

Reproduced in 16:9 and 21:9. A scissored `0xF1` colour/depth clear of the map
panel was treated as a full-frame boundary: consecutive presentations showed
the title/details and map/settings separately. Scissored display clears now
record/replay an ordered rectangle, with their depth clear retained, instead
of presenting or changing the whole-frame clear colour. Full-display clears
retain the boundary path. `RSX_SCISSORED_CLEAR=0` restores the fault.

Private live builds at 720p: corrected 16:9 shows all editor panels together;
corrected 21:9 stops flickering but retains a misplaced map and missing right
labels. Those are separate aspect-dependent defects and remain open. The
initial texture-bounds lead was not established as the cause and is unchanged.
Native recording/rectangle/rollback checks pass (`scissored_clear.py`), as do
private clean patch application and installed-runtime verification. The normal
developer executable was subsequently rebuilt during the SPU helper work above.
Evidence, limits and follow-up:
[Course Maker investigation](course-maker-investigation.md).

A corrected private 720p/21:9 High Speed Ring smoke reached RaceStart and
sampled another 30 seconds, with road, cars, HUD and rear-view visible. This
is not a performance comparison or full-race acceptance.

## Car list: pruned lanes recalled when a car appears (2026-11-14)

**Symptom (user).** In Arcade's car list the frame rate drops when a car
first appears, then settles.

**Measured** (warm cache, preload on as players have it, 21:9, 2x MSAA;
`RSX_HITCH_LOG` and `PS3_TIMELINE` over the car's appearance). The render
list behind the page is workload 4, dispatched on four lanes. For the first
8-14 frames with a car, only lane 0 ran it, 53-68 ms a frame (worst
render-thread frames 64-65 ms, the frame thread waiting in `cond_wait` on
it); then all four lanes ran, about 20 ms each, and the page held 50-53
FPS. While the list is still empty lanes 1-3 find no job, so the lane pool
prunes them after 8 idle dispatches and retries them only every 64th
dispatch: until that retry, lane 0 did all four lanes' work. With preload
off the car's appearance also creates about 200 pipelines from cached blobs
(about 150 ms); preload (the player default) prepares them at boot.

**Change** (runtime, `cellSpurs.c`). Pool lanes record their run time; a
run of `SPURS_LANE_RECALL_US` (default 3000; `0` off) or more on the lanes
sent brings the pruned lanes back on the next dispatch. A recalled lane
that then finds no work is not recalled again until it does some, so a lane
that never takes a job (GT5 Prologue's SPU 3, Phase 64) is not sent again
and again.

**Verified** (timeline, one visit each, same settings):

| | Off (`=0`) | Off (earlier run) | On |
| --- | --- | --- | --- |
| Workload 4 runs over 30 ms | 14 | 8 | 1 |
| Presents in the 2 s after the car appears | 75 | 85 | 102 |
| Frames over 40 ms there | 14 (55-68 ms) | 8 (55-73 ms) | 1 (54 ms) |
| Presents per second, +2 to +13 s | 53.0 / 53.0 / 50.3 | 50.7 / 53.0 / 52.0 | 50.3 / 52.3 / 52.3 |
| Warm HSR FrameTest | 53.6-55.1 FPS (earlier runs) | - | 54.4 FPS, p99 28.6 ms, no stall line |

The hitch trace opens its file only if it does not exist: a rerun under the
same tag keeps the earlier run's rows.

## Render targets made once per frame at their largest size (2026-11-14)

**Cause.** On a cold boot the long renderer batches during menu and race
loading (105-286 ms) were all frame setup. The hitch trace now has
`setup_ms`, `mid_ms` and `tail_ms` columns (setup to the pre-draw loop, the
pre-draw loop to recording, recording to the present), and with
`RSX_HITCH_LOG` set a setup over 100 ms prints `[hitch-setup]` with each
setup step and the target pre-pass split into retired, existing, new,
evicted and recreated targets. Every stall was the pre-pass recreating
targets, 10-59 in one frame: the pre-pass asks for each draw's target in
draw order, a target only ever grows, and loading frames draw one surface
under rising clips (256x256 to 511 rows; 1707x720 to 1437 rows), so the
target was recreated at each step. Each recreation copied its whole
contents in from guest memory again (`initial contents` 105-251 ms of
it). The pre-pass runs before any recording, so those intermediate sizes
were never drawn into.

**Change.** `RSX_RT_FRAME_MAX` (on; `=0` the old growth, also off with
`RT_NO_GROW`): a first pass collects the largest extent each surface
(address and format) is drawn at this frame, and each draw asks for that,
so the target is created once at the size it would have ended at. The
extent rule is unchanged, moved into `rt_draw_extent`. A per-draw index
avoids a search in the second pass.

**Verified** (21:9, 2x MSAA, 16x aniso):

| Check | Off (`=0`) | On |
| --- | --- | --- |
| Cold unraced track, 3 runs: setups over 100 ms | 3 per run (2 earlier runs), 80 recreations | 0, 0 recreations; largest setup 52-54 ms |
| Warm HSR FrameTest | 54.4 / 54.2 / 54.7 / 53.7 / 55.1 FPS | 53.6 / 53.7 / 52.8 / 54.9 / 55.3 FPS |
| Car list, last 20 s | 51.3 / 47.9 / 49.9 FPS | 45.5 / 43.2 / 53.3 FPS |
| Boots to the menu | - | 3 of 3, no crash or stall line |

Warm races and the car list differ within their spread (the first race pair
read 0.6 FPS lower, the next three did not). Cold FrameTest: 43.3, 47.9 and
47.2 FPS, max interval 207-226 ms; the stalls fixed here were at loading,
outside its 60-s window.

## 21:9 opening screens pillarboxed at any display size (2026-11-14)

At 21:9 the WARNING, copyright and Polyphony Digital screens before the
opening movie were stretched. `RSX_ULTRAWIDE_EDGEDBG=1` (now with texture
location, display size and time) and a new `=2` (the candidate programs
active each second) placed them: from 3 to 16 s after the first frame the
only picture drawn is program `0x0FFFFD41`, sampling a 1920x1080 image in
main memory into the display. The pillarbox rule (Phase 126) needs a
main-memory image exactly the display's size; the display is 1280x720 at
720p, so it never matched. The rule now also takes a 16:9 main-memory image
at least the display's size (`RSX_ULTRAWIDE_PILLAR=1` exact size only, `=0`
off). The same program draws in menus only from video memory into
offscreen targets, so menus are unchanged; checked by window shots at 21:9:
the three screens pillarboxed, the movie (already pillarboxed by its own
path), menu and race as before.

Reports: `GT5P_REPORT_REVISION` is now `v<project version> (commit <sha>)`
and the launcher's `PT5_REVISION` the commit, both from CMake's project
version and `git rev-parse` (`-modified` with uncommitted tracked changes).

## The frame thread out of the IDLE band (2026-11-14)

**Change.** `PS3_PPU_PRIO_LOW` (runtime, default `idle` = unchanged) sets the
host level of the guest's lowest band (priority above 1001), and
`PS3_PPU_PRIO_LOW_MAX=<n>` limits it to guest priorities up to n (the rest
stay IDLE; a lower PS3 number is the higher priority, so the title's order is
kept). GT5 sets `lowest` and `2240` in `apply_env_defaults`: its frame thread
`gFKsE` and `9qstY` (2240) and `Z11K6`/`Z1kIS` (2232) run at LOWEST, Windows 8
in the above-normal class, instead of 1. The class change Prologue made
(`GT5P_PRIORITY_CLASS`, its Phase 237) lifts every level except IDLE, so it
never reached GT5's frame thread. Thread sampling 100 s in confirms 4-6
threads at 8 (1 before).

**The whole band was tried first and rejected.** Lifting all 24 idle-band
threads (`PS3_PPU_PRIO_LOW_MAX=0`) cost about 1 FPS in quiet warm races:
FrameTest 53.0/51.3/53.7/50.8 against 53.5/52.3/54.5/52.9, lower in all four
pairs, with more late frames. The 2614-2624 group (eight `ksF3`, `n3FKY`,
`ZYWr6`, `OEyq`) is left at IDLE.

**Verified** (21:9, 2x MSAA, 16x aniso; A = `PS3_PPU_PRIO_LOW=idle`, D = default):

| Check | A | D |
| --- | --- | --- |
| Warm HSR FrameTest, quiet | 54.0 / 54.6 FPS | 54.4 / 53.3 FPS (one pair each way) |
| Warm HSR, background load (one normal-priority process per CPU, 3 ms busy in 10) | 53.3 / 49.6 FPS; race stalls 2 (0.04 s) / 15 (0.64 s); worst 54 / 116 ms | 53.4 / 52.5 FPS; stalls 0 / 0; worst 44 / 47 ms |
| Cold unraced track (-Track 3) | race excess 4.87 / 2.52 s | 2.65 / 3.81 s (spread dominates) |
| Car list, last 30 s | 47.9 / 47.4 / 47.7 FPS | 46.1 / 49.4 / 52.6 FPS |
| Race clock (HUD time over 50.5 s) | 0.999 | 0.996 |
| Boots to the menu | - | 5 of 5, no crash or stall line |
| Race sound | - | 0% silent, no NaN/Inf, 1-2 underruns |

Two single car-list pairs had read 2 FPS lower with the fix; six alternating
runs show that was spread (the list's first seconds settle differently each
visit). The gain is under background load, which is when the profiled frames
starved; on an idle PC the two settings measure the same.

**Test routes.** A miss into GT Life happened with both settings whenever
the menu compiled shaders (a cache without the 21:9 pipelines), so the
earlier attribution of misses to the helper threads alone was too strong;
keeping helpers off the PPU CPUs stays as a precaution. Scripts that loop
over runs must retry a miss (`gt5boot.ps1` now ends one at once).

## The worst frames profiled: the render thread runs at Windows IDLE (2026-11-14)

**Method.** One cold race on an unraced track (`-Track 3`, empty cache,
21:9, 2x MSAA) with three records on one clock:

- `PS3_TIMELINE=45,90`: guest syscalls and HLE waits, SPU lanes, FIFO
  walks, presents and, new, renderer builder jobs (`J`: 1 shader compile,
  2 pso-worker, 3 helper). The dump's first line `#qpc_zero_ms` places it
  on the QueryPerformanceCounter clock.
- `RSX_HITCH_LOG`: replay batches and GPU time.
- A WPR CPU profile (`wpr -start CPU -filemode`, elevated): every
  context switch and ready-thread event, dumped with xperf for the
  kernel thread provider only (`-provider {3d6fa8d1-fe05-11d0-9dda-00c04fd7ba7c}`).

`scripts/diag/worst_frames.py` breaks the worst render-thread frames down
from the timeline. `scripts/diag/etw_frames.py` aligns ETW with the timeline
by matching the render thread's long waits (104 of 143 agreed) and splits
each frame into running, ready and waiting time. WPR's stack collection cost
about a quarter of the frame rate (34.5 FPS FrameTest), so absolute numbers
are worse than an untraced run, but every thread is seen.

**Result.** In every one of the 8 worst race frames (182-397 ms) the
title's render thread (`gFKsE`, host tid 4632) was:

| Frame | Running | Ready (runnable, no CPU) | Waiting |
| ---: | ---: | ---: | ---: |
| 397 ms | 15.3 ms | 360.1 ms | 21.7 ms |
| 296 ms | 14.6 ms | 281.7 ms | 0 |
| 231 ms | 18.0 ms | 213.0 ms | 0 |
| 198 ms | 16.3 ms | 181.5 ms | 0 |
| 188 ms | 16.0 ms | 172.3 ms | 0 |
| 187 ms | 15.5 ms | 171.1 ms | 0.1 ms |
| 186 ms | 17.4 ms | 147.7 ms | 20.8 ms |
| 182 ms | 14.9 ms | 167.3 ms | 0 |

Its own work is a normal frame; the rest is waiting for a CPU. The
timeline's long `cellSpursReadyCountStore` calls (35-177 ms) and its
unaccounted "rest" are the same starvation: a lock-line waiter that sleeps
must be scheduled again.

**Why.** The render thread is created at PS3 priority 2240, like many of
GT5's core threads (2232-2624). `PS3_PPU_PRIO_SCHED` maps every guest
priority above 1001 to `THREAD_PRIORITY_IDLE`, Windows priority 1: the
trace shows it running at 1 in 92% of its switch-ins. It is confined to
CPUs 2-5, where everything outranks it: our shader-compile workers (7),
Chrome (8-11), Defender and Windows Search (8-9), our SPU job threads
(13-14), SignalRGB (13-15). On a PS3 only the title's threads share the PPU,
so a low guest priority still runs whenever higher ones wait; on a PC IDLE
means "when nothing else on the machine wants the CPU". While the render
thread was ready, its CPUs ran our compile workers (112-266 ms in the
compile-burst frames) and, in every frame, other programs (Chrome processes
up to 105 ms each, SearchIndexer, MsMpEng, SignalRGB).

This explains why idle-priority builders helped only a little (they tie the
render thread instead of beating it) and why about half of the stalls had
no renderer work pending (other programs). Next: keep the guest's relative
order but stop mapping its low band to IDLE. That touches the scheduling
behind Phases 22, 42 and 102, so it needs its own A/B.

## 0.1.5: builders at idle priority during races (2026-11-14)

**Player result after the parallel builders** (debug export, process 12008,
new car and new track): queue refusals 204,364 -> 0, dropped learning
3,621 -> 0, interpreted draws 445,235 -> 14,436, helpers built 1,120 of
1,457, and race preparation had 2,454 pipelines ready. One 5 s window was
left: 26 frames at 42.7 ms of replay each while about 60 jobs were pending,
during a burst of new fragment programs (about 27 KB of HLSL each).

**What that window is.** The walker waited under 5 ms a frame for replay,
so most of each ~190 ms frame was the guest's own threads. Earlier records
already put the frame thread's shader text at about 0.2 s per cold run and
its driver calls at zero. A burst runs ten below-normal builders (six
shader-compile workers, the pso-worker, three helpers) beside four PPU CPUs
and the pinned SPU lanes, and races are SPU-bound.

**Measured** with `RSX_HITCH_LOG` (cold cache per run, an unraced track,
the player's settings). Stalls are intervals over 50 ms; "other" means the
renderer's batch was under half the interval. Over 90% of stall time is
"other", and about half of it has compile or pipeline work pending.

All builders at idle priority (`RSX_SHADER_WORKER_PRIO=idle`), pairs
base/idle/idle/base:

| Run | Whole run: stalls, excess, worst | Last 65 s (race): stalls, excess, worst |
| --- | --- | --- |
| base 1 | 94, 8.68 s, 638 ms | 38, 3.72 s, 638 ms |
| idle 1 | 209, 12.42 s, 361 ms | 71, 3.69 s, 266 ms |
| idle 2 | 135, 6.67 s, 223 ms | 56, 2.69 s, 198 ms |
| base 2 | 96, 8.32 s, 988 ms | 34, 3.08 s, 495 ms |

Idle shortens the worst race frames, but menus and loading collect far more
hitches: they need their compiles sooner. So only race scope changes it.

**Change.** `RSX_SHADER_WORKER_PRIO_RACE` (default `idle`; `below`,
`lowest`, or `same` = 0.1.4): shader-compile workers, the pso-worker and
the helpers take this priority before each job while race scope is on
(`s_pso_race_active`, race load to the next menu) and the interpreter
draws for pending shaders. While the frame thread is in its offscreen
wait (`s_frame_waiting`) they keep the normal priority. Race-preparation
helpers are unchanged.

| Run | Whole run: stalls, excess, worst | Race: stalls, excess, worst |
| --- | --- | --- |
| same 1 | 129, 7.24 s, 332 ms | 55, 3.05 s, 329 ms |
| race 1 | 101, 9.18 s, 2,359 ms | 53, 2.58 s, 236 ms |
| race 2 | 112, 5.45 s, 203 ms | 48, 2.13 s, 176 ms |
| same 2 | 125, 6.22 s, 263 ms | 41, 2.15 s, 191 ms |

Race worst frames are lower in both pairs and race excess is equal or
lower; FrameTest FPS 45.9/46.3 against 46.4/47.0. The 2,359 ms gap in
"race 1" is about 20 s after launch (boot and opening movie, an 867 ms
renderer batch with 33 compiles), before race scope begins, where both
modes run identically. The gain is modest; the remaining race stalls are
mostly guest-side with nothing pending.

## 0.1.5: draw-miss pipelines built in parallel, busiest first (2026-11-14)

**Report.** A player's first race on a new track (0.1.4, debug export from
process 8756) ran at about 16 FPS while it caught up. The interpreter was
working (445,235 interpreted draws, 367 left out), but every specialized
pipeline came from one `pso-worker` thread: 4,854 driver creations, 33.3 s in
total (156 ms worst). The 256-job queue sat full (`pending=256`,
`queue_full=204,364`), and 3,621 learning entries were dropped. Frames then
cost about 40 ms of replay plus 22 ms of GPU.

**Changes** (runtime `rsx_d3d12_backend.c`, inside `PSO_ASYNC_BEGIN/END`):

| Change | Switch (old behaviour) |
| --- | --- |
| `pso-demand` helper threads build draw-miss jobs beside the worker: 3 on 8+ logical CPUs, 2 on 6-7, 1 below | `RSX_PSO_DEMAND_THREADS=0` |
| Helpers never run on the guest PPU threads' CPUs (`ppu_sched_mask`) | `RSX_PSO_DEMAND_AFFINITY=0` |
| The most-requested queued job is built first; a frame waiting on one still goes before it | `RSX_PSO_PRIORITY_USES=0` |
| Queue 256 -> 1024 jobs with a hash index; a full queue refuses at once instead of scanning | none |
| Learning ring 1024 -> 8192, drained up to 512 entries per worker turn | `RSX_PSO_LEARN_BATCH=1` |
| `[pso-queue]` line every 5 s while building; "Pipeline builders" line in F8 reports | none |

**The affinity line was found by a regression.** Without it, 4 of 6 runs with
the new code opened GT Life instead of Arcade (0 of 3 old): three more
below-normal builders shared the guest's CPUs during a cold menu, so the menu
took the scripted Right press late. The renderer already records the same
starvation for shader compilers (`rsx_bg_affinity`, opt-in). With helpers
kept off the PPU CPUs: 0 misses in 4, menu to Arcade 9.1-9.3 s either way.

**Measured.** `gt5boot.ps1 -Route race -Track 3 -FrameTest -SampleDelay 0`
(a track never raced in this checkout), empty `RSX_SHADER_CACHE` per run,
the player's settings (21:9, 2x MSAA, 16x aniso), old/new/new/old. "old" is
0.1.4's builder behaviour through the switches; the larger queue is in both.

| Run | FPS | p99 | Max | Interpreted draws | Built (helpers) | Peak queue |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| old1 | 45.4 | 70.5 ms | 495 ms | 108,791 | 1,906 (0) | 541 |
| new1 | 44.7 | 71.3 ms | 238 ms | 26,745 | 1,369 (1,050) | 219 |
| new2 | 46.6 | 68.0 ms | 572 ms | 20,393 | 1,385 (1,071) | 190 |
| old2 | 46.7 | 53.8 ms | 563 ms | 30,290 | 1,385 (0) | 223 |

Helpers build about 77% of the pipelines and the queue stays shallower;
interpreted draws fall by a third to three quarters. FPS, p99 and late
frames do not move beyond run-to-run spread. In these runs the queue never
filled (`full=0`), unlike the player's, so the saturated case is not yet
reproduced: the player's own cache and track are the next test.

**Tests.** `scripts/test/pso_async.py` (new section: parallel helpers,
busiest first, a waiting frame first, index matches every slot; source
budget check follows `PSO_ASYNC_SOURCE_MAX`) and `scripts/test/race_prewarm.py`
pass. Both harnesses had stopped compiling after the interpreter and frame-wait
work; their stubs are updated. Test routes: `GTLife=9/UC/F0` is a milestone,
and a race route that opens GT Life now stops at once ("route missed Arcade").
Holding Right longer was tried and rejected: 220 ms still missed, 350 ms
auto-repeated into the Course Maker.

## Launcher: setup from the disc folder alone (2026-11-14)

The player now supplies only the extracted disc folder; RPCS3 is no longer a
player input. Measured first:

- RPCS3 refuses `--installpkg` without its GUI ("Cannot perform installation
  in no-gui mode"), and refuses to run from a Temp folder unless given
  `--allow-any-location`. Its GUI install dialog ("PKG Installation", with a
  "Precompile caches" box ticked by default) is answerable through Windows UI
  Automation, as MormonFTP-hub/gt5-recomp does for firmware.
- A fresh, firmware-less official build (0.0.43-20583-9b8974d3) installs
  this disc's `DATA000.PKG` in about 2 s: 1,335 files, 201,114,668 bytes in
  `dev_hdd0/game/BCUS98114`, with no welcome or success box once
  `GuiConfigs/CurrentSettings.ini` disables the info boxes. `--decrypt` of
  its `EBOOT.BIN` gives the pinned 01.04 ELF (`1b0ebcd6...`).
- Windows 11's `tar` extracts the RPCS3 7z; 7-Zip's `7zr.exe` 26.06 is the
  pinned fallback for older Windows.

Implementation (`launcher/launcher.cpp`): with no RPCS3/ELF/installed-data
input, setup downloads the pinned archive over WinHTTP (URL, SHA-256, size
in `config/pt5-player.json`), unpacks it to `<storage>/tools/rpcs3`, starts
`--allow-any-location --installpkg`, unticks Precompile caches and invokes
Install via UI Automation, waits until the pinned file count and size are
present and stable, closes RPCS3, decrypts, imports and verifies as before,
then deletes `tools/`. A failed setup keeps the tool for the retry. A
player-supplied `rpcs3.exe` gets the same automatic Install/close (no
`--allow-any-location`, since older builds lack it). Switches:
`PT5_RPCS3_DOWNLOAD=0`, `PT5_RPCS3_ARCHIVE`, `PT5_KEEP_RPCS3=1`,
`PT5_RPCS3_AUTOCLICK=0`, `PT5_RPCS3_NO_TAR=1`. No keys are in the launcher.

Validation: real disc, isolated profile, `--recomplauncher-prepare --game
<disc>` only: exit 0 in 24 s with no clicks, imported ELF hash correct,
1,335 files imported, `--check` passes, no RPCS3 process or tools folder
left. `player_setup.py` (new disc-only block with a pinned fixture archive:
reuse, mismatch refusal, removal, `--configure --game` alone),
`recomplauncher_manifest.py` and `player_package.py` pass. Not yet done:
the built-in GUI route clicked through by hand, and Windows 10's 7zr path
on a real Windows 10 machine (exercised here only as a direct extraction).
ISO files still need extracting first.

## Menu and race sound restored: SPU arithmetic in the audio DSP (2026-11-14)

Users reported no sound; the user confirmed movie audio but silent menus and
races after `e608d51`'s containment. The game-audio port's PCM went bad in
DSP image `j9804ABA8`: (1) `0 * extended-range estimate` from sqrt(0) gave
NaN on the host but 0 on the SPU, and (2) round-to-nearest put one pole of
a 1 Hz coefficient set at ~1.000125 where SPU truncation keeps it stable.
Both fixes are audio-only: a force-included arithmetic header
(`audio_extended_zero_images`, CMake `GT5P_AUDIO_EXTENDED_ZERO`) and
round-toward-zero scopes around five measured constructor calls
(`spu_audio_round_zero_calls`, patched by `spu_native_patch.py`,
`GT5P_AUDIO_ROUND_ZERO=0` off). Live with scrubbing off: menu 77 s and
HSR race 145 s with 0 NaN/Inf; movie 57 s clean with the default. Details,
tests and limits: [audio.md](audio.md).


## Launcher: prepare the supported disc's bundled 01.04 data (2026-11-14)

Built-in setup and RecompLauncher Easy Setup can now take the supported disc
and `rpcs3.exe` without a separate installed-data input. The launcher checks
`PS3_GAME/INSDIR/DATA000.PKG` against the size and SHA-256 in
`config/pt5-player.json`, opens it with RPCS3's `--installpkg`, then locates
the 01.04 installation and uses the existing temporary-copy decryption and
verified import. The player clicks Install in RPCS3 and closes it afterward;
no GT5 boot in RPCS3 or separate update download is needed. Existing 01.04
data can still be imported directly. See [setup](setup.md) and
[RecompLauncher integration](recomplauncher.md).

A different/incomplete GT5 installation, a VFS configuration requiring
explicit paths, a missing/corrupt package, cancellation or a failed process
stops setup. Existing playable storage survives failed imports. Reusing a
matching installation skips package installation. The supported local disc's
package size and hash were measured again and match the pinned metadata.

Validation: production `gt5.exe` / `tourline5.exe` build passes;
`scripts/test/player_setup.py` passes the synthetic installer/decryptor,
quoted paths, package rejection, reuse, version/config protection,
transaction rollback, storage migration, restart ownership and crash-report
checks. `scripts/test/recomplauncher_manifest.py` passes all 17 settings and
the optional installed-data input/prepare arguments. These integration tests
use a fixture process; they do not install into the player's RPCS3 folder or
constitute a real RPCS3 GUI acceptance test. Evidence:
`scratch/finish-player-setup.log`, `scratch/player-setup-l60pezfq/` and
`scratch/finish-build.log`.

## Cold stutter: textures, interpreter pairing, and what is left (2026-11-14)

**F1 setting.** SHADERS > Draw while compiling (`video.shader_interp`, default
on) sets `RSX_SHADER_INTERP` and `_VP`; the launcher manifest
(`launcher/recomplauncher.json`, `shader_interp`) has the same choice. Off
boots with no interpreter, on boots in mode 1; `settings_test.ps1` and
`recomplauncher_manifest.py` cover it.

**Method.** Cold High Speed Ring route (empty `RSX_SHADER_CACHE` per run,
`gt5boot.ps1 -Route race -Settle 40`), hitch CSV split per milestone phase
(`scratch/phase.py`, `cls.py`: intervals >= 50 ms; "render" when the
renderer's own batch is at least half the interval, "other" when it waited).
Run-to-run spread on the same build is large: 6.2-9.6 s of >= 50 ms
intervals for identical cold runs, 3.5-4.4 s warm. The menu background's
scene is chosen by the game; one variant (about 1,550 draws) is far heavier.

**Fixed (renderer side), each with a switch:**

| Change | Measured |
| --- | --- |
| The button-prompt replacer's content hash (byte-wise FNV over every texture up to 1024x1024) runs only for sizes the port lists (`rsx_tex_set_replace_sizes`; `RSX_TEX_REPL_SIZES=0` old) | Race grid's first frame: hashing 42-44 -> 0 ms |
| Large texture decodes split in row bands over 3 helpers (`RSX_TEX_DECODE_THREADS`, `0` old; `RSX_TEX_DECODE_PAR_KB`) | Grid frame decode 21-23 -> 10.8 ms; texture work 77 -> 21 ms with the hash change. Byte-identical: `scripts/test/tex_decode_bands.py` |
| Every fragment-interpreted draw pairs with the vertex interpreter (`RSX_SHADER_INTERP_PAIR_ANY`, `0` old), so its pipeline depends on state only | Interpreter pipelines 315-432 -> 87-105, draws left out 1,558-4,229 -> 591-741, offscreen waits 0.18-0.22 -> 0.03-0.08 s (3 runs each) |

**What is left is mostly not the renderer.** After those, cold runs keep
about 0.8-1.2 s of renderer-bound long frames (warm: 0.7-1.4 s, the game's
own loading transitions) and 5-7 s of "other" (warm: 2.9-3.7 s). In the
"other" frames the renderer batch is 13-35 ms, the GPU 15-25 ms, and the
walker waits for neither replay nor GPU; they coincide with shader compiles.

- Synthetic CPU load (six below-normal spinners) and synthetic file creation
  (50 files/s, as a cold cache writes about 40/s) on a warm run: no change.
  NVIDIA's own threads used under 0.5 s CPU in a whole cold run.
- The cold menu's worst case (frames of 0.7-1.1 s at about 198 s, in every
  cold menu run) was traced with `PS3_TIMELINE`: GT5's render thread used
  8 ms of CPU in 714 ms of wall time, blocked in no syscall, after calls to
  `sys_ppu_thread_set_priority`. Guest threads are confined to 4 logical CPUs
  (`PS3_PPU_CORES=topo-ht`) and guest priorities 800+ run below normal,
  lowest or idle; six below-normal compile workers on the same CPUs starve
  them.
- Keeping the builder threads off those CPUs (`RSX_SHADER_WORKER_AFFINITY=1`)
  ends the menu case (max frame 1,080 -> 309 ms, frames over 200 ms 10-13 ->
  5) but cold races get worse (8.1-12.3 s against 6.6 s): the workers then
  share physical cores with the pinned SPU lanes, and races are SPU-bound.
  Idle-priority workers (`RSX_SHADER_WORKER_PRIO=idle`): menu max 429 ms,
  races 9.0-9.3 s. Fewer workers (`RSX_SHADER_WORKERS=2/3`): no gain. All
  three stay opt-in; defaults unchanged.

**Warm acceptance completed.** The two pending default runs (`scratch/v2.log`,
`v2-warm-ft-a` / `-b`, 60 s HSR FrameTest, existing learned cache) finished:
56.1 / 56.0 FPS, p99 27.5 / 27.6 ms, late (>20 ms) 15.1% / 14.6%,
walk 8.04 / 8.08 ms per frame. These establish the current warm result;
there is no same-session old-build pair to isolate a regression.

**Continuation: worker cooldown, exploratory only.** `RSX_SHADER_WORKER_DUTY`
(default 100, unchanged; experiment 50) gives each async guest-shader worker
an idle gap after publishing its result. The gap uses that thread's kernel
plus user CPU time, rather than time spent descheduled, and is capped at
250 ms. Invalid settings use 100. It does not delay interpreter variants,
synchronous/offline compilation, or publication of a completed shader.

Four fresh-cache HSR routes, order 50 / 100 / 100 / 50, same executable
SHA256 `f1325ceddb9ad63de6f7a2d2745bde7e1053b05a02f8829da61f35bcac515816`:

| Worker duty | Sum of present intervals >=50 ms | Count | Worst interval |
| --- | ---: | ---: | ---: |
| 50, A | 7,307 ms | 76 | 315 ms |
| 100, A | 8,351 ms | 88 | 381 ms |
| 100, B | 11,444 ms | 112 | 941 ms |
| 50, B | 6,086 ms | 62 | 242 ms |

These are whole long intervals, not time exceeding a frame budget. The
cooldown looks promising for menus, but the menu workload varied: the
100-B run interpreted 66,268 draws, versus 16,886 in 100-A. In the first
50 run, intervals after RaceStart totalled 1,747 ms, versus 851 / 1,147 ms
in the two 100 runs. **Do not enable it by default from this sample.**
Evidence, runner, hashes and flags: `scratch/duty-gpu-20261114/` and
`scratch/duty-gpu-runs.ps1`. The earlier `duty-*` and `duty-render-*` trials
are excluded: this program tests whether `PS3_HEADLESS` exists, so both
`=1` and `=0` skip the backend; render measurements require it to be absent.
The scratch phase reader now uses the next *available* milestone: a missing
RaceGrid previously made RaceAssets include RaceStart again. Whole-run
totals and the renderer/other classification were unaffected.

**Descriptor recording.** With the interpreter's CPU descriptor mirror
present, `srv_write_pair` now creates each changed view once in the CPU heap
and copies it into the shader-visible heap. Previously it created the same
view twice. The same view description, slot cache and resource references
are retained; the no-mirror path still creates one view. This also covers
rendered cube views. `RSX_SRV_MIRROR_COPY=0` restores the two-create path.
On the local hardware device, an isolated benchmark of 16,384 descriptor
pairs (18 measured repetitions after two warmups) takes a median 3.764 ms
for two creates and 1.952 ms for create plus copy. This is an API-cost
measurement, not a game FPS claim. Source/build/output are under
`scratch/srv-bench*`.

Live rollback/on checks (`scratch/srv-copy-runs.ps1`, 15 s after RaceStart,
two separate copies of the same learned cache) both reached HSR. The copy
path's race screenshot shows the track, cars, bridge, stands and shadows;
neither log reports device loss/removal. Both runs recorded 4,920 batches.
Cumulative SRV-prepass time was 8.10 / 7.41 s, but draw-recording time was
3.89 / 4.27 s: different work and scheduling remain, so this pair does not
establish a game-level speedup. Executable SHA256:
`3625b5ee59135c4957c6cca0e4dfee3a20816dca2c9bba3f68b9fb0088a57f9e`.
The API benchmark supports the narrower reduction in descriptor creation
cost. Broader visual coverage (including cockpit mirrors and Eiger) remains
open; the existing no-mirror path is structurally unchanged.

The previously measured affinity experiment is now also included in the
saved runtime patch. Only the backend and interpreter integration sections
were refreshed, preserving all other patch bytes. The complete patch passes
clean application on a fresh pinned 5244db9 checkout; `setup_runtime.py
--check` passes against `../ps3recomp-shaderstamp`. Texture decoder parity
still passes 300 cases with zero mismatches. The launcher manifest check
passes for all 17 settings. Separate launcher/setup changes are outside
these shader measurements.

Next: the trade-off between guest PPU time and SPU lane time during a
compile burst is the remaining cold cost. Candidates: a compile budget that
backs off while the guest's frame is late (the interpreter covers the
draws), or workers that leave the PPU CPUs only while guest threads wait
there. The warm grid frame still spends 47 ms in first-time shader lookups
and 38 ms recording (`pso_ms`, `record_ms`).

## C: the interpreter stands in for pending draws by default; cold cache, 90% fewer draws left out (2026-11-14)

The aim is for mode 1 (`RSX_SHADER_INTERP=1 RSX_SHADER_INTERP_VP=1`: interpret
only the draws whose specialized pipeline is still pending) to be the
default. These runs use a cold cache: a fresh `RSX_SHADER_CACHE` per run,
High Speed Ring route from boot, `RSX_SHADER_INTERP_PSO_ASYNC=1
RSX_SHADER_INTERP_PSO_DISK=1`, and `frame_hitches.py` over the whole run.
The 60 s race FrameTest is 55 FPS in every configuration, because race
loading prepares the race's pipelines; the cold cost is in the menus,
loading and race start.

| Cold cache | Offscreen waits | Renderer-long frames | Excess | Worst |
| --- | ---: | ---: | ---: | ---: |
| Interpreter off (3 runs) | 1.15 / 1.39 / 1.21 s | 11 / 11 / 11 | 1.66 / 1.95 / 2.01 s | 481 / 430 / 453 ms |
| Mode 1 as it was (2) | - | 11 / 13 | 1.82 / 2.91 s | 522 / 694 ms |
| + background variant compile (2) | 0.94 / 1.14 s | 11 / 13 | 1.92 / 2.42 s | 559 / 534 ms |
| + offscreen retry, small targets past the budget (2) | 0.18 / 0.26 s | 10 / 7 | 1.35 / 0.87 s | 329 / 393 ms |

- **Background variant compile (`RSX_SHADER_INTERP_BG_COMPILE=0`: old).**
  Startup compiled 16 pixel-shader variants on the init thread: 4.6 s on
  a cold cache. A no-discard variant then compiled on the replay thread
  the first time a draw needed it, about 270 ms each. Variants now compile
  on a below-normal thread. A draw whose variant is not ready is left out
  like a pending draw, which happened 8 times a run. The base variants
  are still compiled at startup when learned classes will be prepared,
  where they are cache hits. Startup now waits 0-16 ms.
- **Per pixel by default.** The interpreter shades once per pixel unless
  `RSX_SHADER_INTERP_SSAA=1` (follow `RSX_SSAA`, the old default). This
  halves the variants to compile.
- **Offscreen waits retry the interpreter (`RSX_SHADER_INTERP_WAIT_RETRY=0`:
  old).** The biggest cold hitches were offscreen waits, single ones of
  411-491 ms. In mode 1 they happened when the interpreter could not take
  the draw yet: its pipeline was still being created, or the GPU budget
  denied it. The wait now also retries the interpreter, which ended 39-47
  waits a run (`offwait_interp` in the `[interp] draws` line).
- **Small targets past the budget (`RSX_SHADER_INTERP_BUDGET_SMALL=1`: old).**
  Draws into targets smaller than the window are few pixels; the
  per-frame GPU budget denied them during loading bursts (5,000-7,000
  denials a run), and they then waited.
- **A prepared base pipeline beats no-discard.** Startup class preparation
  makes pipelines for the base (with-discard) variant only; a draw that
  could use the no-discard variant now takes a prepared base pipeline
  rather than creating a new one.
- **Draws left out.** With the interpreter off a cold run left out
  10,729 fragment-pending and 6,254 vertex-pending draws. Mode 1 now
  leaves out 8,086-8,995 and 3,086-3,262, about 30% fewer. Most of the
  rest are window-sized draws that the GPU budget denies during loading
  bursts.
- **GPU budget off by default (`RSX_SHADER_INTERP_BUDGET=14`: old).** The
  budget was sized when the interpreter cost three times what it does
  now. Unlimited, a cold run left out 1,700-1,900 draws instead of
  11,000-12,000 (90% fewer than with the interpreter off), with no more
  hitches: 8-9 renderer-long frames, 1.06-1.10 s excess, worst 384-400 ms.
- **Mode 1 is GT5's default.** `src/main.cpp` sets `RSX_SHADER_INTERP=1`,
  `RSX_SHADER_INTERP_VP=1`, `RSX_SHADER_INTERP_PSO_ASYNC=1` and
  `RSX_SHADER_INTERP_PSO_DISK=1` unless they are already set;
  `RSX_SHADER_INTERP=0` turns the interpreters off. Validated with no
  interpreter variables set:
  - warm cache, High Speed Ring FrameTest: 56.0 FPS, p99 27.7 ms (no
    regression; 7,122 draws were interpreted while their pipelines
    loaded);
  - cold cache, car list: 788 draws left out; the menu, list and car are
    correct in the shots;
  - cold cache, race: about 2,200 draws left out; the grid and the
    introduction are correct.
- **The hitch log's `pending` column is `g_rsx_shader_busy`** (compiles in
  flight, interpreter jobs included), not draws left out. Left-out draws
  are `[interp-pending] replay_fp/replay_vp` with
  `RSX_SHADER_INTERP_STATS=1`.

## Branch release/v0.1.4: every open branch merged (2026-11-14)

`release/v0.1.4` starts from `feat/shader-interp` and merges
`feat/pgo-build` (profile-guided builds, SPU DMA fast paths, corrupt
audio containment), `feat/crash-report`, `feat/io-unmapped-log`,
`fix/spu-registration-metadata` and `perf/carlist-render-region`. `main`
and the other branches were already contained.

- **Runtime patch.** Four branches changed
  `patches/ps3recomp-5244db9-local.patch`. A file section only one side
  changed was taken verbatim. The two sections both sides changed were
  merged at the source level: `rsx_d3d12_backend.c` (shader interpreter,
  the unmapped-IO log, car-list lane scope) went through `git merge-file`,
  with no conflicts, and its section was regenerated from the merged
  runtime. The patch applies to clean 5244db9 and reverses cleanly from
  the merged runtime.
- **Smoke test, default settings, warm cache.** High Speed Ring
  FrameTest: 55.5 FPS, p99 27.7 ms, 16.7% late. The race renders
  correctly.
- **Still open (from `feat/pgo-build`).** Game audio from the menu and
  races still arrives as invalid samples. The containment keeps movie
  sound clean, but menu and race sound stay silent until the producer is
  found; see `docs/audio.md`.

## Interpreter GPU cost: 22.6 -> 43 FPS with every draw interpreted; per-draw GPU timing (2026-11-13)

Same test as the next section (forced interpreter, both stages,
`RSX_SHADER_INTERP_SSAA=0`, High Speed Ring FrameTest, 1080p 2x MSAA,
warm private cache). Each pair ran in one build, one after the other.

| Run | FPS | GPU | Replay |
| --- | ---: | ---: | ---: |
| `RSX_SHADER_INTERP_LEGACY=1` (old layout) | 22.6 | 32.6 ms | 7.3 ms |
| New layout | 36.4 | 16.8 ms | 9.0 ms |
| New layout with short paths (default) | 37.9 | 15.8 ms | 8.9 ms |

FXC output of the old shader (offline, `scratch/gen/metrics.sh`) showed
18 dynamically indexed arrays. On NVIDIA these live in per-thread memory,
not registers. Three of them did avoidable work on every interpreted
instruction.

- **Layout (`RSX_SHADER_INTERP_LEGACY=1`: old).** This is the change
  that halved GPU time. It has three parts:
  - The full and half register files are one array, indexed
    `register * 2 + half`. A read used to fetch from both arrays and
    select.
  - The ten texture-coordinate inputs are gathered into their array once
    per pixel. Before, they were rebuilt on every interpreted
    instruction: ten stores per step.
  - The three operands are plain variables, not small arrays. The
    control-flow stack is two `uint4` arrays instead of seven.

  Indexed arrays went from 18 to 4, and exports read the register file
  directly instead of copying it into function parameters.
- **Short paths (`RSX_SHADER_INTERP_SHORT=0`: old).** These are small
  changes:
  - Identity swizzles and unmodified operands skip that work.
  - Plain samples go through the biased-sample site with bias 0, cutting
    sample sites from 176 to 128.
  - Texture opcodes are tested before the ALU chain; they used to sit
    about 40 compares down.

  Measured with per-draw timing below: 11.7 ms of interpreted draw
  time per frame, against 12.5 ms with `SHORT=0`.

**A measurement bug, corrected.** The rollback switches were first read
in a loop over names from one `getenv` call site. The backend's
`getenv_cache.h` caches one value per call site, so only the first name
(`RSX_SHADER_INTERP_LEGACY`) ever took effect. The first `SHORT=0`, `FLAT`
and `WMASK` comparisons, and the first probe runs, all ran the default
shader; the log showed the same 47,700-byte blob in each. Each switch now
has its own call site, and the backend logs `[interp] variant defines:`
when any is set. Check that line, or the `[interp] ps` size, before
trusting a variant run.

**Where the interpreter's GPU time goes.** `RSX_GPU_DRAWTIME=1` (new,
measurement) puts a GPU timestamp around every replayed draw and prints
`[drawtime]` every 600 frames: totals by path (specialized or
interpreted; depth-only, smaller target, window-sized target) and the 16
costliest fragment programs. Spans overlap, so they rank draws rather
than add up to the frame. `RSX_SHADER_INTERP_PROBE=1..7` (new,
measurement only, renders wrong) compiles the interpreter with parts
removed. Same race, fragment interpreter forced on every draw:

| Run | Draw time per frame | GPU frame |
| --- | ---: | ---: |
| Specialized shaders | 2.8 ms | 5.2 ms |
| Interpreter (default) | 11.7 ms | 13.9 ms |
| `SHORT=0` | 12.5 ms | 15.0 ms |
| Probe 1: texture fetches return 0.5 | 10.7 ms | 14.1 ms |
| Probe 2: no instruction interpreted | 3.9 ms | 5.4 ms |
| Probe 5: return at once | 1.0 ms | 3.9 ms |

The instruction loop is about 7.8 ms of the 11.7, per-pixel setup
(header loads from the program buffer, register clear, epilogue) about
2.9 ms, and texture sampling about 1 ms. Per draw, interpreted draws are
2.5-6x their specialized cost; the full-screen pass `0581D681` goes from
121 to 780 µs. `RSX_SHADER_INTERP_FORCE_ONLY=zonly|small|main`
(measurement) forces only one class of draw: window-sized targets carry
most of the cost (10.2 ms GPU, against 5.1 and 5.4 ms for depth-only and
smaller targets).

| Change, measured against its rollback | Draw time | GPU frame | FPS |
| --- | ---: | ---: | ---: |
| Flat register array + masked writes (`FLAT=1 WMASK=1`, opt-in) | 11.5 ms (11.7) | 13.4 ms | 41.6 |
| No register clear: a 96-bit written mask (`NOCLEAR=0` old) | 11.7 ms (11.9) | 13.5 ms (13.9) | 41.7 (40.6) |
| Probe 3: no `discard` anywhere (renders wrong) | 9.0 ms | 11.5 ms | 44.1 |
| No-discard variant where legal (`NODISC=0` old) | 11.3 ms (11.7) | 13.1 ms (13.5) | 42.1 (41.8) |
| Opcode dispatch as a switch (`SWITCH=0` old) | 10.5 ms (11.3) | 12.4 ms (13.1) | 43.2 (41.1) |
| Early-depth variant (`EARLYZ=1`, opt-in) | 11.3 ms (11.2) | - | 42.8 (43.2) |

- **No-discard variant (`RSX_SHADER_INTERP_NODISC=0`: old).** A shader that
  can discard is depth-tested after it runs, so hidden pixels ran the
  whole interpreter. The probe puts that at 2 ms a frame. A program with
  no KIL drawn with the alpha test off now gets a variant compiled
  without `discard`. Most race draws have the alpha test on, so only 2
  variants were used and the gain is 0.4 ms. Specialized shaders also
  always contain the alpha-test `discard`, but they are cheap enough that
  it costs little there.
- **Switch dispatch (`RSX_SHADER_INTERP_SWITCH=0`: old).** DXC kept the
  opcode `if` chain as compares: an ALU opcode near the end paid about 40
  of them per interpreted instruction. The generator now also emits the
  chain as one `switch` (44 cases in the DXIL).
- **No register clear (`RSX_SHADER_INTERP_NOCLEAR=0`: old).** The clear
  was not the cost the probes suggested; probe 2 still had `discard`.
  Kept, as it is no slower.
- Race screenshots with every draw interpreted are correct after both.

- **Early-depth variant (`RSX_SHADER_INTERP_EARLYZ=1`, opt-in).** A draw
  that can discard but writes neither depth nor stencil gets
  `[earlydepthstencil]`. Measured no faster: the race's alpha-tested
  draws mostly write depth.
- **Source buffer.** The early-depth attribute took the HLSL past the
  backend's 64 KB source buffer, and every variant was refused without a
  message (the first early-depth run used no interpreter at all). The
  buffer is now 128 KB, and an overflow logs `[interp] shader source does
  not fit`.

**Where this leaves the interpreter.** With every draw interpreted, High
Speed Ring runs at 43 FPS, against 54 for specialized shaders (6.3 at the
start). The instruction loop is the remaining cost, about 7 ms of
interpreted draw time a frame. As a stand-in for only the draws whose
pipelines are not ready it is cheap; the next step is making it that
default (plan C).

Specialized shaders take 5.1 ms GPU; the interpreter is now about 3x that
when it draws everything.

## Interpreter speed: 6.3 -> 22.6 FPS with every draw interpreted (2026-11-13)

All runs below force the interpreter on every draw, for both stages:
High Speed Ring FrameTest, 1080p with 2x MSAA, warm private cache.
GPU time and replay time are per-frame medians over the race, read from
the `RSX_HITCH_LOG` trace (`gpu_previous_ms`, `batch_ms`). For
comparison, specialized shaders take 5.1 ms GPU and 7.8 ms replay for
about 1,010 draws.

| Change | FPS | GPU | Replay |
| --- | ---: | ---: | ---: |
| Before | 6.3 | 109 ms | 49 ms |
| Clear only the registers the program names | 7.6 | - | - |
| ...and shade once per pixel (`RSX_SHADER_INTERP_SSAA=0`) | 12.1 | 34 ms | 48 ms |
| ...and copy descriptors from a CPU-only mirror | 22.6 | 33 ms | 8.4 ms |

- **Register clear (`RSX_SHADER_INTERP_REGCLEAR=all`: old).** The encoder
  records the highest temp register a program names. Header word 11
  carries that, plus the export registers, and the shader clears only that
  many instead of 48+48 float4.
- **Per pixel.** `RSX_SHADER_INTERP_SSAA=0` runs the interpreter once per
  pixel on multisampled targets. Unset, it follows `RSX_SSAA`. It is a
  stand-in only until the real pipeline is ready.
- **Descriptor mirror (`RSX_SHADER_INTERP_SRV_MIRROR=0`: old).** Binding an
  interpreted draw copied its texture views out of the shader-visible heap.
  That memory is write-combined and slow for the CPU to read: 39 µs a draw
  (`[interp-cpu]` under `RSX_SHADER_INTERP_STATS`). The per-draw views and
  the interpreter's template are now also written to a CPU-only heap and
  copied from there: 0.29 µs a draw. The rest of an interpreted draw's CPU
  work is about 1.5 µs (encode 0.8 µs).
- **Measured, no faster, kept opt-in or behind a switch:**
  - register-file size variants (`RSX_SHADER_INTERP_REGCLASS=1`): 11.9
    against 12.1 FPS, and three times the pipelines;
  - decoding only the sources an opcode reads (`RSX_SHADER_INTERP_LAZY=0`
    turns it off): 11.6 against 12.0 FPS. That was measured while frames
    were CPU-bound, so it could be re-measured now.
- The vertex interpreter costs almost nothing: forcing only the fragment
  interpreter gave about the same frame rate.
- The race renders correctly with every draw interpreted, including the
  position-list labels.

The HLSL is generated by `scripts/test/gen_fp_interp_hlsl.py` (from
Tourline Prologue; `INTERP_OUT_DIR=../ps3recomp-shaderstamp/libs/video`
writes into the runtime). Offline FXC/DXC checks show the register arrays
shrinking with the size variant, but `dcl_temps 64` is unchanged.

**Next.** The interpreter now costs 6.5x the GPU time of specialized
shaders (33 against 5.1 ms), and the CPU no longer limits it. Still to
try:
- texture sampling through 16x3x3 switch cases (176 sample sites);
- the control-flow stack and the `tc[10]` rebuild in programs without
  flow control;
- re-measuring lazy decode now that frames are GPU-bound.

## Cold frames: shader handoff, offscreen waits served first (2026-11-13)

Branch `feat/shader-interp`, after merging `perf/prologue-texture-pso`
(fast pipeline lookup, placed textures, staging ring, texture LRU).
Measured with High Speed Ring FrameTest races at 1080p, each with a new
empty `RSX_SHADER_CACHE`. The `RSX_HITCH_LOG` traces are read with
`scripts/diag/frame_hitches.py`. There are two runs per side, interleaved
on/off. Run-to-run spread is large, so read pairs, not single runs.

**Correction to the section below.** Its `cache_us` and `driver_us` are
totals over all threads, including preload and race-prewarm helpers, so
they did not show render-thread time. The trace now has frame-thread-only
columns: `rt_cache_us`, `rt_cache_reads`, `rt_driver_us` and
`rt_driver_calls`.
- `rt_driver_us` is 0 in every run: the frame thread makes no driver
  pipeline calls. There is nothing to move there.

**Shader handoff (`RSX_SHADER_HANDOFF`, default on; `=0` old).** Compile
workers now put the finished bytecode in the memory cache before marking
it done. They used to write only the `.dxbc` file, which the frame thread
then read back (and appended to the bundle).
- Frame-thread shader reads went from 361/407 reads (0.40/0.37 s) to 0/2.
- Stutter did not change measurably: excess over 50 ms was 4.64/4.09 s on
  against 4.30/4.11 s off.

**Offscreen waits served first (`RSX_PSO_WAIT_PRIORITY`, default on; `=0`
old).** The pipeline worker serves the lowest `serial` first. A pending
job's serial was renewed on every lookup, so the GT5 offscreen wait loop
(`RSX_PSO_WAIT_OFFSCREEN_MS`), which looks every 1 ms, kept sending the
job the frame was blocked on to the back of the queue. Now:
- pending jobs keep their place;
- while the frame thread waits, that draw's shader compile and pipeline
  job go to the front of their queues.

The new trace columns `offwait_us` and `offwaits` count every wait. The
`[PSO] ... waited` log line stops after 16 waits.

| Run | Offscreen wait total | Long frames from the renderer (batch ≥ 50 ms) | Worst renderer batch |
| --- | ---: | ---: | ---: |
| on 1 | 0.15 s (7 waits) | 29, excess 6.5 s | 256 ms |
| on 2 | 0.94 s (62) | 12, excess 1.7 s | 361 ms |
| off 1 | 4.74 s (123) | 20, excess 5.9 s | 722 ms |
| off 2 | 1.99 s (77) | 17, excess 2.5 s | 524 ms |

- Offscreen waiting falls 2-30 fold, and the worst renderer frame falls
  from 524-722 ms to 256-361 ms.
- Total excess is mixed. Run "on 1" had an unusual stretch with 270 shaders
  queued in one frame, and its long frames there are mostly `pre_ms` and
  `pso_ms`.
- Frames whose replay batch was short but whose interval was long, up to
  1.35 s and seen both on and off, are loading-time gaps outside the
  renderer. They are not counted above.

**Fragment HLSL built once per key (`RSX_FP_MEMO`, default on; `=0`
old).**

`RSX_PSO_TIMING` split a cold run's frame-thread pipeline misses as
follows:

| Part of the miss | Time over the whole run |
| --- | --- |
| HLSL text | about 0.86 s |
| Bytecode | under 0.1 s |
| Driver work | under 0.1 s |

The HLSL costs 0.3-0.5 ms a miss. There were about 2,400 misses for about
500 compiles, because a new pipeline rebuilt the same text at first sight,
again when its shader finished, and again when its pipeline did.

Now a key that was pending keeps its shader's source hash. When it
finishes, the key takes the bytecode from the memory cache (the handoff
above) and goes straight to the pipeline description. This rests on the
same assumption as the pending table and the pipeline cache: the key
decides the shader. Two cold runs per side, interleaved:

| Run | Frame-thread HLSL | Rebuilds skipped / fell back | Renderer long frames | Excess | Worst batch |
| --- | ---: | ---: | ---: | ---: | ---: |
| on 1 | 0.76 s | 1,649 / 8 | 17 | 2.76 s | 428 ms |
| off 1 | 2.19 s | - (15,429 rebuilds) | 30 | 4.74 s | 709 ms |
| on 2 | 0.59 s | 1,634 / 7 | 12 | 1.82 s | 347 ms |
| off 2 | 1.00 s | - (2,084 rebuilds) | 18 | 2.76 s | 402 ms |

- Every pair improves.
- Race shots from both "on" runs are correct: mirror, HUD, and the
  position-list labels drawn into offscreen targets.
- "Off 1" rebuilt finished keys 15,429 times, so in some runs a key falls
  through every frame.

**The rest of the first build was a file write (`RSX_SHADER_PROFILES_ASYNC`,
default on; `=0` old).** `RSX_PSO_TIMING` now splits the fragment HLSL
time. In one cold run with 898 full builds the split was:

| Part of the build | Time |
| --- | ---: |
| Decompile | 88 ms |
| Text rewrites | 61 ms |
| Sampler map | 2 ms |
| Before the decompile | 464 ms |

The time before the decompile was `fp_profile_record`. For each new
source profile (the offline preparation's input), it created directories,
wrote a temporary file and renamed it, all on the frame thread. Its
"seen" list is per run, so warm runs paid this too. A background thread
writes them now; all 256 profile files are still written.

Finished pending vertex programs also take their bytecode from memory now
(`RSX_VP_MEMO`, default on; `=0` old), and their pending table holds 1024
instead of 256 entries. Vertex decompiles turned out cheap: 3-20 ms in a
cold run, not the 1.3 ms each that an old comment says.

Two cold runs per side, interleaved; "off" sets both switches to 0:

| Run | Frame-thread fragment HLSL | Renderer long frames | Excess | Worst batch | Offscreen wait in them |
| --- | ---: | ---: | ---: | ---: | ---: |
| on 1 | 0.18 s | 11 | 1.24 s | 298 ms | 0.77 s |
| off 1 | 0.61 s | 15 | 3.43 s | 682 ms | 2.71 s |
| on 2 | 0.19 s | 14 | 1.59 s | 306 ms | 1.22 s |
| off 2 | 0.54 s | 12 | 1.58 s | 392 ms | 1.00 s |

Moving the decompile itself to the workers would save at most about
150 ms a cold run, so it is not worth the refactor.

**Interpreter for offscreen targets only (`RSX_SHADER_INTERP=offscreen`,
off by default).** Offscreen pipeline waits are now most of the remaining
renderer stutter. Those targets are small (labels, probes, reductions), so
the interpreter is cheap there even at its present per-pixel cost.

The new mode interprets only pending draws into small offscreen targets.
In two cold runs per side it removed the waits: 0.14/0.09 s against
1.17/1.02 s. But renderer excess rose to 2.24/2.85 s, against 1.61/1.09 s
with the mode off.

The cause is the interpreter's own pipelines. Without
`RSX_SHADER_INTERP_PSO_ASYNC`, each one is created on the frame thread at
first use: 36 pipelines blocked for 1,172 ms in total (worst 219 ms), and
in the other run 6 blocked for 120 ms. Every interpreter pipeline must
therefore be prepared before play (learned classes; the startup prep needs
paired mode) before this mode can help. It stays off.
- The interpreter speed-ups come from the research note
  (`scratch/ubershader-research.md`, untracked). In order:
  - clear only the registers a program uses, and add size-class variants;
  - shade once per pixel, not per sample;
  - index samplers instead of switching over them;
  - precompile the interpreter pipelines at startup;
  - profile first in Nsight Graphics.

## Shader interpreter ported; what a cold frame actually waits on (2026-11-13)

Goal: make shader compilation and pipeline creation stop causing stutter,
with interpreter shaders ("ubershaders") so that new content never waits.

**Port.** GT5 Prologue's interpreter overlay (origin/main, Phase 224) is now
in GT5's runtime patch. It covers fragment and vertex stages, paired
pipelines, the per-frame budget, and disk/async interpreter pipelines.
- New files: `libs/video/rsx_fp_interp*`, `rsx_vp_interp*`. Four backend
  hunks were merged by hand.
- GT5's offscreen pipeline wait (`RSX_PSO_WAIT_OFFSCREEN_MS`) now runs only
  when the interpreter has not drawn the draw.
- The interpreter's `ps_5_1`/`vs_5_1` shaders go through DXC when DXC is on,
  because one pipeline cannot mix DXBC and DXIL.
- New for GT5: paired interpreter classes (native state only) are learned in
  play into `warmup-v1/interp-classes-v1.txt` and prepared at the next start
  (`interp_prewarm`; `RSX_SHADER_INTERP_LEARN=0` off). Prologue embedded its
  starter's classes instead.
- Everything stays off unless `RSX_SHADER_INTERP` / `RSX_SHADER_INTERP_VP` are
  set (`1` while a shader is pending, `force` for every draw).

**Measured.** High Speed Ring `-FrameTest`, 1080p defaults, DXC, a private
cache. The trace is `RSX_HITCH_LOG` over the whole run. "Excess" is the time
above 50 ms summed over frames longer than 50 ms. The NVIDIA driver's own
shader cache was warm from earlier runs on this route, so "cold" is cold for
our cache only.

| Run | FPS | p99 | Max | Frames > 50 ms | Excess | GPU in those frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Cold, interpreter off | 53.6 | 33.1 | 649* | 59 | 4.5 s | 1.1 s |
| Warm, interpreter off | 54.0 | 33.2 | 403* | 61 | 2.0 s | 0.7 s |
| Cold, interpreter for pending (both stages, paired, async) | 54.1 | 31.2 | 433* | 58 | 3.9 s | 2.5 s |
| Interpreter forced on every draw | 6.2 | 236 | 244 | 1,085 | | |

\* Over the whole trace; the FrameTest window's own maxima were 149, 71 and
114 ms.

What it says:
- **Cold content adds about 2.5 s of excess on this route, almost all
  render-thread CPU work, not waiting for the background compiler.** Over
  the long frames, cold minus warm is:
  - draw recording (shader key and HLSL work): +1.5 s;
  - reading freshly compiled bytecode back from disk: +0.6 s;
  - driver calls on that thread: +0.15 s.
- **Warm still has 2.0 s of excess.** Much of it is texture uploads and
  creation (about 130 MB and 1,200 allocations inside the long frames). The
  placed-texture/ring work on `perf/prologue-texture-pso` (Phase 47) targets
  this.
- **The interpreter helps only a little.** It cut excess by 0.6 s and the
  worst frame from 649 to 433 ms, but GPU time in the long frames rose from
  1.1 to 2.5 s.
- **Forced on every draw it is about 160 ms of GPU a frame (6 FPS).**
  Prologue measured 79 ms, never found the cause, and needs a GPU profile.
  Until the interpreted pixel cost falls by an order of magnitude, it can only
  cover a budgeted handful of pending draws. It cannot be the frame's
  renderer.

Next, in order of measured payoff:
1. Merge `perf/prologue-texture-pso`: fast lookup and texture placement.
2. Take bytecode reads and driver calls off the render thread: hand
   compiled bytecode over in memory instead of re-reading it.
3. Profile the interpreter pixel shader before relying on it.

## Pipeline growth per track and car: no saturation (2026-11-13)

Question: would scripted race runs through every track (Prologue's content
sweep) give GT5 a starter set of a manageable size? `scripts/test/gt5_sweep.ps1`
runs race routes one after another into one private cache and counts new
pipeline recipes per run. `gt5boot.ps1 -Route race` now takes `-Track <n>` and
`-Car <n>` (Rights on the track and car lists, `Get-GT5RaceRoute`). Selection
is open loop, so the shots confirm what each run reached. Each route idles
40 s after the race start at 1080p defaults (no throttle).

| Run | Route | New pipelines | Race set after | Badge (s) |
| --- | --- | ---: | ---: | ---: |
| sw1-1 | High Speed Ring, first car (cold) | 834 | 775 | 29.9 |
| sw1-2 | Track 6, Eiger Nordwand in rain | 614 | 1,080 | 33.3 |
| sw1-3 | Stalled at the main menu (menu content only) | 647 | 1,080 | 13.0 |
| sw1-4 | Track 2 | 903 | 1,454 | 36.3 |
| sw1-5 | Track 3 | 833 | 2,256 | 40.6 |
| sw1-6 | High Speed Ring again (control) | 60 | 2,256 | 10.2 |
| sw1-7 | High Speed Ring, car 3 | 1,245 | 3,477 | 46.2 |

- **Each new track adds 600-900 pipelines, with no sign of levelling off**
  after four tracks.
- **A different car on a known track added 1,245**, more than any track did.
  Opponents follow the player's car class, so a car change brings a new
  field of cars. With GT5's ~1,000 cars, a car sweep has no practical end.
- **The control repeat added 60**, and its badge time (10.2 s) matches the
  earlier warm run (13.1 s). A route the cache has seen is served.
- **The shared race set is not built for this.** It reached 3,477 pipelines
  after six races, and each race load prepares all of it within one
  30-second wait budget, up to the 8,192 resident cap. A sweep of every
  track would overflow it. Per-track race sets would be needed first.

The sweep retries a run once when it stops before the race start (sw1-3).
Not done: the full-track sweep and per-track race sets.

## Building driver pipelines from the disc: measured, not worth it (2026-11-13)

Follow-up to the section below. That one showed that compiled shaders alone
do not shorten the wait, because the cost is driver pipeline creation. This
section asks whether the disc predicts the *pipelines*. A pipeline is a
vertex shader, a pixel shader and a render state, so the disc must supply
the (vertex program, fragment program) pairs.

**Render states are predictable.** In a cold High Speed Ring run
(`pc-pairs`), 932 pipelines use 162 vertex shaders, 391 pixel shaders and
90 render states (input layout included). Four states cover about 75% of
the pipelines. Most pixel shaders are used in exactly two states that
always appear together.

**The disc stores pairs, but not the ones the race uses.**

- SHDS has a second program table (header +0x18 count, +0x20 table, 0x28-byte
  records). These are vertex programs: a header whose word at +0x10 is the
  microcode offset (0x30), then microcode ending in the VP END bit.
- Shader definitions (+0x16 count, +0x1C table, 0x0C each) name a
  vertex-program index (+0x08) and a fragment-program index (+0x0A).
- The executable and `GT.VOL` hold 16,848 tables, 5,012 vertex programs,
  30,639 fragment structures and 88,596 defined pairs.

Live pairs come from `RSX_FP_CATALOG` (diagnostic; it now also writes
`vp_<hash>.bin` and `pairs-v1.txt`). They were compared with
`scripts/diag/pair_coverage.py`:

| Of 304 live (VP, FP) pairs | Covered | Pipelines to build (before states) |
| --- | ---: | ---: |
| Vertex programs on disc | 162 of 162 (100%) | |
| Fragment programs on disc | 181 of 241 (75%) | |
| Both programs on disc | 204 (67%) | |
| Same SHDS table, any combination | 183 (60%) | 7.6 million |
| Defined together by a shader definition | 73 (24%) | 88,596 |

The engine combines vertex and fragment programs at run time, beyond what
the definitions say. Reading the two definition fields the other way round
gives 50, not more.

Building the 88,596 defined pairs in the four common states would be
about 350,000 driver pipelines. At about 17 KB a blob that is roughly 6 GB,
and at the ~20 ms per creation seen in cold runs it is hours of building.
It would cover at most about 18% of a first visit's pipelines (24% of pairs
× 75% of states), which is at most about 3-4 s of the 19 s that pipeline
creation adds (31.9 s cold against 13.1 s warm). The exact pixel-shader
variant also depends on learned state profiles, so the real figure is
lower. Not built.

Unchanged: first visits learn their pipelines, and the race pack and
Before start serve them from then on. The unpacked volume was deleted; the
disc hashes (no program bytes) remain in ignored `scratch/pc-pairs/`.

## Offline disc shader pass for GT5: measured, not needed (2026-11-13)

Question: does GT5 need Prologue's offline precompiler run over the whole disc
(`scripts/precompile_shaders.py` with its asset enumeration), or Prologue's
later pipeline templates (Prologue Phases 140-197)? Measured on the High Speed
Ring race route (`gt5boot.ps1 -Route race`, DXC, 1080p defaults).

**Enumeration works on GT5.** GTToolsSharp 5.3.5 (external, needs the .NET 10
runtime; the portable runtime zip with `DOTNET_ROOT` is enough) unpacks the
12 GB `GT.VOL` (41,036 files, 25 GB, about 4 minutes) and the 1.04 installed
`PDIPFS` (19,026 files, 17 GB). The extractor's SHDS reader works unchanged:

| Source | Records | Distinct payloads |
| --- | ---: | ---: |
| Executable (`input/EMAIN.ELF`) | 212 | 203 |
| `GT.VOL` | 270,038 | 48,946 |
| Installed 1.04 data | 159,169 | 43,696 |
| All, by structure (constants ignored) | | 30,658 |

That is about six times Prologue's 8,142 payloads.

**Coverage of what the game actually used.** A cold-cache route
(`RSX_SHADER_CACHE=<empty>`, `RSX_FP_CATALOG`) used 198 distinct fragment
programs. `scripts/diag/fp_coverage.py` matches them by the renderer's
structural identity:

| Catalogue | Route programs found |
| --- | ---: |
| Executable only | 25 / 198 (12.6%) |
| Executable + `GT.VOL` | 138 / 198 (69.7%) |
| + installed 1.04 data | 138 / 198 (no gain) |

The other 60 are built or modified at run time, as in Prologue (55 of 58
there).

**What the precompiler could save at best.** The cold route compiled 946
shaders (689 pixel, 257 vertex) and created 834 driver pipelines. The offline
pass prepares fragment (pixel) shaders only. Its upper bound was measured
directly: the same route with every shader of the cold run already compiled,
but no pipeline files or recipes.

| Run | "Compiling shaders" badge, total | Race start after menu |
| --- | ---: | ---: |
| Cold, nothing cached | 31.9 s (30 showings) | 61.7 s |
| Every shader compiled, no pipelines | 32.0 s (26) | 58.5 s |
| Already played: shaders, pipelines, recipes | 13.1 s (15) | 61.5 s |

Even perfect shader coverage, vertex shaders included, leaves the badge time
unchanged: first-run waiting is driver pipeline creation (and learning the
recipes), not shader compilation. NVIDIA's own driver cache was warm for the
second and third runs, so a real first run is, if anything, more
pipeline-bound. Single runs; AI and car choice vary between them.

**Conclusion.** A disc-wide fragment pass is not worth adding to GT5: it covers
70% of programs but would not shorten the measured wait. Prologue's pipeline
templates aim at the real cost (driver pipelines before the first draw), but
Prologue's own record after ~60 phases still shows no consistent stutter
reduction (its `docs/shader-precompile.md`, item 1); the learned recipes, race
pack and Phase 44's before-start pass already cover replayed content here.
Kept: `scripts/diag/fp_coverage.py`. The unpacked trees were deleted; the
catalogues (game-derived) stay in ignored `scratch/`.

## Phase 44 - Shader preparation before start and a GPU driver stamp (2026-11-12)

Two ideas taken from the Resistance: Fall of Man port's renderer (MIT; read
for the idea, no code copied; its `shaderscan` tool is GPL-2.0 and was not
read). Runtime change: `patches/incremental/gpu-stamp-before-start.patch`,
also folded into the main patch.

**Preload known shaders > Before start** (`RSX_SHADER_WARMUP_STARTUP=1`;
F1, launcher manifest, `shader_warmup_before_start`; default off). The
learned menu set, then the learned race set (from `race-pack-v1.bin` when it
matches) are prepared on `RSX_SHADER_WARMUP_THREADS` helpers (default:
logical CPUs - 1, max 32) while the guest is held, with a "Preparing
shaders N / M" badge (`g_rsx_startup_prep_done/total`,
`src/gt5p_shaderbusy.cpp`). It is Prologue Phase 88's blocking preload
(still `RSX_SHADER_WARMUP_BACKGROUND=0`) made parallel and ordered by the
learned sets instead of one thread walking every recipe in hash order. The
same recipe path as the race prewarm helpers (`pso_race_recipe`); recipe
maintenance runs first, once (the worker then skips it). The background
startup pass is not queued after it; nothing learned is left for it.

**GPU/driver stamp** (`RSX_PSO_GPU_STAMP=0` off). `<cache>/gpu-stamp.txt`
holds vendor, device, subsystem, revision, the user-mode driver version
(`CheckInterfaceSupport(IDXGIDevice)`) and name, plus `since=`, when that
stamp was first seen. A first stamp is written with `since=0` (older blobs
are of unknown origin; the driver still judges them). When the stamp
changes, blob files (`pso_*.bin`) and `race-pack-v1.bin` last written before
`since=` are not read: the pipeline is rebuilt and the file replaced, and
the first race load rewrites the pack. One attribute query per blob open,
and only after a recorded change. The changed run also does the before-start
preparation once (`RSX_PSO_GPU_STAMP_PRELOAD=0` leaves it to the
background). F8 reports carry a `GPU stamp:` line.

**Measured** (RTX 4060, driver 32.0.16.1088, this worktree's cache: 2015
menu + 826 race recipes; HSR route, `gt5boot.ps1 -Route race`):

| Run | Mode | Preparation | Notes |
| --- | --- | --- | --- |
| `ss-bg` | background (default) | 2839 in 10.4 s, beside boot | race gate: pack, 0 ms |
| `ss-bs` | before start, 11 threads | 2838 in 0.375 s, guest held | warm blobs; race index had grown by 2, so files, not pack |
| `ss-drv1` | stamp edited to an older driver (scratch copy of the cache) | forced: 2841 in 4.5 s, 11 threads | 48.3 s of driver time; 0 blobs read; old pack skipped, rewritten after the race load; badge shown 4.0 s |
| `ss-drv2` | next run, same copy | background, no forced pass | new pack hits; driver time 2.0 s (blobs read again) |

All four reached `RaceStart` with the same milestone spacing. **Limit:**
`ss-drv1` faked the change, so NVIDIA's own disk cache still knew these
pipelines; after a real driver update each one compiles cold and the pass
takes longer. Not measured: a real driver update, CPUs with few cores (the
thread count is cores - 1, at least 1), FXC's cache folder.

**Tests:** `scripts/test/gpu_stamp.py` (new; WARP, six processes over one
scratch cache: learn, same driver, changed driver, the run after, off switch,
empty cache), `race_prewarm.py`, `pso_async.py` (stamp stubs added),
`recomplauncher_manifest.py`, `settings_test.ps1` (three-way choice),
`debug_export.ps1`: all pass. `shader_warmup.py` targets Prologue's
`gt5p.exe` and was not run.

**Not done:** the replay's redundant-state filter (the other idea from the
same review) is separate work.
## Phase 47 - Prologue renderer ports: fast pipeline lookup, placed textures, staging ring, texture LRU (2026-11-13)

Branch `perf/prologue-texture-pso`. Four Tourline Prologue renderer changes (Phases 221 and 223) were
measured on GT5 first, then ported where GT5 pays the cost. Phase 46 is taken on another branch.

**Method.** `gt5boot.ps1 -Route race -FrameTest` (High Speed Ring, 60 s FrameTest), `GT5P_NO_SETTINGS=1`
(720p, 4x MSAA, DXC), one private cache (`scratch\cache\base`) warmed by a menu run and a race run.
Every run adds `RSX_PSO_TIMING=1 RSX_TEXUPSTAT=1 RSX_HITCH_LOG=<fresh csv>`. Long frames come from the
hitch trace (display intervals, cumulative columns differenced), counted from the RaceLoad milestone.
"Excess" is the time above 33.4 ms in intervals over 50 ms. Working set is `gt5.exe`'s, sampled every 2 s
over the whole run. FrameTest FPS spread between identical runs is about 1 FPS here; working set spreads
about 300 MB. Readers: `scratch\table.py`, `scratch\hitch_sum.py` (untracked, local).

### What GT5 paid before (baseline build, run m0a)

| Frame | Interval | Pipeline lookup | Texture creation |
| --- | --- | --- | --- |
| Grid | 246 ms | 27 ms | 80 ms (166 textures + 168 staging buffers) |
| Race start | 182 ms | 9 ms | 74 ms (286 + 289) |

Texture creation (a committed texture and a committed staging buffer each, about 0.26 ms a pair; GT5's
own pool from Phase 29 rarely holds a texture of the same description at these moments) was the larger
race-start cost; pipeline lookup was smaller than Prologue's 86 ms but not negligible. After boot the menu
spent 1.3-1.8 s rebuilding HLSL for 7,300-12,500 pipeline misses in its first 5 s.

### 1. Fast pipeline lookup (`RSX_PSO_FAST_LOOKUP`, default on)

Ported from Prologue `59cf049`/`6ffde70` (learned-in-play only; GT5 has no offline preparation that
would write the table). A persistent table maps a session-independent key to the native pipeline hash the
full path produced; a miss whose mapped pipeline is resident in the prepared set uses it directly, without
rebuilding HLSL or finding DXBC. File: `<cache>/<compiler dir>/warmup-v1/fp-lookup-gt5-v1-<tag>.bin`.

- **Key:** fragment program structural identity, FNV-1a 64 of the vertex shader's bytecode, and every field
  of the in-memory pipeline key: blend, colour mask, target count and format, `exp32`, cull, stencil word
  (including the no-depth bit), texel-addressing mask, `cube_mask` (cube units, output gamma and the MSAA
  sample count in bits 16-19), vertex attribute mask, sampler key, gamma/shadow/unnorm-high masks (border
  cube and volume units are in these).
- **Tag** (a different tag starts an empty table): engine executable size and write time, DXC or FXC, the
  guest root signature hash, `rsx_ultrawide()`, native render height, high precision, and every `RSX_`,
  `FP_`, `VP_` environment value plus `CMASK_FORCE`, `CULL_*`, `DEPTH_OFF`, `PSO_DSV_ALWAYS`,
  `GT5P_ULTRAWIDE*`, `GT5P_RESOLUTION`, `GT5P_RENDER_NATIVE`. Texture, cache, preparation and diagnostic
  names are left out (`fplk_env_ignored`). The warmup directory is already per compiler.
- **Safety:** only a pipeline resident under the current root signature and bytecode can be returned
  (`pso_warm_get`), so a stale or absent mapping falls back to the full path. Race membership is still
  learned on a fast hit. `RSX_PSO_FAST_LOOKUP=2` is a check mode: the full path always runs and each
  existing mapping is compared with the hash it produces. **Check run fchk: 1,140 mappings compared, 0
  mismatches.**
- Writes: every 20 s with at least 64 new entries, from a short-lived thread, and at shutdown.
  `[fast-lookup]` every 5 s. `RSX_PSO_FAST_LOOKUP=0`: no reads, writes or lookups.

| Runs (textures at new defaults) | >50 ms frames | Excess | Lookup in those frames | Worst three | FPS | p99 |
| --- | --- | --- | --- | --- | --- | --- |
| on: fon1, fon2, fon3 | 7, 9, 6 | 421, 477, 400 ms | 8, 10, 7 ms | 141/128/127, 148/133/127, 140/130/120 | 55.2, 55.4, 54.4 | 29.9, 29.1, 30.7 |
| off: foff1, foff2 | 12, 10 | 600, 574 ms | 49, 64 ms | 171/129/127, 178/150/129 | 55.4, 55.2 | 29.9, 29.6 |
| learning run fl0 (table empty) | 8 | 621 ms | 111 ms | 264/136/129 | 54.9 | 29.5 |

The grid frame drops from 171-178 ms (off) to 128-148 ms (on), with 1.5 ms of lookup instead of 23-79 ms.
Steady-state FPS and p99 are unchanged. About 510-550 lookups hit per race.

**Menu after boot.** Boots land on one of two menu states: a light one (about 9 s to Arcade) and a heavy one
(about 14 s, ~35 frames over 100 ms). In the light one the table removes most of the cost: excess 2,987 ms
(foff1) against 123-395 ms (seven runs with the table), lookup 1,512 against 71-113 ms. The heavy one is
not helped: fon4 (on) 9,892 ms against m0a 9,683 and foff2 10,219 (both off). Its pipelines are in the
table but were not in the resident prepared set then (`not-resident` 32,000), so every lookup fell back.
Why the menu set is not resident in that state is open.

### 2. Placed textures and a staging ring (`RSX_TEX_PLACED`, `RSX_TEX_RING_MB`, default on)

Ported from Prologue `aa98847`/`6ffde70`, around GT5's own texture pool, which stays as it is:

- Textures are placed resources in 64 MB default heaps (`RSX_TEX_HEAP_MB`), two made at the first upload
  (`RSX_TEX_HEAP_PRE`), one more whenever less than a heap is free, at most 32 (`RSX_TEX_HEAP_MAX`). First
  fit with coalescing, 4 KB alignment for small textures when the driver accepts it; anything else is
  committed as before. **GT5 change:** a released texture's range returns to its heap only at the next
  batch start, after the GPU wait, so a placement later in the same batch never aliases memory an earlier
  draw of that batch reads (a slot's texture can be replaced in the batch that used it). GT5's pool parks
  placed textures like committed ones; its dropped textures release through the heap.
- A texture without its own staging buffer stages through one persistently mapped 64 MB upload buffer,
  reset at the batch start after the GPU wait. An upload that does not fit, or a slot that still has its own
  buffer, uses the per-slot buffer and GT5's staging pool as before. Peak use was 54.6 MB, no fallbacks.
- `[tex-heap]` every 5 s with `RSX_TEXUPSTAT=1`. A race made 4 heaps (13 ms in total) and placed about
  1,400-2,300 textures (50-76 ms in total for the whole run).
- Rollback: `RSX_TEX_PLACED=0` (committed textures), `RSX_TEX_RING_MB=0` (per-slot staging).

| Runs (fast lookup on) | >50 ms frames | Excess | Texture creation in those frames | Worst three | Race-start frame |
| --- | --- | --- | --- | --- | --- |
| on: fon1-fon3 | 6-9 | 400-477 ms | 9-13 ms | 140-148 / 128-133 | 85 ms (talloc 3 ms) |
| off: toff1, toff2 | 12, 13 | 767, 754 ms | 267, 261 ms | 202/173/149, 207/175/134 | 173-175 ms (talloc 82 ms) |

Working set did not separate: toff1 1,848 MB and toff2 2,105 MB median against 2,126-2,255 MB for the
on runs; the ring (64 MB system memory) is inside that spread. Race screenshots (road, signage, crowd,
mirror, HUD) render as with committed textures.
Test: `scripts/test/texture_heap_alloc_native.py` (ported) compiles the real allocator: 157,758 random
operations, 39,506 of them deferred releases. It checks for no overlap and no reuse of a pending range,
that alignment and free bytes hold, and that everything coalesces back to one range per heap.

### 3. Texture LRU (`RSX_TEX_LRU`, now default on)

Already ported in GT5 Phase 33 and off. Measured with the other two on:

| Runs | FPS | p99 | Excess | Worst three | Textures made | Working set median |
| --- | --- | --- | --- | --- | --- | --- |
| LRU: lru1-lru4 | 55.4, 55.3, 54.2, 54.1 | 28.9, 27.5, 29.3, 30.1 | 475, 410, 512, 416 ms | 128-130 / 155 | 2,405-2,430 | 1,859-2,165 MB |
| default then: fon1-fon5 | 55.2, 55.4, 54.4, 54.2, 54.8 | 29.9, 29.1, 30.7, 31.3, 30.0 | 400-708 ms | 131-284 | 11,356-18,119 | 1,874-2,255 MB |

The same FPS, p99 about 1 ms lower, 80% fewer texture creations, and no change in working set: made default.
lru1 and lru3 have FrameTest maxima of 83 and 104 ms; the 104 ms interval had a 9 ms replay batch with no
texture creation, so the time went outside the renderer. Rollback `RSX_TEX_LRU=0`.
`texture_slot_policy_native.py` passes both modes.

### 4. Learned sets after an MSAA change: measured, not ported

On a copy of the warm cache (learned at the default 4x), two races at `RSX_MSAA=2`:

- ms2a: the race prewarm still prepared the 824 learned 4x pipelines (3.25 s, from files: the pack no
  longer matched), none usable. Grid frame 272 ms (lookup 72 ms), race start 131 ms (22 ms), excess
  733 ms, about 240 pipelines made on demand: like a learning run.
- ms2b: GT5 learns race membership in play (`pso_race_learn`), so the race set already had 1,174 members
  (both counts) and prepared them in 234 ms; grid 123 ms, lookup 9 ms in long frames. A 1.3 s stall
  75 s into ms2b had a 4 ms replay batch (outside the renderer) and is not counted against this.

So GT5 loses the warm set only for the first race after an MSAA change. Prologue's fix lives in its
offline preparation helper (`msaa_pipeline_map.py`), which GT5 does not have. A runtime re-target in
recipe and pack preparation would save that one race; not done. The other count's members stay in the
index until the 14-day prune.

### Final defaults

final2 (all defaults, no switch set, table warm): 55.3 FPS, p99 27.8 ms, max 35.3 ms, 6 frames over
50 ms (excess 437 ms), grid frame 125 ms (lookup 1.3 ms); the race start is no longer among the long
frames. No PSO failures, empty textures or device errors in the logs.

Open: the heavy menu state (pipelines not resident); the remaining ~120-160 ms frames at race load
(about 115-145 ms of replay with no lookup or texture cost) and the grid (65 ms of texture work).
Measured on one route, one save, 720p/4x and this machine's GPU only.

## SPU DMA/channel fast paths: live acceptance and A/B (2026-11-13)

Adapted Ascension-R's inactive-diagnostic gate and context-only MFC channel
paths for GT5. `SPU_DMA_FAST=0` rolls back; `SPU_DMA_DIAG=1` forces original
probe checks. Existing validation, coherency, copies, hooks and watchdogs stay.
Native state/diagnostic parity checks and production channel compilation pass.

Built the existing non-PGO Release target and ran one `gt5.exe` at a time,
with `PS3_VERBOSE=0`, DXC, 720p/2x MSAA and VSync off. Existing shader caches
were retained; neither shaderstamp checkout was accessed. The audio thread
waited for the live run slot. Boot/menu, car list, HSR, Eiger rain and the
opening movie passed short visual checks, with no crash/device-loss/stall
reports. Not a full playthrough or audio acceptance.

- HSR, on/off/off/on, 60 s each after 20 s: off 51.088/53.016 FPS;
  on 53.256/53.251. Median 52.052 -> 53.254 (+2.3%); late frames
  30.1% -> 24.1%, p99 34.23 -> 34.77 ms. The off spread exceeds the
  median difference, so the exact gain remains preliminary.
- Eiger rain, one 60 s off/on pair after a separate warmup: 48.427 ->
  50.925 FPS (+5.2%). Inside Phase 45's ~5 FPS spread; needs repetition.
- Car list, one 40 s off/on pair: 48.853 -> 48.939 FPS (+0.2%, neutral).

The fast paths remain enabled with rollback. Details, executable hash,
reproduction and limits: [dma-fastpaths.md](dma-fastpaths.md).
`gt5boot.ps1` now waits for other games and only stops its own child; it also
writes precise sample-window JSON. Evidence is ignored under `scratch/pv/dma-*`
and `scratch/dma-live/`. Pending audio changes are separate.

## Audio live validation: corrupt game PCM contained, movie output restored (2026-11-13)

The reported silence is reproduced. With `PS3_VERBOSE=0`, menu, opening
movie and High Speed Ring routes all produce NaNs in port 0's guest PCM
and in mixed output when containment is disabled. The ring advances;
Windows opens the Razer Barracuda X output, unmuted at 77%, with the GT5
session unmuted at 100%. Its session meter reads zero with invalid PCM.
A menu comparison with `GT5P_AUDIO_NATIVE=0` produces the same invalid
pattern as native audio: this is **not isolated to native FMA**.

The old diagnostics called this 0% silent because `NaN != 0`; peak
comparisons also ignored NaNs. `AUDIO_RATE` / `AUDIO_PEAK` now report finite
signal separately from input/mixed NaN and infinity counts, including port
numbers in bounded error logs. COM, enumerator, default-device and device-ID
startup failures now include operation/HRESULT, with bounded retries.
Debug exports include the peak, containment and no-audio switches.

**Containment, not the upstream repair.** Merely replacing individual NaNs
left a clipped 6 kHz pattern; that version was tested privately and rejected.
The shipped default excludes a corrupt port's entire block from the sum,
while still clearing/consuming its ring and notifying the game. Healthy
ports remain intact. A final output check clears any remaining nonfinite
results. `AUDIO_NONFINITE_SCRUB=0` restores propagation for diagnosis.

- Menu and race rollback recordings contain NaNs in half the output samples
  in their final 20 s; the movie rollback does too. RaceStart was reached
  at 81.2 s in the raw race run, followed by 30 s of capture.
- Contained menu output is finite silence: 0 NaNs/infinities, peak/RMS 0.
  **Menu music and race sound are not repaired**; port 0 still produces bad
  data. Containment prevents that bad data from corrupting other audio.
- Contained opening-movie output has 0 NaNs/infinities, final-20-s peak 0.732,
  RMS 0.0773 and near-zero channel means. The live Windows session meter is
  nonzero (e.g. 0.364). This verifies a healthy movie signal reaching Windows,
  not a subjective listening assessment or picture-playback acceptance.

All launches waited for the DMA owner's handoff and checked for existing
`gt5.exe` processes. The runner only stops its own child. Functional runs
used `PS3_HEADLESS=1`; no shaderstamp tree was modified, and no cache was
moved or deleted. The private candidate reuses the DMA-validated build
objects with only its audio object replaced. Final containment candidate
SHA256: `57AD6D5E7D54396FE4EF76E3D00877F1A37EC0DA6D54A51D7F938E1245B3CAE5`.
The normal Release executable was then rebuilt from the same audio source
and updated debug exporter: SHA256
`90307D9FF504B0164540D24935DA9F16BB32BA2DFAD4B18AE4C3B1BD7CEF8F8E`.
Its final movie smoke test left `AUDIO_NONFINITE_SCRUB` unset (default on):
0 output NaNs/infinities, final-20-s peak 0.683 and RMS 0.0764. The contained
race reached RaceStart at 80.7 s and captured about 30 s thereafter; it too has
0 output NaNs/infinities, but remains silent because port 0 is corrupt.
Raw recordings, per-run flags/hashes, logs and meter readings are ignored
under `scratch/audio-live/` and `scratch/pv/audio-*`.

**Regression checks.** The jitter predicate now inspects every channel and
sample; its old stride skipped stereo's right channel and seven surround
channels. `audio_silence.py` passes 5,120 single-sample cases. The real mixer
in `audio_health.py` preserves healthy ports, drops a corrupt port containing
both NaNs and finite garbage, checks infinity handling and rollback, and
verifies startup HRESULTs/rate limiting with fake COM (no device changes).
The full compatibility patch applies to a private pinned baseline and
`setup_runtime.py --check` verifies the installed runtime. Debug-export
integration checks include the new environment fields.

A private arithmetic trace saw reciprocal estimates of zero and invalid
filter state in image 14 (`jFDFFAAC1`); these observations do not establish
which operation first corrupts the audible PCM. Some exponent-255 register
patterns are SPU extended-range intermediates. The next investigation is
state capture/replay through the output/DSP chain, rather than assuming
hardware FMA or the Windows device caused it. Details: [audio.md](audio.md).

## Profile-guided release builds (2026-11-13)

`scripts/release/clean_build.py --profile <profdata>` makes the player ZIP
profile-guided; `release.ini` records `pgo_profile_sha256`. clang now names
every function the profile has no record of (`pgocc.py` adds
`-pgo-warn-missing-function`). The build fails if any function with counts
changed (limit 0) or if more than 2000 have no record. Workflow and limits:
[pgo.md](pgo.md), "Releases".

- **First test failed, correctly**: 25 hot SPU functions (bodies `b01697100`,
  `b0196FF40`) lost their counts. This checkout's `generated/` had never had
  `spu_regpromo.py` / `spu_region.py` applied; the release lift applies them.
  After applying them, the dev and release lifts were byte-identical.
  `pgo.py gen`/`use` now refuse a lift that misses a post-lift step.
- **Second test, from commit 23ccd0b with a new profile**: 0 lost counts.
  435 functions have no record, all code the race route never runs: launcher
  186, settings page 171, debug export 22, glyphs 20, cellL10n 19, others 17.
- **The packaged exe is the fast one**: High Speed Ring frame tests of the ZIP's
  `gt5.exe` gave 55.1 and 55.7 FPS. The earlier measured PGO build gave 54.9
  in the same session. These are single runs, not an interleaved A/B, and this
  session ran about 1.5 FPS below the 2026-11-12 one.

## Profile-guided builds: +6% at High Speed Ring (2026-11-12)

`scripts/pgo/pgo.py` builds an instrumented `gt5.exe` (`build_pgo_gen/`),
profiles one High Speed Ring race route on it, and builds an optimised exe
from the profile (`build_pgo_use/`). Clang IR PGO is applied through a
compiler launcher (`scripts/pgo/pgocc.py`), so `build/` is unchanged. Details,
commands and timings: [pgo.md](pgo.md).

Interleaved frame tests, 4 rounds, same sources, runtime and lift:

- FPS 53.45 -> 56.65 (+6.0%), with every PGO run above every normal one;
- late frames 24.1% -> 13.2%;
- FIFO walk 8.79 -> 7.54 ms/frame;
- p99 unchanged.

The picture and race state match. The car list, out of sample, is about +2.5%
(both PGO runs above both normal ones). Release builds: see the 2026-11-13 entry and
pgo.md, "Releases".

## Crash reports from the launcher (2026-11-12)

After each run that is not an F1 restart, `tourline5.exe` reads the end of
`logs/play.err` and the exit code (`launcher/crash_report.h`):

- **crash**: an exception exit code (`0xC0000005` and the rest of the
  `0xC...` range, C++ exception, breakpoint) or the game's own
  `[GT5P] ACCESS VIOLATION` / `[GT5P] EXCEPTION` lines from `report_crash`;
- **freeze**: a `[stall] no present for N ms` line with N of at least
  10 s (`PT5_CRASH_FREEZE_MS`), even after a clean exit. The first 3 s
  stall dump alone is not one;
- **error exit**: any other non-zero code.

A task dialog says which, what a report holds, and offers "Report this on
GitHub" or "Save the report only" (Close does nothing).

- **The ZIP**: `logs/reports/<kind>-<time>.zip` holds `README.txt`,
  `summary.md`, `system.txt` (Windows build, CPU, RAM, each GPU with its
  driver), `play.err`/`play.out` (first 256 KB and last 3 MB), the settings
  and `setup.ini`.
- **Scrubbing**: every file has the profile path (either slash) replaced by
  `%USERPROFILE%`, and the user and PC names, as whole words, by
  `<user>`/`<pc>`. UTF-16 files (`setup.ini`) are converted to UTF-8 first,
  or they would pass unscrubbed: the first test run caught that.
- **GitHub**: the report is shown in Explorer, and
  `PT5_ISSUES_URL` (CMake cache; default this repo's `issues/new`, or
  `PT5_CRASH_REPORT_URL` at run time) opens with the title and a summary:
  what happened, a "what were you doing?" prompt, the last `[milestone]`,
  version and revision, the PC lines and up to 24 log lines. Shortened until
  the link is at most 7000 characters. The player attaches the ZIP and
  submits; nothing is uploaded by us. The repository must be public with
  issues enabled.
- **Switches**: `PT5_CRASH_REPORT=0` restores the old "exited with code N"
  message. With `PT5_SETUP_UI=0` the ZIP is saved without a dialog and its
  path printed (`PT5_CRASH_REPORT_URL_FILE` writes the link, for tests).
  `GT5P_CRASH_TEST=<ms>` (game) raises an access violation after that delay.
- `src/pt5_zip.h` is the ZIP writer the F8 debug export already used, now
  shared.

Checked:

- `scripts/test/player_setup.py`, with fixture engine cases:
  - a crash: ZIP contents; no user, profile or PC name in it as UTF-8 or
    UTF-16; the issue title, fault chain and milestone in the link;
  - an 11 s freeze (reported), a 3 s hitch and a raised threshold (not);
  - exit code 3 ("abort");
  - `PT5_CRASH_REPORT=0`, and a clean exit (no report).
- The real launcher and game: `GT5P_CRASH_TEST=25000` gave a 1.5 KB link
  titled "Crash: crashed (access violation, 0xC0000005)", carrying the real
  fault chain and host chain, with nothing personal in the ZIP. The player's
  logs were restored after.
- A capture of the dialog, closed with Close: no ZIP written.

Not checked: clicking the GitHub button, which opens a browser.

## `[io-unmapped]`: texture binds from main memory with no IO mapping (2026-11-12)

A diagnostic, from the idea in MormonFTP-hub/gt5-recomp v0.1.12 (MIT; our
code is written for this backend, not copied). When a texture whose location
bits say MAIN memory is bound, the backend now asks the IO table for the
first byte and for level 0's estimated last byte. With no mapping there,
`cellGcmResolveOffset` falls back to VRAM (or a page once derived from a
local address), so the texture samples bytes the title never put at that
offset. Such a bind prints, once per offset (the first 64):

    [io-unmapped] tex unit U fmt 0xFF WxH main offset 0x........ (+N bytes) has no IO mapping; reading 0x........ instead (fp 0x..., bind #n)

`partly has` replaces `has` when only the end is unmapped. The running count
prints at every power of two. Cost: two table reads per MAIN bind, on the
walker thread. Switches: `RSX_IO_UNMAPPED=0` off, `=2` also names the first
16 distinct mapped MAIN offsets (proof the check runs). Code:
`io_unmapped_check` in `rsx_d3d12_backend.c` (runtime patch).

Measured on a High Speed Ring Arcade race (menus, car list, loading, grid,
race; `gt5boot.ps1 -Route race`): **no unmapped binds** (`iou-race1`, 0
lines). Check mode (`iou-race3`) lists 16 mapped MAIN offsets, among them the
1920x1080 screen copies at `0x0B108100`-`0x0B402100` (fmt 0xA6) and
`0x026BC280`-`0x0400C280` (0xA5), DXT1 at `0x0301D880` and small lookups,
all at EA `0x40000000 + offset`. The unmapped branch itself has not fired
live yet: its value is for other tracks/modes and player reports (Chamonix
snow mis-texturing was the case that prompted it in the other port).
Frame test with the line on: 53.0 FPS, walk 8.81 ms, inside this machine's
~5 FPS run spread.

## Bitdefender "Gen:Variant.Lazy" on gt5.exe: located and changed (2026-11-12)

Release 0.1.2's ZIP had 7/64 VirusTotal detections: Bitdefender
`Gen:Variant.Lazy.746136` and its OEM engines (ALYac, Arcabit, Emsisoft,
GData, VIPRE), plus Microsoft's `Tecabans.STV!cl` and CTX `Zip.unknown.generic`.
The Microsoft one is a cloud verdict on that one ZIP hash: the same files
re-zipped scan clean. The Bitdefender one is in `gt5.exe` alone, and was
located by uploading byte-patched copies (each with a new timestamp, so a new
hash):

- Import names, `.rsrc`, `.data` and `.rdata` contents: not the cause.
- Blanking the 11 KB of CRT startup code, or main.cpp's 20 KB, clears it;
  blanking 114 MB of other code does not.
- An `ExitProcess` patched in at the entry point is still flagged, so it is
  a static score, not emulated behaviour.
- NOP-filling quarters of `main`: only the first clears it; within that, only
  the run of about 25 `getenv`/`_putenv_s` default pairs.

That run is now one table and one loop (`apply_env_defaults`, `src/main.cpp`):
same variables, values, conditions and precedence. A 25 s headless boot
applies them (`topo-ht` placement, priority class). Whether VirusTotal now
scores it clean is to be measured on the rebuilt exe. There is no switch:
nothing behaves differently.

## Vertex-cache write tracking: measured, slower, kept off (2026-11-12)

Opt-in Windows page-write tracking for the cross-frame raw vertex cache
(`RSX_VTXCACHE_WRITE_WATCH=1` skips comparisons of clean guest ranges; `=2`
byte-verifies every clean hit; unset/0 is the existing path). Design,
synthetic tests and rollback: [vertex-write-watch.md](vertex-write-watch.md).

**Correct, but it costs more than it saves.** Same build (this branch, release
0.1.2 lift), HSR frame test (`gt5boot.ps1 -Route race -FrameTest -Settle 60
RSX_VTXSTAT=1`), alternating order:

| Run | Mode | FPS | Late (>20 ms) | Walk ms/frame |
| --- | --- | ---: | ---: | ---: |
| `ww-a0` | 0 | 53.5 | 25.0% | 8.18 |
| `ww-a1` | 1 | 48.8 | 38.8% | 10.27 |
| `ww-b1` | 1 | 51.3 | 30.0% | 9.84 |
| `ww-b0` | 0 | 51.0 | 31.1% | 8.70 |

The FIFO walk costs ~1.6 ms (19%) more a frame with tracking on, in both
pairs. Cause: one `GetWriteWatch` system call per clean hit (4.4 M queries
in the `=2` run); indexed-triangle upload time rose 0.19 -> 0.46 s per 5 s
window. The saving was never available: the existing path already skips
148,043 of 149,128 hits a window (its once-per-frame shortcut) and compares
~390 MB per 5 s, about 0.15 ms a frame. That is the ceiling for any
write-tracking design of this cache. Verification (`ww-v2race`, `=2`):
4.2 M clean hits, 0 mismatches, 0 failures, race drawn normally.

**Do not merge or enable.** Texture checksums are a separate question; only
a once-per-frame query over the vertex/texture ranges could be cheap enough,
and it would first need the texture checksum cost measured (`RSX_TEXUPSTAT=1`).

**Also measured on the same day (no change made):** render-body FMA
(`GT5P_SPU_FMA=1` on the release build, i.e. body `0x0196FF40`), HSR,
adjacent pairs: 54.4/50.4, 52.9/51.6, 46.6/45.3 FPS (FMA first). Every pair
favours FMA (+2.2 FPS mean), but main's Phase 44 pairs went the other way
(50.9 vs 52.1) and the run-to-run spread is ~5 FPS: no default change. The
per-frame GPU drain at replay start is 0.0-0.9 ms a frame in these races;
not worth the risk of overlapping frames yet.

## Unused SPU registration names (2026-11-12)

The public CAPE `vmdetect` YARA rule matches MAC-address fragments inside
ordinary generated SPU function names in the v0.1.2 EXE. The local lift now
removes the unused name column from SPU registration tables, retaining all
function symbols, code and address/pointer pairs. No runtime patch changes.
Evidence, validation and the distinction from unresolved vendor antivirus
labels: [release-av.md](release-av.md). Existing builds need an SPU re-lift.

## Phase 46 - Car list: workload 4's lanes pinned outside races (2026-11-12)

Goal: a faster Arcade car list. Built in full from `main` (6066fe8) against a
private runtime (5244db9 + the tracked patch); the root checkout now holds
another branch, so its objects were not reused.

**Render-body loops merged (measured, not kept).** The car list's frame waits
on workload 4 (body `0x0196FF40`). Its hot functions are each one lifted
function looping on itself (`0xB240`, `0xAD30`, `0xA408`, `0xC5E0`; `0x9500`
with `0x9458`/`0x94E0`), so `scripts/spu_region.py` can take them one at a
time. States were captured at five routine entries at the car list (`clcap`:
`0xB210`, `0xC5A0`, `0xAB00`, `0x9400`, `0xA3C0`, 8 each;
`spu_capture_patch.py` now takes several addresses, each with its own
schedule). `spu_loop_bench.py` now stops a routine that leaves through an
indirect branch (`--ranges entry:lo:hi`), builds the real
`src/gt5p_spu_native.c` in, and reports per routine. All variants were exact.
Three alternating rounds:

| Routine | Region speed |
| --- | --- |
| `0xAB00` (`0xAD30`) | 1.14x |
| `0xA3C0` (`0xA408`) | 1.11x |
| `0xB210` (`0xB240`) | 1.08x |
| `0xC5A0` (`0xC5E0`) | 1.01x |
| `0x9400` (`0x9500` loop) | 0.86x |

In the game, the three helping regions within one boot (`GT5P_SPU_REGION=3`,
`crab1`/`crab2`): workload 4 lane CPU per run 1.02x and 0.97x, frames -5.5%
and +0.8%. Not measurable: removed from `spu_regions`.

**Where workload 4's lanes spend their time** (`cprof1`, this build): body
64% (`0xB240` 23%, `0xAD30` 8.7%, `0xF970` 7.1%, `0xC5E0` 5%, `0xA408` 4%),
runtime 35% (DLL samples 7.9%, `spu_indirect_branch` 7.2%,
`spu_drain_call_impl` 5.1%, `spu_lookup_fast` 4.1%, `mfc_do_transfer` 3.9%).

**Combinations at the car list** (interleaved, 3 rounds, mean of the last
three 5 s windows; 300 = 60 FPS): default 215, FMA copy
(`GT5P_SPU_FMA=b0196FF40`) 247 (+15%), workload 4 pinned
(`SPURS_LANE_CPU_WIDS=4`) 254 (+18%), both 267 (+24%).

**Pinning within one boot.** `SPURS_LANE_PIN_AB=3` (runtime) alternates two
pinning sets each lane-timing window: `SPURS_LANE_PIN_AB_A` (default `4`)
and `_B` (default `0,1`, the normal set); `[lane-cyc] ... pin=` names the
active one. Lane i of workload w goes to core i, hardware thread w mod 2, so
workloads 0 and 4 would share CPUs: set A leaves 0 and 1 free.

| Where | Boot 1 | Boot 2 |
| --- | --- | --- |
| Car list (`pabc`) | -8.2% frame time | -9.1% |
| High Speed Ring (`pabh`) | -5.3% median, +1.6% mean | +7.0% median, +2.3% mean |
| Eiger Nordwand (`pabe`) | +0.9% / mean +1.9% | -0.8% / mean +1.7% |

**Change: pinning follows the race scope** (default for GT5). With
`SPURS_LANE_PIN_SCOPE=1` (runtime) and `SPURS_LANE_PIN=2`, each lane run picks
its set from `g_spurs_race_scope`, which the renderer sets from the scope
labels it already reads (`RaceLoad`/`RaceAssets` on, `Arcade`/`TrackList`/
`CarList` off; `[spurs-lane] race scope on|off`): `SPURS_LANE_PIN_RACE`
(default `0,1`) in races, `SPURS_LANE_PIN_MENU` (default `4`) elsewhere.
`src/main.cpp` sets it for GT5 with race scope (`apply_env_defaults` table);
`SPURS_LANE_PIN_SCOPE=0` restores the fixed set. A lane only calls
`SetThreadAffinityMask` when its set changes. Interleaved checks:

| Run | Scope pinning | Fixed set |
| --- | --- | --- |
| Car list 1 / 2 / 3 (frames / 5 s) | 226 / 239 / 195 | 208 / 202 / 181 |
| High Speed Ring 1 / 2 (FPS) | 49.0 / 52.1 | 52.1 / 47.9 |

Car list +8 to +18%; High Speed Ring within its spread. Runtime changes are in
the main patch (applied to a fresh 5244db9: identical tree, reverse check
passes) and in `patches/incremental/lane-pin-scope.patch`.

**Not changed:** the FMA copy stays opt-in (hardware `fmaf` may round
differently); with it the car list reached 267 frames / 5 s. Scope labels are
measured for Arcade only: other modes count as outside a race, so their races
would pin workload 4 (in Arcade races that measured within noise).

**Next:** the runtime's indirect-branch dispatch (~16% of workload 4's lane
time: `spu_indirect_branch`, `spu_drain_call_impl`, `spu_lookup_fast`).

## Phase 45 - Eiger Nordwand in rain: the changes combined, and what its frame waits on (2026-11-12)

Request: measure on Eiger Nordwand with weather change, a heavier track
than High Speed Ring, and try the changes in combination. Same private
build as Phase 44. Route: Arcade, track list, six Rights, Cross through car
and options (`scratch\go.ps1 -Eiger`, built on `gt5boot.ps1 -Route race
-FrameTest`); the shots confirm Eiger Nordwand in rain. Each run: 60 s frame
test from 15 s after the start, throttle held, one `gt5.exe` at a time.

**Combinations** (FPS; rounds 1-3 interleaved across all configs, rounds
4-5 across default and the two full combinations):

| Config | Runs | Median |
| --- | --- | --- |
| Before Phase 44 (`SPURS_LANE_STAGGER_MS=1 SPU_DRAIN_RET_FAST=0`) | 43.7, 43.4, 47.5 | 43.7 |
| Default (Phase 44: lanes together, drain fast return) | 44.4, 46.7, 43.8, 48.3, 48.4 | 46.7 |
| + render-body FMA (`GT5P_SPU_FMA=b0196FF40`) | 49.6, 46.1, 46.0 | 46.1 |
| + `SPURS_LANE_CPU_WIDS=4` | 45.8, 46.6 | 46.2 |
| FMA + `CPU_WIDS=4` | 45.9, 46.9, 46.8 | 46.8 |
| FMA + `CPU_WIDS=4` + `PS3_USLEEP_GCM_WAKE=1` | 46.5, 47.8, 48.4, 47.3, 46.7 | 47.3 |
| the same with FMA on all four bodies (`GT5P_SPU_FMA=1`) | 49.2, 46.0 | - |
| `GT5P_SPU_REGPROMO=1` | 43.5, 45.2 | - |
| FMA on the three workload-0 bodies only | 46.0 | - |
| `SPURS_LANE_STAY=1 SPURS_LANE_RETRY_MAX=0` | 46.8 | - |
| `SPURS_LANE_KICK_WAKE=1` | 45.7 | - |

The spread within one config is about 5 FPS (default 43.8-48.4), larger
than any difference between configs. After three rounds the full
combination looked ahead (46.5-48.4 against 43.8-46.7), but two more
interleaved rounds put the default level with it. **No change or
combination is measurably better than the default at Eiger.** The Phase 44
default against the old start is +3 FPS by median, inside the same spread.
`SPURS_LANE_CPU_WIDS=4` is not "pin more": the default list is `0,1`, so it
pins workload 4 and unpins workloads 0 and 1.

**What an Eiger frame waits on** (`etl1`, `PS3_TIMELINE=125,4`, ~35 s into
the race, 182 frames, mean 21.8 ms):

- Not workload 4: its passes total 2.2 ms a frame here (the car list's
  bottleneck). Workload 1 passes total 15.8 ms a frame (6.4 ms mean, ~2.5 a
  frame) and workload 6 12.6 ms; the FIFO walk is 5.7 ms a frame.
- The game thread `gFKsE` is busy for the whole frame (CPU 21.65 ms of
  21.69 ms wall). Sampled (`esmp1`, `GT5P_SAMPLE=4`), 90% of its samples
  are in `func_00D1AB10` and `func_00C350C0`: the ring-job completion polls
  of Phase 40 (minimum of a list's per-SPU progress halfwords against a
  target). It is waiting, not computing.
- In a traced frame it kicks workload 0 ~70 times and workloads 1 and 6
  ~20 times each, then spins from ~3 ms to 13 ms. It continues 0.1 ms after
  the FIFO walker raises the frame's user command (`U` at 13.01, delivered
  on `gFKsE` at 13.13). That command follows a workload 1 pass (10.61-12.15)
  and a 1.1 ms walk. No kick is recorded between the previous workload 1
  pass ending (6.48) and that dispatch: a workload-0 lane releases it
  (below).
- One workload-0 lane runs at ~98% of a core in bodies `0x01697100`,
  `0x016B5B00` and `0x016D2700` (real float work: normalise, reciprocal
  square root, a grid lookup), in single lane runs of seconds; the other
  workload-0 lanes made 1-3 short runs in the 4 s window. Workload 1's lanes spend
  64% of their samples in the retry loop's `Sleep(1)` (`ewidA`, 16
  threads sampled), and only 12% in body `0x016CC680`.

**Experiments, each off by default** (all measured above, none helped):

- `SPURS_LANE_RETRY_MAX=<n>` (runtime, default 400, 0 = no cap): retries
  before a lane that keeps finding nothing leaves. With `SPURS_LANE_STAY=1`
  the other workload-0 lanes still ran only 5 short runs in 4 s: that
  list's work does not spread (probably one long job, or jobs that depend
  on each other; hypothesis).
- `SPURS_LANE_KICK_WAKE=1` (runtime): a kick to a running workload wakes its
  lanes sleeping in that retry, once per sleep. Workload 6 went from 281
  passes to 4,326 shorter ones; the frame did not change (22.4 ms). So the
  1 ms retry sleep is not the bound.
- FMA copies of the three workload-0 bodies (`spu_fma_images` in
  `config/targets.json`). `GT5P_SPU_FMA` now takes `1` (all four listed
  bodies; before, `1` meant the render body, the only one listed) or a list
  of body names, e.g. `GT5P_SPU_FMA=b0196FF40` for the Phase 40 behaviour.
  Each body is fingerprint-checked as before; all three installed (1,034,
  2,257 and 1,000 functions).

Runtime changes are in the main patch (applied to a fresh 5244db9: identical
tree, reverse check passes) and in `patches/incremental/spu-render-pass.patch`.

**The cause: one serial SPU loop in workload 0.**

1. *Who releases workload 1* (`erl1`: `SPU_ROWLOG=4FFC2000`, the `PDI`
   instance's ready-count line, with `PS3_TIMELINE`; each write becomes an
   `A` event with writer and SPU pc). Of 461 workload 1 dispatches, 243 follow
   a store from a workload-0 lane at SPU pc `0x3334` (the job manager
   kicking a dependent list), 218 a game-thread kick. For the pass before
   each frame's user command it is a workload-0 lane in 150 of 169 frames,
   a median 12.0 ms after the flip; the kernel dispatches 0.8 ms later (an
   SPU store does not wake it; it waits for its 1 ms poll). Then the pass, the
   walk, the marker, and ~6 ms of game thread work before the next flip.
2. *What workload 0 does* (`ewid0`, `GT5P_SAMPLE=16 GT5P_SAMPLE_WID=0`).
   Its lanes use 142% of a core, 31 ms of CPU per 21.8 ms frame. 51% of
   those samples are body `0x01697100`, almost all in three functions of one
   loop: `0x83D8` 20%, `0x8298` 18%, `0x7F10` 9% (LS 0x7F10-0x8948,
   ~470 SPU instructions of vector loads, shuffles, float compare/select,
   reciprocal (square root) estimates and `cflts`). Lock-line waits are
   0.5%.
3. *Causal test* (`edly1`, a temporary probe, not committed: a calibrated
   spin at the entry of `0x83D8`, on and off in alternate 2 s windows of
   one boot). `0x83D8` runs ~20,000 times a frame. 4.3 us per call would
   add 86 ms a frame if every call were on the critical path; frames grew
   by 90 ms (21.1 -> 111.1 ms median, 15 windows each). **Every call of the
   loop is on Eiger's critical path.** The loop's time (~15 ms a frame) is
   most of the 12 ms from the flip to the release of workload 1.
4. *Specific to Eiger:* the same probe on High Speed Ring (`hdly1`) never
   fired: the loop does not run there. It starts at Eiger's race start. That
   it is the rain/weather simulation is a hypothesis (not run without
   weather change).

**Loop benchmark** (`scripts/test/spu_loop_bench.py`). Real states are
captured in a race with `scripts/diag/spu_capture_patch.py b01697100 7FE0`
and `GT5P_SPU_CAPTURE=<file>` (`gt5p_spu_capture` in `src/gt5p_spu_native.c`:
registers and the 256 KB local store at the function's entry, from 20 s after
its first call, one every 500 ms; the file is game-derived and stays in
`scratch/`). The benchmark builds the whole lifted body standalone with the
production flags, replays each state from `0x7FE0` to its return, checks the
return address, times it and hashes the final registers and local store, so
variants are compared exactly. `--count` counts function entries.

- The loop's routine is `0x7FE0` (called from LS `0x5DA0`), not `0x7DC8`: a
  first capture at `0x7DC8` (`loopcap`) never reached `0x8298`.
- 16 states (`loopcap2`, ~1,900 calls of `0x7FE0` a second in the race): per
  call 2,048 passes of `0x8298`, ~1,193 of `0x83D8`; 98-259 us a call
  (3.1-3.2 ms for all 16), repeatable to ~2%; about 524,000 SPU instructions
  a call, so ~1.5 host cycles per SPU instruction. Most frequent: `selb`
  8.6%, local-store reads 6.6%, `shufb` 6.6%, `rotqbyi` 6.4%, `fcgt` 6.4%.

**Helper work (step 2): nothing faster.** Every variant gives identical
registers and local store on all 16 states:

| Variant | Speed against the current code |
| --- | --- |
| `cflts`/`csflt`/`cuflt` as two-lane SSE doubles (same arithmetic) | 0.94-0.96x |
| Register promotion of the 8 loop functions (`spu_regpromo.py`) | 0.81-0.82x |
| The 8 functions merged into one, registers in locals (`scripts/spu_region.py`) | 0.74-0.75x |

The conversions were already vectorised by clang. Promotion per function
reloads and spills ~45 registers on every call of a 76-141 instruction
function. Merged, the 81 live 128-bit registers spill to the stack and lanes
are extracted one by one (the helpers work lane by lane on a union);
memory-resident `ctx->gpr` compiles better (hypothesis for the cause). None
was kept: the runtime is unchanged. Upper bounds from deliberately wrong cheap
helpers do not work here: wrong values change the loop's control flow.

**The loop merged, registers as `__m128i` (default on).** The merged form
above was slow because its locals were `u128` unions. With the registers held
as `__m128i` and each helper still given and returning its `u128` through a
no-op conversion (the same arithmetic code), clang keeps them in XMM registers
across iterations. `scripts/spu_region.py` is now a post-SPU-lift step (after
`spu_regpromo.py`; `spu_regions` in `config/targets.json`; `--check`,
`--restore`; in `clean_build.py`). Two regions of body `0x01697100`:

- `0x8298` loop (8 functions, 81 registers): 1.28-1.48x on `loopcap2`;
- `0x7E58`/`0x7F10`/`0x7FC4` (3 functions, the `0x7DC8` routine): 1.41-1.43x
  on `loopcap`.

Both give identical registers and local store on all 16 states of each set.
Each member function starts with a switch on `GT5P_SPU_REGION`
(`src/gt5p_spu_native.c`): 1 the region (default), 0 the lifted functions,
3 the region while `g_spu_exp` is set. Only with the local-store probes
compiled out (the default), as for register promotion.

In the game, within one boot (`GT5P_SPU_REGION=3 SPU_EXP_AB=1
SPURS_LANE_CYC=1`, 5 s windows matched to the frame log by the new wall-clock
`t=` on `[lane-cyc]` lines, `scratch/abwin.py`), 90 s at Eiger:

| Boot | Region off | Region on | Change |
| --- | --- | --- | --- |
| `erab1` | 23.81 ms | 22.02 ms | -1.79 ms (-7.5%) |
| `erab2` | 24.50 ms | 22.52 ms | -1.98 ms (-8.1%) |

Whole-run numbers on this machine now swing by 10 FPS with background load
(~30% CPU busy without the game): High Speed Ring gave 45.3 FPS with the
default and 36.2 with `GT5P_SPU_REGION=0` minutes apart, though the loop never
runs there. Compare within one boot.

**SPU kicks wake the kernel** (`SPURS_SPU_KICK_WAKE=1`, runtime, off). A new
`spu_coh_watch_line` hook calls cellSpurs after writes to an instance's
ready-count line; a count that goes from 0 to non-zero for an idle workload
wakes the kernel. Release to dispatch: 0.66 ms median (p90 1.35) -> 0.010 ms
(p90 0.016) (`erl2`). Within one boot (`=2` follows `g_spu_exp`): +1.4 ms
before the idle-workload filter (`ekab1`), then +1.5 and -0.5 ms (`ekab2`,
`ekab3`): not measurable against the lap's window-to-window spread. Off.

**Next:** make that loop faster. Lane counts, FMA copies and wake changes do
not shorten a single serial loop (the FMA copy of the body, one run, 46.0
FPS). In order:

1. ~~An offline benchmark~~ done (above).
2. ~~Cheaper helpers~~ measured: no gain (above).
3. ~~Merged loops~~ done: `spu_region.py`, default on, -7.5 to -8% frame
   time at Eiger.
4. ~~Wake the kernel on an SPU ready-count store~~ done, not measurable, off.
Measured on the merged `0x8298` loop and kept off: exact double `fma` with
`-mavx2 -mfma` 1.01x (the 1.21x of `-mavx2 -mfma` comes from hardware `fmaf`,
which may round differently; it is the opt-in `GT5P_SPU_FMA=b01697100`);
vectorised conversions 1.02-1.03x; only the written registers as locals
(`regionw=`, 49 of 81) 1.01-1.02x. After the merge, workload 0's samples
(`ewid0b`): the two regions 32%, body `0x016B5B00` 9.4% (branchy code spread
over functions that call each other: no tail-call loop to merge),
`0x016D2700` 2.9%. The per-workload sampler also counts the game thread when
its thread id collides with a lane's modulo 4096 (`func_00D1AB10` in that
table).

5. More regions: the rest of workload 0's lane (bodies `0x016B5B00` 11%,
   `0x016D2700` 3.6% of its samples), found with `spu_loop_bench.py --count`
   on fresh captures; then a native loop if still needed.

## Phase 44 - Workload 4's render pass: lane stagger, register promotion (2026-11-11)

Goal: a smooth 60 FPS at the Arcade car list and in races. Plan and next
steps: [plan-gt5-render-pass.md](plan-gt5-render-pass.md). Measured on a
private build linked from the main checkout's objects plus every lifted SPU
image, the changed sources and three runtime files recompiled against the
updated runtime patch.

**Where the car-list frame goes** (720p, `PS3_TIMELINE` evidence run `pfC9`,
177 frames, mean 22.5 ms). The game thread flips, kicks workload 4
(`PDI`, body `0x0196FF40`, four lanes) and works ~8.4 ms; the frame then
waits for: the wid4 pass (20.2 ms mean), one last FIFO walk (~1.4 ms) to the
user command, and its delivery (raise to handler 0.65 ms mean, 1.33 ms p90:
handlers run at the next syscall of any guest thread, usually the
force-feedback worker's usleep poll).

- The four lanes started 0.0, 1.5, 2.9 and 3.9 ms after the dispatch (the
  1 ms per lane `SPURS_LANE_STAGGER_MS`) and ended together; with an even
  start the measured lane work fits ~2.1 ms sooner (60 passes).
- During a pass the lanes are CPU-bound (72-91% of a core each, `pfS2`).
  The body's ring-space wait (LS 0x4540-0x4600: DMA the per-SPU output-ring
  read label, compare with the write window, delay 2,400 decrementer reads)
  is 0.1% of the samples: the walker walks wid4's output as it arrives
  (5-70 us walks every ~50 us), so at the car list it is not what the lanes
  wait on.
- Lane samples: 59% body code (0xB240 19%, 0xAD30 7.5%, 0xF970 6.7%,
  0xC5E0 4.9%, 0xA408 4.5%, 0x96A0 4.1%, 0x9500 3.5%), 41% runtime.
  The runtime samples that land in DLLs: `mfc_do_transfer` 4.5% (the copy),
  `spu_irq_regs_maybe_restore` 2.6% (register-file copies and `longjmp`,
  which unwinds host frames on Windows), `gcm_note_spu_put` 1.6% (walker wake
  `SetEvent`), `spu_restart_dispatch`/`spu_halt` 1.1%.
- `tl.py`'s lane list can show three lanes for a pass: the last lane's `L`
  event shares its microsecond with `E` and sorts after it. All four ran.

**Changes, each with a switch:**

1. **GT5 lanes start together** (`src/main.cpp`: `SPURS_LANE_STAGGER_MS=0`
   for GT5 unless set; `=1` old; Prologue unchanged).
2. **Register promotion** (`scripts/spu_regpromo.py`, new post-SPU-lift
   step after `spu_native_patch.py`; `spu_regpromo` in `config/targets.json`,
   14 functions of body `0x0196FF40`). Each gets a copy with the SPU
   registers in C locals, stored back before every exit or call given ctx.
   `GT5P_SPU_REGPROMO`: 0 off (default), 1 on, 2 check (runs original and
   promoted to their first exit from the same registers and local store,
   compares, restores; `GT5P_SPU_REGPROMO_CHECK_EVERY`, default 64), 3 A/B
   on `g_spu_exp`. Test: `scripts/test/spu_regpromo.py`.
3. **Indirect returns skip the full drain** (runtime, `spu_context.h`
   `spu_drain_call`): a callee that returns through a register other than
   the link (pc + `spu_indirect_branch` trampoline) to exactly the expected
   pc no longer calls `spu_drain_call_impl` (3.9% of the lane samples).
   Exact: the full drain's first step does the same. `SPU_DRAIN_RET_FAST=0`
   off; off while `SPU_IBHIST` is set.
4. **User commands wake a sleeping thread** (runtime, `cellGcmSys.c`,
   `sys_timer.c`): `PS3_USLEEP_GCM_WAKE=1` lets one thread in
   `sys_timer_usleep` deliver a raised user command at once. Off by default.

Runtime changes are in the main patch (hunks edited in place and checked by
applying it to a fresh 5244db9: identical tree, reverse check passes) and in
`patches/incremental/spu-render-pass.patch`.

**Measured** (car list: steady `[present-thread] 5 s` windows after the list
appears, 300 = 60 FPS; race: `gt5boot.ps1 -Route race -FrameTest -Settle 50`,
High Speed Ring):

| Case | Car list, frames / 5 s | HSR FPS |
| --- | --- | --- |
| Baseline (drain fast return on) | 222-223; 217-220 | 51.8; 52.5 |
| `SPURS_LANE_STAGGER_MS=0` | 237-244; 243-245 | 52.9; 52.0 |
| `SPURS_LANE_STAGGER_US=200` | 238-240; 238-244 | 51.6; 51.8 |
| `SPU_DRAIN_RET_FAST=0` | 224-227; 224-227 | - |
| `PS3_USLEEP_GCM_WAKE=1` | 222-226; 230-231 | - |
| `GT5P_SPU_REGPROMO=1` | 173-200 (late car list) | - |

- **Stagger: car list +9%** in all four runs; races unchanged (they are
  bounded elsewhere, as the other thread found for lane pinning and the FMA
  copy). Made the GT5 default; with the new build and no switches the car
  list drew 242 and 242 (`cdef1`, `cdef2`), with `SPURS_LANE_STAGGER_MS=1`
  223 (`cold1`).
- **Register promotion is slower.** Within one boot (`=3 SPU_EXP_AB=1
  SPURS_LANE_CYC=1`, `cab1`), workload 4's lane CPU per run was 18.0-18.9 ms
  with it off and 20.4-22.6 ms on (+14%); frames per 5 s alternated
  ~217-222 / ~189-206. The promoted 0xB240 compiles to 2,134 instructions with
  772 stack references against about 1,280 for the original body: ~84 live
  128-bit values on 16 XMM registers spill more than the memory-resident
  original costs. The original already spends ~20 x86 instructions per SPU
  instruction on the helpers (`pshufb`/`pblendvb` for shufb, float ops
  through doubles); that, not `ctx->gpr` traffic, is the body's cost. Left
  off by default; the step stays so the A/B can be repeated.
- **Exactness:** `scripts/test/spu_regpromo.py`: 14 functions x 100 random
  register/local-store states agree (loops guarded), the check routine
  restores state. Live check mode (`rpchk0`, menu and car list): ~2.2 million
  compared runs, 4 differ, all one lane of one register that is a NaN in
  both copies with a different sign bit (`7FC563F0`/`FFC563F0`, blocks
  0xAD30 and 0xF970): the NaN's sign follows instruction selection. The SPU
  has no NaNs, so that lane is already outside exact emulation.
- **Drain fast return, usleep wake:** no change beyond the ~+-3% spread at
  the car list. Drain fast return stays on (exact); the wake stays off.

**Race timeline** (`rtl1`, HSR, 4 s from 125 s, frame test 52.1 FPS): that
window ran at 60 FPS (16.7 ms mean frame), with the game thread at 9.3 ms of
CPU a frame (56% busy), the walk 7.0 ms/frame and workload 4's passes ~5 ms.
The race's ~52 FPS average comes from slower stretches of the lap (30% of
intervals over 20 ms); a timeline placed on one of those is the next step.

**Not done:** that slow-stretch timeline; the 1080p car list. Eiger
Nordwand and the combinations are in Phase 45.

## Phase 44 - Initial car-list and race measurements: where the time goes; two switches measured (2026-11-11)

User report: the Arcade car list drops when a car is selected and settles
near 45 fps; races (Eiger Nordwand) are not a steady 60. 720p, defaults.

**Car list.** 60 fps until the car appears, then ~43-45 (`pfC1`: 215-227
frames per 5 s). Process CPU 2.8 of 12 logical CPUs. Timeline (`pfC9`,
`"PS3_TIMELINE=60,4"`, 13 s into the page): no blocking presents; frames
16-30 ms, mostly 20-24 ms, not vblank-quantised. Critical path: SPU render
workload 4 (4 lanes) runs 17-22 ms a pass; the game thread (`gFKsE`) waits
in `cond_wait` until it ends, then flips and kicks the next pass. Lane CPU
profile while running workload 4 (`pfS2`, `GT5P_SAMPLE=8 GT5P_SAMPLE_WID=4`):
59% body `0x0196FF40` (`0xB240` 19%, `0xAD30`, `0xF970`, `0xC5E0`, `0xA408`)
and 41% runtime (`mfc_do_transfer` 8%, `spu_indirect_branch` 7%,
`spu_lookup_fast` 4%, `spu_drain_call_impl` 4%, `spu_irq_regs_maybe_restore`
2.6%). Not reconciled: lanes run ~20 ms a pass but used only 31-44% of a
core each (`pfC1 -Cpu`).

**Two existing switches, A/B** (frames per 5 s at the car list, steady
state; HSR frame test FPS, 50 s, two runs each):

| Case | Car list | HSR race |
| --- | ---: | ---: |
| baseline | ~227 | 52.1, 52.0 |
| `GT5P_SPU_FMA=1` (FMA copy of body 0x0196FF40) | ~246 | 50.9, 50.9 |
| `SPURS_LANE_CPU_WIDS=4` (pin workload 4's lanes) | ~240 | 45.1, 51.3 |
| both | ~250 | 48.3, 49.8 |

Both help the car list ~8-10% and do not help races, whose frame is
bounded elsewhere (Phase 29: the game thread, FIFO walk and the ring-space
label wait). Neither becomes a default. Deeper work (SPU runtime overhead,
the label wait, job-list parallelism) continues on branch
`perf/spu-render-pass`.

**Also seen.** An intermittent boot hang, 2 of ~50 boots today (`pfC2`
at OpeningMovie, `rf_fma1` at LoadData): frames keep presenting with 3-80
draws, and after the 120 s grace the policy module (image 1, pc 0x2534) is
halted on ea `0x40026000`. Older logs (12:00 `a1`, `b1`; 28 in the root
checkout) show the same halt, so it predates this session's changes;
open. Harness pitfalls: a PowerShell `if` returning a one-element array
yields a string, and `@v` then splats its characters (declare
`[string[]]`); quote values with commas (`"PS3_TIMELINE=60,4"`); timeline
time counts from the present thread's start.

## Phase 43 - Eiger Nordwand weather-change crash: unlifted job-body functions (2026-11-11)

**Report.** Arcade, Eiger Nordwand with weather change: the track loaded,
then the game exited with `0xC00000FD` (stack overflow) on a `spurs-lane`
thread (user log, 0.1.1 release build). The log's tail: image-1 (job
policy module) code at LS `0x13128` repeatedly handed to the SPU interpreter
(`[spu-smc] microstep img=1 pc=0x13128 word 0x040001D4`), then
`[spu] drain-resume ... depth=82` and `depth=206`: the SPU call depth grew
until the lane's host stack overflowed. Image-15 interpreter handoffs in the
same log also appear in every normal HSR race and are not the cause.

**Where.** All 36 bodies in the executable are already listed
(`scripts/diag/find_bodies.py`). The word `0x040001D4` at body offset `0xF128`
is in body `0x016B5B00`. No found function covers LS `0x130E0`-`0x13128`;
the previous one ends at `0x130DC`, after a `bi $r0` return and an `lnop`.
It is reached from LS `0xAA30` (`func` at `0xAA18`), a C++ member-function
dispatch: `ila $r36, 0x6A30; brsl $r35, +4; sf $r79, $r36, $r35` gives the
link-to-LS delta (`0x4000`), then a 64-entry table of 8-byte pointer/adjust
pairs at LS `0x1AA50`, just past the end of the 0x16A50-byte body image: BSS,
filled at run time, so the function finder cannot see the targets. After
that was lifted, two more handoffs appeared in body `0x016AD700` (`0x84B8`,
`0x8DC0`, after a tail-call `br`, same dispatch from `0x6E00`), then a third
with the throttle held (`0x9E00`, a leaf function with no frame).

**Fix (lift time).** `scripts/lift_spu_jobs.py` `return_gap_seeds`: in every
job body, the first instruction after an unconditional branch (`bi`, `br`,
`bra`), skipping lnop/nop padding, that no found function covers and that is
not itself an unconditional branch (branch tables), is seeded as a function
entry. Code there is reached by no static branch. This also seeds return
points of manual calls (`ila $r0, n; a $r0, $r0, $r126; br f`, LS `0x40DC`
in most bodies). Covered addresses are never seeded, so no found function is
split. `SPU_GAP_SEEDS=0` at lift time lifts without them. 14 bodies change;
no other image; the registry source is unchanged; no `/* TODO:` lines.
Narrower versions (after `bi $r0` only; or requiring a stack-spill prologue)
missed the leaf at `0x9E00`.

**Checked** (`eig*` runs; route: Arcade, six Rights on the Original track
list, Cross through car and options):

- Before (0.1.1, user log): crash after the track loaded.
- First version (`bi $r0` only), `eig4`: 54 s of racing; `0x84B8`/`0x8DC0`
  still interpreted. Second (prologue rule), `eig5`: `0x9E04` interpreted.
- Final, `eig6`: 150 s of racing in rain, throttle held, no exception and no
  image-1 interpreter handoff.
- HSR regression, `fzD1-2`: 51.8 and 51.4 FPS, max interval 72/65 ms, no
  image-1 handoffs (the Phase 42 runs: 42-51 FPS).

**Not checked:** other weather-change tracks, night tracks, full race
length. The windscreen raindrops in the cockpit view look blocky
(`eig6.menu5.png`); not investigated. Any further `[spu-smc] microstep img=1`
line names the next unlifted entry: find the body by the word at
`pc - 0x4000`.

**Main-menu idle sequence** (user question): the grey-studio Subaru with no
tyres in view is one shot of the menu's idle sequence (cave, Subaru studio,
night track, racing cars). The wide shot of the same scene shows its tyres,
contact shadow and floor, so this is probably not a fault. Scene changes dip
to 9-33 frames per 5 s while loading, then return to 30 fps.

## Phase 42 - The 2.5 s race freeze fixed: lock-line priority inversion (2026-11-11)

Phase 32's freeze (roughly every second race, 1-4 s, all render lanes waiting
on the runtime's lock-line lock) is fixed. Runtime change in
`runtime/spu/spu_coherency.c` (main patch, and
`patches/incremental/lockline-sleep.patch`).

**The holder, measured.** The lock now records its holder's host thread id
and acquire time. A waiter blocked for 250 ms or more prints both
(`[lockline]`, `SPU_LOCKLINE_WARN_MS`, 0 = off), and the stall dump prints the
holder and its host stack (`[stall] lockline holder`,
`lockline-holder-stack`). Baseline, six High Speed Ring races
(`fzhunt.ps1 -Prefix fzA`, five reached the race):

- Three froze (max frame interval 2.84, 4.31 and 1.41 s). In both freezes
  with a dump, one holder held the lock for over a second while about 18
  threads waited (host priority 0 or +1).
- The holder was guest thread 27 (entry `0x018DDBE0`) in both runs, at host
  priority **-15 (IDLE)**. Its stack: a lifted PPU store (`func_00A560CC`, via
  `func_00A2FB94` and `func_0049664C`) in `vm_write32` ->
  `spu_coh_notify_write`, or at `spu_lockline_unlock+0`. That is a coherent
  guest store, a critical section of microseconds: the thread was runnable
  but not running.
- Cause: the waiters spun with `_mm_pause` and `SwitchToThread`, which never
  yields to a lower-priority thread. With the cores full of higher-priority
  spinners, the IDLE-priority holder ran only when Windows' starvation boost
  picked it, seconds later.

**The fix.** A waiter that has waited 1 ms (`SPU_LOCKLINE_SLEEP_US`, QPC,
checked every 4096 pauses) calls `Sleep(1)` instead of `SwitchToThread`, so
its core is free for the holder. Short waits are unchanged.
`SPU_LOCKLINE_SLEEP_US=0` restores the old spin.

**Measured** (`scripts/test/fzhunt.ps1`, HSR, throttle held, 50 s windows,
`RSX_PRESENT_SYNC=0`, stall dumps after 1 s):

| Build / switch | Races | Max interval >= 1 s | Lock waits >= 250 ms |
| --- | ---: | ---: | ---: |
| Before (`fzA`) | 5 | 3 (2.84, 4.31, 1.41 s) | 4 races |
| Fix, default (`fzB`) | 6 | 0 (worst 349 ms) | 0 |
| Fix, `SPU_LOCKLINE_SLEEP_US=0` (`fzC`) | 4 | 1 (1.19 s; another 429 ms) | 2 races |

Mean FPS in the windows: before 42.4-49.5, fix 42.1-51.3. The windows'
content differs from run to run; this is not a frame test. The remaining 349 ms
and 120 ms intervals have no lock wait behind them and are not analysed.

**Synthetic regression.** `scripts/test/lockline_inversion.py` builds the
runtime's real `spu_coherency.c` with a driver that pins an IDLE-priority
holder and three above-normal waiters to one CPU, the holder preempted inside
its 2 ms critical section. With the old spin the last waiter got the lock
after 2559 ms (the freeze's length). With the default, it took 15 ms: one
`Sleep(1)` at the default 15.6 ms timer resolution. The game sets 1 ms.

**Not done.** Why guest thread 27 maps to IDLE (the priority-scheduling map,
`PS3_PPU_PRIO_SCHED`) is left alone: the lock no longer depends on it. Not
checked: other tracks and modes, long sessions, and CPU use while waiters
sleep. `scripts/test/fzhunt.ps1` now runs from this checkout, runs every
race unless `-StopOnFreeze`, and summarises each run.

## Phase 41 - Ultrawide 21:9 on GT5 (2026-11-11)

The Prologue ultrawide path (Phases 121-126) needs three aspect constants per
executable; v104 had none, so `video.aspect = "21:9"` did nothing. All three
are now measured for **BCUS98114-v104** and set in `config/targets.json`. No
runtime, backend or shader change: the stage B renderer, edge stretching and
pillarboxing were already shared.

**Finding them (static).** The ELF holds twelve 16/9 floats (`0x3FE38E39`),
all reached as `lfs d(r2)` from one of four TOCs (`0x18E9B58`, `0x18F96F8`,
`0x19096F0`, `0x1919684`). No word or `lis`/`addi` pair points at any of them,
so readers were found by resolving each instruction's TOC from the nearest
OPD entry.

- **`aspect_16_9_float` = `0x019133B0`.** Followed by 1.0 and 4/3, like
  Prologue's table. Its only reader is `func_009AC680` (GT5's counterpart of
  Prologue's `func_007AE548`). It calls the video aspect-mode getter
  `0xD27970` and picks 4/3 for mode 1, 16/9 for mode 2, else 1.0. It then stores
  set A and set B of the display block at `this+0x5D4` through `0xA51290` (+0x2C)
  and `0xA512A0` (+0x28).
- **`ui_aspect_16_9_float` = `0x01914A48`** (4/3 just before it). Read
  three times. In `0xA0C6A8` it feeds set B (mode not 1) and then set A, and in
  `0xA0DAF0` set A again, both through the set-A wrapper `0x9ABFCC`.
  Unlike Prologue, this constant also reaches set B, so `GT5P_ULTRAWIDE_UI=0`
  may leave the race camera at 16/9 if that path runs after boot (unmeasured).
- **`scene_camera_aspect_16_9_float` = `0x018EB70C`.** Read only by
  `0x1F2FAC` (two sites), which passes it to the camera setter `0xDD4504`.

**Measured (runtime).** `GT5P_MEMSNAP` at the main menu with the first two
patched: the display block (`0x4FFC65E8`, 1920x1080 twice) held 64/27 in both
sets, but camera objects (vtable `0x01846C98`, field of view at +4, near 0.1,
far 5000, aspect at +0x10) still held 16/9. One of them, with a 21.9 degree
field of view, is in use. Their constructor `0x9FF210` copies the defaults from
`0x191460C`, but patching that left them at 16/9. A store watch
(`PPU_WWATCH=4FBE901C`) showed the constructor writing the patched value, then
`0x1F3A64` overwriting it with 16/9 from `0x18EB70C`. With `0x18EB70C`
patched, all three cameras hold 64/27. Five array entries (field of view about
38 degrees) and one other object stay 16/9. Nothing seen needed them, and the
constructor default `0x191460C` is left alone.

**Checked** with the new build and `GT5P_ULTRAWIDE=1`, Arcade route
(`gt5boot.ps1 -Route race|carlist|menu`), window shots in `scratch/pv/uw5*`:

- 1080p (2560x1080), High Speed Ring: the view is wider with the same vertical
  framing; the HUD is laid out centred at 16:9 by the game.
- 1440p (3440x1440, 43/18): the same. The window was clamped to this monitor
  (3232x1353 client area); proportions hold.
- Car list: the 2D layout is centred at 16:9 and the background gradient
  reaches the edges. The 3D car's length/height on screen is 2.23; the Fiat
  500's is 2970/1335 = 2.22.
- Main menu (3D background, icons centred) and the loading GT logo
  (pillarboxed).
- Frame delivery in the logged 5-second windows matches 16:9 runs. This is not
  a frame test.

**Not checked:** GT Mode, dealers, the garage, photo mode, replays, the
opening movie at 21:9, pause menus, `GT5P_ULTRAWIDE_UI=0` and
`GT5P_ULTRAWIDE_CAM=0`, anamorphic mode, 4K ultrawide. Prologue's My Page
label-mask patch (`ui_label_mask_func`) stays Prologue-only. No GT5 label
cut-off was seen on these screens.

Build note: the earlier session's runtime junction
`..\ps3recomp-tourline5` (beside this worktree) had disappeared; it was
re-created pointing at the shared isolated runtime, which `setup_runtime.py
--check` reports as 5244db9 plus the tracked patch. The runtime was not modified.

## Phase 40 - GT5 wait yielding, FMA images and native clears (2026-11-11)

Implemented against **BCUS98114-v104**, using a private runtime at the pinned
5244db9 baseline. No runtime patch, FIFO, pager, SPURS scheduler, texture
lifetime, shader compiler or guest timing constants changed.

**PPU waits yield.** `func_00D1B930` waits for SPU job progress: it repeatedly
loads the completed halfwords at +2 through +0xE of the selected job slot,
compares their minimum with the requested progress, and branches back to
`0x00D1B9B0` to reload them. This is a wait, not the adjacent bounded list
walk at `0x00D1B990`. The target now lists this wait, the pure slot-3
completion wait at
`0x00D1DE48`, and three ring-job completion polling loops
(`0x00C34BDC`, `0x00C35254`, `0x00C357FC`) in `spin_waits`;
`scripts/spin_patch.py` adds the existing pause/yield/short-sleep helper on
each back edge after every lift. Guest loads, fences and comparisons still
run. `GT5P_SPIN_YIELD=0` restores pause-only spinning;
`GT5P_SPIN_SLEEP_US` retains the shared 100 us default. The first live
trace, with only the direct `0x00D1B9B0` hook, recorded
no `Q` sleep events; no race-speed benefit is claimed for that hook. The
other four waits call the same measured completion query `0x00D1AB10`;
their waiting paths have no memory writes or service calls. `spin_waits.py`
checks the actual private source, each single back edge and exact
patch/restore equivalence, then exercises the production helper's pause,
yield and timer-sleep tiers with default/on/off settings. This does not
replace the runtime's atomic/mutex waits or claim to resolve Phase 32's
job-countdown freeze.

**Audio images.** `audio_native_images` in `config/targets.json` supplies
this executable's measured identities to CMake and the baseline CPU
dispatcher. GT5's mixer is `jD58063CD` (image 11); the audio chain also uses
`jEB79FDFC`, `jF523F26F` and `jFDFFAAC1` (12-14). The race baseline sampled
the mixer's blocks 0x4720, 0x4C80 and 0x44CC; earlier menu measurements
identified image 13's AC3 path and image 14's output stage. Prologue retains
its own three identities. There is no cross-title address substitution.

Private aliases of these lifted images compile with `-msse4.1 -mfma`;
CPU selection and all normal game/runtime code retain baseline flags.
CPUID, OSXSAVE and XCR0 must permit FMA/YMM, the image fingerprint and ID
must match, and every function must exist in the registry before any
replacement is installed. `GT5P_AUDIO_NATIVE=0` restores the portable
images. Registrations happen before workers or lookup caches can run.

**SPU rendering.** The baseline's workload-4 sample is led by GT5's own
vector kernels (body `0x0196FF40`, particularly blocks 0xB240, 0xAD30 and
0xC5E0), not a measured Prologue-style sorted-list replacement. A private
FMA copy of that body is available with **`GT5P_SPU_FMA=1`**, off by default.
Before replacing its function table, the dispatcher checks the loaded
55,488 bytes at `0x0196FF40` against fingerprint `76FF30204F3B9A9E` and
preflights image 51's whole table. It retains the overlay mapping and all
guest branches, registers, DMA and interrupt handling. This compiles the
existing translated code with hardware fused helpers; it is not a new
handwritten approximation of the render algorithm. Broader scene and
race acceptance is still needed before making it a default. F8 exports
this switch so a report identifies the active path.

The already measured `gt5p_spu_clear_words` loop now uses one bulk clear,
or two when local store wraps, instead of a host word-at-a-time loop.
It still leaves the final iteration lifted to reproduce every scratch
register. `GT5P_SPU_NATIVE=0` disables it; check mode 2 leaves guest state
untouched. The live run reports tens of thousands of native clears per
five-second window.

**Frame-pacing result: no GT5 race sleep to skip.** The `perf39-audio`
High Speed Ring trace recorded 850 render frames, including the rolling
start, and **zero** render-thread `S` (usleep) events. Logging every sleep
(`PS3_USLEEP_LONG=1`) found thread 32's sleeps only while booting/loading:
33,332 us at `0x006474B8` and 2,000 us at `0x00A59F9C`. The continuous
16,000/12,500 us callers belong to other service threads. They are not
Prologue's history-based frame padding. `frame_pacer_sleep_lr` therefore
stays unset for GT5; bypassing those service sleeps would not implement
the Prologue optimization. Other GT5 modes remain unmeasured.

**Validation.** Release engine and launcher build against the private
runtime. `audio_native.py` checks both target tables, CPU/OS fallback,
missing fingerprints/IDs/functions, all-or-nothing preflight, independent
audio/render switches and render-body fingerprint mismatch. The real
registry replacement check also passes. `audio_math.py`: six million
fused-helper lanes match scalar `fmaf`, MXCSR controls unchanged.
`audio_gt5.py`: 512 comparisons of the actual private mixer loops at
0x4720/0x4C80 agree with scalar fused code for all registers and all
256 KiB of local store, FTZ/DAZ on and off. `spu_clear.py`: 1,200 actual
lifted-loop comparisons, including LS wrapping, unaligned bases and
nonzero-fill fallback, plus check-mode state retention. The new tests
extract private lifted instructions into ignored scratch files; no game
code or data is added to the repository.

The `perf39-on` live High Speed Ring run registers 2,410 native audio
functions and 498 render-body functions, reaches gameplay and draws the
race/HUD/mirror. Audio runs at ~187.5 blocks/s, 0% silent in the recorded
race windows. These are functional checks, not a controlled FPS improvement
claim. Hardware FMA agrees with scalar fused arithmetic; rare rounding
results may differ from the portable double-intermediate approximation.
The merged `perf40-final` run uses default native audio, bulk clears and all
five wait hooks, with render FMA off. It reaches gameplay after the latest
split-storage fix; 1,132 traced render frames again contain no `S` events.
No `Q` sleeps occur on any thread in that window, so the new hooks are
wired but this run does not establish a long-wait scheduling benefit.
Audio remains ~187.5 blocks/s with 0% silent blocks in the race windows;
one startup underrun is reported, without a growing race underrun count.
The portable rollback run also reaches gameplay. All 36 settings/export
checks and the merged split-storage translator regression pass.

All captures, traces, image aliases and caches remain private in scratch.

## Phase 39 - Disc access with separate player storage (2026-11-11)

The user's SSD setup showed text but no foreground panel/controller diagram
in Options > Button Assignments, with both DXC and FXC. All 156 installed
assets opened in the original session matched their source files byte for
byte. However, cellFs prepended the writable storage root to the launcher's
absolute disc mapping. Both attempts to open `GT.VOL` failed with an invalid
host path containing two drive letters. Update assets could still load,
masking the missing disc access. The earlier launcher fixture tests did not
exercise the actual runtime's path translation.

The runtime now roots only relative mapping destinations under its VFS root;
absolute drive, UNC and slash-rooted destinations retain their own root.
Overlong output paths fail instead of silently truncating.
`PS3_FS_ABSOLUTE_MAPPINGS=0` restores the old concatenation.

Validation: production cellFs translator regression checks cover absolute
paths on the same and different drives, UNC/slash roots, relative developer
mappings, bare device roots, short output buffers and rollback. Release build
and runtime patch verification pass. A live SSD-profile launch now opens and
reads the actual disc `GT.VOL` successfully. The user confirmed restored
artwork; paired RenderDoc captures retain the before and after evidence:
`scratch/ui-ssd/options_frame1833.rdc` and
`scratch/ui-ssd/fixed-options_frame2582.rdc` (private/ignored).

## Phase 38 — Skip movie, button prompts, F1 race pause and the Options hint on GT5 (2026-11-11)

Four settings-page features came from Prologue keyed to its screen-script
names, texture hashes and addresses, so on GT5 they did nothing
([prologue-gaps.md](prologue-gaps.md) 1.1, 1.2, 1.4, 1.5). Each was
measured on BCUS98114-v104 with this branch's own build.

**Skip opening movie.** With `PAD_FILE_LOG=2` and no presses, the whole
opening (logos and film) is one file, `MOVIE/tv_451_120285132.pam`, first read
1.4 s after `installed00.dat`. It is now the labelled screen `OpeningMovie`
(`screen_files`, `movie_screen` in `config/targets.json`); `src/main.cpp`
gives it to the settings as `GT5P_MOVIE_SCREEN`, which `skip_movie` turns
into `PAD_SKIP_MOVIE`. Cross 2 s into the movie skips it: the menu's
`MusicDecode` came 4.8 s after the movie started (it had not come within 60 s
without the press). Checked through a settings file with `skip_movie = true`
and the target's defaults, not only by environment.

**Screens for the settings page.** cellPad now passes labelled screens to
the page's screen hook as well as the renderer's (`PAD_LABEL_HOOK=0` off).
`GT5P_SCREEN_ROLES` (`screen_roles`) gives labels a role: `RaceStart:race`,
`Options:options`, and `screen` for the menus that end both.

- Returning to the top menu, from Options or from a race, reads no file.
  Memory snapshots at the top menu and in Options (`GT5P_MEMSNAP`, two of
  each) found the word at `0x0199359C`: 2 at the top menu, 1 elsewhere;
  `GT5P_WATCH` confirmed it through boot, menu and an Arcade race. It is
  `top_menu_word` (`GT5P_TOP_MENU_WORD=0199359C=2`) and ends both states.
- Options is `9/7T/AN`, read when the Options screen loads and in no Arcade
  run. The new label `RaceGrid` (`9/RA/HH`, the grid screen) ends a race.

**F1 pauses a race.** GT5 has the same `mListBox` class (vtable
`0x01870B78`). Snapshots of a running and a paused race show one object
with the word at +4 equal to 3 and +8 changing 3 to 7 while the pause bar is
up: Prologue's layout. The page found none at first only because it scanned
0x20000000 to 0x40000000; GT5's heap objects sit near 0x4F000000, so the range
is now `GT5P_LISTBOX_RANGE` (`menu_listbox_range`, 0x40000000-0x50000000 for
GT5; Prologue keeps its default). Live: F1 while racing pressed Start and the
race stayed paused after F1 closed; F1 while already paused pressed nothing
(1 shown) and the race stayed paused.

**Options hint.** The "PC settings" tag shows on GT5's Options screen,
Select opens the page there, and the tag goes when Options is left for the
top menu.

**Button prompts.** A texture dump of menus and an Arcade race
(`RSX_TEX_REPL_DUMP`) found GT5's help-bar buttons: Cross, Circle, Triangle
and Square as 36x36 A8R8G8B8 linear textures, and R1 as 68x52 DXT5. The
replacer handled DXT5 only; it now also handles A8R8G8B8 (linear, or
swizzled with power-of-two sides; `GT5P_GLYPHS_ARGB=0` off). These icons'
bytes are R,G,B,A in memory (the alpha is the fourth byte; the title's
sampler remap reorders them), so `textures.txt` entries take `order=rgba`.
`GT5P_GLYPHS_DBG=2` writes the game's and the replacement bytes to
`scratch/glyphs`. Live on the Arcade and car-list screens: Xbox (A/B/Y),
Nintendo and keyboard (Z/X) art replace the PlayStation buttons; a
PlayStation pad keeps the game's art. The R1 texture was replaced but the
screen showing it was not captured.

**Tests.** `debug_export.ps1` passes (36 checks). The runtime patch's
`cellPad.c` section changed; the patch applies cleanly and reproduces the
tested runtime.

**Limits.** Measured on Arcade screens, Options and High Speed Ring only.
GT Life, licence and replay screens may use other button textures or other
screen files. Where another GT5 screen draws a button with a texture not in
the list, it keeps the PlayStation art. The top-menu word is one address in
the executable's data; a different executable would need it measured again.
## Phase 37 - Native player setup and storage selection (2026-11-11)

Adapted Prologue's native launcher for GT5's disc/update layout. `tourline5.exe`
offers the same default/current or custom storage choice (including external
SSDs), then selects the BCUS98114 v02.00 disc, 01.04 installed data and decrypted
executable. The user's RPCS3 can decrypt a temporary copy of the update's
EBOOT.BIN. Exact ELF size/SHA-256 are pinned in `config/pt5-player.json`, measured
against both input/EMAIN.ELF and RPCS3's decrypted EBOOT.elf. No Prologue
executable addresses or preparation catalogue were copied.

The disc is read in place. Installed data is staged, copied and SHA-verified
before activation. Replaced imports are backed up; saves remain separate.
Storage relocation also copies/verifies before changing the locator, retaining
the source. Overlapping/nonempty destinations, linked source entries and missing
external drives are handled without resetting the saved selection. Copying has
native progress/cancellation. Source game files and old developer profiles are
unchanged.

The launcher sets the engine's existing root/VFS/game/settings/cache paths and
owns its process group/storage locks. F1 Restart signals it to wait for exit and
start again under those locks; direct launches keep their original restart path.
New profiles use 720p/2x MSAA and the current DXC default. The existing release
allowlist includes the launcher, shortcuts and metadata. `--stage-dir` creates
an unpacked player folder without game files. The earlier release ZIP remains
unchanged. [Setup instructions](setup.md).

**Validation:** integrated Release build; production launcher with synthetic
identities and a fixture engine; import/check/launch, source retention, SFO/ELF
rejection, settings retention, managed restarts, storage migration including
saves/cache, missing-drive retention, profile locks, junction refusal and engine
tampering. Copy failure and failure at final setup commit preserve/restore the
previous setup. A mock RPCS3 child verifies temporary-copy decryption, quoting,
nonzero exit and missing-output errors.

Production `--check` passed read-only against actual disc/installed data, update
ELF and matching engine through an isolated validation profile. No game process
was started, stopped or driven: the other thread's session was left alone. This
is not live-game or physical external-drive acceptance. No public release was
published or replaced.

## Phase 36 — GT5 race scope: the race set is learned and prepared (2026-11-11)

**Found.** On GT5 the renderer never knew a race was loading. Race scope and
the loading gate key on Prologue's `.gpb` screen scripts; GT5 reads hashed
PDIPFS paths, so no name ever matched. Evidence from earlier runs: `race index
0->0` on every boot, no `[race-prewarm]` line, and a menu index of 9,094
entries cut to its 8,192 cap. Every race pipeline was filed as a menu
pipeline. The race pack and helper threads of Phase 35 could not run at all,
and neither could the race shader pack (Prologue Phase 103).

**Measured on BCUS98114-v104** (private build, `PAD_FILE_LOG=2`, which logs
every stat/open; five scripted runs, Arcade mode):

| File (PDIPFS tail) | Read when | Runs |
| --- | --- | --- |
| `5K/E1` | start of a Single Race load | every first load of a session; not on a Time Trial load later in the same session |
| `9/OC/B7` | 4 to 15 s into every race load | every load measured, including that Time Trial load |
| `9/HV/GE`, `9/7B/M3`, `9/9U/4I` | Arcade, track list and car list screens, on every visit | re-read after leaving a race |
| `55/04` | race start from the grid, every time | all |
| `9/RA/HH` | the starting-grid screen, also when a race is left for it | most |

A run on the next track in the list read 11 different asset files and the
same markers, so the markers are not per track. Leaving a race returns to the
grid screen without reading a menu file; leaving the grid reads the Arcade
screen. Going back to the main menu reads no file at all.

**Changed.**
- cellPad: a labelled `PAD_MILESTONE_FILES` entry is passed to the listener
  on every read (`PAD_LABEL_HOOK=0` marks only). `PAD_FILE_LOG=2` logs every
  stat/open.
- Backend: `RSX_SCOPE_LABELS` gives labels a role. `<label>:load` acts as a
  race load (race scope, loading gate); `<label>:menu` as a menu screen.
- `config/targets.json` holds the measured `screen_files` and `scope_labels`
  for BCUS98114-v104; `src/main.cpp` sets both variables from them
  (`GT5P_RACE_SCOPE=0` off; a value already in the environment wins).
  `RaceLoad` and `RaceAssets` are loads; `Arcade`, `TrackList` and `CarList`
  are menus.
- Index maintenance moves race members out of the menu index
  (`RSX_PSO_MENU_EXCLUDE_RACE=0` keeps them in both). The startup pass still
  prepares them, in its race phase.

**Live, High Speed Ring, 720p, scratch copy of the FXC cache, preload off:**

| Run | Race set | Gate | Log |
| --- | --- | --- | --- |
| learn | 0 -> 775 | open at once | set recorded |
| second | 775 | 640 ms, 4 helpers, files | pack stored, 35.9 MB |
| third | 781 (6 new) | 187 ms, files | pack stale, rewritten |
| fourth | 781 | 93 ms, pack hit, 17 ms read | 0 rejected |
| defaults only, two loads in one session | 781 then 786 | 109 ms pack hit; second load from files | race scope ended at the Arcade screen |

Race pictures after a pack-hit load show track, cars, HUD and mirror. A boot
with preload on then rewrote the menu index from 8,193 to 7,379 entries.
`race_prewarm.py` (16 checks) and `pso_async.py` (7 groups) pass.

**Also seen.** With preload on, the menu-time pass prepared 8,192 "menu"
pipelines in 199 s and one five-second window at the main menu had 72
frames. One scripted run lost its Right press there and entered GT Life.
The menu set shrinks as races re-learn their pipelines; it was not measured
again after that.

**Method.** The test build was linked from the main checkout's existing
object files plus the three changed sources (`main.cpp`, `cellPad.c`, the
D3D12 backend) compiled with the flags in that checkout's `build.ninja`, so
the lifted code was not rebuilt. A full `scripts/build.cmd` build of this
branch has not been run.

**Limits.** Arcade Single Race and Time Trial on two tracks only. GT Life
events, licences, special events, online and replays were not measured:
if they do not read `5K/E1` or `9/OC/B7` they get no race scope, as before;
if they do, race scope lasts until an Arcade, track-list or car-list screen
is read, so GT Life menus visited after such a race would be learned as race
pipelines. No timing comparison against the single-thread path was made on
GT5: the gate is under a second either way at this set size. Not tested with
DXC. GT5 draws its own loading progress bar, so Prologue's bar is not needed.

## Phase 35 — Race pack and helper-thread race preparation (2026-11-11; run in game in Phase 36)

Ported from Tourline Prologue Phases 221, 228 and 229, on branch
`port/deferred-prologue-improvements`. The loading gate used to prepare the
learned race set one pipeline per worker turn, opening a recipe, two bytecode
files and a driver blob for each. It now uses four helper threads
(`RSX_RACE_PREWARM_THREADS`, `=1` old) and one file,
`shadercache/warmup-v1/race-pack-v1.bin` (`RSX_RACE_PREWARM_PACK=0` old).
The renderer writes the pack after a load whose pack was missing or stale.
The menu-time warmup reads the same file for its race phase. Details,
differences from Prologue's code and the test list are in
[prologue-sync-review.md](prologue-sync-review.md), "Follow-up".

**Measured (synthetic only):** `scripts/test/race_prewarm.py` runs the real
backend code on D3D12 WARP with 48 pipelines: 6 of 6 runs pass. With every
per-file input moved away, the pack alone prepares all 48. Damaged, stale and
reordered packs, a refused driver blob, overlapping reloads and shutdown
during a load are covered. The Python tool rebuilds the renderer's pack byte
for byte. `scripts/test/pso_async.py` passes on the rollback path.

**Not measured:** no GT5 run, no `gt5.exe` link, no loading time, memory or
picture check. Prologue's loading-time figures are for its own title and are
not carried over. The live checks are listed in the review document.

## Phase 34 - Optional DXC guest shaders (2026-11-11)

Implemented Prologue's DXC/SM6 path on the isolated GT5 5244db9 runtime, with
GT5-specific selection, cache and dependency handling. No executable constants,
SPU code, generated sources or shader translation were replaced. The shared
runtime remains untouched. The compatibility patch changes only its backend
section relative to Phase 33; all other 82 sections are byte-for-byte retained.

F1 SHADERS now offers FXC/DXC, saved as `video.shader_compiler`; the environment
override is `RSX_SHADER_COMPILER`. Restart is required. FXC remains the default.
The pinned official v1.8.2502 compiler/validator pair and notices are fetched
with `scripts/get_dxc.py`, hash-checked, then copied beside the engine by CMake.
The loader selects one guest compiler before compilation, checks device SM6
support, and falls back to FXC if the pair is missing. Individual shader failures
never fall back across stage formats. F8 reports the actual compiler/cache.

DXC uses strict HLSL 2018, literal resource-array scalarization and a distinct
`dxc-1.8.2502-sm60-v1/` child namespace for bytecode, bundles, packs, driver PSOs,
recipes/indexes and profiles. Existing FXC data is preserved. Synchronous and
asynchronous compilation map targets/keys consistently. DLL initialization and
cache resolution use `InitOnce`; compiler objects are released after each call.
The port's paired helper shaders retain FXC.

The offline script now targets `gt5.exe`, checks both game process names, accepts
`--compiler`, verifies the requested DXC pair and keeps its log/cache namespace
consistent. A bounded executable-catalog check extracted 203 programs and
prepared one program's two variants: two compiled, zero rejected, guest entry
not executed (`scratch/dxc/offline.log`). See [DXC setup](dxc.md).

**Checks:** release build; production C compiler block with signed DXIL, sparse
root-signature PSO creation on WARP, concurrent init/compilation, repeatability,
error propagation, explicit/invalid/unset selection, missing compiler and
missing-validator fallback; archive integrity/notices; bundle corruption/repair;
production asynchronous PSO queue; settings/export and F1 save/restore. The
six-row shader page now fits above its help text. Full patch application and
reverse-check pass in a clean pinned runtime, with matching backend text after
Windows checkout EOL normalization. Runtime setup `--check` passes.

**Live:** `dxc34-cold` reaches the menu and High Speed Ring, then runs another
40 seconds; `dxc34-warm` reaches RaceStart and runs 30 seconds. Window captures
show road, cars, crowd, HUD and rear-view image. Warm startup prepares 859
recorded DXC recipes with zero rejections in about 2.3 seconds. These changing
scenes are not an FPS comparison or a full-race/stall acceptance test. Explicit
FXC selects the old cache and renders GT Life; that run's timed input misses
Arcade, so it is not a successful race-route comparison.

**Why DXC is opt-in:** 491 translated sources were captured locally. Two trials
of the first 100 in the Prologue GPU parity diagnostic execute 20 vertex and
75 pixel shaders, with zero compile failures; five CPU-fetch vertex shaders
are unsupported by that harness. Four vertex shaders flag non-finite
differences and six pixel shaders flag values beyond 1/1024 tolerance, without
discard-coverage differences. Smooth-texture trials still flag four pixel
shaders. The FXC-vs-FXC optimization-level control has zero differences across
6,782,976 values. These artificial inputs do not prove a visible game defect,
but parity is not established. Reports/corpus remain ignored under
`scratch/dxc/`. Further analysis and broader rendering acceptance are required
before switching the default. Phase 32's intermittent freeze remains open.

## Phase 33 — Shared improvements from Tourline Prologue v0.2.5 (2026-11-11)

Reviewed the source range from common ancestor `7ca5059` through Prologue
`7d0ab12` (236 commits including merges). The complete adoption/defer record,
source commits, rollback switches and validation are in
[prologue-sync-review.md](prologue-sync-review.md).

Ported analog pressure and PPU join-lifetime fixes; trigger response and
optional SDL feedback; the 128-byte capability response; cheaper shader text
and sample sharing; separate preload/demand badges; source-keyed shader
bundling; process priority; optional texture LRU and bounded hitch diagnostics.
New settings enable preload by default, preserving existing explicit false.
The default runtime is isolated in `../ps3recomp-tourline5`, still on the GT5
5244db9 base with this branch's compatibility patch. The shared runtime was
left untouched. No GT5 addresses or generated sources were replaced.

**Measured:** delayed PPU exits pass 128 iterations and original/rollback
reproduce premature slot reuse. Trigger/capability/feedback fixtures pass;
physical vibration is not verified. Two WARP vertex comparisons total
3,899,392 output values with zero differences. Fragment arithmetic, volume
lookups, async PSO queue, bundle corruption/repair and settings/export checks
pass. Release `gt5.exe` builds. F1 Controls/Feedback values save correctly;
Controls, Feedback and Debug captures were inspected.

**GT5 run:** `prologue-sync-race` reaches MusicDecode, Arcade, TrackList,
CarList, Transmission, RaceLoad and RaceStart, then runs another 40 seconds.
Window shots show the track, cars, names, HUD and rear-view image. The shader
bundle imports the old files while retaining them. This first run compiles new
shader text: it is not an FPS comparison or a full-race/stall acceptance test.
Phase 32's intermittent 2.5-second freeze remains open.

Prologue's native assignment/opening hooks, catalogue, player release,
DXC/interpreter migration and texture/PSO preparation redesign need GT5-specific
work and were deferred. The existing GT5 milestone system and 256-event input
scripts were explicitly retained when porting the newer input implementation.

## Open race rendering bugs (user report, 2026-10-29)

Seen before the Phase 23 fixes; not caused by them.

1. About 18 s into the race (and during the rolling start) the screen
   flickers and the road turns blue for a split second. Not reproduced
   after Phases 23-25: window shots every 60-80 ms over the first 40 s
   after RaceStart (`scratch/burst/bf1`, `bf2`, ~370 shots) show only the
   intro camera, START and the bridge's shadow. Hypothesis, untested: a
   dropped SPU display list (the false park timeouts of Phase 23, frequent
   at the start) leaves a frame without its road, sky colour behind.
2. ~~A dark band lies across the road ahead.~~ Fixed, Phase 25.
3. ~~The position list shows numbers but no names.~~ Fixed, Phase 24.
4. ~~After a collision the hit car's textures break into rainbow colours.~~
   Fixed, Phase 26.

## Phase 32 — The 2.5 s race freeze: a stalled job-count decrement (2026-10-30; fixed in Phase 42)

**Shape.** Roughly every second race has one or more freezes of 2.4-2.85 s
(near-constant length) at varying track points. Independent of vsync
(happens with `RSX_PRESENT_SYNC=0`) and of the SPU interpreter (new: every
interpreter run over 50 ms is printed as `[spu-interp]`; none in a frozen
run). The walker sits parked on an unfilled SPU command block; it is not
the park timeout (the block fills by itself).

**What the dumps show** (`GT5P_STALL_MS=1000`, five frozen runs):

- Every time, one workload-0 lane is inside job body `0x01697100` in the
  routine at LS 0x89F8 (called from 0x5F40, lr 0x5F44): GETLLAR the line
  at `0x48E64080`, decrement its first word, PUTLLC, retry from 0x8A1C on
  failure. Its job index lags the list head (e.g. 0x0C9 vs head 0x0EB).
- That word is a per-frame job countdown: the game thread (`gFKsE`, PPU
  store) sets it to 0x20 every frame and workload-0 jobs decrement it
  (`SPU_ROWLOG=48E64080 SPU_ROWLOG_FROM=0`). Normally all 32 decrements
  land within ~5 ms. Before a freeze the count stops part-way (0x10, 0x0F)
  and **nothing writes the line for ~2.5 s**, then it resumes.
- So the stuck lane's PUTLLC is not losing to another writer. Between two
  snapshots 1.5 s apart the lane advanced only ~1,000 drain steps: it is
  not spinning hot either, which points to it being blocked in the
  runtime around the GETLLAR/PUTLLC (the global lock-line lock,
  `spu_lockline_lock`, is a candidate) rather than in guest code. Not yet
  proven.

**Result (`fu2`, lane host stacks).** Every workload-0 lane thread is in
`spu_lockline_lock` (the stuck one via `spu_wrch` from
`gt5p_b01697100_spu_func_00008A24`, the GETLLAR; the others from the job
manager). So no lane holds the global lock-line lock: another thread holds
it for ~2.5 s. Hypothesis, to verify next: priority inversion. Waiters spin
with `_mm_pause` and `SwitchToThread` (which only yields to threads on the
same CPU) at above-normal priority on pinned cores, starving a lower-priority
holder (e.g. a PPU thread inside `VM_WRITE_COH` or a coherent atomic) until
Windows' starvation boost runs it after a few seconds, which fits the
near-constant freeze length. Next: record the holder's thread id in
`spu_lockline_lock` and print it in the stall dump; then make waiters
block (e.g. `WaitOnAddress` after a short spin, with a switch) instead of
spinning.

**How the stack was captured.** The stall dump now
prints each SPURS pool lane's host call stack (`[stall] lane-stack`,
tids from `g_spurs_lane_tid`); run
`scripts	estzhunt.ps1 -N 6 -Prefix fu GT5P_STALL_DUMPS=3 GT5P_STALL_SECOND_MS=300`
(race runs with `RSX_PRESENT_SYNC=0 GT5P_STALL_MS=1000`, stops at the first
gap over 1 s), resolve the stack offsets against `build/gt5.map`, and see
what the lane in 0x8A1C-0x8A54 is blocked in, and who holds it.

New diagnostics: `[spu-interp]` long interpreter runs; `SPU_ROWLOG_FROM`
(first offset shown); `GT5P_STALL_DUMPS` / `GT5P_STALL_SECOND_MS`
(repeated snapshots); `[stall] body@4000` (resident job body header, match
against `analysis/spu/body_*.bin`); `[stall] lane-stack`; lane threads log
`wid=`/`lane=` at start.

## Phase 31 — Native hooks in workload 4; a profiler artifact (2026-10-30)

**Correction to Phase 30.** "~28% of workload 4's busy time is its
label-poll delay loop (QPC reads in `spu_host_ns`)" is wrong. A native hook
on that loop (LS 0x4600 in body `0x0196FF40`) never ran, and
`SPU_DEC_HIST=1` (new: the (image, pc) that read the decrementer most, every
5 s) shows every decrementer read in the race comes from the job manager
(image 1: 0x25F8, 0x2C50, 0x19F0, and the stub at 0x40DC-0x4094 every body
carries), ~300k a second, about 0.1 ms of lane time a frame. The sampler had
charged lane threads' samples inside a system call to a stale return address
(`spu_host_ns (dll)`). Treat `(dll)` buckets of lane threads as unreliable;
the delay hook was removed.

**Table clear, LS 0x4C14** (`gt5p_spu_clear_words`, `spu_native_hooks` in
`config/targets.json` for BCUS98114-v104; run `scripts/spu_native_patch.py`
after every SPU lift): the body zeroes 320 words of local store one at a
time, ~370 times a frame (`GT5P_SPU_NATIVE_STATS=1`). Done natively up to
the last word, which the lifted loop then writes, so its registers end as
before. `GT5P_SPU_NATIVE=0`: off. A/B (vsync off, two runs each): 44.1 and
47.7 FPS on, 51.1 and 48.0 off; both "on" runs had the known 2.8 s walker
park (also seen with it off, `ab0`), medians 19.1/19.1 against 18.1/19.4 ms.
Within run-to-run noise, as expected for ~3% of one workload's lane time.

Note: while the display sleeps, vsync presents are throttled to ~4 FPS
(every frame "waited ~250 ms for the GPU"); `RSX_PRESENT_SYNC=0` measures
normally.

## Phase 30 — Game-thread overhead; the frame is an SPU job chain (2026-10-30)

**Game thread profile** (`GT5P_SAMPLE`, `GT5P_SAMPLE_DLL=1`, race): ~45%
blocked in the user-command wait, the rest spread thin over guest code
(the hottest guest function, `func_002FD96C`, a vector loop, is 2%). Of
its running time ~8% was `ZwSetEvent`, plus semaphore calls for every
lightweight mutex and `SetThreadPriority` calls. Changes, each switchable:

- `PS3_LWM_FUTEX` (on): `sys_lwmutex` lock/unlock is a compare-exchange
  on a word in the slot, `WaitOnAddress` only when held; timed waits give
  up without leaving a permit. Every lock and unlock was a semaphore system
  call. Also used by `sys_lwcond_wait`.
- `SPURS_KERN_WAKE_LAZY` (on): the kick stores the ready count first, then
  signals the kernel event only while the kernel waits (a `pending` flag
  makes a wake that lands during its scan count).
  `SPURS_KICK_BUSY_SKIP` (on): no wake at all while the workload's lanes
  run; the group's end clears `busy` and wakes the kernel after the store.
- `PS3_PRIO_CACHE` (on): `sys_ppu_thread_set_priority` skips the three
  host calls when the thread's host level is unchanged (creation always
  applies).
- `PPU_LOOKUP_CACHE` (on): a 1024-entry per-thread cache in front of the
  PPU function table for indirect calls.

Game thread CPU per frame (timeline `C`): 10.0-10.1 -> 9.3 ms. **FPS did
not change** (51-52; `v1`-`v3`: 52.4, 48.2 with the known 2.6 s park,
51.6): the game thread now waits that much longer.

**What a cycle waits on** (user command to user command, scratch
`tail.py`/`cyc.py`, timeline with new events: `B` = render-ring label
writes 0x400-0x5FF, `A` = writes to a `SPU_ROWLOG` line). Mean of `gl6`:
cycle 18.9 ms; game thread prepares its flip at 9.7, last workload-1 kick
8.9, workload 1 ends 12.6, workload 0 7.9, **workload 4 ends 18.0**, user
command ~0.9 ms later. Workload 4 (`PDI`, labels 72-79 = per-SPU output
ring read positions) is kicked once per cycle by the game thread right
after it wakes (its ready byte, set by inline atomics, is cleared by the
job manager at pass end, pc 0x2C38). Its pass lasts until its last jobs,
which follow workload 1's lists and the walker freeing ring space: in one
cycle the walker sat idle 17-21 ms, then walked 5.6 ms of workload 4's
draw-heavy output in one burst. Workload 4's busy time is mostly body
`0x0196FF40` code (spread over ~30 functions) and ~20% SPU runtime
(indirect branches, drain, DMA). (A "28% label-poll delay loop" reading
here was a profiler artifact; see Phase 31.)

Not the cause: lane stagger (`SPURS_LANE_STAGGER_MS=0` 52.2 FPS,
`SPURS_LANE_STAGGER_US=300` 51.0, cycle unchanged), kernel idle cadence
(a ready count of 4 counts as kicked).

So the next lever is the SPU chain (workload 1 and 4 job code, the walk
of workload 4's output), not game logic.

## Phase 29 — A cheaper FIFO walk; where a race frame waits (2026-10-29)

Frame test (`gt5boot.ps1 -Route race -FrameTest -Settle 50`, 720p, warm
cache), one run each, same build line:

| Change | FPS | Median | Late (>20 ms) | Walk ms/frame |
| --- | --- | --- | --- | --- |
| before (`pf1`) | 43.6 | 19.5 ms | 47% | 14.1 |
| volatile textures copied once a frame (`pf3`) | 47.0 | 18.7 ms | 37% | 10.9 |
| + method runs (`mr1`) | 47.9 | 18.2 ms | 31% | 10.0 |
| + DRAW_INDEX_ARRAY coalescing (`dc1`) | 48.8 | 17.9 ms | 28% | 8.8 |
| ceiling: every draw skipped, `RSX_VTX_SKIP=1` (`vs1`) | 54.5 | 17.5 ms | 23% | 3.8 |

- **Volatile texture snapshots** (`tex_snap_draw`): a texture seen changing
  between uploads is copied at record time, and the copy was redone at
  every draw that binds it. GT5 streams textures, so many are volatile;
  the memcpy was ~15% of the walker. Now once per frame per texture
  (`RSX_TEX_SNAP_EVERY=1`: old). The first copy is also the one a later
  NV0039 copy must not replace (Phase 28), which the re-copy undid.
- **Method runs** (`rsx_process_method_run`): `RSX_METHPROF=1` (new) gives
  the method mix: ~150-200k words a frame, a third vertex-program microcode
  (GT5 re-sends each draw's program, `0x0B80`-`0x0BFC`), a third transform
  constants. The walker now hands a header's microcode and constant words
  to one call instead of one dispatch each. Rewriting microcode with the
  same words no longer advances `vp_ucode_gen`, so the VS lookup memo
  survives the re-send (`RSX_VP_SAME=0`: old). `RSX_METHOD_RUNS=0`: off.
- **Draw coalescing** (`rsx_process_draw_index_run`): libgcm splits a draw
  into 256-index `DRAW_INDEX_ARRAY` words, ~3 a GT5 draw, and each paid the
  backend's whole per-call recording. Contiguous triangle-list words of one
  header now go as one call of up to 1024 indices (the indexed path's
  limit): backend calls ~3,900 -> ~1,700 a frame for ~1,170 records.
  `RSX_DRAW_COALESCE=0`: off. Window shots unchanged.

**Texture pool: the streaming stretch.** One 5 s stretch of every run
(the same place on the track) ran at ~100-130 frames, replay 27-38 ms a
frame. `RSX_TEXUPSTAT=1` (new: uploads per frame, new or changed, bytes,
held-texture checksum time, resource creation time, the most uploaded
textures) showed GT5 streaming the next section in: ~22-35 new textures a
frame, each creating a committed texture and a committed staging buffer,
~0.24 ms per creation, ~9 ms of replay a frame. Released texture and
staging resources now go to a pool and are reused for the same
description (`RSX_TEX_POOL=0`: off; `RSX_TEX_POOL_MB`, default 192, a
quarter of it for staging; unused 600 frames: freed). The replay drains the
GPU before recording, so pooled resources are idle. Creation in that
stretch: 22.6 -> ~1 M cycles a frame (89% pool hits).

| Run | FPS | Median | p99 | Late | Longest |
| --- | --- | --- | --- | --- | --- |
| before (`ck1`) | 48.8 | 18.0 ms | 82 ms | 28% | 237 ms |
| pool (`tp1`) | 50.0 | 18.4 ms | 35 ms | 32% | 1229 ms |
| pool (`tp2`) | 45.5 | 18.5 ms | 41 ms | 35% | 2643 ms |
| pool (`tp3`) | 52.2 | 18.1 ms | 34 ms | 29% | 75 ms |

The cluster of 150-260 ms hitches every earlier run had at 137-145 s is
gone. `tp2`'s two 2.6 s gaps are the walker parked on an unfilled SPU
block (`park at io 01055080 held 2563 ms`), the shape of Phase 23's
unexplained 2.6 s frame; `cs0` (before the pool) had one of 2.8 s. Open.

Also tried, kept as switches: `SPU_DEC_FAST` (on; decrementer reads
without 64-bit divisions, ~70 -> ~15 ns), `SPU_COH_MIRROR` (on; a packed
copy of each context's reserved line so notifies skip contexts),
`SPURS_KICK_SAME_WAKE=0` (experiment; a kick storing the count already
there skips the kernel wake: an idle workload keeps its count, so its next
kick waited for the 1 ms poll, kick->dispatch 0.01 -> 0.1 ms; default stays
wake-always), `SPURS_LANE_PRIO_WIDS=<wids>` (off; lanes above normal). No
FPS change measured from any of them alone. Current build (`fin1`): 51.7
FPS, median 18.2 ms, p99 37 ms, longest 105 ms.

**Where the frame waits** (`PS3_TIMELINE` + scratch `crit.py`). The game
thread (`gFKsE`) works ~10 ms a frame, then waits in `sys_cond_wait` for a
user command near the end of its frame's commands (~8-9 ms). With draws
recorded, the walker is busy for ~6 of those ms. With every draw skipped
(walk 3.8 ms) the wait is still 7.8 ms and the walker idle most of it:
the critical path is then workload 4 (`PDI`, a WWS job list): kicked when
the game thread wakes, its pass takes 8-25 ms, its list is walked and the
user command follows. Its lanes are ~77% idle; a hot loop at LS 0x4540-
0x4600 in body `0x0196FF40` DMAs a value, compares it with three bounds
and delays 2,400 decrementer reads between tries: it waits for the
command stream to pass a label. Which label, and what holds it, is next.

Ruled out: shader work (all from cache; `RSX_SHADER_WARMUP=1` preloads
7,325 pipelines and the per-5 s frame pattern is unchanged, so the dips
follow the track), user-command delivery (raise to handler 0.3 ms mean),
`SPURS_LANE_PIN=0` (34 FPS, multi-second stalls).

## Phase 28 — One-frame texture flashes: copies ordered with replay (2026-10-29)

User video stills of the flash: the road as purple noise, grass texture on
the road, noise in the mirror, each for one frame, with "Compiling
shaders" up. The FIFO walker performs GT5's NV0039 copies (texture moves
in VRAM, Phase 21) as it walks, but replay reads texture bytes later; a
copy in frame N+1 changed textures that frame N (still replaying) or the
earlier draws of frame N+1 itself had bound. Measured: with
`RSX_COPY_SNAP_DBG=1`, many copies of 0x55580 bytes each race land on
textures of the frame being replayed.

`rsx_d3d12_before_guest_copy` (called by the NV0039 path before it copies):
waits for the frame being replayed if it binds a texture in the range (at
most `RSX_COPY_SNAP_WAIT_MS`, 30; uncapped, waits behind a replay's
pipeline wait made 0.6-0.7 s hitches), and copies every texture the frame
being recorded binds there into its `snap` list (`RSX_TEX_SNAP`'s
mechanism; `TEX_SNAP_MAX` 16 -> 128). Each frame keeps a list of its
distinct textures (`FrameSet.ts`) so the check is cheap. `RSX_COPY_SNAP=0`:
off. Cost: walker +2 ms/frame, about 1-2 FPS (`cs11`-`cs13`: 45.2/46.9 on,
47.1 off); the waits are the game's copies of the same ranges every frame,
which the console also runs in order. Not reproduced here before or after
(cold shader cache, 720p and 1080p 2x, shots every 40 ms: `fl0`-`fl3`); the
user's run compiled 7,000+ shaders, far more replay lag than these.

## Phase 27 — 1080p race drawn at full width (2026-10-29)

User report: antialiasing looks bad at 1080p. At 1080p GT5 draws the race
into a 1280x1080 surface (`0x01980000`, surface AA mode 3, 2x side by side,
which the backend does multisample) and stretches it to 1920, as on the
console: soft, stair-stepped edges. GT5P's `RSX_RACE_FULLWIDTH` makes a
2/3-width race surface full width, but only with native scaling on
(`RSX_RENDER_HEIGHT` above the guest height: 1440p, 4K). The backend now
accepts `RSX_RENDER_HEIGHT` equal to the guest height (scaling paths on, no
extra rows), and GT5 sets it to 1080 at 1080p (`src/main.cpp`; an explicit
`RSX_RENDER_HEIGHT` or `RSX_RACE_FULLWIDTH=0` overrides). The scene target
becomes 1920x1080; HUD, mirror and list unchanged; lamp posts and barrier
edges visibly cleaner (`scratch/pv/aa_crop.png`). One run each: 48.7 FPS
(1280) against 45.8 (1920). The menu is not affected; its wavy grandstands
are the same either way (depth of field or haze, not investigated).

## Phase 26 — Rainbow noise on damaged cars (2026-10-29)

Reproduced with the chase camera (`gt5boot.ps1 -ExtraHold
"@RaceStart+3000-3200:SELECT"`, new): every car hit showed rows of
coloured noise on its body. RenderDoc pixel history (`RSX_RDOC=1`) put the
body on a draw sampling a 256x512 map whose top half held scratches and
whose bottom half was noise. Each car has such a map (`0x0xxx9100`, guest
unit 8): cleared opaque black at race load, and on a hit the game blends
the damage over it (program `0x06A41401`, viewport the whole map).

- **The map was created from main memory.** A new render target is filled
  from guest memory first; the address came from `cellGcmResolveOffset`,
  which prefers the IO mapping, and GT5 maps main memory to IO from offset
  0: the target at local `0x06A99100` was filled from `0x46A99100`. The
  damage, blended over that, left the rest as noise. Targets are now
  filled from local memory (`RSX_RT_INIT_LOCAL=0`: as before), as the
  eviction write-back already writes (Phase 21's car paint).
- **Units 4-15 read guest memory, never the live target** (the scale
  constants exist for units 0-3 only). Unit 8 now binds the target when it
  is an exact match: whole, same size, single-sample, not texel-addressed,
  not the draw's own target (`RSX_RT_TEX_HI=0`: units 0-3 only).

`RSX_CAP_RT=~<hex>` (new) captures the first frame drawing (not clearing)
to any surface whose low 16 bits match (`~9100`: any car's map).

Also open: occasional 0.4-3 s hitches in a race, a FIFO park held while a
few new shaders compile (`db3`: 2.7 s at 40 s into the race; `pn1`-`pn3`
2.6-3.0 s; `ab2` 0.24 s). Under the 3 s park timeout, so no dropped list.

## Phase 25 — Dark band ahead of the car (2026-10-29)

`RSX_SHADOW=0` (every shadow compare passes) removed it, so it was the
shadow lookup. Two faults:

- **Z16 clears read as D24S8.** The shadow map (`0x05380000`, surface
  format 0x128: depth format 1, Z16) is cleared with value `0x0000FFFF`,
  far. The clear decoded every value as D24S8 (depth = bits 8-31, stencil
  = bits 0-7): depth 1/65536, stencil 255. The scene compares with GEQUAL
  (unit address bits 28-30 = 6: lit where stored >= reference), so
  everywhere without a caster read as shadowed. Z16 clears now take the
  depth from the low 16 bits (`RSX_Z16_CLEAR=0`: as before;
  `rsx_commands.c`).
- **Three buffers for one shadow map.** GT5 stacks three cascades in the
  1024x2048 surface (rows 0-682, 682-1365, 1365-2048), each drawn with the
  target capped at its own scissor bottom, so the depth-only buffers were
  keyed 1024x682, 1024x1365 and 1024x2048; the lookup bound one, holding
  only its own cascade. A larger buffer for the same surface now serves
  smaller requests (`RSX_ZB_SHARE=0`: one per size). Alone, this made it
  worse (all three cascades present, all cleared "near"): the clear above
  had been hiding behind the missing data.

Road brightness (mean of open road, near/mid/far): no shadows 70/72/101;
before 80/87/71 (the band); shared buffer only 43/49/47; both fixes
73/74/107, with car shadows still cast.

## Phase 24 — Race position list names (2026-10-29)

**How GT5 draws a name.** At the start of a race, for each of the list's
rows, in one frame: target a 256x48 label (`0x0F445180` + 0xC000 per row,
zeta `0x01100000`) and clear it; fill each glyph's outline into the stencil
of the 2048x1080 depth surface at `0x01100000` (ZERO with write mask 0xFE
over its box, then INVERT with mask 0x80); then draw the name into the
label with program `0x0581FD41`, which samples that surface as A8R8G8B8
(remap 0xAAFF: every channel from B, the stencil byte) and uses its alpha
as coverage. The list then samples the labels every frame. The backend's
glyph-mask redirect turns the stencil fills into a colour target at
`0x01100000`; that part worked (its first row shows the glyphs).

**Three faults, each enough to empty the labels:**

- **Pipelines still compiling.** The label draws are made in one frame
  only, and replay leaves out any draw whose pipeline is still being built
  in the background (`dpso=NULL fp_pending=1`). Draws into offscreen targets
  smaller than the screen now wait for theirs: at most
  `RSX_PSO_WAIT_OFFSCREEN_MS` (500; 0: leave out) per frame in all, and a
  draw whose wait once ran out is not waited for again. Measured waits:
  15-16 ms. The first version waited for every offscreen draw, the race
  scene's 1280x720 target included, up to 500 ms each: 2.6-3.0 s hitches
  in three of three races; scoped as above, 53.6 FPS with a 240 ms worst
  frame (`ab2`, against `ab0` 52.8 FPS / 1.0 s with no wait).
- **16 render target slots.** A race frame already uses 16 before the
  labels; `off_rt_get_impl` then returned -1 and labels 2-9 had no target.
  `MAX_OFF_RTS` is 64 and `RSX_RT_SLOTS` (default 48; 16 = old) the number
  used. Targets 16 and up keep their SRVs at heap slot 32 onward
  (`RT_SRV_SLOT`; slots 21-23 are taken), and the per-draw windows moved
  up to `DRAW_SRV_BASE` 80.
- **Stale targets, once the slots stopped churning.** With 48 slots a menu
  target at `0x05A81100` (800x452) outlived its screen, and the race HUD's
  images later loaded into that memory sampled its picture: the HUD's
  labels and gauge panels disappeared. A target nothing has drawn to for
  `RSX_RT_RETIRE_FRAMES` frames (120; 0: never) is now retired through the
  eviction write-back: its pixels reach guest memory if that still holds
  what the target was made from (the labels, which the list then samples
  from memory), and it is dropped if the title has put something else
  there (the HUD's images).

Also: GT5 now waits 3 s for an unpatched FIFO park
(`GCM_PARK_TIMEOUT_MS=3000` from `src/main.cpp`; the runtime keeps 500 for
GT5P). A genuine 500 ms hold during a burst of shader compiles dropped a
list and cost a 5 s stall.

New tools: `RSX_CAP_RT=<surface>` (capture the first frame drawing to it),
`RSX_RDOC=2` with it (RenderDoc frame capture of exactly that frame),
`RSX_SKIPDBG_RT=<surface>`, `RSX_FP_OUT=<fp>:<hlsl>` (replace a program's
output, to read intermediate values from a target), `RSX_DBG_VP_FP=<fp>`,
`GCM_FTRACE_ARGS=1`, `GCM_VAL_WATCH_FT=<n>` / `_FT_HIT=<k>`.

## Phase 23 — Race freezes: two shapes (2026-10-29)

**The kick-to-dispatch delay was a measuring error.** `tl.py` charged the
kicks the game issues while a pass is running (it appends jobs, which the
running lanes take) to the next dispatch. Counting only kicks that reach an
idle workload: 0.01-0.11 ms for every workload. Fixed in `tl.py`.

**Where the game thread waits.** `gFKsE` puts a user command at the end of
its frame and waits (about 9 ms a frame) until the FIFO walker reaches it;
the pump delivers it about 0.7 ms later on the next guest HLE call. The walk
(about 11 ms of CPU a frame) is therefore the game thread's wait, on top of
its own 10.9 ms.

**Row history.** `SPU_ROWLOG_N=<n>` sets the entries per line (default 64),
each entry now carries the writer's last SPU PC, and `SPU_ROWLOG_OUT=<file>`
sends the dump to a file. 131072 entries cover about 30 s of a render list.

**The freeze: a dropped job** (`fz1`, `infl1`; both at the same place,
about 85 s into the frame test). On list `40240080` one SPU's slot took a
job (pc 0x3334) and never wrote 0xFFFF; the other lanes all leave through
0x3334 -> 0xFFFF. Just before, the log has

    [spu_interp] unimplemented op 'mpyui' (0x75340384) at LS 0x063E0
    [SPU] BRANCH-TO-0 unresolved pc=0x063E0 image=1 lr=0x0A99C

The job manager (pc trail ending 0x2C38, the job allocation) resumed a
job at 0x063E0, mid-function in body `0x016AD700` (0x63A8-0x63F8, after
an `mpyh`), where nothing is lifted. Such a resume point is an interrupt
taken while the SPU interpreter ran (it saves a precise SRR0; lifted code
only at transfers). The interpreter lacked `mpyui`, the lane's module was
abandoned with the job in its slot, and the game waited on that slot for
ever. Fixes:

- **Interpreter:** `mpyui`, `rothmi`, `rotmahi`, `mpyhhau`, `bgx` and the
  double-precision ops were decoded but had no case. `mpyhha` wrote its
  result to `rc`, which in its RR format is part of the opcode; it now
  accumulates into `rt`, as the lifter does.
- **Lifted entries:** the interpreter ran at all because body
  `0x016D2700`'s switches (LS 0x10BA8, 0x10D00, 0x11024 table) add a load
  offset they compute (`r79 = r11 - r12`) instead of r126, which
  `pic_tables` required. It now accepts any register when a `bi` follows
  (`SPU_PIC_ANYREG=0` at lift time: r126 only); 65 new entries in that body.
- `SPURS_LANE_INFLIGHT=1` (GT5P Phase 63, off) re-entered the lane, which
  left again within microseconds: the module had dropped the job. Its
  address bound (`< 0x40000000`) skipped GT5's lists at 0x402xxxxx;
  `wws_addr_ok` now accepts any committed page below 0xC0000000, queried
  and never committed (`SPURS_WWS_LOW=1`: old bound).

The lane mask keeps the old bound: GT5's headers hold four 16-bit queue
masks at +0x20..+0x2F (workload 5: `03FF 03FF 000F 000F`), so +0x2F is no
SPU mask; read as one, workload 5 ran on one lane.

**The 5-10 s stalls: a false park timeout** (`fix1`, `cv1`, `ww1`, `uc1`;
every stall). Once the dropped job was fixed, races ran on but stopped
presenting for 5-10 s a few times each. The game thread waits on an event
object at `0x01AE7E80` (`func_00D320A8` sets byte +8 each frame,
`func_00D32128` clears it from the user-command handler, on whichever
thread the pump runs; `sys_cond_wait` with a 5 s timeout). At each stall
user commands raised = delivered, but one to four fewer than frames
presented: the walker had skipped some. Every stall follows
`park at io ... unpatched for 500 ms: following put`. The park timeout
(`GCM_PARK_TIMEOUT_MS`, from GT5P) measured a hold that only reset when
the walker parked somewhere else or after a 100 ms gap. GT5's SPU lists
are the same size every frame, so the walker parks at the same io each
frame, briefly, and the hold added up across frames
(`GCM_PARK_TIMEOUT_MS=0` printed one "held 67 s" while frames ran
normally). At 500 ms the walker dropped a live list, user command
included. The hold now also resets whenever a method has been walked
since the last look (`GCM_PARK_PROGRESS=0`: old rule).
New: `PS3_COND_TRACE_ID` signal lines name the thread and lr; the stall
dump counts user commands raised and delivered.

**Boot load stuck: lanes halted as "wedged"** (`pp1`, also `pt3` on
2026-10-28). The runtime halts an SPU after 256 identical DMA transfers in
a row (`SPU_DMA_REPEAT_LIMIT`), with a 120 s grace for small reads that
poll a label, up to 16 bytes. The job manager (image 1, pc 0x2534) polls its
job queue's 128-byte line (workload 4: 0x40016000) the same way while it
waits for jobs; at boot three lanes were halted there and the load never
finished. Most race runs show one such halt on 0x01AC0C80. Reads of up to
one line now get the grace (`SPU_DMA_REPEAT_LINE=0`: 16 bytes).

**Result** (`pq1`-`pq6`, all three fixes, 100 s frame test each): six of
six reached the race and ran the window without a stall (3 s without a
present) or a halted lane. Before, about one race in three froze or
stalled.

| Run | FPS | Median | p99 | Late (>20 ms) | Walk |
| --- | --- | --- | --- | --- | --- |
| pq1 | 38.0 | 23.4 ms | 72 ms | 73% | 13.3 ms |
| pq2 | 52.1 | 17.1 ms | 56 ms | 20% | 8.7 ms |
| pq3 | 52.3 | 17.1 ms | 58 ms | 20% | 8.7 ms |
| pq4 | 52.0 | 17.1 ms | 62 ms | 20% | 8.6 ms |
| pq5 | 40.0 | 19.5 ms | 122 ms | 47% | 10.7 ms |
| pq6 | 52.5 | 17.4 ms | 53 ms | 23% | 9.0 ms |

Four runs near 52 FPS, two slower (host load is not controlled). `pq5`
has one 2.6 s frame, below the stall dump's 3 s, not yet explained.

**Ring space** (`inf1`, with that mistaken mask only). Workload 4's
three lanes spin at pc 0x04600 polling GCM labels 0x49-0x4B (guest
0x03000490..), which semaphore releases in the command stream write. The
FIFO is drained (get = put) and the game thread waits on workload 4's
progress row (0x2CB of 0x2EF): a circle. The stall dump now prints labels
0x40-0x5F.

## Phase 22 — Performance: first measurements (2026-10-29)

**Frame test.** `gt5boot.ps1 -Route race -FrameTest [-Cpu] -Settle 60`
holds Cross from RaceStart, logs every present (`GT5P_FRAME_LOG`) and
reports FPS, median/p99 interval, late share and FIFO walk over the window.
Its in-script window filter sometimes keeps only part of the log; the
reliable numbers below are over the log's last 55 s.

| Run | FPS | Median | p99 | Late (>20 ms) |
| --- | --- | --- | --- | --- |
| baseline (`perf0`) | 43.9 | 18.4 ms | 60 ms | 39% |
| inline memory on (`perf1`) | 35.3 | 24.8 ms | 91 ms | 81% |
| same build, `VM_INLINE=0` (`perf1b`) | 38.3 | 24.8 ms | 54 ms | 95% |
| + SPURS SPU count fixed (`perf2`) | 43.8 | 21.0 ms | 57 ms | 62% |

Run-to-run noise is large (the host has 26% background load); one pair is
not a verdict.

**Inline guest memory.** The sampler (`GT5P_SAMPLE=4`) had the busy guest
threads mostly in out-of-line `vm_read32`/`vm_write64`: this build's cache
had `GT5P_VM_INLINE=OFF`, though the option defaults to ON. Rebuilt ON (exe
244 MB). The one A/B within the build was 3 FPS worse inline. Unresolved:
re-measure, and look for guest spin loops that inlining makes hotter.

**SPURS SPU count (fixed).** `_cellSpursAttributeInitialize` is the library
export with `(attr, revision, sdkVersion, nSpus, ...)`; the runtime
forwarded it as `(attr, nSpus, ...)`, so the revision (2) became the SPU
count. GT5 asks for 5 (`"PDI"`, render) and 1 (`"sgx-spurs-"`, audio):
`PS3_HLE_ARGS=95180230`. Both ran as 2-SPU instances, which the policy
module and `cellSpursGetNumSpuThread` report. `SPURS_ATTR_OLD_ARGS=1`:
old reading.

**Where a frame goes** (`PS3_TIMELINE=112,6` + `tl.py --sum`, 278 frames,
21.5 ms mean):

- The game thread (`gFKsE`, guest tid 27, the one calling
  `cellGcmSetPrepareFlip`) blocks about 9 ms a frame in a condition wait
  until the present thread has presented and walked the FIFO. In a 34.7 ms
  frame that wait was one 21 ms present call.
- The FIFO walk is about 11 ms of CPU a frame; replay about 11 ms on its
  own thread.
- Render workloads 0-2 (`Wws_Job/ElemSetRenderHP`, `ElemSetRender`,
  `ElemSetUpdate`) wait 14-20 ms on average from kick to dispatch;
  4 and 5 dispatch within 0.3 ms. Not yet explained.

**Freezes.** About one race in three stops presenting.

- **Permanent kind** (`perf0`, `pp1`): `gFKsE` (and `9qstY`) spin in
  `0x00C350C4`, a loop over `func_00D1AB10` (yield `0x00C450C0` between
  tries). That function takes the minimum of a job list's progress row:
  +0x40 + 16 x queue, with +2 completed and +4.. one slot per lane, 0xFFFF
  when idle. It waits for that minimum to reach a target. In `pp1`
  workload 1's row was one short (0x669 for 0x66A): a lane slot that
  never cleared.
- **Recoverable kind** (`perf1`, `spin1`): a few seconds, then frames
  resume.
- `SPU_ROWLOG=40240080,40232080` caught a slot sitting at 0x0740 while
  the others advanced. Its 64-write ring covers only about 5 ms, too short
  to see the moment a slot freezes; a longer history is the next tool. This
  is the family of GT5P Phases 64 and 92 (`SPURS_PM_ARG64` is on and does
  not cover it).

## Phase 21 — The race runs; a faster route there (2026-10-28)

**Status.** Arcade → High Speed Ring → race, at 30 fps on the grid screen
and 40-60 fps racing. The purple road is fixed (2026-10-29, next
paragraph): asphalt, markings, kerbs, banners and mirror now draw. Still
to check against that fix: the kerbs' rainbow noise and the noisy barriers
(the shot after the fix shows neither), the livery of a car in the mirror.

**Clock wrong (fixed, 2026-10-29).** The menu clock is not built from
`cellRtc` at all (`RTC_TRACE=<n>`, new, logged no call on the way to the
menu): GT5 reads `sys_time_get_current_time` (correct) and converts it with
`sys_time_get_timezone`, syscall 144. That was an unregistered stub: it
returned CELL_OK and wrote nothing, so the conversion used whatever its two
variables held. That is why the time and date differed at boot and on each
page load (3 minutes ahead and 10 days behind in one report). Syscall 144
now writes the host's zone. Daylight saving is folded into the zone and
the flag reported as 0: with the flag set separately, GT5 showed New
Zealand summer time an hour behind, so it ignores the flag
(`PS3_TZ_HOST=2`: standard zone plus flag, `=0`: UTC). The system
parameters TIMEZONE/SUMMERTIME (were UTC, no DST) report the same
(`SYSPARAM_TZ_HOST=0` old). Measured: 12:08 shown from 12:08:38 to 12:08:58,
12:09 at 12:09:08, date 29 on the 29th.

Also found unregistered on the way, both answering a fake CELL_OK:
`cellRtcIsLeapYear` (said no for every year; now Gregorian) and
`sceNpManagerGetNetworkTime` (wrote no tick; now the host's UTC when
signed in, `SCE_NP_ERROR_OFFLINE` otherwise, `NP_NETWORK_TIME=1` always
the host time). `src/gen/ppu_hle_nids.cpp` regenerated (`--all`): those
two registrations are the only change.

**Loading-logo reflection showed the menu (fixed, 2026-10-29).** The GT
logo's moving reflection band (program `0x05809341`, logo body
`0x05807E81`) samples a 256x159 image at a scratch surface (`0x03780000`
or `0x02880000`, alternating). The game first draws the logo into that
surface's top-left corner: a 2048-pitch surface, scissor 256x160 and
viewport rectangle 1088x620, with VIEWPORT_SCALE (960, -540) and OFFSET
(128, 80), i.e. a full 1920x1080 frame centred on the corner. The backend
placed primitives by the viewport rectangle and ignored scale and offset
for x and y. The logo landed mid-rectangle, the scissor removed all of
it, and the band sampled what the menu's blur chain had left in the
corner. `RSX_VP_XFORM` (on; `=0` off) places the D3D viewport by scale and
offset whenever they describe a different rectangle (y flipped); the clip
is still the rectangle and the scissor. Only these two passes differ in
the menus and the race (`RSX_VP_XFORM_DBG=1` lists them).
`VP_VIEWDBG_RT=<offset>` limits `VP_VIEWDBG` to one surface. Found with ID
colours on the loading screen, `RSX_TEXDUMP_FP` and an `RSX_CAP` of a
loading frame.

**Speckled car paint: evicted render targets (fixed, 2026-10-29).** Every
car's paint showed multicoloured per-pixel noise, in the mirror and in the
main view. The paint program (`0x05E00A01`, found by ID colours read from
the raw scene target) takes its diffuse colour from unit 8, a 256x512
linear ARGB texture at `0x05E59100`. GT5 renders that texture once per
car at load: it is a render target. The race load then needs more than
the backend's 16 target slots and evicts it, and the contents existed only
on the GPU. Unit 8 then sampled the never-written local memory. Units 4-15
never resolve to targets by address anyway.

`RSX_RT_EVICT_WB` (on; `=0` off) reads an evicted target back into guest
local memory before releasing it. It writes only while the guest bytes
hash the same as when the target was created, so anything the title wrote
there since wins. The readback uses its own command list (the frame's list
is open mid-replay) and the eviction's existing GPU wait.
`RSX_RT_EVICT_WB_DBG=1` logs each eviction and why it was or was not
written back. Pitfall met on the way: `cellGcmResolveOffset` resolves a
local surface offset through the IO map, to main memory (`0x05E59100` gave
`0x45E59100`); the first version wrote there and hung the game. The
write-back uses `cellGcmResolveLocated(1, off)`. The target creation path
still fills new targets through `cellGcmResolveOffset` (not changed;
GT5P depends on it).

Also checked on the way: the car reflection cube (unit 14, six 256x511
linear faces with the mip chain stacked below at the same pitch, rebuilt
each frame by downsample draws) is assembled correctly by `RSX_CUBE_RT`.
`RSX_TEXALL_FP=<fp>[,n]` (new) prints every bound unit of a program's
draws with format, mips, cube, control0, filter and address.

**The black border is the game's own screen-size option** (user). GT5
draws its picture into a centred 1152x648 rectangle at `0x01AE6280`
(x 64, y 36), set by func `0x00A35DB4`.

**The purple road was a dropped copy engine (fixed, 2026-10-29).**
GT5's libgcm binds the NV0039 memory-to-memory engine to FIFO subchannel 1
(`cellGcmSetTransferData`, func `0x00D38134`: headers `0x00082184` DMA
in/out, then `0x0020230C` offset in/out, pitch in/out, line length, line
count, format `0x101`, buffer notify). The FIFO walker sent subchannel 1
to the 3D engine, a rule made for Gran Turismo 5 Prologue's SPU lists,
which put NV4097 methods there. NV0039 was not implemented at all. So
every copy was dropped, and its registers landed on NV4097's alpha-test
and blend methods (`0x30C`-`0x328`). Two things depend on those copies:

- **Texture tails.** Every texture is loaded in two parts: chunks the SPU
  inflates (lifted body `0x01788E00`), and a small-mip tail copied from a
  staging area (entry `+0`, size `+4` of the 32-byte texture table
  entries). Those tails were never copied.
- **Heap compaction.** When a texture is freed (func `0x00C28530`), the
  texture manager's tick (func `0x00A22A54`) runs the allocator's
  defragmenter (func `0x00C288D4`, 8 MB a tick). That asks the owner
  (vtable `0x01886EC8`) to start a move: `+8` = `0x01091788` issues the
  NV0039 copy through func `0x00D2A970`. Later it calls `+0x10` =
  `0x010916DC`, which repoints every material record holding the old
  offset. With the copy dropped, the records moved and the bytes did not.
  On High Speed Ring the colour texture (handle `0x816`, DXT5 512x512)
  slid into the slot of a freed 1024x512 DXT1 normal map of the same
  rounded size (`0x55580`). The road's colour layer then sampled the
  normal map: the lilac colour.

`GCM_SUBCH1_M2MF=1` (set by GT5's `main.cpp`; `=0` for the old routing)
sends subchannel 1 to a new NV0039 engine in the walker: line copies with
memmove, in the order that is safe when source and destination overlap.
Only format `0x101` (byte in, byte out) is implemented; anything else is
logged and skipped. Before the fix, every run checked had a normal map on a
colour unit; after it, none did (`RSX_TEXNM_CHECK=09B96581`).

How it was found, for the next one like it:

- `SPU_JOBDESC=<ea>` logs each inflate job's parameter block with a hash of
  its source, and flags a source rewritten under a running job. There
  were none, so a staging-buffer race was ruled out.
- `FS_READLOG=<lo>-<hi>` (`FS_READLOG_FRAMES=<n>` adds guest call chains)
  logs `cellFsRead` landing in a range.
- `PPU_WVAL=<value>` on the destination address found the allocator
  (func `0x00C28B54`, first fit, handles mapped to addresses by a hash).
  On the record offset it found the record fix-up (func `0x00A20B68`,
  key = allocator handle).
- Temporary prints in the generated loader (func `0x00A21884`, a state
  machine: queue, sorted file-key table, allocate, inflate chunks, insert)
  showed the load itself consistent.
- `GCM_VAL_WATCH=<value>` now prints the next two words, the guest address
  and the flip (`GCM_VAL_WATCH_MAX=<n>`). It showed the SPU-built ring
  setting unit 0 to the normal map's offset with the DXT5 format word.
  It also showed the stray NV0039 words on subchannel 1.
- `GT5P_MEMSNAP=RaceStart+12000` caught the allocator table after the
  compaction: handle `0x816` at the old normal map's address.
- `GCM_M2MF_DBG=<n>` logs the first n copies.

**The race load hung the GPU.** Every run reached the race loading screen
and then crawled at 1-2 fps for minutes, the bar near full. The first race
frame drew with `DEVICE_HUNG` (0x887A0006); the backend kept replaying
against a removed device, 700-950 ms a frame. The debug layer reported
nothing. DRED (new, `RSX_DRED=1`) put the fault in a `CopyTextureRegion`
reading a freed resource; logging each copy's source line per list named
the copy that fills a new offscreen render target from guest memory. That
frame evicts 17 of the 16 target slots, four resources each, into the
64-entry deferred-release list; it overflowed and released the rest while
the open command list still used them. The list now grows
(`RSX_RT_GRAVE_GROW=0`: the old fixed 64). Same frame, same fault in all
three runs before; none after.

**New diagnostics (ps3recomp):**

- `RSX_DRED=1`: DRED auto-breadcrumbs and page faults. On a removal the
  report lists each unfinished command list's ops around the last one the
  GPU completed, the source line of that copy (copies log their line per
  list, since this driver kept no marker strings) and the faulting VA.
  Draws set a marker too (record, fragment program, target).
- `PAD_FILE_LOG=1`: `[file] <path> at <ms>` on the first open or stat of
  every guest path, on the milestone clock.
- `PAD_MILESTONE_FILES` takes `<label>=<path tail>` entries: GT5's PDIPFS
  base names are two characters, so screens are named by path tail.

**Route (`scripts/test`).** GT5 has no `.gpb` screen scripts, so the route
pressed every 15 s from MusicDecode. A `PAD_FILE_LOG` run matched each
screen's first file with window shots: Arcade `9/HV/GE`, track list
`9/7B/M3`, car list `9/9U/4I`, transmission `5B/PF`, race load `5K/E1`,
race start `55/04` (difficulty and colour read nothing new). Every step
after the icon bar is Cross on the default, so the route presses Cross
every 3 s until the screen wanted:

| `gt5boot.ps1 -Route` | Reaches | After the menu |
| --- | --- | --- |
| `carlist` | car list | 19 s (was 52 s) |
| `grid` | race loading, then the grid screen | 28 s to RaceLoad (was 110 s) |
| `race` | racing (Start on the grid screen) | 59 s |

The script prints each milestone with its time; `-ShotsFrom` picks where
shots start (grid: RaceLoad, race: RaceStart).

**The purple road: textures loaded into each other's slots (superseded by the fix above;
2026-10-29).** Measured, with the scene target read raw
(`RSX_CAP_ALLRT=1`, below) instead of through tone mapping and motion blur:

- Road program `0x09B96581` blends four colour layers (units 2, 3, 1, 0),
  then lighting, specular and fog. Snapshots of each stage
  (`FP_SHOW_AT`) show the colour already blue before any lighting: the
  unit-0 layer adds it. Light vector, lightmap, shadow and constants are
  all sane (`RSX_VCB_DBG`: c462 = (2, 1, 0.5, 8), c466 the sun).
- The game's texture descriptors (68-byte records holding a prebuilt
  SET_TEXTURE block, near `0x46FD7000`; found by searching a
  `GT5P_MEMSNAP` snapshot) all agree: `0x0B3E6480` is a 512x512 DXT5 colour
  texture (sRGB), `0x0B59BF00` a 1024x512 DXT1 normal map. Video memory
  holds the opposite: a 1024x512 DXT1 normal map (road-marking panels)
  at `0x0B3E6480`, 512x512 DXT5 tyre marks at `0x0B59BF00`. With mips the
  two are 0x55570 and 0x55568 bytes, equal once rounded to 128.
- The bytes come from an SPU decompression job (lifted body `0x01788E00`)
  that inflates a compressed chunk from one staging buffer (`0x48DBA000`)
  into video memory; its descriptor is {0, 0x4FAE8520, source, source size,
  destination, output size} (`SPU_DMA_RANGE_HIST` with
  `SPU_DMA_HIST_LS=A800:80`). So the PPU paired the normal map's chunk with
  the colour texture's destination: the pairing of file chunks to
  destinations is swapped for equal-size textures, which suggests a sort
  whose tie order differs here (heap addresses or a recompiled compare).
  The job builder is called from `0x00DC6614` ← `0x00DC8184` ←
  `0x00E6775C` ← `0x002ACC74` ← `0x002AD424`; the pairing code is not
  found yet. Next: Ghidra/REA on that chain.
- Same layout in every run checked (deterministic). `RSX_TEXNM_CHECK=<fp>`
  lists every colour (sRGB) unit of a program whose DXT data averages like
  a normal map.
- Separate, open: one road draw has `0x0B4BBD00` on unit 2 as a 1024x128
  DXT5, while every command block in memory sets it on unit 3 as a
  2048x128 DXT1. Not yet known whether the game or our state tracking
  pairs them.

New diagnostics (ps3recomp): `RSX_CAP_ALLRT=1` (every live target,
16-bit UNORM supported), `FP_SHOW_AT=<n>` (the `FP_SHOW` value just
before statement n), `RSX_VCB_DBG=<vs hash>[,n]`, `RSX_VPLAN_DBG=<n>[,attr]`
(every attribute a vertex program reads, with raw bytes of the first
vertices), `RSX_TEXDUMP_FP`/`_UNIT`/`_AROUND`, `RSX_TEXNM_CHECK`.
`scripts/test/rdcap.ps1 -Gt5Race` captures a race frame in RenderDoc (it
lost the device on this machine: memory).

Earlier notes, superseded by the above:

- The road is fragment program `0x09B96581` (found by painting candidate
  programs red with `FP_SHOW`/`FP_TEX_FP`; the barriers are `0x0A779301`,
  the stands `0x0A777E01`).
- Its shader blends the sample of unit 0 into the colour by that sample's
  alpha (a lerp over the asphalt, unit 2). The game binds a 512x512 DXT5
  normal map (embossed lettering, alpha noise) to unit 0 at `0x0B3E6480`;
  that is the lilac colour and the noise. The bytes are stable (identical
  dumps 3000 binds apart) and decode cleanly as DXT5, so the binding and the
  data agree; the open question is why the program treats that unit as a
  colour layer. Earlier in the boot the same address was bound as a
  512x1024 DXT1.
- Not it: shader cache (cold cache also purple), shader pack and recipes,
  the Phase 19 border/half-float upload switches, the SRV cache, texture
  unit decoding (4-bit field), default components of short vertex arrays
  (tried (0,0,0,1): no change, reverted), the vertex colour (tc0 measured
  (1,1,1,0.75)) and the light vector (col0 measured, plausible).
- One run drew the road correctly; a repeat of the same settings did not:
  the fault is timing-dependent.
- Tools for this: `FP_IDCOLOR=4` (ID colours for the `FP_TEX_FP` list
  only; the scene's tone mapping blows flat colours to white, so threshold
  grids work better: `FP_SHOW` with `(value > column threshold) ? 1 : 0`),
  `RSX_CAP_VPC_FP=<fp>` (vertex constants of that program's draws; the
  values read look stale, so treat them with care), `RSX_TEXDUMP` with
  `RSX_TEXDUMP_SIZE` now matches both, `FPK_FP` prints up to 32 constants.
  The kerbs' rainbow noise is a separate 1024x128 DXT1 normal map (unit 5
  of the kerb draws), not yet examined.

## Phase 20 — No more car-list freezes: MFC slots leaked (2026-10-28)

**Status.** Arcade → car list → pick a car → colour → transmission → race
loading, with no freeze in 8 runs (4 idling on the car list, 4 picking a
car). The user watched one load into the High Speed Ring race. The car list
runs at about 45 fps (225 frames per 5 s, from about 40).

**Cause.** Every SPU context needs an MFC engine (DMA queue and tag state),
held in a 32-slot table (`spu_channels.c`). Only the lifted SPU thread path
released its slot. One-shot job contexts (`spu_run_lifted_job_abi`,
`spurs_job.c`) are stack locals, often on new threads, so each run took a
fresh slot. GT5's movie converter task runs every frame, so the table filled
on every boot (`more than 32 contexts hold an MFC engine`). Every context
after that shared one fallback engine: a list one of them parked on a
stall-and-notify left its tag busy for all the others, and a render lane
then waited for ever on that tag (job manager load state 3, helper
`0x22C0`, mask 2). That was the "idle loop" freeze shape of Phase 19.

**Fix (ps3recomp):**

- Job contexts release their slot when they end
  (`spu_mfc_release_job`; `SPU_MFC_RELEASE_JOBS=0`: old).
- The table holds 128 (`SPU_MFC_SLOTS=<n>` caps it), and `mfc_for` keeps a
  per-thread cache in front of the scan, invalidated by a generation count
  on every release.

The Phase 19 stall-notify deferral (`spu_sn_defer`) stays on; untested
without it now.

**Test harness:** `PAD_HOLD` held 64 timed presses, and `$GT5BootHold` alone
is 59, so presses added after the car-list route were dropped silently: the
earlier "pick a car" runs never picked one. It now holds 256 and says so
when more are given.

**The loading dip, measured (not fixed).** Entering the car list, about
2.5 s of 60-85 ms frames, then a steady 45 fps (`GT5P_FRAME_LOG`, a
`PS3_TIMELINE` across the entry, `tl.py`):

- The FIFO walk stays at 8-14 ms a frame, and no guest or host thread is
  saturated (`GT5P_SAMPLE=12`): the frames wait on SPU work.
- The render workload `Wws_Job/GPUSyncArray` (wid 4; the game allows it 4
  SPUs, `maxC=4`) takes about 65 ms a pass for those 2.5 s, then about 21 ms:
  the 21 ms is what holds the car list at 45 fps.
- `GT5P_SAMPLE_WID=4`: 65% in job body `0x0196FF40` (its software-pipelined
  loop `0xB240` alone 21%), 35% runtime (`mfc_do_transfer` 8%,
  `spu_indirect_branch` 7%, `spu_lookup_fast` 4%, `spu_drain_call_impl` 4%).
  The dip's profile is the same as the steady one: the same jobs do about
  three times the work for a while (plausibly the reflection cube built on
  entry), not different code.
- Not it: pipeline creation (about 220 new pipelines on entry; background
  creation and startup preload each change the dip little), lane pinning
  (`SPURS_LANE_PIN=0`: 41.9 fps against 45.1), `spu_fma` (no libm call).
- So the dip and the 45 fps are SPU compute. Faster needs GT5P-style work on
  this body: a native replacement for its hot loop, or cutting the dispatch
  overhead.

**Next:** the race (High Speed Ring loads), then the SPU render cost above.

## Phase 19 — Cars painted; fewer car-list freezes (2026-10-28)

**Black cars: fixed.** The cars drew glossy black: reflections, no paint.

- The paint program (`fp 0x05D90601`) takes diffuse light from unit 11, an
  8x8 half-float cube (`W16Z16Y16X16`, `0x9A`). The car's cube is built by
  job body `0x01769000` from lighting coefficients and PUT to `0x4FA46000`
  (12288 bytes). The background's cube is a static asset at `0x05C00680`.
- The backend never uploaded `0x9A` textures from memory: only 8-bit and
  DXT formats were uploaded, and other units got a null view, which samples
  0. Now uploaded as `R16G16B16A16_FLOAT` (`RSX_TEX_HALF_UPLOAD=0`: old).
- Both cubes are **border textures** (`SET_TEXTURE_FORMAT` bit 3 clear). Each
  face is a 16x16 swizzled grid holding the 8x8 image centred, with a
  one-texel border (rows and columns 3 and 12). The upload copies the image
  out of each face's grid (`RSX_TEX_BORDER_ADDR=0`: old reading). Running the job
  body on the interpreter (`SPU_INTERP_OVL=40`, new) gives the same layout,
  so this is the game's format, not a lifting fault.
- The Fiat now draws painted (grey). Its thumbnail is cream, so the tint may
  still be off; unchecked.

**Car-list freezes.** Measured with `$GT5CarListHold` (new in
`milestone.ps1`: Right at +5 s, then Cross at +7, +22, +37, +52 s; the
Arcade screen has a Single Race step before the level picker).

- **FIFO watchdog.** `stuck-get` dropped an SPU list parked at its write
  head after 8 passes. `gcm_io_same_ring` counts every GT5 SPU list as the
  PPU's ring (Phase 12), so the park was never treated as a wait, and the
  lanes then waited for ever on labels in the dropped part. Now it uses the
  park rule's put window (`GCM_STUCK_PUTWIN=0`: old).
- **Stall-and-notify race.** The runtime runs DMA lists inline, so the
  list-stall interrupt can reach the job manager before it has set its load
  state. The notify is then consumed and the job ring idles for good (render
  thread `gFKsE` waits at `0x00D1AFC8` for workload 0's job count, two
  short; the lane spins in the manager's idle loop at `0x2C18`-`0x2CE4`).
  The interrupt is now held off 4 drain ticks for GT5 (`spu_sn_defer` in
  `config/targets.json`; `SPU_SN_DEFER=<n>` overrides; the slot is now per
  host thread). Car list reached: 0 freezes in 4 runs, against 4 in about 13
  before.
- **Still open: picking a car** (Cross on the list) freezes in 3 of 4 runs,
  in two shapes: the idle-loop one above, and workload 6's lanes polling the
  word the FIFO is parked on while one of its lanes is pruned. Lane pruning
  off (`SPURS_LANE_PRUNE=0`) and a longer defer (16) did not help (3 of 4).
- Measuring needs care: a freeze is intermittent, and two runs that never
  started (empty logs) looked like passes.

**Diagnostics added:** `GT5P_STALL_MEMSNAP=1` (a guest memory snapshot with
the stall dump), lane lines in the stall dump show the list-stall mask and
LS `0x12A0`, `RSX_TEX_SIZE_OVR=<hex offset>:<w>x<h>` (bind a texture at
another size), `CUBEDBG=1` prints raw cube formats.

## Phase 18 — Arcade car list: crash fixed, car models load (2026-10-28)

**Status.** Arcade → Single Race → Beginner → High Speed Ring → car list no
longer crashes. The car list draws each car's 3D model and can be browsed
(Copen, then Fiat 500). The cars draw black (open). Picking a car (Cross on
the list) then freezes on the next screen (open; see below).

**The crash.** `0xC0000028` (STATUS_BAD_STACK) on a `spurs-lane` thread, not
an access violation, so the report started at a misleading "fault chain" of
`func_00D803D4` (host addresses of lifted SPU code named as the nearest PPU
function). The host frames (`build/gt5.map`) were the job manager (image 1)
→ `spu_drain_call_impl` → `spu_indirect_branch` →
`spu_irq_regs_maybe_restore` → `longjmp` into an interrupt frame that no
longer existed. Three faults stacked up:

1. **Unlifted job-body entries.** The car-list render body `0x0173BF00`
   (141 KB) is linked at its load address 0x4000: its prologue
   (`ila r2, 0x4068; brsl r126; sf r126, r2, r126`) leaves r126 = 0, and its
   `ila` values are LS addresses. `lift_spu_jobs.py`'s `pic_tables` and
   `pic_continuations` read them as offsets from 0, so the 75-entry jump
   table at LS 0x12D3C was read from the wrong place and 25 of its 44
   handlers were never lifted. Bodies `0x0165A700` and `0x01673D80` are
   linked the same way. New in the script:
   - `link_base()` (`SPU_LINK_BASE=0` at lift time: old reading);
   - `linked_seeds()` for such bodies (`SPU_LINKED_SEEDS=0`): pointer-table
     quadwords with one pointer (LS 0x27040 → 0x7AD0), code after a `bi $r0`
     (0x21C40), and `brsl rX, +4; ai rX, rX, n` targets (0x2369C).
   At run time those handlers fell to the SPU interpreter, which has no
   `mpyui` (LS 0x17D74), and branched to 0.
2. **The drain loop ignored span-resident bodies.** `spu_drain_call_impl`
   looked up only `resident_ovl` and the current image, not the
   `resident_code` spans `spu_indirect_branch` uses. The body's return to
   its lifted entry 0x40DC missed, and `spu_restart_dispatch` unwound every
   host frame, so every return still pending in them became a lookup of a
   mid-function address. It now checks the spans (`SPU_DRAIN_SPANS=0`: old).
3. **The restart left a dangling interrupt frame.** `spu_run_with_halt`'s
   restart (`case 2`) reset `host_depth` but kept `ctx->irq_frame`, a drain
   frame it had just discarded; the next interrupt return `longjmp`'d into
   it. It now clears it (`SPU_RESTART_KEEP_IRQ_FRAME=1`: old).

**Still open: freeze after picking a car.** Render workload 4's lanes spin
at 0x4600 waiting for RSX label `0x030004C0` (ring space) with the FIFO
empty (`get == put`), the shape of Phase 11's render stall. Not
investigated.

**Diagnostics added.**

- The crash report names the exception code and host thread, and prints
  the raw host chain (`host chain (exe+)`), to resolve against
  `build/gt5.map`.
- `SPU_OVL_SPANLOG=<min span, hex>`: transfers that evict a resident body.
- The `BRANCH-TO-0` report lists the resident spans, the last drain pcs and
  the LS words around the pc. The interpreter hand-off log keeps 8 lines for
  job-body code run by image 1 (boot stubs used up the old 8).
- The restart log names its trigger (`dispatch`, `stack-reset`, `task`).

**Test route** (`gt5boot.ps1`, timings from `MusicDecode`): the main menu's
icon bar shows for about 8 s, then hides during the idle camera and only
comes back on a press, so Right goes at +5 s. Then Cross at +7 s (Arcade),
+22 s (Beginner) and +37 s (High Speed Ring). Screen loads vary by up to
8 s, so presses closer together miss screens.

## Phase 17 — Game audio plays: no stand-in job completions (2026-10-28)

**Status.** Menu music and sounds play: port 0 went from 100% to 0% silent
blocks (`AUDIO_RATE=1`, 30 s on the menu with Right/Left presses). Movie
audio is unchanged (port 1, 0% silent).

**Cause.** The runtime's job-chain walker sent a stand-in completion event
(`jc_signal_done`) after every pass of the sound chain `soc-job`
(`0x40040000`), to every queue attached to SPURS:

- queue 4 (dynamic port 16), which the sound engine reads its module replies
  from;
- queue 3 (port 1), the SPU printf service. Its thread (loop at
  `0x009E04D0`: receive, handler `0x00D49DB8`, then
  `sys_spu_thread_write_spu_mb(data1, reply)`) took `data1 = 0x40040000` as
  an SPU thread id. Over 16,000 of those mailbox writes were dropped in 40 s.

With them, the music stream decoded for about one second (175 blocks: the
AC3 job read `0x4FFA8000` only then) and stopped for good. Phase 16's
"mixer outputs zeros" was this: the mixer had nothing new to mix.

**Fix.** `spurs_synth_job_done` is now `false` for `BCUS98114-v104`, as for
GT5P's disc build. Every GT5 sound module job sends its own completion
(Phase 11). `GT5P_SPURS_SYNTH_DONE=1|0` overrides it at run time
(`src/main.cpp`); `SPURS_NO_SYNTH_DONE=1` still forces it off. The v02.00
target (`BCUS98114`) is untested and keeps `true`.

**Also.** The runtime's dropped-mailbox warning now prints the word, the
caller's `lr` and a count (at powers of two after the first 8).

## Phase 16 — Game audio silent: narrowed to the sgx mixer's input (2026-10-28)

**Status.** Movie audio plays. The sound engine (sgx) outputs only zeros:
no menu music, no effects. Not fixed. What is known so far is below.

**Output side, the same as GT5 Prologue.**

- Device-change handling (`AUDIO_HOTPLUG`, WASAPI notifications) is in this
  runtime's `cellAudio.c`, as in GT5P.
- The mixer thread now also registers with MMCSS as "Pro Audio", as GT5P's
  runtime does (`AUDIO_MMCSS=0` off).
- `cellAudioSetPortLevel` (`0x56DFE179`) was unresolved. It now sets the
  port's level, read from f1. The movie sets port 1 to 0.708.
- `PS3_MUTE` in GT5P's runtime is read but never applied, so it was not
  copied.

**Where the zeros come from (`AUDIO_RATE`, `SPU_DMA_RANGE` with `_HIST` and
`SPU_DMA_HIST_LS`, `PPU_WWATCH`, `GT5P_PEEK`).**

- Port 0 (8 channels, 16 blocks) belongs to sgx; it is 100% silent on the
  menu, with or without presses.
- The sound chain `0x40040000` runs three job images:
  - image 13 (`0x017C9800`), an AC3 decoder: its input frames start with
    `0B77`;
  - image 11, the mixer;
  - image 14, the output stage (writes port 0).
- Images 2-10, 12 and 15 run nine times each at boot and never again: those
  are the module queries.
- The menu music stream is fine:
  - the audio thread (tid 18, `func_009D894C`) writes the voice block at
    `0x4FFA8000` every block, and its source steps by 0x280 (one AC3 frame)
    every 6 blocks;
  - the decoder's output is real, quiet audio (about ±1e-3);
  - menu presses do reach the engine (fncount on 0x990000-0x9F0000) and its
    command area `0x40070000`.
- The mixer (image 11) is where the signal stops:
  - it writes the bus `0x4FF9E000`; image 14 reads that and writes port 0;
  - in 1,500 bus writes it read the voice buffers (`0x4003C0D0`,
    `0x4003D0F0`) only 172 times;
  - even then its voice input in LS was non-zero and its bus output zero;
  - its voice list is at `0x4FFA6000` (`0x22` entries for channels 2 and 3)
    and its bus commands at `0x40070010`.
- Not the lift: running image 11 on the SPU interpreter (`SPU_INTERP_IMG=11`,
  new) is just as silent. The mixer runs correctly on state that tells it
  to output nothing.

**Ruled out:**

- the audio-out configuration (6 channels reported);
- the save (a fresh save is just as silent; the original is restored);
- a second walker on the chain (create/run coalesce by address);
- unlifted DSP code (no unlifted-branch reports);
- the conversion helpers (`csflt` and `cflts` scaling are correct).

`SPURS_SYNTH_SKIP_SENT=0` (Phase 11's corruption) does not reach the menu.

**Next.**

- Work out how the mixer reads the bus routing and gains: the `0x40070010`
  command list (`0x20`, argument `0xA2`; then `0x21`, `0x23`, `0x24`, `0x30`,
  `0x40` per channel) and its module state at `0x40046000`.
- Find why the voice list is only present in about 11% of blocks.
- Compare with GT5P, whose sgx engine plays on this runtime. Its bus counts
  come from the job mailbox (commands 0x105/0x106, `cellSpurs.c`); GT5's
  jobs post no mailbox values.

**Also seen.** A run with directional presses on the menu crashed in a
recursive `func_00D803D4` chain (`scratch/pv/aud2.err`); the report was cut
short. Not investigated.

## Phase 15 — Movies play: SPURS Taskset2 and the lifted converter task (2026-10-28)

**Result.** The opening movie plays: the Polyphony Digital logo over the
Earth, then the film (user-confirmed). The menu follows. In a 30 s movie run,
all 1,428 converter tasks ran to completion (`async image=52 RETURNED`).
The frame rate held 60 during loading and 30 on the menu.

**ps3recomp (`cellSpurs.c`).** The Taskset2 API is now implemented on top of
the version-1 task path (the version-2 taskset starts with the version-1
layout):

- `_cellSpursTasksetAttribute2Initialize` and
  `_cellSpursTaskAttribute2Initialize` fill in the SDK defaults.
- `cellSpursCreateTaskset2` and `cellSpursDestroyTaskset2`.
- `cellSpursCreateTask2` takes the context and LS pattern from the version-2
  attribute.
- `cellSpursJoinTask2` waits until the task's enabled bit clears. It logs
  if a task is still running after 5 s.

`gen_hle_nids.py` registered all six NIDs.

**Two fixes in the shared task path, each with a switch.**

- `SPURS_TASK_MISS_EXIT` (on): a task whose image has no lifted code counts
  as exited at once, so a join cannot wait for ever and the task id can be
  reused.
- `SPURS_TASK_MARK_EARLY` (on, `spu_workload.c`): a task counts as running
  from dispatch. Before this, another task's exit could start it a second
  time before its own thread began.

**The converter task.**

- `SPU_DUMP_MISS=analysis/spu/taskdump` captured it:
  `spujob_CDCD962FAC770DB9_17400.bin`, an ELF linked at LS `0x3000`, entry
  `0x3050`.
- `scripts/lift_spu_jobs.py` now lifts task ELFs from `analysis/spu/taskdump`
  (`task_elf_flat`): their segments are laid out flat at their addresses,
  lifted at that base, and registered at `e_entry`. The converter is 109
  functions with no TODO lines.
- The re-lift reproduced the other 50 images and the registry unchanged.

To capture another task ELF, run with `SPU_DUMP_MISS=analysis/spu/taskdump`
and re-run the lift.

## Phase 14 — FFmpeg added; movies still black (missing SPURS Taskset2) (2026-10-28)

**Result.** The build decodes GT5's movies with FFmpeg: the H.264 video
(1920x1080, 29.97 fps) and both audio streams. The picture stays black,
because GT5 converts each decoded picture to ARGB on SPURS tasks that
ps3recomp does not implement.

**FFmpeg.** CMake and `scripts/get_ffmpeg.ps1` were already in place; only
`third_party/ffmpeg` (gitignored) was missing. GT5P's copy is the same pinned
LGPL build (avcodec 61, avutil 59) and was copied across. Rebuilding copies
the DLLs beside `build/gt5.exe`. The log shows `[cellVdec] Open(codec 1) ...
decoding with FFmpeg`. Over 25 s, `VDEC_TRACE`/`DMUX_TRACE`/`ADEC_TRACE`
showed about 900 video access units decoded into about 670 pictures, and
PCM from the audio decoder.

**Why the picture is black.**

- Each movie frame is one quad sampling a 1920x1080 ARGB texture in main
  memory (`RSX_CAP`). The texture is one slot of a ring 0x870000 apart
  (`0x42E1E280`, `0x4368E280`, `0x43EFE280`, ...). It changes every second
  flip, matching the video rate (`GCM_FTRACE`).
- That texture is all zeros (`RSX_TEXDUMP`). The pictures themselves arrive:
  the movie thread "PDI" (`func_009B61F8`) calls `cellVdecGetPicture` with
  format 3 (YUV420 planar) into staging slots (`0x4476E280`, `0x44A98280`).
- `func_009B24EC` then writes four 0x80-byte commands to the array named by
  TOC slot `0x01913410`. Seen live: command 8, slice, source = the YUV
  staging slot, destination = a ring slot, 1920x1080 in and out. It then
  calls `cellSpursCreateTask2` with the task ELF at `0x01704280` (a word at
  +4 of each worker object; TOC slot `0x01913414`, stride 0x140), and
  `cellSpursJoinTask2` on each.
- The log has `[hle] unresolved NID` for `0xE14CA62D` (`cellSpursCreateTask2`)
  and `0xA7A94892` (`cellSpursJoinTask2`), and also for `0x4A6465E3`
  (`cellSpursCreateTaskset2`), `0xC2ACDF43`
  (`_cellSpursTasksetAttribute2Initialize`) and `0x8ADADF65`
  (`_cellSpursTaskAttribute2Initialize`). No task runs, and GT5 draws the
  empty ring slot.
- Ruled out by measurement: `cellVpost` is never called (`HLE_BT_NID`); no
  SPU DMA touches 0x42000000-0x45400000 (`SPU_DMA_RANGE`, which does catch
  the audio mixer's writes); the frame's FIFO has no blit or copy methods;
  the PPU runs no conversion (`GT5P_SAMPLE`).

**To make movies play.** Implement the Taskset2 API in ps3recomp: create and
join, with the join waiting for the task to exit. Then capture the task ELF
with `SPU_DUMP_MISS` and lift it into `spu_registry`. The version-1 task path
(`cellSpursCreateTask`) carries assumptions from YDKJ and LBP: an r3 marker
read from the context, and a single global "current" taskset. Its
`cellSpursJoinTask` does not wait.

**Tools added.**

- `scripts/test/gt5boot.ps1 -Movie`: no presses; shots from
  `installed00.dat`, covering the opening movie of an installed boot.
- `RSX_TEXDUMP_SKIP=<n>`: skip the first n matching draws.
- `RSX_TEXDUMP_SIZE=<w>x<h>:<fmt hex>`: also match the format byte.

## Phase 13 — Menu buttons and badge fixed (2026-10-28)

**Result.** The main menu draws its UI correctly: the four mode icons, the
help, settings and record buttons, and the top-right badge ("12:00", level
18). Still a steady 30 fps (151 frames per 5 s idle).

**Cause.** The UI art sat inside a render target's address range, so the
backend sampled the target instead of the texture.

- `RT_TEXDBG=100` showed every UI texture in the pool at `0x0590xxxx`-
  `0x0597xxxx` (DXT5 and ARGB, 12x68 to 192x120) resolving as
  `-> target`, at a scale and origin inside the target at `0x058F1680`.
- The menu draws a 256x1 colour ramp into `0x058F1680` (surface clip 256x1,
  viewport 256x1, pitch 1024; it feeds the badge's gradient). The backend
  treated clips under 16 on a side as unset (`current_rt_off`), so the
  record carried size 0x0. `off_rt_get` then made a window-sized (1280x720)
  target, which the viewport cap could not shrink: that cap only applies to
  a known size.
- 720 rows at pitch 1024 run to `0x059A5680`, past the whole texture pool.
  `off_rt_find_in` matched each texture as a corner of that target. The
  target held one drawn row, so the stretched labels and 9-slice frames
  came out as horizontal stripes.

**Fix (ps3recomp `rsx_d3d12_backend.c`).** Clips of 1 to 15 on a side are
real sizes (`RSX_RT_SMALL_CLIP`, default on; `=0` restores the old rule).

**Ruled out first, by measurement:**

- Unsupported formats: `RSX_TEXREJ=1` rejected only a 1024x2048 depth
  texture on unit 13.
- Linear-texture pitch: `TEXFMTDBG` (now prints CONTROL3's pitch) showed the
  UI textures tightly packed (156x76 DXT5, pitch 624).
- A stale texture cache: `TEX_NOCACHE=1` was still garbled.
- Bad texture data: `RSX_TEXDUMP=05928380` decoded offline to a clean
  button shadow.

`RSX_CAP` with `RSX_CAP_AFTER` works for GT5 (milestone `MusicDecode`).
Quote the value: unquoted, PowerShell splits it at the comma and the
capture never arms.

## Phase 12 — The menu at full speed; milestone-driven GT5 tests (2026-10-28)

**Result.** The main menu holds a steady 30 fps (151 frames per 5 s over 90 s
idle; the preceding loading runs at 60) and draws its 3D background: a pit
crew in front of the Indianapolis grandstand. The menu buttons and the
top-right badge are still striped and garbled. Before this phase the menu
slid from 60 fps to about 0.4 within 15 s of loading and drew no background.

**Fixed: SPU display lists dropped by the FIFO walker.**

- The render thread (`gFKsE`, guest tid 27; it issues the flips) waits each
  frame (`func_00D30DA8` → `func_00D320A8`, timeout `0x4C4B40` = 5 s) on the
  object at `0x01AE7E80`. The user handler (`0x00D33E8C`) signals that object
  for user command 0. User commands come from the command stream
  (`GCM_SET_USER_COMMAND`, method `0xEB00`; one per frame, near the start of
  each 4 KB PPU segment at io `0x10020`/`0x11020`/...).
- `GCM_FLIPSUM=1` showed the slow frames with about 6,100-6,600 words and no
  user command. Normal menu frames have about 17,600 words and one.
- Each slow frame followed `FIFO resync (jump-park)`. The walker had found
  an SPU display list parked at its write head (io `0x00A5xxxx` or
  `0x0133xxxx`), judged it to be in the same ring as `put` (io `0x10080`),
  and jumped to `put`, dropping the rest of the frame.
- `gcm_io_same_ring` treats one contiguous run of mapped IO pages as one
  ring. GT5 maps its main memory to IO in one contiguous run, so every SPU
  list counted as the PPU's ring (Prologue's lists are at `0x095xxxxx`).
- Fix (ps3recomp `cellGcmSys.c`): `GCM_PARK_RESYNC` mode 2 also requires the
  park to lie within 64 KB of the range `put` has occupied
  (`GCM_PARK_PUTWIN`, default on; `=0` restores the old test). Resyncs fell
  from one per frame to 2-3 per run, and those are the `stuck-get` watchdog,
  which is still open.

**Also changed in ps3recomp:**

- **User commands are queued** (`GCM_USER_QUEUE`, default on; `=0` keeps
  the single slot, which let a later command overwrite an undelivered one).
  It did not change GT5's frame rate, but the overwrite was real.
- **Diagnostics:**
  - `GCM_FLIPSUM=1`: command words and user commands per flip.
  - `GCM_FTRACE_SLOW=<n>`: start `GCM_FTRACE` at the first flip of 1,000+
    words with no user command.
  - `GCM_PUMP_DBG=1`: now also counts user commands by value.
  - Timeline events: `U` for user commands raised and delivered.

**Corrections to the investigation:**

- `GCM_FLIPCB_ONTICK=1` (flip handler only at the tick) made no difference:
  the render thread waits for the user handler, not the flip handler.
- Lane re-entry (`SPURS_LANE_STAY=1`) made no difference.
- Not PSN: GT5 is told it is offline (`sceNpManagerGetStatus`), as under
  RPCS3.
- The broken movie link (below) did not cause the slowdown either: the
  opening movie plays while the game is still at 60 fps.

**Local setup: the GT5 dump moved** to `D:\Games\ROMS\PS3\...`
(`AGENTS.local.md` updated). `input/pkg/USRDIR/MOVIE` was a link into the old
location; it is now a junction to the new one. `GT.VOL` is a hard link and
was unaffected. Without the link GT5 found none of its 16 `MOVIE/*.pam`
files. The movies now open, but this build has no FFmpeg
(`third_party/ffmpeg` is missing from this tree), so `cellVdec` returns black
pictures.

**Milestone-driven GT5 tests:**

- GT5 reads hashed `PDIPFS` paths, so it had no `.gpb` milestones and the
  timed Cross presses also landed on the menu.
- ps3recomp cellPad now accepts named milestones from other libraries
  (`pad_milestone_mark`) and file milestones from
  `PAD_MILESTONE_FILES=<name>,...`. Milestones added:
  - `SaveData` / `LoadData` (cellSaveData);
  - `MusicDecode` (`cellMusicDecodeInitialize2`; GT5 calls it as the menu
    loads, on every boot).
- `scripts/test/milestone.ps1`: `$GT5BootHold` presses Cross from 8 s after
  `installed00.dat` (the first named file of every boot), every 5 s up to
  300 s. Each press is skipped once `MusicDecode` has been seen, so nothing
  is pressed on the menu.
- `scripts/test/gt5boot.ps1 -Tag t [-Settle 60] [-Gap 10] [-Fresh]
  [-FreshSave]`: boots to the menu, idles with window shots, and prints
  frames per 5 s.
- `-Fresh` runs `scripts/test/gt5_reset.py` first. It restores the
  first-boot install state; `--save` also deletes the save.

**Open, next:**

1. The garbled menu buttons and badge (texture decode or layout).
2. The `stuck-get` resyncs (2-3 per run, each a frame dip).
3. FFmpeg for this tree (movies decode to black).
4. The intermittent early stall during loading (about half of
   installed-state boots).

## Phase 11 — The heap corruption: doubled job completions (2026-10-28)

**Fixed: sound DSP state written over the menu's heap objects.** Main's
recurring `bctr to NULL` (`func_00524768`) and thread 29's null calls are
gone, and the level-meter job no longer reads pointers as sample counts.
The menu still runs at about 0.4 fps with garbled buttons and no background;
that is a separate render stall (below).

Chain of cause:

- A `PPU_WWATCH` from boot on `0x4FFF27C0` and `SPU_DMA_RANGE` showed two
  sound SPU jobs:
  - image 14 (`jFDFFAAC1`) GETs and PUTs `0x8A10` bytes at `0x4FFF2790`
    (copy loop at `0x3918`/`0x3964`, size fixed in code);
  - image 11 (`jD58063CD`) does the same with 16 KB at `0x4FFF2780`.
- These jobs ran from early boot. Main later built menu objects at
  `0x4FFF27C0`+ (`0x00544F54`).
- The sound init (`func_009EA9F0` → `009D7A6C`/`9D7CA4`/`9D7DE0`) sizes each
  module's buffers as `align16(query) + 0x10`, with
  `query = func_009D61AC(module, table, 0, 0x102 or 0x104)`. A probe showed
  the 0x102 query returning 0, so the buffers were 16 bytes apart.
- The query (`func_009D60B8` → `func_009DE758`) runs a one-job SPURS job chain
  (`soc-job`, `0x40040000`). It reads the reply from the completion event's
  `data3` (`lwz r31, 0xbc(r1)` after syscall 130); `data2` is the job index.
- Each module job answers with its own `throw_event` on port 16 (code 80, to
  queue 4; `SPURS_PORT_DBG=1` shows images 11-14 doing so). ps3recomp's
  job-chain walker also sends a stand-in completion (`jc_signal_done`, on for
  GT5 by `spurs_synth_job_done`), with `data3 = 0` for every command except
  `0x105`/`0x106`. It sends one per job, one at the chain's END, and one when
  the walker thread exits.
- So every query produced its real answer plus up to two zero answers. The
  zeros were consumed by the *next* waits: modules got zero-sized state
  buffers, and their jobs wrote 16-35 KB of state over whatever the heap
  placed there.
- `SPURS_NO_SYNTH_DONE=1` (no stand-ins at all) also cleared the null calls.
- Not the cause: the AC3 module (image 13, `jF523F26F`) really answers 0 to
  `0x102`. Its dispatch handles `0x100`, `0x104` (`0x83C0`), `0x3100`,
  `0x3101` and `0x3300` and returns 0 for anything else.

Fix (ps3recomp `cellSpurs.c`, `spu_channels.c`): `SPURS_SYNTH_SKIP_SENT`,
default on (`=0` restores the old behaviour). The walker counts user events
delivered on its thread (`g_spu_user_events_sent`, incremented when
`g_spu_user_event_hook` takes an interrupt-mailbox write). It sends no
stand-in for a job, a pass's END, or the chain's exit when the job, or that
pass's jobs, signalled for themselves. Jobs that never signal still get
stand-ins.

**Open: the menu's render stall (0.4 fps).**

- The sound thread `gFKsE` waits in `func_00D1B930` for SPU progress counters
  at `0x01AC0CC0` (`0x24 0x24 0x04`, target `0x24`: the third lags).
- The stall dump shows render workload `wid=4`, lane `spu=0`, inside job
  image `b0196FF40` at `pc 0x4600` (`int=1 evmask=2`), the `spu_rdch`
  busy-wait the sampler showed. Its last MFC transfer read 4 bytes from the
  RSX label at `0x03000480`, while the FIFO is empty (`get == put`).
- Likely the SPU render job waits for an RSX label or ring position that our
  RSX never advances. Next: find what `0x4600` waits for and who should write
  `0x03000480`.

The garbled menu buttons and missing background did not change with this fix.

**Also this phase:**

- The intermittent early stall (about half of the installed-state boots)
  remains.
- Thread 32's poll for the music-decode result (Phase 10) and the null calls
  are not seen again.

## Phase 10 — Past the install to the main menu (2026-10-28)

**Result.** From a fresh install, with Cross pressed at each prompt, GT5 shows
its install screen ("Installing data...", progress bar, time left), then
"Installation complete", Adjust Display Area, creates its save
(`BCUS98114-GAME`) and reaches the **main menu**. The menu shows the copyright
text, the "5" logo, the cursor and four buttons. Booting again from the
installed state goes straight to the menu. All 16,446 installed `PDIPFS`
files are byte-identical to RPCS3's install.

**Correction to Phase 9's "Open, next" item 1.** The "stall" after
`installed00.dat` was the confirmation prompt (its text drew once it had faded
in), waiting for Cross. Main and the workers were idle because the title was
waiting for input. Unattended runs press Cross on a timer:
`PAD_HOLD` = `20000-20300:CROSS,30000-30300:CROSS,...` (GT5 prints no
`[milestone]` lines).

**Fixed: the black screen after the save.** `n3FKY` loads module 0x53, creates
a memory container and calls `cellMusicDecodeInitialize2` (from
`func_00A5AA60`, a script native at `0x00822078`). It then polls a result slot
every 2 ms (`func_00A59EBC`/`0x00A59F98`, no timeout) until the callback posts
the initialise result. ps3recomp's music-decode stubs used names no title
imports (`cellMusicDecode2Init` and so on), so the import was unresolved, the
call returned 0, and the callback never came. GT5 imports seven:
`Initialize2, Finalize2, SelectContents2, SetDecodeCommand2,
Get/SetSelectionContext2, Read2`. They now model a console with no custom
soundtrack. `Initialize2` and `Finalize2` succeed and post their result
through `cellSysutilQueueGuestCallbackArgs` (delivered at the title's
`cellSysutilCheckCallback`). Select, decode command and selection context
post `0x8002C103` (no active content), and `Read2` returns it.
`CELL_MUSIC_DECODE2_CB=0` withholds the callbacks. `src/gen/ppu_hle_nids.cpp`
is regenerated (`gen_hle_nids.py --all`; the only change is these seven).
RPCS3 shows the same call (`LR 0x00A5AC20`), after which GT5 starts a thread
and continues.

Also resolved (offline network model, `ppu_sysprx.cpp`): `getsockname`
(AF_INET 0.0.0.0:0), `inet_pton` (dotted quads) and
`sceNpTrophySetSoundLevel` (0). Unresolved, each returned its first argument.
They did not change the menu. Still unresolved: three `cellUsbd` functions
and `sys_prx_get_module_list`.

**Open: the menu runs at 0.1-0.4 fps, its buttons are garbled and the
background scene is missing.** The cause found so far is memory corruption,
not rendering:

- The sampler (`GT5P_SAMPLE=6`) shows three threads at about 100%:
  - sound thread `gFKsE` (guest tid 27), spinning in `func_00D1B930`. That is
    a wait for SPU job progress: the minimum of eight u16 counters at
    `+0x42..+0x4E` must reach a target;
  - the job-chain thread, entirely in SPU image `jFDFFAAC1` `0x7318`;
  - an SPU lane busy-waiting in `spu_rdch`.
- `jFDFFAAC1` `0x7318` is a level meter: it sums samples `r21` times, then
  takes a square root. A probe at `0x72E4` showed `r21 = 0x4FFF0084` and
  `r23 = 0x42088000`. Both are guest addresses where a count belongs, so each
  job loops about 1.3 billion times. The struct is in local store at
  `0x90B0`.
- `SPU_DMA_RANGE=4FFF2700-4FFF2900`: a sound SPU job (image 14) GETs and PUTs
  16 KB at EA `0x4FFF2780` (local store `0x8800`, which contains `0x90B0`).
  The same span holds `0x4FFF27D4` (= `0x4FFF0084`, the only copy in memory,
  `GT5P_FIND`) and `0x4FFF27E0`.
- Main's recurring `bctr to NULL` (`func_00524768`, a recursive list walk:
  `node->next` at +4, then vtable +0xC) reaches node `0x4FFF27E0`.
  `PPU_NULL_BT=1` gives the chain `0x001748A0` → `0x005218B8` → `0x0052AB94` →
  `0x0052625C` (object `0x42088000`) → `0x005464F8` → `0x00545DB0`.

So a sound DSP context and main's menu objects share the same memory in
GT5's heap at the top of its `0x40000000` area (1 MB block `0x4FF00000`).
Either the heap hands the memory out twice or one side holds a stale pointer.
The cause is not found.

Ruled out:
- Mmapper blocks mapped over one another (new `[mmapper] OVERLAP` check; none
  seen).
- Stale data in newly mapped blocks: zeroing each block's first mapping (all
  blocks, or 1 MB blocks only) left the same values and null calls. The code
  was removed.
- Bad installed data: every file read matches RPCS3.

**Intermittent early stall.** About half the boots from the installed state
stop during loading. Each stops at a different file in `PDIPFS/K/`, before
the music-decode call, with the screen black or on the GT logo. This happened
with and without every change in this phase; the cause is not investigated.
The thread-29 null calls (`func_00985D7C`, `func_0098C458`) are still seen.

**New diagnostics:**
- `PPU_NULL_BT=1`: guest stack with the first 8 `bctr to NULL` reports.
- `[mmapper] OVERLAP`: logged for legacy blocks mapped over a mapped block.
- `GT5P_FIND`: now scans 0x10000000-0x70000000 and prints the word at −0x20.

**Next:**

1. Find who allocates the 16 KB DSP context at `0x4FFF2780` and who allocates
   the list node at `0x4FFF27E0`. Use `PPU_WWATCH` on `0x4FFF27E0` from boot
   (first writer), and trace allocations on GT5's heap object.
2. The intermittent early stall.
3. The menu's garbled textures and missing background, once the corruption
   is fixed.

## Phase 9 — Memory accounting and pager faults: the install runs to its end (2026-10-28)

**Result.** With the new defaults the first-boot install matches RPCS3 for
746 of 747 file steps (`scratch fsdiff`; the one gap is a `mkdir` of a folder
the reset tree already has). It creates `/dev_hdd1/grim2` (cache, file,
`grim007.db`) and reaches `stat installed00.dat`, where RPCS3 goes on to scan
`PDIPFS_bdmark`. From about 10 s in, GT5 draws its own panel (a dark box with
a title bar) in place of the logo; the panel has no text or contents yet.
Two of two runs behaved identically. Every run before this stopped somewhere
between `9/6L/LZ` and `car/S/1`, at a different file each time.

**Stop 1: the install spun in GT5's page compaction.** The install driver
`n3FKY` asked for 16 KB (`func_00C011B4` → `func_00C277B0`, aligned 0x80).
`func_00C276CC` retries a failed allocation for ever, running the compaction
tick (`func_00C485EC` → `func_00C4B22C`) between tries. That routine
reallocates every in-use 64 KB page of the heap into a fresh block: unmap,
map at a scratch slot, copy, free, allocate, copy back, map. Thread dumps
showed the same caller chain minutes apart with the loop index changing.
`cdis.py`'s TOC annotation is wrong for this code: the live `r2` is
`0x01919684`, and with it the allocator is `func_00C4B0D8` on the pager
object `0x01AB9ED8`.

- The allocation failed because of GT5's physical page budget, which it
  takes from `sys_memory_get_user_memory_size` (polled from `0x00C4C3DC`;
  `func_00C49988` reserves free − 1 MB). Ours answered a constant 192 MB
  free. RPCS3 answers total 0xD500000 and a free figure that moves between
  0xB860000 and about 7 MB as blocks come and go.
- Our legacy `sys_mmapper_unmap_memory` never wrote the block id back. GT5
  pre-stores −1, so the compaction then mapped and freed id −1. No block was
  ever freed either: one run made 1,075,580 `allocate_memory` calls.

Fix, `PS3_USER_MEM_ACCOUNT=1` (ps3recomp `sys_memory.c`, `ppu_sysprx.cpp`,
`ppu_loader.cpp`), default for GT5 (`=0` restores the old behaviour):

- Syscall 352 answers total (213 MB, `PS3_USER_MEM_TOTAL`) − base
  (0x1AF0000, `PS3_USER_MEM_BASE`) − everything allocated. Allocated means
  `sys_memory` blocks, memory containers and mmapper blocks; a block from a
  container is not charged twice. The base is RPCS3's first answer for GT5
  (0xB860000 free) less the 0x1B0000 GT5 had allocated by then. Our first
  answer is 0xB910000.
- With accounting on, legacy blocks record where they are mapped, unmap
  writes the real id, and free drops the block and refunds it.
- `PS3_MEMTRACE=1` also logs each free-memory answer (`[mem]`) and each
  `free_memory`.

**Stop 2: a leaked C library lock.** With accounting alone, the install got
as far as `car/S/1` in two of four runs and then deadlocked: `n3FKY` waited
for lwmutex `0x01AE8260`, owned by main, while main waited for `n3FKY`.

- `0x01AE8250` is lock 1 of the C library's lock table: count at +0, owner
  at +8, lwmutex at +0x10. It guards the `atexit` table at `0x01AED410`.
- A write watch (`PPU_WWATCH=01AE8250 PPU_WWATCH_FRAMES`) showed main taking
  it 28 times in a row through `func_00D41260`. The callers were static
  initialisers registering destructors.
- `func_00D41260`'s error path (`0x00D4137C`, taken when `func_00D411D0`
  cannot grow the table) returns without unlocking. Growth failed because
  the pager heap's `realloc` (`func_00C4BE44`) returned null once free memory
  reached 0.

Free memory reached 0 because GT5's pager never saw a page fault:

- In RPCS3, main reserves 1 MB blocks, the pager thread `MpAnk` answers
  faults in its 0x60000000 area with 64 KB pages, and the reservations are
  freed: 156 by main and 300 by `n3FKY`. All 605 of RPCS3's faults are in
  that area.
- Ours committed every fault silently, so GT5 kept all its reservations and
  free memory sat at 0 for thousands of polls.

Fix, `PS3_PAGE_FAULT=2` plus `PS3_MMAPPER_LV2_AREA=1`, both default for GT5
(`=0` for either restores the old behaviour):

- Faults on the title's notified areas reach its pager with legacy blocks
  too. A fault on an address a block is mapped over is just that block's
  first touch (legacy blocks commit lazily) and is not reported
  (`ps3_mmapper_is_mapped`). Without that check the pager got faults for its
  own heap and 14 of them timed out.
- The lv2 layout is needed as well: with the old layout the pager answered
  its faults but freed no reservations, and the run ended in the same
  deadlock at `car/S/1`.
- With both, 157 of the 1 MB reservations are freed, free memory holds near
  0x8720000, and 98 of 99 faults are answered. The exception is
  `0x3BE50004`, read by thread 29 (`9qstY`) after its null calls (below).

**Full pager mode (`PS3_MMAPPER_SHM=1 PS3_PAGE_FAULT=1`) still fails.** It
reached the same 1 MB conversion, but 2 of 3 runs crashed in the pager
object's lock (`LR 0x00C44F70`, `r3 0x01AB9ED8`) after null virtual calls on
zeroed objects at `0x3000CC68` and `0x300C8D24`. Those pages were mapped once
and never unmapped, so the mmapper did not wipe them; the cause is open.

**Other findings.**
- The request handshake between install worker `ksF3` and I/O helper `kFeqP`
  (`func_00C07AE4`: signal the event at `+0x1AA8`, wait on `+0x1B98`; event
  = lwmutex, lwcond at `+0x18`, waiting `+0x28`, signalled `+0x29`) stalled
  in 2 of the 14 runs before the fix. An `lwcond` trace of a completed
  exchange showed every signal reaching its waiter. The cause is not found.
- `GT5P_PEEK` in `main.cpp` parses with base 0: give it a `0x` prefix.
- New runtime switches: `PS3_PAGE_FAULT_LOG=<n>` (faults logged, default
  16; lines now carry the guest `lr`).

**Open, next:**

1. After `installed00.dat` main waits on an event of the object at
   `0x4FE72018` (`func_005DE308`, from `0x00773310`), and `n3FKY` threads
   32-34 wait idle for work on the same object (`0x006386A8` ← `0x0065B944`).
   RPCS3's next step is scanning `PDIPFS_bdmark`.
2. Thread 29 (`9qstY`) calls through null descriptors in `func_00985D7C+0x470`
   and `func_0098C458+0x840` (`r3=0xFFFF`), then reads unmapped
   `0x3BE50004`.
3. Main's `bctr to NULL` in `func_00524768+0x1F1` (Phase 8) still happens
   in every run.
4. The panel draws without text.
5. Seeding RPCS3's finished install (Phase 8) is still a separate option.

## Phase 8 — SQLite fixed (file open modes); the pager implemented (2026-10-27)

**Fixed: the install stopping after `PDIPFS/9/DC/DS`.** It was not memory.
Right after that file GT5 commits its first SQLite transaction on
`/dev_hdd1/game249.db`, which failed, and the title then showed (auto-dismissed
by our dialog stub, so the run looked stuck):
"Insufficient free space on Hard Disk Drive (HDD). At least 32MB required.
0x00000001 [115]".

- Cause: `cellFsOpen` mapped `RDWR|CREAT` without `TRUNC` (0x42, the db;
  0xC2, the journal) to `fopen("a+b")`. That is append mode, so every write
  went to the end of the file whatever the seek. `WRONLY|CREAT` mapped to
  `"wb"`, which truncates.
- Fix (ps3recomp `cellFs.c`): create without truncate or append opens in
  place (`"r+b"`, creating with `"w+b"` if missing). `O_CREAT|O_EXCL` fails on
  an existing file. `FS_OPEN_LEGACY_MODES=1` restores the old table.
- Found with the new `HLE_BT_NID=<hex>` switch (guest stack at each call to
  one import): the dialog is opened by a short-lived thread "PDI", and the
  message was built on `n3FKY`, the script VM thread.
- Result: SQLite transactions now succeed back to back, as in RPCS3 (68 in
  two minutes, database at 100 KB). File accesses match RPCS3 for 708-715
  operations and go on past `9/DC/DS` to `9/6L/LZ`. RPCS3 goes on to
  `9/PO/MB` and `car/*`; ours stops. The screen stays on the GRAN TURISMO 5
  logo. The main thread's `bctr to NULL` in `func_00524768` is still there.
  That function walks a linked list (recursing into `next` at +4, then
  calling virtual slot 0xC) and reaches a garbage node (`this=0x7E00165F`,
  "vtable" word `0x24004024`, which looks like a saved CR value).

**Also fixed in `cellFs`:**

- `cellFsWrite` touches each source page from user mode before `fwrite`, as
  `cellFsRead` already did. `WriteFile` from an uncommitted guest page fails
  instead of faulting (`FS_WRITE_PRETOUCH=0` off; short writes are logged).
- `cellFsFsync` and `cellFsAllocateFileAreaWithoutZeroFill` (NIDs `0x967A162B`
  and `0x7A0329A1`) were unregistered and faked CELL_OK. GT5 sizes each
  `PDIPFS/*.psctmp99999` copy with the second one. Both are implemented now:
  a real flush, and setting the file size (`FS_ALLOCATE_AREA=0` off).
  `src/gen/ppu_hle_nids.cpp` was regenerated (only these two lines change).
  The helper `cellfs_syscache_prepare` was renamed `ps3_fs_syscache_prepare`,
  because the generator registers every exported `cell*` name.

**The pager, built and working, opt-in:** `PS3_PAGE_FAULT=1` (needs
`PS3_MMAPPER_SHM=1`).

- lv2 327 records each notified 256 MB area and its queue. GT5 asks twice,
  for `0x60000000` and `0x30000000`, as in RPCS3.
- A guest PPU thread faulting inside such an area queues
  `(0xFFFE000000000000, address, thread id, 2)` and waits (10 s,
  `PS3_PAGE_FAULT_MS`) for lv2 57. Then the access is retried.
- GT5's `MpAnk` serves the faults in RPCS3's order (`0x60000000`,
  `0x60110004`, `0x60010000`, ...) and writes its page files under
  `/dev_hdd1/mem/page`.
- Why it matters: without it our fault handler commits zero pages behind the
  pager. With real blocks (`PS3_MMAPPER_SHM=1`) the pager's later map of such
  a page wiped what the game had written there.
- `search_and_map` (lv2 337) under block semantics is now a first fit inside
  the area that holds `start_addr`, reusing unmapped room. The bump counter
  never reused and rounded every block to 1 MB. GT5 never calls 337 in our
  runs, though; it maps through `sys_mmapper_map_memory` at its own
  addresses. No overlapping or double maps were found in a trace
  (`PS3_MEMTRACE=1` now logs map and unmap).
- With all three switches (`SHM`, `LV2_AREA`, `PAGE_FAULT`) runs still
  corrupt: wild reads from `0x81560000` upwards and the same NULL-list call.
  Not the default.

**Runs vary a lot.** The same build and clean data give different outcomes:

- About 1 boot in 3 dies in the first seconds in an endless recursion
  between `0x00BE20D4` and `0x00BC1870` (`func_00BC183C` ->
  `func_00BE1F2C`). It is not caused by this phase's changes: it happens with
  `FS_WRITE_PRETOUCH=0` too.
- One non-verbose 5-minute run created `USRDIR/grim2/grim007.db` (RPCS3 does
  that about 3 s after `game249.db`) but no `game249.db`, went black from
  10 s, and its policy module looped on one DMA until halted.
- A verbose run once stopped silently after `PDIPFS/K/LG` (423 operations).

**New diagnostics:**

- `GT5P_FAULT_LOG=<n>`: log the first n committed faults (24 before), now
  with the host thread and `rip exe+offset` (resolve with `build/gt5.map`).
- `HLE_BT_NID=<hex>`.
- `PS3_MEMTRACE=1`: also logs map, unmap and search_and_map.

**For later (the user asked to note it): skip the install.** GT5's
first-boot install is the game's own logic (it copies files from `GT.VOL` into
`PDIPFS` and builds `game249.db`). It can't be removed, but it can be skipped
by giving the port a finished install, as the Prologue port runs from
`gamedata`. RPCS3 has one:

- `dev_hdd0/game/BCUS98114`: 6.5 GB, 31,581 files, with `PDIPFS`,
  `PDIPFS_bdmark`, `db`, `grim2`, `installed00.dat` and `pace`;
- `dev_hdd1/caches/BCUS98114_BCUS98114`: `game249.db`, `grim2`, `mem`,
  `tmp_save_work.dat`.

To use it, copy the first to `gamedata/dev_hdd0/game/BCUS98114` and the
second's contents to `gamedata/dev_hdd1`, with `gamedata/dev_hdd1.id`
containing `BCUS98114` so the cache mount relays instead of clearing.

- Test the installed path that way first, since it is what players will run.
- Keep the from-scratch install (`reset_gd.py`) as a separate test.
- Unverified: whether GT5 accepts RPCS3's cache as relayed.

**Next:**

1. Seed the install from RPCS3 and see how far the installed boot gets.
2. The list corruption behind `func_00524768` (who links the garbage node).
3. The early recursion at `0x00BC1870`.

## Phase 7 — Computed-goto labels: past the warning to the GT5 logo (2026-10-27)

**Fixed: the black screen after the warning.**

- The script VM's state machine `func_00B52140` uses GCC computed goto. Its
  label addresses (`0x00B5248C`, `0x00B52524`, `0x00B526D8`, `0x00B521AC`)
  exist only as raw words in the TOC.
- The `bctr` through them was lifted as `ps3_indirect_tail`. The runtime
  found no lifted entry ("[ppu] indirect tail to 0x00B521AC: no lifted
  entry") and returned without the epilogue, so the caller `func_00B52768`
  got `r26 = 0` back. That `r26` is its `this`, and the NULL-object loop of
  Phases 5-6 followed.
- Found with per-call `r26` checks in the lifted caller.
- New required pre-lift step: `scripts/code_labels.py --write`. It finds the
  TOC bases from the `.opd` descriptors and seeds every word within ±32 KB of
  a TOC that points into code and is not a descriptor entry. That is 359
  labels for 01.04, merged into `config/extra_seeds_bcus98114_v104.json`;
  the lift now has 84,813 functions.
- Ruled out first: guest C++ exceptions. A log at the four libgcc
  `__builtin_eh_return` exits never fired. Note for later: those exits are
  lifted as a plain `return`, so a real guest throw would not reach its
  landing pad.

**Result:** from a clean first boot, our file accesses match RPCS3's for 699
operations. That covers the `PDIPFS` cache rebuild and the SQLite system
database `/dev_hdd1/game249.db`. The screens go warning, black, then the
**GRAN TURISMO 5 logo** (fades in about 30 s after launch), which then stays.

It stops after `PDIPFS/9/DC/DS`; RPCS3 goes on to `9/KW/PC`. The main thread
makes three `bctr to NULL` calls from `func_0052xxxx`: methods on objects in
the game's 512 MB area whose first word is garbage (`0x5A4E01C1`, not a
vtable). The failing function varies from run to run.

**Leading hypothesis: memory blocks.** liblv2's `sys_mmapper_map_memory`,
`_unmap_memory` and `_free_memory` are no-ops in the runtime
(`ppu_sysprx.cpp`):

- a block remapped elsewhere arrives empty;
- a new block mapped where an old one was shows stale data;
- RPCS3's first boot cycles about 1,950 blocks (64 KB and 1 MB).

The game imports exactly these four functions.

**Built, opt-in, not working yet:**

- `PS3_MMAPPER_SHM=1`: real block semantics. A block's contents follow it,
  unmap saves and decommits, free releases, and `search_and_map` takes part.
  With the old layout the run crashed in endless recursion on a garbage
  vcall, `this=0x2000C790`. GT5 carves liblv2 blocks with
  `search_and_map(0x20000000)`, and our first game area is also at
  `0x20000000`, so mapping zeroes live game data.
- `PS3_MMAPPER_LV2_AREA=1`: RPCS3's layout. liblv2's area is reserved at
  `0x20000000` and the `sys_memory_allocate` window moves to `0x10000000`,
  so GT5's areas land at `0x30000000`, `0x40000000` and `0x60000000`, as in
  RPCS3 (verified). With both switches the game exited about 16 s in:
  thread 32 read guest `0x1_00000000` (computed from -1 + 1) in
  `func_00CCF5E8`, called from `func_00CF2F6C`/`func_00B08F18`.
- With the layout switch alone and the old allocator rules (sys_vm window
  held back, 512 MB area at `0x70000000`) it regressed to 332 matching
  operations. Areas across `0x80000000` look unsafe; that is not
  investigated.

**Next:**

1. Run with both switches and find the call that returns -1 before the
   crash.
2. Check that `search_and_map` honours `start_addr` inside the liblv2 area.
3. The pager: implement lv2 327 (page-fault notification) and 57 (recover),
   using the event layout from Phase 6.

Defaults are unchanged for Prologue. GT5 runs the label fix only, its
best-measured state.

## Phase 6 — The 01.04 executable; system cache and address areas (2026-10-27)

**Retarget.** The port now lifts the 01.04 update executable. It was
decrypted with RPCS3 from its install of the disc's `INSDIR/DATA000.PKG`.
`BCUS98114-v104` in `config/targets.json` carries its values; CMake and
`scripts/target.py` gained `title_id`, so a config key need not be a title
id. Re-derived for 01.04:

| Value | 01.00 | 01.04 |
| --- | --- | --- |
| `code_end` | `0x0111C684` | `0x011752A4` |
| setjmp / longjmp | `0x00D00D74` / `0x00D00E98` | `0x00D49E94` / `0x00D49FB8` |
| Policy module | `0x0177F200` | `0x0182C400` (byte-identical) |
| Job bodies | 28 | 36 (11 byte-identical, moved) |
| Jump tables / seeds | 338 / 4,486 | 349 / 4,617 |
| Lifted PPU functions | 83,175 | 84,413 |
| Import stubs | 716 | 702 |

The job bodies are every 16-byte-aligned header with the `0xC0DEC0DE` magic,
the same rule that gave 01.00's list. The policy module and 11 bodies were
found in 01.04 by exact byte search. The SPU lift has 32,747 functions, the
14 job images captured under 01.00 still match, and no new job image missed.
Import changes: on-screen-keyboard and NP additions and one `cellUsbd` call;
`cellImeJp` is dropped.

**01.04 behaves like 01.00 after the warning.** The NULL object of Phase 5
appears at the same code (`func_00B5169C` in 01.04 is `func_00B128F4` in
01.00). The executable mismatch was not its cause. 01.04 stays the target
because it is what the data and RPCS3 correspond to.

**System cache (runtime fix).** `cellSysCacheMount` reported
`/dev_hdd1/cache/<id>`, and nothing mapped `/dev_hdd1`. GT5 stat'd the path,
then `/dev_hdd1`, tried to mkdir `/dev_hdd1` and gave up on its paging
directory. Now:

- `/dev_hdd1/` maps to `gamedata/dev_hdd1/`;
- the mount reports `/dev_hdd1`, as firmware and RPCS3 do;
- the same cache id mounted again keeps the contents (relayed, 1); any other
  id clears them (0). The id is stored in `gamedata/dev_hdd1.id`.

`PS3_SYSCACHE_LEGACY=1` restores the old behaviour. GT5 now creates
`/dev_hdd1/mem/page` exactly as RPCS3 does.

**Address areas (runtime fix).** `sys_mmapper_allocate_address` (lv2 330,
in `ppu_loader.cpp`) handed out addresses from a counter. GT5's 512 MB area
landed on `0x30000000`-`0x50000000`, across the runtime's own
`sys_memory_allocate` window (`0x40000000`-`0x50000000`). It now hands out
the lowest free aligned area that overlaps neither earlier areas nor the
runtime's fixed windows. `PS3_MMAPPER_AREA_LEGACY=1` restores the counter.

| Area | RPCS3 | This port now |
| --- | --- | --- |
| 256 MB | `0x30000000` | `0x20000000` |
| 512 MB | `0x40000000` | `0x50000000` |
| Pager, 256 MB | `0x60000000` | `0x30000000` |

RPCS3 also puts liblv2's own heap at `0x20000000`. Prologue's single request
still gets `0x20000000`. Its dealer page was re-checked: 30 FPS, no fault
markers.

**Still black after the warning.** From a clean first-boot state (package
files only; the old `PDIPFS` cache files from earlier runs removed), our file
accesses match RPCS3's one for one for 145-152 operations. That includes the
`PDIPFS_bdmark` rebuild, and the 32 files the title extracts are
byte-identical to RPCS3's. The stopping point then varies between runs: after
`9/QW/GV` once, after `K/AK` another time.

The main thread spins in the NULL path:

- `func_00BC22A8` takes a reference-counted pointer from `func_00B4EAB0`;
- that function allocates 0x90 bytes, constructs the object
  (`func_00B4E6AC`) and wraps it;
- its landing pad `0x00B4EAE4` deletes the object and rethrows;
- the allocator wrapper `func_00B3E4FC` retries for ever, so it cannot
  return NULL.

Hypothesis, untested: the constructor throws a guest C++ exception, and
unwinding through lifted code leaves the pointer NULL. `func_00BC22A8` then
calls its assert routine (`0x00B3FBB4`, which returns) and carries on with
NULL. That loop is the black screen. Every other thread is idle in normal
waits.

**Also measured, not yet fixed:**

- GT5 pages memory itself. It reserves a 256 MB area, calls
  `sys_mmapper_enable_page_fault_notification` (lv2 327, still a stub here),
  and its thread `MpAnk` serves the faults: it receives the event on the
  queue, maps 64 KB shared memory, loads the page from `/dev_hdd1/mem/page`
  and calls `sys_ppu_thread_recover_page_fault` (lv2 57). RPCS3 serves 605
  faults on a first boot.
- The pager's event layout, read from its code (`0x00C4784C`):
  - source is `0xFFFE000000000000`;
  - data1 is the fault address;
  - data2 is (type << 32) | thread id, with type 0 for PPU and 1 for SPU;
  - data3 & 3 == 2.
- This runtime commits any untouched page as zeros, so the pager is never
  asked. That is correct only until a page is evicted and touched again.
  `sys_mmapper_unmap_shared_memory` and `_free_shared_memory` are not
  implemented either.
- One job image (`jD58063CD`, LS `0x410`) falls back to the SPU interpreter
  8 times per boot. 01.00 did not, and the NULL path happens either way.

## Phase 5 — RPCS3 reference boot; the disc's update package (2026-10-23)

**The RPCS3 first boot.** The user drove a first boot in RPCS3. Screen order:

1. warning;
2. an install prompt the player must accept, then the install itself
   (about 5 minutes);
3. logo;
4. "adjust display area";
5. "creating GT5 system files";
6. logo;
7. opening movie;
8. main menu.

The install prompt is drawn by the title. The RPCS3 log has no
`cellMsgDialog` call.

**What runs is not the disc executable.** Before GT5 starts, RPCS3 installs
`PS3_GAME/INSDIR/DATA000.PKG`. It is a category-GD update, `APP_VER`
01.04, 201 MB. Its contents:

- `USRDIR/EBOOT.BIN`, 26,708,368 bytes. The disc's is 26,031,880, so this is
  a different executable.
- 1,330 `USRDIR/PDIPFS` files.
- `PARAM.SFO`, `ICON0.PNG`, `PS3LOGO.DAT` and `TROPDIR`.

RPCS3 then boots `/dev_hdd0/game/BCUS98114/USRDIR/EBOOT.BIN` ("Updates found
at /dev_hdd0/game/BCUS98114/"). A console also installs the disc's INSDIR
package and runs the newer executable. This port lifts the disc's 01.00
executable, which a console normally never runs.

**The 01.00 executable expects the package's files.** Right after the
warning it opens `PDIPFS/K/4D` and `PDIPFS/K/7M`; both failed here before.
The 1,330 package files were copied from RPCS3's install into
`gamedata/dev_hdd0/game/BCUS98114` (the list comes from the log's
`PKG: Created file` lines; ignored game data). The title now reads them: `K/*` and
`9/*`. The screen after the warning is still black.

The in-game install, which the player accepts, writes the rest of `PDIPFS`
(from `GT.VOL`) and creates:

- the SQLite databases `db/system.db`, `grim2/grim007.db` and
  `pace/data/pace.db`;
- `installed00.dat`;
- `/dev_hdd1/game249.db`.

The call order after the warning in RPCS3 is: `cellGameBootCheck`,
`ContentPermit`, `cellGameDataCheck(type=3)`, `ContentPermit`,
`cellSysCacheMount`, then `cellSaveDataAutoLoad2`, which fails with
`CBRESULT` because no save exists. The save is written much later with
`cellSaveDataAutoSave2` into `BCUS98114-GAME`.

**Why the screen stays black (open).** About 12 s after boot, the main thread
reaches the null branch of a NULL check in `func_00B13248`: it calls
`0x00B00E28`, which looks like an assert or throw. It then carries on with the
NULL object:

- `func_00B128F4` writes state 3 to `NULL+0x50`; the write is dropped;
- `func_00B3F930` walks a list at `NULL+0x18`, called from the virtual method
  `func_00B12DB4` (descriptor `0x018356C8`);
- that is about 10,000 NULL reads a second (1.9 M in 100 s; `[null-read]` in
  stderr).

The same happens with and without the package files, and with Cross pressed
every 3 s from 15 s. Which object is missing, and whether `0x00B00E28`
throws, is not known.

**Decision pending.** Lift the 01.04 package executable (what consoles and
RPCS3 run), or keep debugging the 01.00 disc executable. With 01.04, every
build-specific value would be re-derived for the new executable: `code_end`,
seeds, jump tables, `wws_job_bodies`, HLE stubs. The scripts from Phases 1-4
cover each step. Decrypting it needs RPCS3's Decrypt PS3 Binaries on the
installed `EBOOT.BIN`.

Evidence (ignored, local): `scratch/rpcs3/gt5-firstboot.log` (RPCS3, 136 MB),
`scratch/rpcs3/pkg_files.txt`, `scratch/gamedata-BCUS98114-before-pkg/`.

## Phase 4 — First screen: a lifter bug in split-off epilogues (2026-10-23)

**GT5 boots to its own first screen** (the epilepsy warning, drawn by the
title through the D3D12 backend, about 12 s after launch), then goes black and
keeps running: a 90 s headless boot made 5,327 flips (~60/s) with no exit, no
null calls and one unresolved indirect call (Phase 3 open item below, still
to check). What follows the warning is not investigated; the opening movie
(the disc's `MOVIE` directory) is the first suspect.

The cause of Phase 3's exit was a PPU lifter bug. A function whose tail is
a branch target (here the `lwarx`/`stwcx.` retry loop in `func_006383DC`) is
split, and the tail lifts as its own fragment (`func_00638434`). The lifter's
tail-entry optimisation snapshots the callee-saved restores (`ld r29..r31,
-0x18..-0x8(r1)`) from memory at the fragment's entry. Those restores come
after the epilogue's `addi r1,r1,0x90`, so the snapshot read 0x90 bytes too
low and returned r29-r31 as stack garbage. The caller was the static-init
walker `func_00B835A4` (a list of 24-byte nodes `{?, init OPD, fini OPD, ?,
next}` pushed by `func_00B71878`); with r31 corrupted it followed a `next`
into the RTTI tables, called a `type_info` as a function, and the title went
on to `sys_process_exit(1)`.

How it was found: logging every push (all 324 well-formed) and every node
the walker visits showed the second pass leave the list after node
`0x0190E064`; the page guard (`PPU_WWATCH` + `PPU_WW_GUARD=1`) showed no
store to that node's `next`, so the walker's own register was wrong; the
lifted fragment showed the entry snapshot.

The fix (ps3recomp `tools/ppu_lifter.py`) adds the body's cumulative `r1`
adjustment to each snapshot offset and skips the snapshot when `r1` is
written any other way (`PPU_LIFT_CS_R1DELTA=0` at lift time for the old
behaviour). It changed 20 fragments in GT5's lift. **Prologue's lift needs
the same re-lift** to pick it up; not yet done or measured there.

## Phase 3 — Merge of Prologue Phases 71-133; seven boot blockers (2026-10-23)

`bcus98158-disc-build` (Prologue Phases 71-133) was merged into `gt5`. The
two conflicts (`CMakeLists.txt`, `config/targets.json`) kept both sides: GT5's
`gcm_ctrl_base` and Prologue's optional per-target addresses. The new required
post-lift steps (`spin_patch.py`, `ui_mask_patch.py`, `spu_native_patch.py`)
report "nothing for BCUS98114" and pass. Both lifts were redone with the
current ps3recomp.

State before this phase: 2 flips, a white window, the game shutting itself
down (pads ended, callbacks unregistered, threads joined). State after: 28
flips and 96 file opens headless, then `sys_process_exit(1)` (below). Not a
visual boot yet. Each fix, in the order found, with its measurement:

1. **`cellFsRead` into uncommitted guest pages returned 0 bytes.** The port
   commits guest pages from an access-violation handler, but `ReadFile` into
   an uncommitted page fails with `ERROR_NOACCESS` instead of faulting. GT5's
   646,672-byte `GT.VOL` index read (to `0x302A2000`) returned 0, and the
   title shut down. `cellFsRead` now reads one byte per destination page
   first (`FS_READ_PRETOUCH=0` off); `ppu_fs.cpp` already prefaulted.
2. **`cellGcmMapEaIoAddressWithFlags` (`0x626E8518`) was missing**: 221
   calls, each unresolved. Added; the flags (RSX access rights) are ignored.
3. **The PPU lifter dropped four instructions**: `stdbrx` (arrives as
   `op31_x660`, 4 sites), `vpkuhum` (2), `vexptefp` (8) and `vlogefp` (9).
   Now lowered; the re-lift has no `/* TODO:` other than `.word`. Vector
   registers hold big-endian bytes, so `vpkuhum` indexes bytes.
4. **`sys_mempool_*` was missing** (four pools at boot). Implemented in
   `ppu_sysprx.cpp`.
5. **`sys_lwcond_wait` returned after 1 ms whether signalled or not, and
   every signal was a no-op.** GT5's main thread hands a worker (`ksF3`) a
   request object on its own stack and waits once; it left early, reused
   the frame, and the worker called through a dead vtable (400 null calls in
   60 s, then shutdown). `PS3_LWCOND_REAL=1` (GT5's default, set in
   `main.cpp`) gives real waits: a FIFO of per-waiter nodes, signals reach
   only queued waiters, timeouts honoured, and GCM handlers are pumped every
   2 ms while waiting (they are otherwise delivered only at HLE entry, and
   with every thread waiting none arrived). `PS3_LWCOND_TRACE=1` logs each
   wait, wake and signal. Null calls: 400 -> 0.
6. **lv2 timers refused one-shots.** `_sys_timer_start` with period 0 is a
   one-shot at `base_time` (system time, us); the runtime returned
   `EINVAL` (593 refusals in 60 s) and ignored `base_time`. GT5's timer
   threads (`MEfYS`, queue 8) use nothing else, so the 6-tick wait main
   makes on the counter at `toc+0x271C` (`func_00BD5E94`, waits for the
   counter to advance; `func_00BD5C30` ticks it) never ended. Now: one-shot
   and periodic with an absolute first expiry, `data2` from connect,
   `data3` = expiry time. `PS3_TIMER_ONESHOT=1` enables this; GT5 sets it
   in `main.cpp`, and the runtime default keeps the old timer for Prologue.
   The guest clock is shared as `ps3_system_time_us()`.
7. **No WWS job bodies were lifted.** The policy module streamed bodies into
   LS and fell to the SPU interpreter (`[spu-smc] microstep img=1
   pc=0x0AD58`), while thread 26 spun in `func_00CD29E8` (the job-list
   completion wait, a minimum over per-SPU progress halfwords). 28 bodies
   found by `scripts/diag/find_bodies.py` (now follows `GT5P_TARGET`) are in
   `wws_job_bodies`, all at LS `0x4000`: 28,467 SPU functions. After this:
   no interpreter fallbacks, flips 2 -> 21-28, opens 6 -> 56-96.

Also: `cellKbRead` (`0xFF0A21B7`) and `cellKbGetConfiguration`
(`0x1F71ECBE`) were unresolved; the runtime's reader was named
`cellKbGetData`, which no title imports. Both added.

New diagnostics: `GT5P_FIND=<value>` (scan guest memory for a word, with
each main-stack dump), `PS3_HLE_TRACE_NIDS=<hex>,...` (trace only these
imports), `PS3_LWCOND_TRACE=1`.

### Open: the exit after the cached data loads

Every run, headless or windowed, now ends in `sys_process_exit(1)` from
`func_00D19F8C`, called up from `func_00D0C6E0` / `func_01027F1C`. A fresh
PDIPFS cache (the old one is in `scratch/pdipfs-bak-1`) changes when, not
whether. The first divergence on main is earlier: `func_00B835A4` takes the
head of a context list (`func_00B71878(0)`), reads its `+4` as a function
descriptor and calls it. The head is `0x017C7BC0`, inside RTTI tables, so
the "descriptor" is a `type_info` record (`{0x017F6E90 type_info vtable,
0x01595E58 name, base}`) and the call goes to `0x017F6E90` (unresolved). A
second unresolved call lands mid-function at `0x00B13404` (from
`0x00B133A0`), which looks like a longjmp-style landing. Hypothesis, not
tested: GT5's try/exception context push is a setjmp-like path that
`setjmp_patch.py` does not cover. Main then stores instruction words as data
and exits. The window shows white throughout.

Other open items: `sgx-spurs-printf-handler` (tid 18) makes ~16,000
`sys_spu_thread_write_spu_mb` calls to `0x30040000`, an SPU thread id the
runtime does not know (the `soc-job` chain's address); unresolved imports
`cellUsbdSetThreadPriority2`, `cellUsbdRegisterExtraLdd2`,
`sys_prx_get_module_list`; lv2 syscall 327 (page-fault notification) is a
stub.

## Phase 2 — First lift, build and boot (2026-10-17)

### Baseline preparation

The first GT5 baseline reused the GT5P lift/runtime pipeline with a separate
`BCUS98114` target. `code_end` is set to `0x0111C684`; jump-table analysis
generated 4,486 seed targets from 338 tables. Function discovery produced
67,556 map entries, of which 65,015 start below the code boundary. The PPU
lifter emitted 83,175 functions, including 14,207 mid-function tail-entry
wrappers, in 11 source chunks. The setjmp/longjmp pass patched the two scanned
call sites at `0x00D00D74` and `0x00D00E98`.

The initial policy-image estimate was 11,648 bytes and 190 discovered
functions; runtime later showed that the title requests 12,032 bytes. The
corrected lift contains 194 functions. The initial registry contained only
the policy module; the follow-up below records captured runtime job images.

`lift_audit.py` completed and wrote its baseline under ignored
`analysis/gt5/`. It found 14,074 TODO markers: 14,051 `.word` data-in-text
markers and 23 other unhandled-instruction markers (`vlogefp`, `vexptefp`,
`op31_x660` and `vpkuhum`); there were no unresolved-target markers. The
heuristic audit also reported 23 fall-through-into-gap hazards, 29,238 branch
targets outside the function map, and 94,661 mid-function targets. These
counts are audit leads, not proof that all such targets are executable
functions.

The Release build succeeded through `scripts/build.cmd -DGT5P_TARGET=BCUS98114`
with `CMAKE_BUILD_PARALLEL_LEVEL=4`.

### First boot result

For one headless run, `input/pkg/PARAM.SFO` was copied from the extracted disc;
`GT.VOL` was hard-linked and `MOVIE` junctioned into the ignored staging tree,
so the 12 GB volume was not copied. The runtime read `BCUS98114` from the SFO
and loaded both ELF segments and its entry descriptor successfully.

The guest then returned immediately with `r3=0x2` and the host process exited
with status 0. The run emitted no HLE trace entries and the boot summary found
no filesystem paths touched. This is the first observed runtime blocker; its
cause is unknown. No claim is made yet about the title's actual boot path,
SPU job requirements, or frame output. The initial target choices
`spurs_synth_job_done=true`, `boot_from=bdvd`, and `hdd_title=false` remain
baseline hypotheses.

### Follow-up: launcher, policy size and captured jobs

The immediate return was caused by the custom entry setup: the ELF entry
requires its thread/TLS and LV2 page-size registers, and the top-level launcher
must drain generated tail-call trampolines after the entry returns. Seeding
those inputs and draining the trampoline queue lets startup proceed. The
runtime then showed that the policy module registered with the initial
11,648-byte size did not match the 12,032 bytes requested by the title. The
BCUS98114-only target value was corrected and the policy relifted.

With `SPU_DUMP_MISS=analysis/spu/dump` and that directory present, a 30-second
headless run captured 14 unique SPURS job images. `lift_spu_jobs.py` found
6,384 functions across them and regenerated the BCUS98114 registry. The
Release rebuild succeeded. A further bounded headless run remained alive
until the 30-second harness timeout, read `GT.VOL`, initialized graphics and
issued `SetPrepareFlip` calls. The log showed jobs returning/completing and no
SPURS `dispatch MISS` entries; this verifies the captured registry is being
used, not that the game reached a usable screen.

The BCUS98114 target now builds as `build/gt5.exe`; Prologue targets retain
`build/gt5p.exe`. The boot and soak scripts select the executable from the
same target configuration.

The remaining observed wait is not explained. The run logged
`sys_spu_thread_write_spu_mb` attempts for thread `0x30040000` that the runtime
could not resolve and therefore dropped, and the sampled main-thread path
waited on `ppu_thread_join(tid=27)`. These coincide in the run but are not yet
proven causal. No visual boot has been confirmed; trace the missing thread and
join before claiming the game has booted.

## Phase 1 — Disc and executable triage (2026-10-17)

### Disc contents and metadata

Measured from the extracted BCUS98114 disc:

| Item | Measurement |
| --- | --- |
| `TITLE_ID` / title | `BCUS98114` / Gran Turismo 5 |
| `VERSION` / `APP_VER` | `02.00` / `01.00` |
| `PS3_SYSTEM_VER` / `CATEGORY` | `03.5600` / `DG` |
| Executable layout | One retail `PS3_GAME/USRDIR/EBOOT.BIN`; no `EMAIN.SELF` |
| Data | `GT.VOL` (12,098,856,960 bytes) and a `MOVIE` directory |
| SELF | Retail SELF, key revision `0x000D` |
| Decrypted ELF | `input/EMAIN.ELF`, 26,029,448 bytes; ELF64, big-endian PPC64 ET_EXEC |

The executable was decrypted with the RPCS3 GUI's **Utilities → Decrypt PS3
Binaries** command. The output was checked for ELF magic (`7F 45 4C 46`).
The original disc image was not modified.

### Executable structure and imports

`elf_parser.py` reports two non-empty load segments. The executable section
flags identify the last executable section end at `0x111C684`, used here as a
provisional `code_end` boundary for triage. It must be confirmed against the
function listing before it is used in a lift.

| Measurement | BCUS98158 v03.00 | BCUS98114 v02.00 |
| --- | ---: | ---: |
| ELF file size | 20,452,272 bytes | 26,029,448 bytes |
| Last executable section end | `0xE3EC24` | `0x111C684` |
| `find_functions.py` total / starts below boundary | 45,324 / 43,137 | 62,989 / 60,448 |
| Unique OPD functions (`ppu_loader.py`) | not recorded | 27,012 |
| Firmware imports | 565 across 31 modules | 716 across 42 modules |

`find_functions.py` is heuristic; its count is not the same as the ELF's
unique OPD-function count. BCUS98114 imports 14 modules not present in the
BCUS98158 import list:

`cellCamera`, `cellGame`, `cellMusicDecodeUtility`, `cellPhotoUtility`,
`cellRudp`, `cellSail`, `cellSailRec`, `cellSysutilNpEula`, `cellUsbPspcm`,
`cellUserInfo`, `cellVideoExportUtility`, `sceNpCommerce2`, `sceNpTrophy`,
`sceNpUtil`.

BCUS98158 imports `cellMusicUtility`, `cellSync` and
`cellSysutilAvconfExt`, none of which appear in the BCUS98114 import list.

### State at end of Phase 1

At that point lifting, building and booting had not been attempted. Phase 2
records the baseline results; target-specific runtime behavior and the game's
use of `GT.VOL`/`MOVIE` remain unmeasured.
