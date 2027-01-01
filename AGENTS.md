# AGENTS.md

Instructions for AI agents working on **Project Tourline 5**. Keep this file
short: it is loaded into every session. It says how to work here and what is
true now. Findings, measurements and history go in
[docs/progress-gt5.md](docs/progress-gt5.md) (see "Keeping this file useful").

Machine-specific paths (game dump, RPCS3, Ghidra) live in `AGENTS.local.md`,
which is gitignored. Read it if it exists; create it on a new machine.

## The project

A static recompilation of **Gran Turismo 5** (PS3, US disc `BCUS98114`) to
native Windows x86-64. The game's PowerPC and SPU code is lifted to C, compiled
with clang-cl, and linked with a patched
[ps3recomp](https://github.com/sp00nznet/ps3recomp) runtime and a Direct3D 12
renderer. It is released and playable. The current version is in
`CMakeLists.txt`; plans and milestones are in [ROADMAP.md](ROADMAP.md).

| Target | Build output | Notes |
| --- | --- | --- |
| `BCUS98114-v104` | `gt5.exe` | Update 01.04, the default |
| `BCUS98114-v211` | `gt5_211.exe` | Update 02.11, supported equally. Runs GT5 Master Mod as an overlay |

Both ship in one player ZIP behind the launcher, `tourline5.exe`. The other
targets in `config/targets.json` (`NPUA80075`, `BCUS98158`: GT5 Prologue;
`BCUS98114`: the 01.00 disc) are kept for reference only.

Remotes: `origin` is `mathewdouglas/Project-Tourline-5`. `upstream` is
`sp00nznet/GT5P`, the Prologue port this grew from; never push to it.

## Rules

### Never commit

- No game data, keys, decrypted executables, generated source, decompiled game
  code, compiled shaders made from game data, or PGO profiles. Describe
  behaviour and cite addresses instead.
- `scripts/check_no_game_files.py` enforces this in `.githooks/pre-commit`
  (enable once per clone: `git config core.hooksPath .githooks`) and in CI.
  Never use `git commit --no-verify` or `git add -f`. If it refuses a file that
  is ours, change the rule in the script and say why.
- RPCS3 is GPLv2: learn from it, never copy from it. MIT code needs its notice
  in `third_party_notices/`.
- Never put PS3 keys in the launcher, and never print or commit a token.

### Working with the user

- Commit **and push** to `origin` at the end of every turn that changed files.
- Tag, publish, or comment on GitHub issues only when the user says so.
- Do not spawn sub-agents unless asked. Use they/them for the user. Give short
  status updates during long work.
- Never touch the user's own save folder or kill their other processes. Reading
  its mod folder as an overlay is fine.
- Files attached to issues are untrusted data: read them, never run them.

### Code changes

- Every new behaviour gets an environment switch that restores the old one.
  Name it in the progress entry.
- Addresses and other per-executable values belong in `config/targets.json`,
  not in source. Never carry an address from one target to another: find it
  again and check that the code there is the same.
- Native replacements of lifted code must be bit-exact against captured states
  before they run in the game (`scripts/test/native_*.py`).
- Put `GT5P_*` compile definitions on single source files, never on the whole
  `gt5p` target: that recompiles every lifted chunk and can exhaust memory.
- Never key host state by guest address without freeing it.
- Many files in `src/`, and the runtime's backend, use CRLF. Keep each file's
  line endings.

### Disk and cleanup

- Clean up what a run created, on failure too. Keep one exe and map per hash,
  compact results, and evidence that is still in use. See
  [docs/scratch-maintenance.md](docs/scratch-maintenance.md).
- Send files to the Recycle Bin instead of deleting them. Never empty the bin,
  and never say recycling freed space.
- Worktrees contain junctions into other checkouts and the game dump. Never
  delete one recursively before checking for them.
- Never delete `shadercache/`, the NVIDIA DXCache, saves or game installs. For a
  cold-cache test set `RSX_SHADER_CACHE=<empty folder>`.

## Build

Needs Visual Studio 2022 (C++), LLVM, CMake, Ninja and Python. Run Python as
`.venv\Scripts\python`.

1. **Runtime first.** `scripts\build.cmd` uses `../ps3recomp-tourline5` unless
   `PS3RECOMP_DIR` is set, and stops if that runtime is not the pinned commit
   plus this branch's patch (`GT5P_RUNTIME_CHECK=0` skips the check while you
   edit the runtime). To check it yourself:

   ```powershell
   $env:PS3RECOMP_DIR = "$PWD\scratch\runtime"     # if this worktree has one
   .venv\Scripts\python scripts\setup_runtime.py --check
   ```

   Without `--check` it creates a missing runtime: the commit pinned in
   `config/ps3recomp.json` plus `patches/ps3recomp-5244db9-local.patch`. It
   never overwrites an existing one. Do not edit or reset a runtime that
   another checkout uses.
2. **Third-party files:** `scripts/get_dxc.py`, `get_ffmpeg.ps1`,
   `get_sdl2.ps1`, `get_fidelityfx.py`, `get_xess.py`, `get_smaa.py`. Optional: `get_ccache.py`, a
   compile cache shared by all checkouts (`-DGT5P_CCACHE=OFF`).
