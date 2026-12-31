# RecompLauncher integration

`launcher/recomplauncher.json` follows Tourline Prologue's integration at
`7d0ab12`, adapted to Project Tourline 5. Both source-build staging and the
release packager put it beside `tourline5.exe` at the player folder's root.
See RecompLauncher's [developer guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md).

Play starts **tourline5.exe**, preserving GT5's disc/update selection, identity
checks, storage locks and managed F1 restarts. Easy Setup uses named `inputs`
and a `prepare` hook. Direct launches without RecompLauncher
still open the built-in storage/game-file dialogs when setup is needed.

For optional 2.11 package setup, imports and F1 version switching, see
[GT5 2.11 setup](setup-v211.md). PC settings remain shared; saves and caches
are separate.

## Easy Setup

Drop the following into RecompLauncher's Easy Setup inputs:

1. The extracted **BCUS98114 v02.00 disc folder**, or its `PS3_GAME` folder.
   That is all: leave the optional inputs empty. A **v04.00 disc** (XL Edition)
   also needs your update packages: see [setup-v211.md](setup-v211.md).

Preparation then downloads one pinned official RPCS3 build into
`<storage>\tools\rpcs3`, installs the disc's bundled 01.04 package with it
(pressing Install itself; an RPCS3 window opens and closes on its own),
decrypts a temporary copy of the executable, imports verified data and
deletes the tool. Measured on the real disc: 24 s, no clicks. See
[setup](setup.md) for the switches.

Your own **rpcs3.exe** in **RPCS3 / Executable** is used instead of the
download; setup presses Install and closes it for you.
Alternatively provide existing **01.04 installed data** (or its RPCS3 folder)
in the optional input, plus a decrypted **01.04 EBOOT.elf** or `rpcs3.exe` if
not found there. This route supports custom RPCS3 game-data locations.

