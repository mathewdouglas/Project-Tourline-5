# Plan: Native Controller-Friendly Launcher UI (`tourline5.exe`)

Status: **built** on `feature/launcher-ui` (2026-12-28), for 0.8.9. Section 0 says what was built and
decided; it wins where the plan below differs.
Based on `origin/main` `8d6613b5` (release `0.8.8`).
Companion interactive UI mockup: [launcher-ui-mockup.html](mockups/launcher-ui-mockup.html).

## 0. As built

**Decisions by the user (2026-12-27):** the window opens for new and old players with Play chosen;
it closes when the game's window is there and only comes back after a crash, a freeze or an error
(so there is no `close_on_exit`, no "Open launcher" row in F1 and no `open_launcher` exit code);
the seven `.cmd` files ship with 0.8.9 and go in the version after it; every feature of the old
launcher stays; players set up by RecompLauncher never see a setup step, or only what is missing.

| File | What it does |
| --- | --- |
| `launcher/ui/ui.h` | The window's interface: `open`, `wait` for a command, `ask`, `progress`, `starting`, `close` |
| `launcher/ui/ui.cpp`, `app.h`, `draw.h`, `pads.h`, `settings_list.h` | Window and threads; pages, input and layout; Direct2D and DirectWrite; XInput and SDL 2; the settings shown |
| `launcher/hub.h` | What each page lists and what each button does, with the functions the command line uses; setup, crash page, main loop |
| `launcher/dialogs.h`, `file_browser.h` | `task_dialog` and `message_box`: the old questions and warnings, in the window while it is open, else as Windows dialogs; folders and files with a controller |
| `launcher/launcher.cpp` | `with_window` (hub, start, crash, again), `play`, `SafeMode` |

- **Threads:** the window has its own; setup, copying and the game's start stay on the launcher's.
- **Start:** headless options, `PT5_SETUP_UI=0` and `PT5_LAUNCHER_UI=0` as in 0.8.8. `--launcher`, or
  Shift or Start held: the window. `--play`, `RL_SESSION` or `[launcher] skip`: no window, unless a
  step of the setup is missing; then that step, and on to the game.
- **Setup page:** only the rows that are missing: disc, version, game data, storage (never chosen
  before), picture (no settings file yet). Each choice is checked when it is made; `wrong()` is
  for what the player can put right (no report offered), `fail()` for the rest.
- **Safe mode** is a set of environment variables for one start (`RSX_RT=0`, `RSX_FG=0`, `RSX_AA=off`,
  no overlay). Settings and mods on disk stay as they are.
- **Save backup** when the window opens, so Play is quick; checked again before the start.
- **Presets:** section 7's idea, with the PC's monitor as the upper limit; built-in graphics use the
  same low-end values as the game's first start. Not measured on other PCs.
- **Not built:** the save overview cards, "open mods folder", the disc's ISO reading (built for 0.9.0: `launcher/disc_iso.h`).
- **Tests:** `scripts/test/launcher_ui.py` (every page as a picture, every button),
  `launcher_window.py` (the real window on an invisible desktop with a stand-in game; it reads
  `PT5_UI_STATE`, and `PT5_OPEN_LOG` keeps Explorer and the browser closed).

## 1. Problem and goals

Project Tourline 5 serves two distinct groups of players through the same
player ZIP and executable (`tourline5.exe`):

1. **RecompLauncher players.** RecompLauncher already gives them a full desktop
   UI for settings, saves, folders, actions, and updates via
   [launcher/recomplauncher.json](../launcher/recomplauncher.json), and launches
   `tourline5.exe` with `RL_SESSION` set in the environment (and prepares via
   `--recomplauncher-prepare`). Showing a second launcher window to these
   players would be unwanted double-launching.
2. **Direct `.exe` players.** Double-clicking `tourline5.exe` today launches
   straight into the game, using Win32 `TaskDialogIndirect` popups only for
   setup, updates, and errors, while everyday management is split across seven
   separate `.cmd` scripts in the root player folder (`Change game files.cmd`,
   `Change storage.cmd`, `Check for updates.cmd`, `Copy 01.04 save to 2.11.cmd`,
   `Open storage.cmd`, `Restore a save.cmd`, `Verify game files.cmd`) plus the
   in-game `F1` overlay. None of the `.cmd` scripts or Win32 task dialogs work
   well with a controller, living-room PC, Steam Big Picture, or PC handheld.

**Goals:**