3. **Build:**

   ```powershell
   $env:CMAKE_BUILD_PARALLEL_LEVEL = "4"           # 2 for instrumented PGO builds
   cmd /c "scripts\build.cmd -DGT5P_TARGET=BCUS98114-v104"
   ```

   An ordinary 01.04 build uses `scratch/pgo/gt5.profdata` when it exists
   (`-DGT5P_PGO_AUTO=OFF` turns that off). See [docs/pgo.md](docs/pgo.md).

**After changing the runtime,** refresh the patch in the same commit. Diff
against `5244db9` with `core.autocrlf=false` and raw bytes (Git Bash `>`;
PowerShell's `>` re-encodes the file), and include new files with `git add -N`.
Then run `setup_runtime.py --check`, and check that the patch applies to a fresh
`5244db9`. Names of our own functions must not begin with `cell` or `sys_`: the
release's lift lists those as PS3 functions and then stops. `patches/incremental/` holds single changes that are already in the
main patch; `patches/experiments/` is not applied.

## Tools: lifting and post-lift steps

`generated/` is the lifted source. Re-lift after a change to the lifter, the
seeds, or the code addresses in `config/targets.json`. The full command
sequence, in order, is in `scripts/release/clean_build.py`, and for 01.04 in the
README ("Building from source"). Keep the README's copy in step with it.

Every step is required after a lift, in this order. `pgo.py` and the release
build expect all of them:

1. `setjmp_patch.py`, then `lift_spu_jobs.py` (the SPU lift)
2. `spin_patch.py`
3. `ppu_native_patch.py`
4. `ui_mask_patch.py`
5. `script_error_patch.py`
6. `guest_eh_patch.py`
7. `spu_native_patch.py`
8. `spu_region.py`
9. `spu_ib_direct.py`
10. `spu_w6_merge.py`
11. `spu_selfloop.py`
12. `spu_pm_chain.py`
13. `spu_regflow.py`

- Steps 2 to 13 take `--check`, which ends with 1 when something is not patched. After a separate SPU lift, repeat 7 to 13.
- Afterwards grep `generated/` for `/* TODO:` lines other than `.word`: an
  unsupported instruction or a lost jump table compiles cleanly and fails
  silently.
- Instrumenters edit `generated/` in place. Before a real build, check that no
  `*.fnc_orig`, `*.spc_orig` or `*.sfc_orig` files are left (`--restore`).

Static analysis: `cdis.py 0xADDR` disassembles a function, `xref.py` lists
callers, `vtab.py` and `rtti.py` name classes. The target in use is
`GT5P_TARGET`, else `input/target`. For Ghidra and REA, see `AGENTS.local.md`
and the `reverse-engineer-anything` skill. Ghidra needs JDK 21.

## Run and test

Ask before starting a long test campaign, and prefer one batch at the end over
testing after every edit.

**Before each run:** at least 8 GiB of free commit and 15 GiB of free disk. Runs
crash when commit runs out. Run one game exe at a time.

`scripts\test\gt5boot.ps1` is the main harness; its header lists every option.

```powershell
scripts\test\gt5boot.ps1 -Tag t1                    # boot to the menu
scripts\test\gt5boot.ps1 -Tag t2 -Route race -FrameTest
scripts\test\gt5boot.ps1 -Tag t3 -Monza -Exe <path> NAME=VALUE   # crowded grid
scripts\test\gt5boot.ps1 -Tag t4 -Route race -AiDriver   # the game's AI drives the car
```

Logs and shots go to `scratch\pv\<tag>.*`. For 2.11, set up the run as
[docs/gt5-v211-live-checks.md](docs/gt5-v211-live-checks.md) says. The pass/fail
gate for a release is `scripts/test/release_gate.py`
([docs/release-gate.md](docs/release-gate.md)). `scripts/test/*.py` are mostly
offline tests; run the ones for the code you changed.

- Set these for automated runs: `GT5P_NO_SETTINGS=1`, `PS3_VERBOSE=0` (verbose
  logging changes timing), `FS_HIDE=grim/file/contents` (no boot movie),
  `GT5P_MOUSE_POINTER=0` (the PC mouse moves menus) and `GT5P_DISC_SHADERS=0`.
  Check what your harness already sets.
- A switch must be in the environment before launch. Some diagnostics turn on
  when the variable merely exists, so unset them instead of passing `=0`.
- Capture the game window (PrintWindow), never the desktop.
- Never pipe a run script into `Select-Object -First`: it skips closing the game.
- Start long runs detached, and wait for the result instead of a fixed time.

**Measuring.** Boot-to-boot spread at Monza is several FPS. Use at least three
runs per side, alternating, with the same exe or equally fresh PGO profiles and
equally warm shader caches. Report CPU per frame, pacing and the race clock as
well as FPS. Keep the profilers off. A switch that acts at once is better compared inside one
race: `GT5P_AB=8f` with the switch at `3` (see `src/gt5p_ab.cpp`), about 0.6% exact.

**Before stating a conclusion, run the check that would disprove it.** Reading
lifted code has been wrong far more often than measuring it. Label anything
untested as a hypothesis. Host backtraces and the in-process sampler
mis-attribute work; treat them as a place to look, not proof.

## Release

`scripts/release/release.py` runs steps 2 to 4 and goes on where it stopped.
See [docs/release-process.md](docs/release-process.md).

1. Set the version in `CMakeLists.txt`, and write the CHANGELOG entry and
   `docs/release-notes-<version>.md` first: the ZIP carries the changelog.
   Commit and push.
2. `release.py --ref HEAD --until freeze`: clean lift, every shader, launcher
   tests, instrumented build and a short race per engine. Look at the shots. A
   fix after this point is a new commit and a new run.
3. `release.py --ref HEAD`: fresh PGO profiles for both engines (`--patch-of` takes
   the last release's, for a small update with the same lift), final builds,
   ZIP, release gate and virus scan ([docs/release-av.md](docs/release-av.md)).
   Skip or accept a failed gate or scan only when the user says so (`--accept`).
4. It stops with the tag and publish commands. Tag the built commit, and
   publish, on the user's go. Upload only release files.

## Current defaults worth knowing

The source decides, not this table. Port defaults are the `defaults[]` table in
`src/main.cpp`; runtime defaults are beside each `getenv` in the runtime.
"Few CPUs" means four or fewer logical CPUs.

| Switch | Default |
| --- | --- |
| `RSX_PSO_KEEP_MEMO` (2 compares), `RSX_PACKET_STATE`, `RSX_TS_HASH`, `RSX_IX_FAST`, `RSX_VCB_WB` | On |
| `RSX_ASYNC_PREP` | On, except with few CPUs |
| `RSX_COPY_SNAP_ALL` | 1: when the game moves textures, cubes and all levels are kept for the picture still being drawn, so the walker does not wait for it; `0` as before, `3` in turn for tests |
| `RSX_TEX_SNAP_FAST`, `RSX_VP_CB_TEX_CACHE`, `RSX_SRV_TABLE_POOL`, `RSX_SRV_FAST_DESC`, `RSX_SRV_MIRROR_LAZY`, `RSX_SPLIT_FPCB_PARTIAL` | 1: volatile-texture snap skip, lazy per-unit CB cache, 2048-table static SRV pool (`scripts/test/srv_table_pool.py`), `GetDesc`-free SRV writes, lazy interpreter SRV mirror heap, partial split-submit FP CB copy (`0` each restores 0.8.9) |
| `RSX_FRAMES_IN_FLIGHT` | Unset: replay overlaps the GPU's work on the frame before, with ray tracing on or above 1080p. `2` always, `1` never. 1 with few CPUs |
| `GT5P_WALKER_CPUS` (the walker gets its own CPU) | The highest CPU, with 10 or more logical CPUs |
| `GT5P_CAR_GATE`, `GT5P_EARLY_GEOMETRY` (01.04), `RSX_PREDRAW_THREAD` | On with 10 or more logical CPUs: car geometry starts as soon as it is safe; the replay's texture tables on their own thread |
| `SPURS_LANE_RACE_FREE` | `0,1,6`: in races these workloads' lanes run above normal on any CPU. `none`: 0 and 1 pinned |
| `GT5P_AUTO_DETAIL` | Off, opt-in (F1 > DETAIL): lowers detail step by step when a race misses its frame rate, and starts the next race at that step (`GT5P_AUTO_DETAIL_START`). With vsync a monitor below 59 Hz is what it holds (`GT5P_AUTO_DETAIL_MONITOR=0`: 59.94 always). It steps down on CPU load, before a miss (`_EARLY=0` off); `_LADDER=1` the steps of 0.8.10. With an upscaler on and the graphics card at its limit it draws one upscaler mode smaller at a time (`_SCALE=0` off, `3` for tests). `scripts/test/auto_detail.py` |
| `RSX_UPSCALE_KEEP` | 1: FSR and DLSS are not made again for a smaller mode, so changing it does not pause the game |
| `PS3_PPU_PRIO_REST` | `below`: the frame thread's low moments and its helpers run below normal, not idle, so other busy programs cannot stop the game; the builders in races are one step under them (`RSX_SHADER_WORKER_PRIO_RACE`, lowest). `idle` for both as in 0.8.9 |
| `PS3_HOST_AVOID_PPU` | 0: SPU lanes, walker and replay may use the guest PPU threads' two cores |
| `GT5P_NATIVE_W4_VM`, `GT5P_W4_VM_FMA`, `SPU_IB_DIRECT`, `SPU_WRCH_INLINE` | On |
| `GT5P_SPU_WHOLE` | 1: the scene and 27 other SPU programs keep their registers in locals over the whole program (`scripts/spu_regflow.py`). `scripts/test/spu_regflow_helpers.py`, and `spu_whole_replay.py` on recorded jobs, after any change to it or to that lift; a new program gets into its list only that way |
| `GT5P_NATIVE_WWSJOB` | 1: the SPU job manager in native code. `scripts/test/native_wws.py` must pass after any change to it or to its lift |
| `HLE_FAST_DISPATCH`, `PS3_LWM_FAST`, `PS3_LWCOND_PUMP_WAKE` (`scripts/test/lwcond_pump_wake.py` after any change), `PS3_SYNC_FAST`, `SPURS_LANE_FAST`, `SPU_DMA_HOT_FAST`, `RSX_TEX_DECODE_SIMD`, `RSX_HASH_FAST`, `RSX_LAZY_TABLES`, `AUDIO_HRTIMER` and the rest of `perf/lighter-faster` | On. All of them: progress, 2026-12-26 |
| `GT5P_UNPACK` | 1: the game's file unpacker in native code; 2 does both and compares. `scripts/test/unpack.py` after any change |
| `GT5P_PACE_LOG` | 1: `[pace]` lines in the log, one a minute of race: FPS, long pictures and what the three longest waited for; 2 also each long picture (`scripts/test/pace_log.py`) |
| `PS3_SOUND_FIRST` | 1: the game's sound thread and its SPU jobs run before the other work, with few CPUs too |
| `GT5P_FEW_CPUS`, `GT5P_W6_SPLIT` | On: guest thread priorities are not mapped with few CPUs. 3 lanes, with 6 or more logical CPUs |
| `RSX_SHADER_COMPILER`, `RSX_PSO_VARIANTS` | DXC (`fxc` to go back). 1: after ray tracing or the upscaler is switched, the known race shaders are made for it in the menus |
| `GT5P_DISC_SHADERS` | 1: builds the game's shaders from the player's disc once, before the first start |
| `RSX_UPSCALER` | `auto`: DLSS on NVIDIA, XeSS on an Intel card with 3 GB or more of its own (`RSX_UPSCALER_AUTO_XESS` 0: never, 1: any Intel GPU), FSR 3.1 otherwise. Frame Generation: `RSX_FG_BACKEND` `auto` (follows the upscaler; AMD's where NVIDIA's cannot run), `dlss`, `fsr`; `RSX_FG_AMD=0` leaves AMD's out. `RSX_FG_ADAPT` 1: on a monitor too slow for it, it comes on while the game is slow (`scripts/test/fg_adapt.py`); `RSX_FG_OVER` 0: 1 also above the monitor's rate; `RSX_FG_PACE` 2: without vsync the real picture is shown later by its own thread; `RSX_FG_OVERLAP` 1: the next replay need not wait for the GPU |
| `RSX_AA=smaa`, `RSX_VRAM_BUDGET` | Off, opt-in |
| `RSX_RT` (ray tracing) | Off, opt-in. When on: `RSX_RT_HIT_TEX`, `RSX_RT_DENOISE`, `RSX_RT_REACH`, `RSX_RT_REFL_MOVE`, `RSX_RT_STILL`, `RSX_RT_TLAS_TRACE`, `RSX_RT_SETTLED`, `RSX_RT_HEADLIGHTS`, `RSX_RT_GLASS`, `RSX_RT_NEAR_NORMALS`, `RSX_RT_PLAIN_HITS`, `RSX_RT_SUN_CAR`, `RSX_RT_REFL_FAR`, `RSX_RT_FIX`, `RSX_RT_MESH`, `RSX_RT_CUTOUT`, `RSX_RT_ALPHA`, `RSX_RT_TREES`, `RSX_RT_SUN_FULL`, `RSX_RT_MEMORY`, `RSX_RT_AO_SKY`, `RSX_RT_SPLIT`, `RSX_RT_KEEP`, `RSX_RT_REFL_FULL`, `RSX_RT_WHEELS`, `RSX_RT_PROGRAM_LIGHT`, `RSX_RT_SUN_VOTE`, `RSX_RT_COCKPIT`, `RSX_RT_SUN_CRISP`, `RSX_RT_GLOW_KEEP`, `RSX_RT_ROOM_MIRROR`, `RSX_RT_ROOM_CAR`, `RSX_RT_SUN_UNIT`, `RSX_RT_STILL_NEW`, `RSX_RT_DEPTH_SNAP`, `RSX_RT_STORE` (`scripts/test/rt_store.py` after any change), `RSX_RT_NIGHT_TRACK`, `RSX_RT_SOFT_HOLES`, `RSX_RT_REFL_AA`, `RSX_RT_CAR_SHADE`, `RSX_RT_ONE_SHADOW`, `RSX_RT_SUN_NATIVE`, `RSX_RT_FLOOR`, `RSX_RT_HALF`, `RSX_RT_LEAF_RAYS`, `RSX_RT_CORNER`, `RSX_RT_LIST_OWN`, `RSX_RT_MASK_FAST`, `RSX_RT_MSAA` (without an upscaler the 3D picture keeps its MSAA; `0`: SMAA), `RSX_CAM_WORLD` and `RSX_CAM_HAND` are on, `RSX_RT_REFL_NEAR` is 0.05 m, `RSX_RT_REFL_LIGHT` is 0.35 (how much of what a ray meets outdoors shows in car paint; 1 as before), `RSX_RT_NEW_RAYS` is 3, `RSX_RT_SPECK` is 30 cm (falling snow stays out of the rays' scene; `0` off) for programs with more than `RSX_RT_SWARM_CAP` (128) moving draws (`scripts/test/rt_snow_guard.py` after any change), `RSX_RT_GLASS_CUBE` is 64 (`0` any cubemap), `RSX_RT_NEW_MESHES` is 192 (`0` uncapped), `RSX_RT_OWN_LIGHT` (F1 > Shadows and light: the shade GT5 painted on track and cars is left out, `scripts/test/rt_split.py --own` and an empty shader cache after any change; at night the painted light stays, `RSX_RT_OWN_NIGHT`=1: not; `RSX_RT_ALL_LIGHTS` 1: with it every car in view has headlights), `RSX_RT_GLOW_DAY`, `RSX_RT_GI_SKY`, `RSX_RT_REACH_NIGHT` and `RSX_RT_LAMPS` are off, and so are `RSX_RT_ROOM_WALLS` (1: in dealerships and the car list rays see the room too, not only the car) and `RSX_RT_ROOM_AO` (1: corner shading on a dealership's shiny floor) |
| `GT5P_PPU_FAST` (CMake: PPU rewriter, run by the build itself) | On. A PGO profile fits only the setting it was made with |
| `GT5P_FREE_LOOK` | 0, opt-in (F1 > CONTROLLERS): the right stick looks around in races. 1 all around, 2 left and right |
| `GT5P_RA` | 1: the port knows when a race's adjustments menu (RA) is open; with `PAD_RS_DPAD` the right stick works it and the view waits. `scripts/test/ra_stick.py` after any change |
| `GT5P_REPORT_VIDEO`, `GT5P_REPORT_REPLAY` | 1, only while F1 > Record for a report is on: F8's ZIP also gets the last 10 seconds as video (`src/gt5p_clip.cpp`, `d3d12/clip.inc`) and the race's replay file. `scripts/test/report_clip.py`, `debug_export_check.py` after any change; `GT5P_REPORT_FILE` asks for a report from a script |
| `GT5P_NOTES_IN_PICTURE`, `GT5P_PICTURE_KEY` | 1: messages, speed sign and FPS counter are drawn in the picture (Steam Link); `0`: windows over the game. `F12` saves the picture as a PNG in `Pictures\Tourline 5` (`GT5P_PICTURE_DIR`); `off` removes it |
| `GT5P_MENU_STYLE` | `modern`: the F1 page in the launcher's look; `original` as before 0.8.9 (F1 > System > Menu style). A new setting needs a row in `items()` and a line in `src/gt5p_menu_map.h`: `scripts/test/menu_modern.py`. `GT5P_SETTINGS_PAUSE_LIVE` 1: F1 race pause uses live driving and menu-render hooks instead of only the `RaceStart` file marker and `mListBox` scan (`0` as before; `scripts/test/f1_pause.py`) |
| `PT5_LAUNCHER_UI` | 1: the launcher opens its window, closes it when the game opens and shows it again only after a crash. `0`: as in 0.8.8. `[launcher] skip`, `--play` and `RL_SESSION` start the game without it, `--launcher` and Shift or Start held open it. `PT5_LAUNCHER_SDL=0`: Xbox controllers only. After a graphics error the next start has `RSX_DRED=1` (`PT5_LAUNCHER_DRED=0`: never) |
| `PT5_DISC_ISO`, `PT5_SELF_UPDATE` | 1: a decrypted `.iso` is a disc too, read in place (`disc_iso.py`, `volmap_fs.py`). 1: the launcher offers "Update now", and updates by itself only when turned on (`update.ini`, `auto`); a file that ships must be in `player-files.txt`, which `package_player.py` writes (`launcher_update.py`) |
| `RSX_HDR` | 0, opt-in (F1 > HDR): 1 HDR10 output when the monitor is in HDR mode, 2 always (tests). `RSX_HDR_PAPER_WHITE` 200, `RSX_HDR_PEAK` 0: the monitor's. `RSX_HDR_SCENE` 1: the 3D picture is drawn in floats, `0` cuts it at white as the PS3 does. `RSX_HDR_KEEP` 1: small pictures drawn into the same memory do not take its target away |
| `GT5P_SHOW_EARLY`, `PAD_READ_LATE` | 1 on 01.04 with more than four logical CPUs, else 0 (uneven pictures there); 1.5 ms: a finished picture is shown at once, not a refresh later, and the controller is read just before the game's step (12 ms less delay with both). Not early with ray tracing (`4`: there too), Unlock FPS, the 30 FPS cap or a busy renderer, and off for a minute or more when pictures come unevenly. `scripts/test/input_delay.py` |
| `RSX_PSO_WAIT_RACE_MS`, `RSX_TEX_HEAP_AHEAD` | 40: on the track, waits for a small target's pipeline take at most this long in a second (`4000` as before). 1: the next block of texture memory is asked for ahead |
| `RSX_GPU_WARM` | 1: wakes the graphics card before a race is first drawn; 2 also on battery and with graphics in the processor |
| `RSX_TEX_RELEASE_LATE` | 1: textures are released once the GPU is done with them with one frame in flight too; `0` hangs races with few CPUs |
| `GT5P_SEAT_ADJUST` | 1: F1 > COCKPIT moves the driver's eye (`GT5P_SEAT_HEIGHT`, `_FORWARD`, `_SIDE` in cm, `GT5P_SEAT_TILT` in degrees, all 0). `0` leaves the camera alone |
| `GT5P_SPRAY_DISTANCE` | 100 (the game's), opt-in to 400 (F1 > Detail): how far away cars throw up spray, dust and smoke in races |
| `GT5P_WHEEL_FRONT`, `GT5P_WHEEL_REAR`, `GT5P_WHEEL_CARS` | 0, opt-in (F1 > Driving > Car): wheels further out in mm, for looks; your car or (1) every car. `GT5P_WHEEL_OFFSET=0`: not hooked |
| `GT5P_CAR_KEEP` | 1 with more than 12 GB of memory, else 0: car parts that come again are drawn from up to 256 MB of finished ones (`GT5P_CAR_KEEP_MB`). `2` compares only, `3` turns it on and off for tests. `GT5P_CAR_KEEP_AES=0` forces the non-AES-NI hash fallback (`scripts/test/car_keep_hash.py` after any change) |
| `GT5P_MOUSE_HW_CURSOR`, `GT5P_MOUSE_HOVER_SELECT`, `GT5P_MOUSE_SLIDERS`, `GT5P_MOUSE_KEEP_FOCUS`, `GT5P_MOUSE_LIST_VIEW` | 1: Windows draws the menus' arrow; the item under it is the chosen one; sliders and open lists of choices take the mouse; the last item stays chosen over empty space; lists stay put and the wheel moves them. `GT5P_MOUSE_PAGE_SCROLL` 0: pages stay put, the wheel moves them. `GT5P_MOUSE_SCROLL_V2` 1: sideways too. `GT5P_MOUSE_RACE_MENUS` 1: also in a race's menus and in replays. `PAD_KBD_MENU_STICK` 0: arrow keys move menus one step |
| `GT5P_MOUSE_PHOTO` | 1: Photo Travel and Photo Mode take the mouse and W A S D; `0` as before. `GT5P_MOUSE_PHOTO_SPEED` 100 (%) |
| `GT5P_HUD`, `GT5P_HUD_EDIT` | Unset, opt-in (F1 > RACE DISPLAY): moves, resizes and hides parts of the race display; `map2` is a second map with the whole track. `GT5P_HUD_EDIT=0`: not hooked |
| `GT5P_PIT_KEEP_TIRES`, `GT5P_PIT_GO` | 1: "Don't Change" in the pit stop's tire lists; Triangle (`GT5P_PIT_GO_PAD`) sends the car off (fuel so far; no wait for the crew without new tires). Race scripts are changed where the game reads them (`src/gt5p_script_load.cpp`): `script_patch.py`, `script_load.py`, `race_display.py` and `pit_stop.py` in `scripts/test/` after any change |
| `GT5P_SPEED_PAD`, `GT5P_AI_DRIVER_PAD`, `GT5P_RT_PAD`, `GT5P_PICTURE_PAD`, `GT5P_RA_PAD` (and `GT5P_RA_KEY`) | Off, opt-in: controller buttons for the hotkeys, one or two together (`l3+r3`) |
| `GT5P_AI_DRIVER` | 1: `F7` hands the car to the game's AI. 2 starts with it (tests), 0 removes it. `GT5P_AI_DRIVER_SAFE_START` 1: who takes over also takes the grid's hold along |
| `PAD_STEAM` | 1: started by Steam, XInput pads are read directly, not through SDL (#132); 2 as if Steam had started it (tests). `scripts/test/controls_ports.ps1` after any change |
| `PAD_DS_HAPTICS`, `PAD_DS_LIGHTS`, `GT5P_TELEMETRY` | Off, opt-in. `PAD_MENU_HAPTICS` 1: a light click at each step in the F1 page and the launcher (`0` off, to `3`; `PAD_MENU_CLICK=0`: plain vibration). `GT5P_CAR_DATA=0` stops reading the player's car, `PAD_DS_CAR=0` keeps the triggers on the game's vibration |
| `PS3_VM_PAGES`, `GT5P_UNPARK` | 1: our own list of committed guest pages instead of `VirtualQuery`; 2 checks it. 1: wakes sleeping CPU cores while the game is slow; 2 only logs |
| `PS3_VM_LAZY`, `PS3_MEM_WATCH` | 1: guest memory is taken from the PC when the game first touches it; below 768 MB left in Windows nothing is made ahead, below 384 MB it is given back. `PS3_MEM_WATCH_TEST=<MB>` pretends |
| `RSX_SMOKE_SCALE`, `RSX_REFLECTION_SCALE`, `RSX_SHADOW_SCALE` | Automatic: smoke pictures about as high as the 3D picture; the reflection cube at 2x with a video memory budget of 5 GB or more, except with ray tracing on and in menus (`RSX_REFLECTION_MENUS=1`: there too). shadow maps at 2x with that budget. `1`: the game's sizes |
| `RSX_DISPLAY_LOCK` | 1: the 59.94 Hz clock follows a monitor of about 60 Hz or a multiple (vsync on, no frame generation, no variable refresh); 2 also logs |
| `RSX_PART_TEX` | 1: a texture on units 4 to 15 that is only part of a target gets its own copy with its levels (wet roads); `0` binds the whole target. `RSX_PART_TEX_LOW` 1: also a large picture with levels on units 0 to 3 (a replay's blur). `RSX_PART_TEX_NARROW` 1: also when the target is wider than the texture (Autumn Ring's lake) |
| `RSX_RT_ALIAS_LAYOUT`, `RSX_RT_GUEST_EXTENT` | 1: a swizzled or compressed texture inside an old target's memory is not that target (blue cars in the car lists); a target's guest memory extent uses its guest size rather than its enlarged host size (lamps reading the smoke buffer above 1080p) |
| `RSX_PHOTO_SCREEN`, `RSX_TEX_PITCH_CHECK`, `GT5P_CAMERA_KEEP` | 1, Photo Mode: of the game's two display buffers only a finished one is shown; a texture inside a target but with another row length is not that target; the photo's camera is not deleted while a picture is prepared from it (`scripts/test/camera_keep.py` after any change). `RSX_VPIB_MB` 32: indices a picture; what does not fit is not drawn, and a photo with Master Mod needs 23 |
| `RSX_DEPTH_COPY_OWN` | 1: with an upscaler the game reads the depth of the smaller 3D picture, so smoke and dust stay behind cars and out of the cockpit; `3` turns it on and off for tests |
| `RSX_SCENE_COPY`, `RSX_SCREEN_MARGIN` | 1: the game's copy of its 3D picture reads every column (it stretched 1280 of them); `0` only with DLSS or FSR. 1: a scene drawn a little smaller by the game's Screen Size setting counts as the full-size scene |
| `RSX_MV_PAIR` | 1: motion vectors find a car's part where its own motion took it, not the nearest one (torn cars with AMD's Frame Generation); `3` turns it on and off for tests. `scripts/test/mv_pair.py` after any change |
| `RSX_DEPTH_EXACT`, `RSX_POLY_OFFSET_SIZE` | 1: depth is made from the same matrix row as w, so letters on signs do not flicker (`scripts/test/depth_exact.py` after any change); the slope part of a polygon offset grows with the picture. `3`: for tests |
| `RSX_BLOOM_STEADY` | 1: the first pass of the game's bloom looks at 16 points per pixel, not one, so the glow of small lamps does not flash; `3` for tests |
| `RSX_STILL_STEADY` | 1: with DLSS or FSR the half-pixel step the game's camera makes every second frame of a still picture is taken out; `0` as the game does |
| `RSX_SPLIT_SCREEN` | 1: in a two-player race and on its car page each half is drawn at the output's size, with MSAA and without the upscaler's camera shake; `0` as the game does |
| `RSX_SELF_FRESH` | 1: glass that reads the picture it is drawn into gets a new copy once something else was drawn (black hangar windows, empty headlamps); `3` turns it on and off for tests. `RSX_SELF_FAR` (5.5; `0` never): not for distant cars in a race |
| `GT5P_RT_SAVE` | 1: in races with traced shadows and reflections the game draws its own in a simpler form; `3` turns it on and off for tests |
| `GT5P_MIRROR_DETAIL` | 40: cars and track change to simpler models at 40% of the distance in the rear mirror; `100`: as the game does |
| `SPU_COH_ACK_STRIPES`, `GT5P_SPU_PM_CHAIN`, `GT5P_SPU_MERGE`, `SPU_SMC_RUNS`, `SPU_IRQ_LJ` | 1: an event acknowledge takes only its own line locks; the job manager's blocks call each other directly; three more SPU programs with joined blocks; the job manager's saves and restores at an interrupt are decoded once; the way back from an interrupt skips Windows' unwinding |
| `RSX_SCENE_PACE`, `GT5P_UNLOCK_OWN_DT` | 1, with Unlock FPS only: a picture waits until the time that passes in it has passed (`3` turns it on and off for tests); the game's own time step for scenery |
| `RSX_LIVE_MIP_BIAS`, `RSX_GAME_LOD_BIAS` | 1: texture sharpness follows the upscaler mode live, and the game's own request for finer mips. `RSX_MIP_BIAS_EXTRA` (0, user's decision) adds a level |
| `GT5P_KEEP_SMALL_TRIS`, `GT5P_W4_CULL_P3` | 1: triangles too small for a 720p pixel stay on cars near the camera when the picture is finer; `2` on far cars too. 1: the native car cull takes sample pattern 3 at every picture size. `GT5P_W4_CULL_CHECK=1` compares it with the game's own code |
| `RSX_CUBE_RT_SLOTS`, `GT5P_GUEST_EH_LOG` | 16 cubes made from the game's targets; 4 as before. On: logs guest exceptions (2.11) |

If you change compiled shader text, the root signature or a pipeline key, every
player rebuilds their shaders once. Batch such changes, and bump `disc_tag` or
the race profile marker in `src/gt5p_disc_shaders.cpp` when compatibility
breaks.

## Tried and not kept

Do not repeat these without a new reason. Details and numbers are in
[docs/progress-gt5.md](docs/progress-gt5.md); search for the switch name. Most
of these were taken out of the code in 0.8.9.

| Area | Off or dropped | Result |
| --- | --- | --- |
| Walker, vertices | `RSX_VP_REUSE`, `RSX_VRAW_BATCH`, `RSX_VCB_RANGE`, `RSX_VC_COMPACT`, `RSX_VC_WW`, `RSX_VTXCACHE_WRITE_WATCH`, `GCM_2D_DRAIN_EFFECTS`, `RSX_TEX_UNIT_MEMO` | No gain, or slower |
| Shaders | `RSX_ZETA_IMPORT`, `RSX_SHADER_TIER`, `RSX_SHADER_WORKERS_RACE=auto`, `RSX_PSO_SEED_EARLY` and `_GATE` in a race, `RSX_MV_KEEP_BLEND`, a larger `RSX_FPHASH_CACHE` table, `RSX_PSO_CROSS_MEMO`, `RSX_PSO_OLD_LOOKUP`, a list of where a shader's constants are | No gain; keep-blend made slow builds worse |
| Scheduling | `GT5P_W6_REENTER`, `GT5P_WALKER_PRIO`, thread priority changes for `9qstY`, completion wake (`GT5P_CWAKE`), the mirror every second frame, `GT5P_REFLECT_DETAIL` below 100, `RSX_PREP_SPIN`, `RSX_REPLAY_PARTS`, `RSX_RECORD_THREAD`, shorter SPU waits (`GT5P_SPIN_KEEP_US`) | Race clock lost, or no gain shown |
| Native SPU work | `GT5P_W4_RING_WAIT`, `GT5P_NATIVE_SKIN`, `GT5P_CAR_BATCH`, `GT5P_NATIVE_GEOMETRY`, `GT5P_W4_IX`, live native W6, `GT5P_CAR_KEEP_NEAR` (not exact: user's decision) | Exact offline, no gain in the game or not proven safe |
| SPU code | `GT5P_SPU_REGPROMO`, `SPU_LS_DIRECT`, `SPU_MFC_FASTCOPY`, `GT5P_SPU_FMA`, `SPU_GATE`, `SPU_LABEL_WAIT`, `SPU_COH_ACK_LR` | Slower, no gain, or rounding differs |
| PPU | `GT5P_PPU_MEMMOVE`, `GT5P_NATIVE_FILL`, `GT5P_PGO_CG_SORT`, `GT5P_GETENV_FAST` | No FPS change, or slower |

## Where things are

| Path | Contents |
| --- | --- |
| `src/main.cpp`, `src/gt5p_present.cpp` | Startup and defaults; the present loop, walker and lane placement |
| `src/gt5p_settings*.cpp`, `src/gt5p_menu_*` | `gt5p_settings.toml` and the F1 page; its Modern style |
| `src/gt5p_native_*`, `src/gt5p_spu_native.c` | Native replacements of SPU code |
| `src/pt5_upscale_*.cpp` | DLSS, FSR and XeSS plug-ins, one shared interface |
| `launcher/` | `tourline5.exe`: setup, mods, storage, crash reports. `ui/` draws its window, `hub.h` fills it, `dialogs.h` shows every question in it. `disc_iso.h` reads disc images, `updater.h` updates it. Tests: `launcher_ui.py`, `launcher_window.py`, `launcher_saves_updates.py`, `player_setup.py` |
| `<runtime>/libs/video/rsx_d3d12_backend.c`, `d3d12/*.inc` | The renderer: one program in parts. `scripts/diag/backend_text.py` gives its whole text |
| `<runtime>/libs/video/cellGcmSys.c`, `rsx_commands.c` | The command walker |
| `<runtime>/libs/spurs/`, `<runtime>/runtime/spu/` | SPURS, SPU execution and coherency |
| `.recomp.json` | Public project listing read by recomp.board; update it when the status, targets or supported game versions change |
| `scripts/diag/` | Profilers, log readers, RenderDoc scripts, shader catalogs |

Terms used in the docs: the **walker** reads the game's graphics commands on the
present thread. **Replay** records and submits them to D3D12 on another thread.
**Lanes** are the host threads that run SPU jobs. **W4, W5 and W6** are SPURS
workloads 4 to 6: car geometry, the stage feeding it, and scene processing.
`gFKsE` is the game's frame thread and `9qstY` its simulation thread.

| Topic | Document |
| --- | --- |
| Findings, newest first | [progress-gt5.md](docs/progress-gt5.md) |
| This file before 2026-12-19, and Prologue's log | [agents-history.md](docs/agents-history.md), [progress.md](docs/progress.md) |
| Setup, 2.11, mods, RecompLauncher | [setup.md](docs/setup.md), [plan-disc-0400.md](docs/plan-disc-0400.md), [setup-v211.md](docs/setup-v211.md), [recomplauncher.md](docs/recomplauncher.md) |
| Shaders, ray tracing | [dxc.md](docs/dxc.md), [plan-0.6.3-shaders.md](docs/plan-0.6.3-shaders.md), [shader-precompile.md](docs/shader-precompile.md), [plan-photoreal-rt.md](docs/plan-photoreal-rt.md) |
| Upscaling and display | [plan-fsr3-xess.md](docs/plan-fsr3-xess.md), [plan-dlss.md](docs/plan-dlss.md), [plan-ultrawide.md](docs/plan-ultrawide.md), [plan-vrr.md](docs/plan-vrr.md) |
| The launcher's window: decisions, design, what was built | [plan-launcher-ui.md](docs/plan-launcher-ui.md) |
| The F1 menu in two styles | [plan-f1-menu.md](docs/plan-f1-menu.md) |
| Codebase review, 2026-12 (read its section 0 first) | [codebase-review-2026-12.md](docs/codebase-review-2026-12.md) |
| SPU and scene work, kept car parts (plan) | [spu-codegen.md](docs/spu-codegen.md), [dma-fastpaths.md](docs/dma-fastpaths.md), [v035-scene-producer-contract.md](docs/v035-scene-producer-contract.md), [w4-whole-job-contract.md](docs/w4-whole-job-contract.md), [plan-kept-cars.md](docs/plan-kept-cars.md) |
| Scheduling | [diagnosis-m128.md](docs/diagnosis-m128.md), [w6-scheduling-reentry.md](docs/w6-scheduling-reentry.md), [cwake-prototype.md](docs/cwake-prototype.md) |
| Releases, benchmarks | [release-process.md](docs/release-process.md), [release-av.md](docs/release-av.md), [replay-benchmark.md](docs/replay-benchmark.md), [release-gate.md](docs/release-gate.md) |
| Audio, wheels, controls, DualSense, renderer errors | [audio.md](docs/audio.md), [wheels.md](docs/wheels.md), [modern-controls.md](docs/modern-controls.md), [dualsense.md](docs/dualsense.md), [renderer-errors.md](docs/renderer-errors.md) |

## Open work

[ROADMAP.md](ROADMAP.md) has the 0.7.0 list and later milestones, and GitHub
issues have the reports. The newest entries in `docs/progress-gt5.md` say where
each investigation stopped. Read them before starting on one.

## Keeping this file useful

- A finding, measurement, experiment or release record goes in
  `docs/progress-gt5.md`, newest first. Leave earlier readings in place when a
  later one corrects them.
- Change this file only when an instruction, a default listed here, or a path
  changes. Edit the existing line; never add dated entries.
- A rejected experiment gets its switch name in "Tried and not kept", nothing
  more.
- Keep it under about 350 lines. If it grows past that, move detail into `docs/`.