The supported disc includes the required 01.04 package at
`PS3_GAME/INSDIR/DATA000.PKG`; no separate update download is required.
Extract the whole disc, INSDIR included. (The port's own launcher also takes a decrypted `.iso`; here the input is a folder.) 02.11 is supported as an experimental second target through the optional
update-packages input or an existing installation. Other versions, regions
and the original disc executable are refused by native setup.
Disc preparation installs that package into RPCS3 before importing its data
and verified ELF. An existing different GT5 version or VFS configuration is
left unchanged; use a separate default-layout RPCS3 folder or explicit import.
Keep the disc folder available for play.

RecompLauncher runs `tourline5.exe --recomplauncher-prepare --game DISC
[--game-data=UPDATE] [--executable=ELF_OR_RPCS3] [--updates=PKG_FOLDER]` before Play. This uses the
same staged copy, executable hash and commit/rollback checks as built-in
setup. It uses default or remembered storage without a picker, emits
`progress` lines while importing/verifying and exits without starting the
game. Missing or invalid inputs fail with stderr and `logs/setup.err`;
they never open another launcher setup dialog. The 01.04 disc-only route answers RPCS3's installer window automatically. The
2.11 chain uses its headless installer behind one Tourline 5 progress window. The preparation timeout is four hours
to allow large imports on slower drives. No shared key or file destinations
are declared in the manifest: RecompLauncher passes selected paths directly.

RecompLauncher's Verified Copies support uses the PS3 title ID `BCUS98114`
to identify the US disc. Tourline's preparation then checks the exact disc
revision and verifies the extracted files against the retail disc. A damaged,
missing or wrong-sized file fails preparation with the list in stderr and
`logs/setup.err`. To repeat the file check on an existing setup, use
**Verify game files.cmd** in the player folder. If the player chooses Quit
at the disc warning on Play, RecompLauncher shows a message pointing at
`logs/disc-check.txt`. See [Game copy check](setup.md#game-copy-check).

After preparation, Play starts the native launcher normally. Existing setup
is remembered by both launch paths. Use Change storage.cmd to relocate it.
RecompLauncher reruns preparation when setup inputs or the installed version
change. Older RecompLauncher versions that do not support named inputs can
still use the built-in setup on Play.

The settings page edits `gt5p_settings.toml`: resolution, aspect, window mode,
MSAA, V-Sync, filtering, smooth colour, shader preload/compiler, skip movie,
button prompts, trigger response/dead zone and the three optional feedback
settings. Changes apply on the next launch; F1 edits remain in the same file.
`config.new` matches the native launcher's first-run preset: 720p, 2x MSAA,
DXC and preload enabled. Existing explicit preload-off settings are preserved.
GT5 skips the movie with a timed button press; Prologue's native opening-option
hook and its defaults-version migration are not used here.

## Selected storage

RecompLauncher cannot read the selected path from `storage.ini`. As in Prologue,
the native launcher maintains a directory junction at
`%LOCALAPPDATA%\ProjectTourline5\selected-storage`. The manifest selects settings,
logs and storage through it when present, otherwise the default folder.

Normal launches and setup/storage changes repair the junction while holding
the storage locks. A successful relocation retargets it; returning to default
storage removes it. Only the link is removed, never its target. Real folders
and other reparse-point types are preserved. A disconnected target can be
retargeted after reconnection. Network targets are unsupported by junctions.
Link failures are logged to the selected storage's `logs/storage-link.err` and
do not stop play. `PT5_STORAGE_LINK=0` leaves the link alone. `PT5_USER_DIR`
runs never change it; `--check` remains read-only.

For an existing relocated profile, run the updated native launcher once before
editing settings in RecompLauncher, so it can establish the junction. While an
external drive is disconnected, RecompLauncher falls back to the default
folder; the native launcher still refuses play until the selected drive returns.
The Open Storage Folder, Open Logs and mods buttons follow the same path selection.

## Save backups

RecompLauncher's Saves tab uses both versions' `gamedata/dev_hdd0/home`
directories, including the main and backup GT5 saves. The manifest keeps the
01.04 and 2.11 paths in a fixed order so a restore goes back to the matching
version. The native launcher maintains `save-access-104` and `save-access-211`
junctions in `%LOCALAPPDATA%\ProjectTourline5`, including when default storage
is selected. They point into the current storage and are refreshed when
storage changes. Settings, installed content, shaders and mods are outside
these backup paths.

Run setup or launch the updated game once before using Saves on an existing
profile. For a restore, set up each version present in the backup and reconnect
any external storage drive first.

## Mods

Use **Open GT5 01.04 Mods Folder** or **Open GT5 2.11 Mods Folder** in
RecompLauncher to put a compatible ZIP where the matching game's F1 mod
installer opens. In the game, use **F1 > Game > Mods** to install or remove it,
and **F1 > Game > Mod** to select what loads on restart. The native installer
handles the PDIPFS overlay, checks version compatibility when the archive
includes original files, and backs up saves when enabling a mod from Off.
RecompLauncher's storefront installers currently support NRM, OTR/O2R and
Hedge Mod Manager formats. See the [RecompLauncher developer guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md#mods).

## Achievements

RecompLauncher passes `RL_SESSION` (`\\.\pipe\RecompLauncher-<session>`) to
`tourline5.exe`, which forwards the environment unchanged to `gt5.exe` /
`gt5-v211.exe` (including across F1 version restarts). Outside RecompLauncher
(`RL_SESSION` unset) or with `GT5P_ACHIEVEMENTS=0`, the bridge does not connect
and registers no HLE wrappers.

When connected (`src/gt5p_achievements.cpp`, SDK format version 1,
`console: "ps3"`):

- `sceNpTrophyRegisterContext` reads `TROP.SFM` from the player's own
  `TROPDIR/<commId>_<num>/TROPHY.TRP`, sends `native_list` (omitting platinum
  id `0`, since completing the list awards Mastered; `GT5P_ACH_NATIVE_LIST=0`
  disables this), and reports previously-saved unlocks from
  `gamedata/trophies/<commId>.json` with `earlier: true` (Casual).
- `sceNpTrophyUnlockTrophy` forwards each newly-unlocked non-platinum trophy as
  `{"t":"native","id":<id>,"frame":<frame>}`.
- `cellSaveData*Load*` sends `save_loaded` so immediate post-load unlock bursts
  follow Recomp Achievements' Ranked rules.
- Using the 2x/3x game speed multiplier (`g_gt5p_game_speed > 1`) sends
  `{"t":"casual","reason":"speedhack"}` once per session.

To generate a local `achievements/dev-lists/project-tourline-5.json` (or a
RecompStore hub list) from your own disc's `TROPHY.TRP` without storing Sony/PD
text in this repository:

```powershell
.venv\Scripts\python scripts/export_achievements_list.py "<disc>\PS3_GAME\TROPDIR\NPWR00651_00\TROPHY.TRP" -o project-tourline-5.json
```

## Linux

`launcher/recomplauncher.json` and `.recomp.json` support Linux in two ways:

- **Windows player ZIP under Proton (Steam Deck / RecompLauncher store):**
  `start.env` and `prepare.env` set
  `WINEDLLOVERRIDES=msvcp140,msvcp140_atomic_wait,vcruntime140,vcruntime140_1,concrt140=n,b`
  so Wine/Proton loads the bundled MSVC runtime DLLs beside `tourline5.exe`
  instead of Wine's stubs (ignored on Windows). RecompLauncher's store lists
  only native Linux executables as Linux builds, so store installs on Linux
  run the Windows ZIP through Proton.
- **Linux AppImage (standalone / Bring Your Games):**
  `scripts/release/package_appimage.py` embeds `recomplauncher.json` at the
  `AppDir` root, `start.program` and `prepare.program` list
  `Project-Tourline-5-linux-x86_64.AppImage` after `tourline5.exe`, `AppRun`
  honours `RECOMPLAUNCHER_DATA` when `PT5_DATA_DIR` is unset and converts
  POSIX `/...` paths on setup flags (`--game`, `--game-data`, `--executable`,
  `--elf`, `--updates`) to Wine `Z:\...` (`PT5_APPIMAGE_MAP_ARGS=0` disables),
  and `config[0].file` / `folders.*` carry conditional `{ "if": "{data}/prefix" }`
  entries that activate only for the AppImage layout. The AppImage save folders
  are appended at `saves[2..3]` so Windows/Proton positional indices `0..1`
  remain unchanged.

## Validation

```powershell
.venv\Scripts\python scripts/test/recomplauncher_manifest.py
.venv\Scripts\python scripts/test/player_package.py
.venv\Scripts\python scripts/test/player_setup.py
.venv\Scripts\python scripts/test/achievements.py
```

The manifest test exercises every choice with a TOML line editor, checking
accepted keys/values, preservation of other lines and first-run preset parity.
Package tests check ZIP and CMake staging and refuse an engine-only start.
The setup test compiles the launcher and fixture engine into private scratch
folders, checks junction repair/removal and rollback/override behavior, and
retains the existing setup, migration, restart, locking and rejection checks.
It also runs the actual manifest's prepare arguments with optional inputs
present/absent, automatic ELF/RPCS3 discovery, progress output, failed
decryption, wrong executables and subsequent native Play. GUI setup is enabled
in those fixtures to catch accidental dialogs, and preparation must not run
the game engine. Failed imports preserve the previous setup and settings.
It never starts a real game or changes a real player profile.

`scripts/test/storage_link_probe.cpp` and `storage_link.py --probe PATH` also
exercise the junction helper directly, including retargeting a disconnected
target, drive roots, preserving real folders and refusing network targets.

An actual RecompLauncher Developer tools import and player-page check remain
manual acceptance work. No catalogue registration or public release is made
by this change. Keyboard bindings and Big Picture-specific
behavior remain as in Prologue's initial integration.