- Give direct players a fast, cohesive, **controller-first launcher hub** built
  directly into `tourline5.exe` that unifies Play, `01.04` / `02.11` version
  switching, Settings (with automatic hardware presets), Mods, Saves & Backups,
  First-Run Setup, Maintenance, and Crash Recovery.
- **Auto-skip cleanly for RecompLauncher** without changing how RecompLauncher
  works or breaking `recomplauncher.json`.
- Make the launcher **optional for direct players**: a one-click *"Launch
  directly into game (skip launcher)"* setting lets direct players boot straight
  into GT5, with reliable keyboard, controller, CLI, and `F1` escape hatches to
  reopen it whenever needed.
- **Retire root-folder `.cmd` clutter** once every action is reachable inside
  the launcher (keeping all existing CLI flags working for scripts and custom
  shortcuts).
- Keep `tourline5.exe` **small, fast (<50 ms cold open), zero-bloat, and
  AV-clean**: native C++ with built-in Windows Direct2D/DirectWrite — no
  Electron, Chromium, WebView2, .NET runtime, or extra redistributables.

## 2. Design invariants and non-goals

- **No game data, keys, or lifted code in `tourline5.exe`.** Preserves the
  existing clean boundary of [launcher/launcher.cpp](../launcher/launcher.cpp).
- **Single source of truth for settings.** `gt5p_settings.toml` stays the only
  settings file shared by RecompLauncher, the launcher UI, and the in-game `F1`
  overlay. The launcher links [src/gt5p_settings.cpp](../src/gt5p_settings.cpp)
  directly instead of maintaining a parallel TOML parser.
- **Rollback switches for every new behavior** (per `AGENTS.md`). Setting
  `PT5_LAUNCHER_UI=0` restores the exact 0.8.8 direct-launch + `TaskDialog`
  behavior immediately.
- **Zero-regression automation & tests.** `quiet`, `silent_errors`,
  `PT5_SETUP_UI=0`, `--recomplauncher-prepare`, and all existing CLI action
  flags (`--setup`, `--mods`, `--restore-save`, `--verify-disc`,
  `--check-updates`, `--copy-104-save`, `--change-storage`, `--open-storage`,
  `--target`) remain headless and unchanged.
- **Non-goals (not in this plan):**
  - Automatic in-place self-updating/downloading of release ZIPs (keep the
    existing read-only release check + browser link in
    [launcher/update_check.h](../launcher/update_check.h) to stay AV-clean).
  - Mod repository / online mod browser (keep local ZIP / folder import via
    [launcher/mods.h](../launcher/mods.h)).
  - Replacing the in-game `F1` menu (live in-race settings, wheel live axes,
    and keyboard remap remain in `F1`).

## 3. Launch-mode precedence and skip contract

When `tourline5.exe` starts, it resolves whether to open the Launcher UI or
launch straight into the engine using this strict top-to-bottom precedence:

| Priority | Condition | Result | Notes |
| --- | --- | --- | --- |
| 1 | Headless action CLI flag (`--recomplauncher-prepare`, `--verify-disc`, `--open-storage`, `--change-storage`, `--check-updates`, `--copy-104-save`, `--restore-save`, `--mods`, `--setup`) or `quiet` / `silent_errors` | **Headless / legacy action** | Preserves scripts, CI, and RecompLauncher actions verbatim |
| 2 | `PT5_LAUNCHER_UI=0` | **Skip UI (0.8.8 behavior)** | Global rollback switch |
| 3 | `PT5_LAUNCHER_UI=1` or CLI `--launcher` | **Force UI open** | Even if `skip = true` or `RL_SESSION` is set |
| 4 | CLI `--play` (or `--direct`) | **Skip UI → Play** | Used by "Direct Play" shortcuts and optionally `recomplauncher.json` |
| 5 | `RL_SESSION` environment variable is non-empty | **Skip UI → Play** | Automatic zero-config RecompLauncher detection (already used in `launcher/update_check.h` and `src/gt5p_achievements.cpp`) |
| 6 | Escape hatch held at launch: `Shift` (keyboard) OR `Start` / `LB+RB` (controller) | **Force UI open once** | Lets skip-mode players open the launcher without editing files |
| 7 | First-run setup incomplete or invalid (`validate_setup()` fails) | **Open UI (Setup Wizard)** | Guided visual setup instead of chained `TaskDialog` popups |
| 8 | `[launcher] skip = true` in `gt5p_settings.toml` | **Skip UI → Play** | Opt-in direct launch for `.exe` players |
| 9 | Default (first-time direct `.exe` player, setup valid) | **Open UI (Play tab)** | Opens with **Play** focused for 1-press `A` / `Cross` / `Enter` launch |

### Returning to the launcher from gameplay or crashes

`launcher/launcher.cpp` already runs an outer supervisor loop around `gt5.exe`
and `gt5_211.exe` driven by exit codes in [src/pt5_restart.h](../src/pt5_restart.h).
We extend that loop cleanly:

- Add `constexpr unsigned long open_launcher = 0x5054354C;` (`"PT5L"`) to
  `src/pt5_restart.h`, wired to **`F1 > SYSTEM > Open Launcher`** (visible when
  `pt5_restart::managed()` is true and `RL_SESSION` is empty). Exiting with
  `open_launcher` brings `tourline5.exe`'s UI back to the foreground on the Play
  tab.
- **Non-zero crash exit:** When the engine crashes (or returns
  `pt5_restart::renderer_error`), and the UI is available (not `RL_SESSION`,
  not `PT5_LAUNCHER_UI=0`, not `silent_errors`), `tourline5.exe` reopens onto
  the **Crash Recovery / Safe Mode** overlay even if `skip = true` was set.
- **Normal exit (`0`):** Controlled by `[launcher] close_on_exit` (default
  `true` so quitting GT5 returns cleanly to desktop/Steam; setting `false`
  reopens the launcher hub after quitting).

### RecompLauncher compatibility

- [launcher/recomplauncher.json](../launcher/recomplauncher.json) keeps
  `"start": { "program": ["tourline5.exe"] }` working with zero changes because
  RecompLauncher sets `RL_SESSION`. We may optionally also add `"--play"` to
  `start.program` for belt-and-suspenders clarity, and add an `"open-launcher"`
  optional action in `recomplauncher.json` (`["tourline5.exe", "--launcher"]`)
  if RecompLauncher users ever want the Safe Mode / preset tools.
- The new `[launcher]` keys in `gt5p_settings.toml` are ignored gracefully by
  RecompLauncher (`format: "toml"` edits only keys declared in `settings`).

## 4. UI rendering and controller-first input stack

### 4.1 Native Direct2D + DirectWrite renderer

- **Libraries:** `d2d1.lib`, `dwrite.lib`, `windowscodecs.lib` (WIC, for PNG
  glyphs/branding from `assets/glyphs/` and `assets/branding/pt5-logo.png`),
  `dxgi.lib` (adapter/VRAM probe for hardware presets), `dwmapi.lib` (dark
  titlebar via `DWMWA_USE_IMMERSIVE_DARK_MODE` + Mica/dark frame). All are
  standard inbox Windows 10/11 system DLLs — **zero additional files in the
  player ZIP**.
- **Fallback:** If D2D/WIC init fails (e.g. headless VM or stripped Windows),
  or if `PT5_LAUNCHER_D2D=0`, fall back transparently to the existing
  `TaskDialogIndirect` flow.
- **DPI & windowing:**
  - Per-monitor DPI aware v2 in `launcher/launcher.manifest`.
  - Default desktop window size: `1120 × 680` DIPs, centered on the monitor
    where the cursor/primary display sits, resizable down to `760 × 540` DIPs.
  - **Steam Big Picture / Handheld mode:** When `SteamTenfoot=1` is present in
    the environment, or the primary work area is `<= 1280 × 800` DIPs (Steam
    Deck, ROG Ally, Legion Go), start borderless maximized with slightly larger
    focus rings and row heights so 7-inch screens stay legible from couch or
    handheld distance.
- **Render cadence:** Event-driven repaint on input/state change, ramping to
  60 Hz only during short focus/tab transitions or active progress bars
  (0% idle CPU/GPU usage while sitting open).

### 4.2 Controller, keyboard, and mouse input

- **Dual backend (zero extra DLLs):**
  1. **Dynamic `SDL2.dll` (`LoadLibraryW` from `install`):** `SDL2.dll` already
     ships beside `tourline5.exe` in every player ZIP. Loading it dynamically
     with `SDL_INIT_GAMECONTROLLER` gives native DualSense, DualShock 4, Switch
     Pro, Steam Virtual Gamepad, and generic HID support, plus automatic
     controller-type detection (`SDL_GameControllerGetType`) for PlayStation vs
     Xbox vs Nintendo glyphs. If `SDL2.dll` is missing or `PT5_LAUNCHER_SDL=0`,
     fall back seamlessly.
  2. **Dynamic `XInput` (`xinput1_4.dll` / `xinput9_1_0.dll`):** Zero-dependency
     fallback for Xbox controllers.
- **Input parity & navigation rules:**
  - **Initial focus:** The **Play** button is focused on launch — a single press
    of `A` / `Cross` / `Enter` starts the game immediately.
  - **Unified bindings:**
    - `D-pad` / `Left Stick` / `Arrow keys` / `Tab`: move focus cleanly with
      key-repeat (initial delay 320 ms, repeat 90 ms) and stick deadzone `0.45`.
    - `A` / `Cross` / `Enter` / `Space` / `Left Click`: activate / toggle.
    - `B` / `Circle` / `Esc`: back / close modal / (on Home) prompt or exit.
    - `LB` / `RB` (`L1` / `R1`) / `Q` / `E`: switch top-level tabs.
    - `LT` / `RT` (`L2` / `R2`) / `Z` / `C`: switch what is above a list: the group
      in Settings, the game version in Mods and Saves.
    - `Y` / `Triangle`: quick-switch game version (`01.04` ↔ `02.11`) from Play
      tab, or secondary action (reorder mod / reset preset) on sub-tabs.
    - `X` / `Square`: context action (e.g. open mods/saves folder, view details).
    - `Mouse`: full hover, click, wheel scroll, and drag-and-drop (`.zip` onto
      Mods tab, disc folder onto Setup Wizard).
  - **Dynamic glyph bar:** Bottom footer bar renders real PNG glyphs loaded via
    WIC from `install/assets/glyphs/kenney/`, auto-switching on
    last input device used (respecting `[input] button_prompts` if the player
    pinned a style in `gt5p_settings.toml`).

## 5. Screen-by-screen specification

See the interactive reference mockup at
[docs/mockups/launcher-ui-mockup.html](mockups/launcher-ui-mockup.html) for
layout, visual hierarchy, and all interactive states.

### 5.0 Visual direction (mock-up of 2026-12-27; it wins where 5.1 to 5.7 differ)

- **One picture carries the design.** The player's own pictures (`F12`,
  `Pictures\Tourline 5`) fill the Play page, newest first, and `X` shows the next.
  With no picture yet, the PT5 mark on flat blue takes its place, so no game art
  ships with the launcher.
- **Two layouts, one picture.** On Play the picture fills the window and darkens
  smoothly towards the bottom, where the title, the version switch and the blue Play
  button stand. On every other page, setup and crash recovery included, the same
  picture shrinks into the upper left and melts into the page; the list is on the
  right, and the text under the picture explains the chosen row and shows its choices.
- **The bottom bar names what each button does to the chosen row**, so a controller
  never has to move into the left column. `L1`/`R1` stand beside the page tabs and
  `L2`/`R2` beside the group or version tabs they turn.
- **Colour:** always dark (user's decision). Blue is for Play and for what is on;
  nothing else is coloured but the button symbols. Shades only where text stands on
  the picture; no glass, glow or badges.
- **One focus frame:** a white outline that glides from row to row (about 0.2 s), and
  the same outline with a gap around Play. On/off settings are switches; other choices
  show small marks for how many there are and which one is chosen.
- **Motion:** pages and pictures cross-fade, the picture on Play drifts very slowly.
  All of it is off when Windows' animation effects are off, and nothing is redrawn
  while the window is not in front.
- **Type:** Archivo (SIL Open Font License, notice in `third_party_notices/`), wide
  for titles, loaded from the exe with DirectWrite; Segoe UI if that fails.
- **Button symbols:** Kenney's Input Prompts (CC0), as in the game, in colour:
  `playstation_button_color_*`, `xbox_button_color_*`, white shoulder buttons and keys
  (user's decision). Small: the visible symbol is about 21 px beside 15 px text.
- **Words for players:** no exe names, `toml` keys or internal terms.

### 5.1 Play (Home) tab

- **Visual direction:** see 5.0.
- **Header:** Integrated dark title bar with the `PT5` wordmark
  (`assets/branding/pt5-logo.png`), version label, 5 primary tabs (`Play`,
  `Settings`, `Mods`, `Saves`, `System`), and a quiet inline update link when
  [launcher/update_check.h](../launcher/update_check.h) finds a newer release
  (never blocking launch with a modal popup).
- **Version selector (`01.04` vs `02.11`):** Compact segmented toggle right
  above the title showing vanilla/mod state and switching `selection.ini`
  instantly; choosing an unconfigured `02.11` launches the guided 2.11
  update-package setup step.
- **Primary Play area:** Focused high-contrast **Play** button paired with the
  inline **"Skip launcher next time"** switch and a quiet preset pill in the
  top right (`1440p • DLSS Quality • 60 FPS`). During launch, an inline
  progress line tracks setup → disc check → save backup → engine start
  (`start_status.h` remains active in skip-launcher / `RL_SESSION` mode).
- **Quiet bottom spec strip:** Hairline-separated typographic readout of
  detected GPU + auto upscaler, CPU count, free storage, and disc verification
  status, with a single-line hint for the `Shift`/`Start` and `F1 > System >
  Open Launcher` escape hatches.

### 5.2 Settings tab (shared `gt5p_settings.toml`)

- **One-Click Hardware Presets bar** at the top of the tab:
  - *Recommended (Auto)* — computed from local GPU/VRAM + CPU cores (Section 7).
  - *Handheld / 60 FPS* — 720p/900p, FSR Balanced/Quality, Auto Detail On,
    lighter mirror/reflections.
  - *Sharp 1440p* — 1440p, best native upscaler (DLSS/XeSS/FSR) Quality, 2×
    shadows & reflections.
  - *4K Upscaled* — 2160p, best upscaler Balanced/Quality, 2× shadows.
  - *Experimental RT* — 1440p + upscaler Quality + DXR Standard RT (disabled
    with tooltip if DXR / VRAM `< 6 GB` is absent).
  - Clicking a preset writes the corresponding keys via `gt5p_settings.cpp` and
    highlights what changed; manual edits mark the active badge as *Custom*.
- **Focused category list** (sub-pills: *Display & Upscaling*, *Performance &
  Detail*, *Ray Tracing*, *Controls & DualSense*, *Audio & Launcher*):
  - Covers the high-impact ~30 settings players want *before* launching
    (resolution, borderless, vsync/VRR, HDR, upscaler & mode, frame gen, RT
    mode/quality, detail preset, auto-detail, unlock FPS, controller glyphs,
    DualSense adaptive triggers/haptics/lights, free look, wheel enabled,
    launcher skip & close-on-exit).
  - Every change saves atomically to `gt5p_settings.toml` right away and shows a
    subtle *"Saved to gt5p_settings.toml"* confirmation.
  - Rare / live-calibration items (per-key remapping, wheel axis live monitor,
    debug toggles) stay in `F1` with a short note (*"More live controls & wheel
    calibration available in-game via F1 / PS button"*).

### 5.3 Mods tab (per-version `01.04` / `02.11`)

- Replaces the multi-step modal `TaskDialog` loop in
  [launcher/mods.h](../launcher/mods.h) while reusing all of `mods.h`'s safe
  extraction, `PDIPFS_ORIGINAL` verification, `mods.ini` persistence, and
  automatic pre-mod save backup.
- Displays the currently selected version's installed mods and add-ons as a
  clean list with:
  - Enable/disable toggle (respecting the `kMaxLayers = 8` overlay cap, showing
    `Active layers: N / 8`).
  - Load-order move up/down buttons (`Y` + D-pad on controller).
  - Remove button with confirmation modal.
  - **Add Mod (`.zip` or folder)** button + window-wide drag-and-drop dropzone
    showing live extraction & verification progress.
  - **Open Mods Folder** shortcut.

### 5.4 Saves & Backups tab

- Replaces `Restore a save.cmd` and `Copy 01.04 save to 2.11.cmd`, calling
  directly into [launcher/save_backups.h](../launcher/save_backups.h) and
  `copy_104_save()` in `launcher.cpp`.
- **Top summary:** Side-by-side cards for `01.04` and `02.11` career saves
  (presence, last modified timestamp, size) + **Copy 01.04 Save → 02.11**
  button (with confirmation before overwriting an existing 2.11 save).
- **Backup timeline:** Scrollable list of snapshots under
  `<storage>/backups/saves/<version>/` showing date/time, size, completeness
  badge, and 1-click **Restore** (which still takes a safety backup of the
  current save first, matching `save_backups.h`).
- **Open Saves Folder** button.

### 5.5 Setup & Maintenance tab

Absorbs the remaining five `.cmd` scripts cleanly into one diagnostic &
maintenance view:

| Legacy `.cmd` file | Launcher location | Underlying function |
| --- | --- | --- |
| `Change game files.cmd` | Maintenance → Game Disc Folder | `configure()` / `--setup` |
| `Verify game files.cmd` | Maintenance → Verify Disc Integrity | `check_disc(..., DiscCheck::verify)` |
| `Change storage.cmd` | Maintenance → Storage Location (Relocate) | `storage_picker()` |
| `Open storage.cmd` | Maintenance → Open Storage Folder | `ShellExecuteW` |
| `Check for updates.cmd` | Maintenance → Check for Updates (now) | `update_check::check_now()` |
| `Restore a save.cmd` | Saves tab → Backup timeline | `save_backups::restore()` |
| `Copy 01.04 save to 2.11.cmd` | Saves tab → Copy 01.04 → 02.11 | `copy_104_save()` |

Additional maintenance actions:
- **Shader Cache card:** Shows current `shadercache/` size and a **Rebuild
  Disc Shaders on Next Start** toggle (`disc_shaders = 2`) — never deleting
  `shadercache/` silently, only offering a deliberate confirmed reset when
  troubleshot.
- **Shortcuts card:** One-click **Create Desktop Shortcut (Launcher)** and
  **Create Direct Play Shortcut (`tourline5.exe --play`)** via `IShellLinkW`.
- **Support & Diagnostics card:** Open `logs/` folder or generate a zipped
  debug/support bundle via [launcher/crash_report.h](../launcher/crash_report.h).

### 5.6 Guided First-Run Setup Wizard (modal / full-canvas flow)

Replaces the chained `TaskDialog` + `IFileOpenDialog` first-run flow when the
launcher UI is active:

1. **Step 1 — Game Files:** Drag-and-drop or browse for the `BCUS98114` disc
   folder (and optionally `02.11` PKG folder), with instant inline validation
   (detecting `BCUS98114` disc vs `0400` digital, split `GT.VOL.66600` needing
   join, etc.).
2. **Step 2 — Storage & Hardware Preset:** Confirm storage folder (showing free
   disk space; warning if `< 15 GB`) and pick an initial hardware preset
   (pre-selected to *Recommended (Auto)* instead of raw 720p).
3. **Step 3 — Prepare:** Inline progress bar for copying/joining split volume,
   decrypting/verifying EMAIN, and linking installed data — ending straight on
   **Play Gran Turismo 5**.

### 5.7 Crash Recovery & Safe Mode overlay

When `gt5.exe` / `gt5_211.exe` exits with a non-zero code (or
`pt5_restart::renderer_error`):

- Reopen `tourline5.exe` directly on a controller-navigable **Crash Recovery**
  card displaying exit code / renderer error summary and log path.
- Three primary actions:
  1. **Relaunch in Safe Mode** — starts the engine for a single run with
     overrides `PT5_SAFE_MODE=1` (`PS3_FS_OVERLAY=""`, `RSX_RT=0`,
     `RSX_FG=0`, `RSX_UPSCALER=off`, `GT5P_AUTO_DETAIL=1`) **without mutating
     `gt5p_settings.toml` or `mods.ini`**, so players can immediately isolate
     mod/RT/FG issues.
  2. **Create Crash Report** — runs existing `crash_report.h` flow.
  3. **Return to Launcher** (to disable a mod, lower a setting, or verify disc
     files).

## 6. Settings synchronization and TOML schema

Add a small `[launcher]` section to `Gt5pSettings` in
[src/gt5p_settings.h](../src/gt5p_settings.h) and
[src/gt5p_settings.cpp](../src/gt5p_settings.cpp):

```toml
[launcher]
skip = false            # true: double-clicking tourline5.exe launches straight into GT5
close_on_exit = true    # true: close launcher when GT5 exits normally; false: return to launcher
preset = "auto"         # last applied hardware preset label ("auto", "handheld", "1440p", "4k", "rt", "custom")
```

- **Sharing `gt5p_settings.cpp` with `pt5_launcher`:**
  - Audit `src/gt5p_settings.cpp` for any game-engine-only symbols (e.g. runtime
    `apply` callbacks or `gt5p_keymap` helpers) and split pure TOML
    read/write/defaults into a clean, dependency-free translation unit (or
    guard engine-only hooks with `#ifndef PT5_LAUNCHER_BUILD`) so
    `pt5_launcher` links `gt5p_settings.cpp` with zero game-runtime
    dependencies.
  - Because `gt5p_settings.cpp` preserves unknown keys and comments when saving,
    RecompLauncher's settings and any hand-edited user keys remain untouched.

## 7. Hardware preset heuristic

At launcher startup (on a background thread so window creation is never
blocked), query:

- **GPU via DXGI (`CreateDXGIFactory1` → `EnumAdapters1`):** Pick the highest-VRAM
  non-software adapter (`!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)`). Record
  `VendorId` (`0x10DE` NVIDIA, `0x1002` AMD, `0x8086` Intel), `Description`,
  `DedicatedVideoMemory`, and whether DXR (`D3D12_FEATURE_DATA_D3D12_OPTIONS5`
  `RaytracingTier >= 1_0`) is supported.
- **CPU via `GetLogicalProcessorInformationEx`:** Logical thread count
  (matches the `<= 4`, `6+`, `10+` thresholds documented in `AGENTS.md`).
- **Display via `EnumDisplaySettingsW`:** Primary monitor native resolution
  and refresh rate (for `resolution`, `ultrawide`, `hdr` hint, `vrr` hint).

### Recommended (`auto`) tier mapping (hypothesis — validate on real GPUs before shipping)

| Detected hardware | Resolution | Upscaler & mode | Detail / Auto-detail | Notes |
| --- | --- | --- | --- | --- |
| Integrated GPU or `< 4 GB` VRAM or `<= 4` CPUs | `720p` (or `1080p` + FSR Performance) | Auto (FSR / XeSS) | Auto Detail `On`, MSAA `2` | Targets steady 60 FPS on handhelds/laptops |
| Midrange discrete (`4–7 GB` VRAM) | `1080p` (or monitor native up to `1440p`) | Auto (`dlss`/`xess`/`fsr`) Quality | Game defaults, Auto Detail `Off` | Safe headroom under 8 GB |
| High discrete (`>= 8 GB` VRAM, `>= 8` CPUs) | Monitor native (`1440p` or `2160p`) | Auto (`dlss`/`xess`/`fsr`) Quality | Game defaults, 2× shadows/reflections (automatic) | Crisp native/upscaled look without RT overhead |

- **Never silently overwrite** an existing `gt5p_settings.toml`. The heuristic
  only pre-populates first-run setup (replacing the hard-coded 720p snippet at
  [launcher/launcher.cpp:1875-1881](../launcher/launcher.cpp#L1875-L1881)) or
  applies when the player explicitly clicks **Recommended (Auto)** in Settings.

## 8. Code layout and build impact

### Proposed files

```text
launcher/
  launcher.cpp              # CLI/precedence dispatch, supervisor loop, safe-mode env
  ui/
    launcher_ui.h           # Public entry points: run_hub(), run_wizard(), run_crash_card()
    d2d_window.cpp          # Win32 window, D2D/DW/WIC device & HiDPI lifecycle, dark frame
    input_nav.cpp           # Dynamic SDL2 + XInput polling, keyboard/mouse focus engine
    glyphs.cpp              # WIC loader for assets/glyphs/kenney/
    hw_probe.cpp            # Async DXGI + CPU + monitor probe and preset calculator
    view_play.cpp           # Play tab + inline launch progress + version cards + update banner
    view_settings.cpp       # Hardware presets + categorized gt5p_settings.toml editor
    view_mods.cpp           # Visual per-version mod stack + drag-drop ZIP installer
    view_saves.cpp          # 01.04/02.11 save overview + backup timeline + restore/copy
    view_maintenance.cpp    # Disc verify, storage, shader cache, shortcuts, debug bundle
    view_overlays.cpp       # Guided first-run wizard + Safe Mode crash recovery modal
```

### Other touched files

- [src/pt5_restart.h](../src/pt5_restart.h): add `open_launcher = 0x5054354C`.
- [src/gt5p_settings.h](../src/gt5p_settings.h),
  [src/gt5p_settings.cpp](../src/gt5p_settings.cpp),
  [src/gt5p_settings_ui.cpp](../src/gt5p_settings_ui.cpp): add `[launcher]`
  keys and `F1 > SYSTEM > Open Launcher` row.
- [CMakeLists.txt](../CMakeLists.txt): add `launcher/ui/*.cpp` +
  `src/gt5p_settings.cpp` to `pt5_launcher` and link `d2d1 dwrite windowscodecs
  dxgi dwmapi`.
- [scripts/release/package_player.py](../scripts/release/package_player.py):
  once Phase 3 completes, retire or move the 7 root `.cmd` scripts so the root
  player folder stays clean (`tourline5.exe` as the single obvious entry point).

### Size and antivirus budget

- Expected `tourline5.exe` size increase: **~180–300 KB** (pure C++ + inbox
  Windows COM interfaces).
- **Zero new DLLs** in the player ZIP.
- Must pass the existing release antivirus scan workflow
  ([docs/release-av.md](release-av.md)) cleanly with no packed resources or
  self-modifying behavior.

## 9. Environment switches and CLI flags

Every new behavior has a rollback switch:

| Switch / Flag | Default | Effect |
| --- | --- | --- |
| `PT5_LAUNCHER_UI` | `1` | `0` restores the 0.8.8 direct-launch + `TaskDialog` behavior; `1` forces UI |
| `PT5_LAUNCHER_D2D` | `1` | `0` forces `TaskDialog` fallback even if D2D is available |
| `PT5_LAUNCHER_SDL` | `1` | `0` skips dynamic `SDL2.dll` load in launcher (XInput + KB/mouse only) |
| `PT5_LAUNCHER_PRESETS` | `1` | `0` hides hardware presets and restores the static 720p first-run TOML |
| `PT5_SAFE_MODE` | unset | Set to `1` by Crash Recovery for one-shot launch with mods, RT, FG, and upscaler disabled |
| `--play` / `--direct` | — | Skip launcher UI and start the selected engine immediately |
| `--launcher` | — | Open launcher UI even if `skip = true` or `RL_SESSION` is set |
| `--safe-mode` | — | Launch directly with one-shot Safe Mode overrides |

## 10. Verification and test plan

1. **Offline unit & contract tests (`scripts/test/launcher_ui.py`):**
   - Launch-mode precedence matrix (verify `RL_SESSION=1`, `--play`,
     `PT5_LAUNCHER_UI=0`, `skip = true`, `--launcher`, and all 9 headless CLI
     flags resolve deterministically).
   - `[launcher]` TOML round-trip via `gt5p_settings.cpp` verifying comments and
     RecompLauncher keys are preserved.
   - Safe Mode environment construction (verifying `gt5p_settings.toml` and
     `mods.ini` remain unmodified on disk).
   - Hardware preset table unit tests across mocked `(vendor, vram_gb, cpus,
     native_res)` tuples.
2. **Interactive & input verification checklist:**
   - Full keyboard-only run-through (no mouse touched): navigate all 5 tabs,
     switch 01.04 ↔ 02.11, toggle a preset, toggle a mod, launch, return via
     `F1 > SYSTEM > Open Launcher`.
   - Full controller-only run-through on both **DualSense (SDL2)** and **Xbox
     (XInput)**: verify dynamic glyph switching, D-pad & stick deadzone/repeat,
     `LB/RB` tab cycling, `Start`/`LB+RB` hold escape hatch from skip mode.
   - DPI & screen sizes: 100% 1080p, 150% 1440p, 200% 4K, and `1280×800`
     (`SteamTenfoot=1`) handheld layout — zero clipping or overlap.
   - RecompLauncher smoke test: verify launching via RecompLauncher skips the
     launcher UI completely and `--recomplauncher-prepare` progress stdout is
     unchanged.
3. **Release gate & AV scan:**
   - Verify `scripts/test/player_package.py` and the VirusTotal / Defender
     release scan ([docs/release-av.md](release-av.md)).

## 11. Phased rollout

- **Phase 1 — D2D Shell, Controller Nav, Skip Contract, Play & Maintenance:**
  - `d2d_window.cpp`, `input_nav.cpp`, `glyphs.cpp`, `view_play.cpp`,
    `view_maintenance.cpp`.
  - Exact precedence rules (`RL_SESSION`, `--play`, `--launcher`, `[launcher]
    skip`, `Shift`/`Start` hold, `F1 > SYSTEM > Open Launcher`).
  - Maintenance buttons invoke existing `launcher.cpp` / `mods.h` /
    `save_backups.h` / `disc_check.h` flows immediately so Phase 1 is complete
    and shippable on its own.
- **Phase 2 — Shared Settings, Hardware Presets, Visual Mods & Saves:**
  - Link `src/gt5p_settings.cpp` into `pt5_launcher`, add `hw_probe.cpp`,
    `view_settings.cpp`, `view_mods.cpp`, `view_saves.cpp`.
  - Replace modal `TaskDialog` pickers for Mods and Save Restore with native
    controller-friendly lists.
- **Phase 3 — First-Run Setup Wizard, Safe Mode Crash Recovery, Cleanup:**
  - `view_overlays.cpp` (guided 3-step setup wizard + Safe Mode crash card +
    desktop/direct-play shortcut generator).
  - Inline launch progress inside the Play view when UI is open.
  - Retire the 7 loose `.cmd` scripts from the root player folder (optional
    `tools/` fallback or removal once tested).

## 12. Open decisions before Phase 1

1. **Default for brand-new direct `.exe` players:** Open the Launcher Hub by
   default with Play focused (recommended, 1 click/button press to play), or
   default to direct-launch and open the hub only on first run / `F1`?
2. **Legacy `.cmd` scripts:** Remove all 7 root `.cmd` files in Phase 3, or
   move them into a `tools/` subfolder for a transition release?
3. **Close on normal game exit:** Default `close_on_exit = true` (recommended,
   matches Steam/console expectations) or return to the launcher window after
   quitting GT5?
