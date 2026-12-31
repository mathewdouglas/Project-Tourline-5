# Project Tourline 5 setup

Optional **GT5 2.11** installation, separate saves/caches and F1 version
switching are described in [2.11 setup](setup-v211.md). Disc-only setup
continues to prepare 01.04.


Run **tourline5.exe**. A source build puts it in `build/`; **Setup and play.cmd**
opens it too. In a player package, run the launcher at the top of the extracted
folder. Setup follows Tourline Prologue's storage and file-selection flow:

1. Keep the default storage, or choose an empty folder on another drive,
   including an external SSD. Default: `%LOCALAPPDATA%\ProjectTourline5`.
2. Select the extracted **GT5 US disc, BCUS98114, disc version 02.00**, or its
   `PS3_GAME` folder. (Disc 04.00, the XL Edition, plays as 2.11 only: see
   [setup-v211.md](setup-v211.md).) The disc stays in place; `GT.VOL` is not copied.
   A decrypted `.iso` works too: see "Disc images" below.
3. Choose **Prepare from my disc**. Nothing else is selected or clicked:
   setup downloads one pinned official RPCS3 build (37 MB, SHA-256 checked)
   into `<storage>\tools\rpcs3`, opens the disc's bundled
   `INSDIR\DATA000.PKG` in it, presses **Install** with "Precompile caches"
   unticked (Windows UI Automation), and closes RPCS3 once the package's
   1,335 files are all present. No update download, firmware or GT5 boot in
   RPCS3 is required.
4. Setup decrypts a temporary copy of `EBOOT.BIN` with that RPCS3, copies and
   verifies the required data into your chosen storage, and deletes the
   tools folder. A failed setup keeps it, so a retry does not download again.

**A dump on a FAT32 drive** has `GT.VOL` split into `GT.VOL.66600`,
`GT.VOL.66601`, ... (FAT32 holds no file of 4 GiB or more). Setup joins the
parts into `<storage>\disc-join\GT.VOL` (12 GB; the storage drive must be
NTFS or exFAT with room for it) before checking the disc, and the game reads
`GT.VOL` from there. The parts stay where they are; the join is redone only
if they change. `PT5_SPLIT_VOL=0` turns this off.

**If the RPCS3 download fails** (offline, blocked by a firewall or proxy, or
the address moved), setup tries any mirror addresses the release lists
(`rpcs3_mirror_urls` in `config/pt5-player.json`). No mirror is hosted for
now, so the list is empty and setup goes straight to the manual download. It
then stops with the official address, the file's name and size, and two
folders to save it in: `<storage>\downloads` or your Downloads folder.
Download the file in a browser, keep its name, and run setup again. Setup
only uses a copy whose size and SHA-256 match the pinned build, and leaves
your copy where it is. The same applies to the 7-Zip extractor that older
Windows versions need. Switches: `PT5_RPCS3_MIRRORS` /
`PT5_SEVENZIP_MIRRORS` (`|`-separated test mirrors), `PT5_DOWNLOADS_DIR`
(instead of the Downloads folder), and `PT5_MANUAL_DOWNLOADS=0` (look in
neither).

**Prepare from my disc with my installed RPCS3** does the same with your own
`rpcs3.exe` (no download). Close other RPCS3 windows first; setup presses
Install and closes it for you. An existing standard-layout 01.04 install in
that RPCS3 is reused, and a different GT5 version or custom VFS there is left
unchanged.

Alternatively choose **Import an existing 01.04 installation** and select
your RPCS3 folder or `dev_hdd0\game\BCUS98114`, then the decrypted update's
`EBOOT.elf` or your installed RPCS3. This also supports completed game installs
and custom RPCS3 game-data locations. Existing source files are retained.

In **RecompLauncher**, drop only the extracted disc folder into Easy Setup
and leave the other inputs empty: preparation runs the route above unattended.
You can instead supply your own `rpcs3.exe`, or an existing 01.04 installation
and optional `EBOOT.elf`.
Play uses the same native launcher. Direct launches keep the built-in prompts.
See [RecompLauncher integration](recomplauncher.md).

The supported disc already contains the required 01.04 package. Its INSDIR
folder must be present; a dump containing only USRDIR is incomplete for this
setup route. The disc executable and newer updates are different builds. Setup checks
title/version metadata when available and the executable's exact SHA-256.
No game files, keys or firmware are downloaded or included. RPCS3 is not
included either: the only download is the pinned official build above
(`rpcs3_url`/`rpcs3_sha256` in `config/pt5-player.json`), and on Windows
without a 7z-capable `tar` also 7-Zip's pinned `7zr.exe`. An incomplete
GT5 install finishes in the game on first boot; a completed install can also
be imported.

If RPCS3 already contains another GT5 version, disc preparation stops before
installing over it. Use a separate RPCS3 folder or import matching 01.04 data.
With a custom RPCS3 `dev_hdd0` location, import that installation explicitly.
Package-installation logs are saved as `logs/install-package.out` and `.err`.

Later launches use the remembered setup. **F1** opens settings; Restart goes
through the launcher while keeping storage locked. New profiles use 720p/2x
MSAA and the current DXC default. Existing settings in storage are preserved.

## Storage and later changes

**Open storage.cmd** opens your files in Explorer. **Change storage.cmd** has
Prologue's current-folder/custom-folder choice. It copies and verifies storage
before remembering the new location, keeping the old folder as a backup.
Nonempty destinations and overlapping folders are refused. A disconnected
drive leaves the saved selection intact; reconnect it before launching.

**Change game files.cmd** selects source files again. Imports are staged;
cancellation or failed copying leaves the previous setup selected. Replaced
installed data/executables are retained under `backups/`. Saves are separate
and are not replaced. Copying shows progress and offers cancellation. Linked
source files/folders are refused rather than traversed.

## Startup status

The launcher's window (`launcher/ui`, `launcher/hub.h`, [plan](plan-launcher-ui.md)) shows
these steps on its Play button and closes when the game's window is there.
`PT5_LAUNCHER_UI=0` starts without it. The rest of this section is about starts
without the window.

Between Play and the game window the launcher checks the engine, setup,
installed data and disc, then starts the engine: about 0.1-1 s normally.
After an update, players saw nothing for about a minute on the first start
(RecompLauncher's trail also shows short sessions after each update). It was
not reproduced on the developer machine: freshly extracted engines read in
0.2 s, start in 0.2 s, and a fresh copy of the 0.1.9 install showed its
window in 1.1 s; the downloaded files carry no Mark of the Web, and Defender
logged nothing. Antivirus checks remain the suspicion.

`launcher/start_status.h` therefore shows a small status window (moving bar,
current step, elapsed time; an antivirus hint after 10 s) once a start has
taken 1.5 s, hides it while any other launcher window is up, and closes it
when the game's first visible window appears or the game exits. Its Close
button hides it only. F1 restarts are timed the same way. Each start appends
one line to `logs/launcher-start.txt` (step times, outcome, launcher
version; trimmed past 32 KiB), which problem reports include: the next slow
start names its step. `PT5_START_STATUS=0` hides the window; runs without UI
(`PT5_SETUP_UI=0`) never show it. Test: `player_setup.py` (fixture game
window after 5 s: status shown at 1.7 s, gone at 5.4 s).

## Save backups

`launcher/save_backups.h`. Before each engine start, F1 restarts included, the
selected version's `BCUS98114-GAME` and `BCUS98114-BKUP` folders are copied to
`backups/saves/<target>/<UTC time>/<user>/` when their contents differ from the
newest backup. The launcher holds the storage lock and the engine is not
running, so a copy never catches a save half written. Each file is hashed after
copying, and the folder is renamed into place only when complete.

- Kept: the newest 10 (`PT5_SAVE_BACKUPS=<n>`, `0` off), plus the last backup of
  each day until 7 days are covered. Only folders with this launcher's
  `backup.ini` are ever removed.
- A save whose `PARAM.SFO` or `GT5.0` is missing or empty is not backed up. A
  file cut short part-way is not recognised; earlier backups cover that.
- **Restore a save.cmd** (`--restore-save`) lists the backups.
  `--restore-save=<folder name>` restores one without asking, for the selected
  version or `--target=`. The current save is backed up first, both save folders
  are swapped as a set, and a failure puts the old ones back. The game's cached
  `dev_hdd1/game*.db` files are cleared, as F1's garage repair does.
- A failed backup never stops the game. Results: `logs/save-backups.txt`.
- Nothing is copied while the game runs. A crash while saving leaves the save
  before it: the runtime writes a save to `.<save folder>.new` and puts it in
  place only when it is complete (`cellSaveData.c`, `PS3_SAVEDATA_ATOMIC`).
  While one waits to be put in place, no backup is made, and restoring sets it
  aside.

## Disc images

`launcher/disc_iso.h`. A decrypted `.iso` (or a folder with nothing but one) is
read in place. `<storage>\disc-iso\<id>\PS3_GAME` stands in for the disc folder:
files up to 8 MB are copied out of the image, and larger ones (`GT.VOL`, the
videos) are 256-byte records of where their bytes are in it, the same records a
virtual install uses. The engine follows them (`GT5P_DISC_IMAGE`, runtime
`cellFs.c`). The folder is made again when the image's size or write time
changes; `setup.ini` keeps the path of the image. The update package on the
disc is copied out for RPCS3 during setup and removed again.

- Nothing decrypts an image. One whose `PARAM.SFO`, `EBOOT.BIN` or `GT.VOL` does
  not start as it should is refused as still encrypted.
- ISO 9660, with long names (Joliet) or without, and files stored in several
  parts that follow each other. Every number in the image is checked first.
- `PT5_DISC_ISO=0`: images are not accepted. Tests: `scripts/test/disc_iso.py`
  (launcher), `volmap_fs.py` (engine).

## Update notice

`launcher/update_check.h`. While the game starts, a background thread asks
GitHub's API for the newest release (`PT5_UPDATE_API` in `CMakeLists.txt`) at
most every 20 hours, and only its version number is used. A start never waits:
an answer that comes too late is kept in `update.ini`, beside `storage.ini`, for
the next start. A newer version shows a notice before the game starts: open the
download page, play now (reminder in 3 days), skip this version, or don't check.
The page opened is fixed at build time, not taken from the answer.

**Update now** (`launcher/updater.h`) downloads the release's ZIP, checks its
size and SHA-256 against GitHub's answer and the files against the release's own
lists, and renames them into place from `<launcher folder>\.update`. A step that
fails is taken back at once, one that the PC cut off at the next start. Only
files named in a release's `player-files.txt` are replaced, added or removed.
**Update by itself** (System > Updates, `auto=1` in `update.ini`, off by default)
does the same at a start of the launcher once a newer version is known; after a
failure the version you have starts, and it is tried again a day later.
It is not offered under RecompLauncher, in the AppImage, in a folder that cannot
be written in or is not an unpacked player ZIP, and with `PT5_SELF_UPDATE=0`.
Test: `scripts/test/launcher_update.py`.

**Check for updates.cmd** (`--check-updates`) checks at once and clears "don't
check" and "skip". No automatic check runs with `PT5_UPDATE_CHECK=0`, without UI
(`PT5_SETUP_UI=0`) or under RecompLauncher (`RL_SESSION`).

Test for both: `scripts/test/launcher_saves_updates.py`. Its dialogs open on an
invisible desktop, so it can run beside other work.

## Game copy check

Setup compares the disc folder with the retail BCUS98114 v02.00 disc: the
files the engine reads (`USRDIR/GT.VOL` and `USRDIR/MOVIE/*.pam`, 18.4 GiB)
must be present, the right size and match their SHA-256
(`launcher/disc_check.h`; the list is `launcher/disc_files.h`, generated with
`config/gt5-disc.json` by `scripts/disc_manifest.py` from a Redump-named
dump). Other disc files are not checked: the engine does not use them, setup
verifies `DATA000.PKG` itself, and folder-dump tools may change `EBOOT.BIN`
or `PARAM.SFO`. Each file's hash is stored in `disc-check.ini` with its path,
size and write time, so later checks cost a directory listing. Measured on
this machine: 13-19 s for the first check (possibly from the file cache),
0 s after.

Before any full read, a fast pass hashes 8 x 64 KiB spread over each file not
yet checked (a "sample" hash per file in the list; 32 ms here). Files
extracted from an encrypted PS3 disc image keep their sizes but not their
bytes: issues #15 and #35 had GT.VOL at its exact size with a different hash,
and RPCS3 refused those folders too. The sample finds that at once, and the
message names the likely cause (extract from a decrypted image or dump again)
instead of a generic "damaged" file.

- The launcher's window runs the fast pass as soon as a disc folder is chosen, and
  checks the other choices too: storage (writable, free space), RPCS3 and the
  update's packages (`PT5_SETUP_CHECKS=0`: only during setup). Setup itself is one
  bar over its steps and can be stopped in each (`PT5_SETUP_STEPS=0`: a bar each).
- Setup with a damaged, missing or wrong-sized file stops and lists the files.
  Interactive setup offers Continue setup anyway; `--configure` and
  RecompLauncher's preparation fail, leaving the previous setup selected.
- Play checks once per launcher run. An install from before the check reads
  its files once, behind a progress window that can be cancelled (the game
  then starts, reported as "not fully checked"). Problems show a warning with
  Play anyway or Quit; Quit exits with code 3, which RecompLauncher's
  `exit_codes` turns into a message. Without UI (`PT5_SETUP_UI=0`) play
  continues. The list of bad files is written to `logs/disc-check.txt`.
- **Verify game files.cmd** (`--verify-disc`) reads every file again and
  reports the result; exit code 3 when there are problems.
- The result reaches the engine as `GT5P_DISC_CHECK` and appears in problem
  reports (`system.txt` and the issue text, with the game version and active
  mods) and in the F8 debug export.
- `PT5_DISC_CHECK=0` turns the check off. `PT5_DISC_MANIFEST=<file>` replaces
  the reference list (`<bytes> <sha256> <path>` per line; tests only).

| Storage location | Contents |
| --- | --- |
| `setup.ini` | Remembered disc location and target |
| `disc-check.ini` | Stored game copy check results per disc file |
| `input/EMAIN.ELF` | Verified imported update executable |
| `gamedata/` | Installed data, saves and guest writable files |
| `backups/saves/` | Automatic career save backups per game version |
| `gt5p_settings.toml` | F1 settings |
| `shadercache/` | Locally generated shaders and pipelines |
| `logs/` | Play, setup and decryption diagnostics |

The locator is `%LOCALAPPDATA%\ProjectTourline5\storage.ini`. No administrator
rights are needed. As in Prologue, the current runtime requires reasonably
short paths representable in the Windows system language. Unsupported paths
are rejected before launch.

Developer files in the checkout remain in place; direct `build/gt5.exe`
launches still support that layout. To transfer a developer profile, close
the game and copy its settings, shadercache and `gamedata/dev_hdd0/home/` to
the corresponding storage locations before playing. Keep the source backup.

## Automation and packages

`--check` validates setup and engine without dialogs or guest execution.
`--setup`, `--choose-storage` and `--open-data` match the shortcuts.
`--set-storage "EMPTY FOLDER"` performs a noninteractive relocation. Scripted
setup, with no game launch:

```powershell
build\tourline5.exe --configure --game "D:\GT5"
build\tourline5.exe --configure --game "D:\GT5\PS3_GAME" --game-data "D:\RPCS3" --elf "D:\GT5-update\EBOOT.elf"
```

The first form uses setup's own RPCS3. Switches for it:
`PT5_RPCS3_DOWNLOAD=0` (no download: an rpcs3.exe or existing installation
is required, as before), `PT5_RPCS3_ARCHIVE=<file>` (a local copy of the
pinned archive, for offline setup; still hash-checked), `PT5_KEEP_RPCS3=1`
(keep `<storage>\tools` after setup), `PT5_RPCS3_AUTOCLICK=0` (the player
clicks Install), `PT5_RPCS3_NO_TAR=1` (always use `7zr.exe`). To move to a
newer RPCS3, update the pinned URL, SHA-256 and size and rebuild.

`PT5_LAUNCHER_HOME` overrides the locator home. `PT5_USER_DIR` selects a profile
without changing the locator; remembered storage changes are then refused.
`PT5_STORAGE_PICKER=0` suppresses the first storage dialog. `PT5_SETUP_UI=0`
disables interactive setup for automation. The launcher owns storage locks
through play and F1 restarts. Direct engine launches retain their original
restart behavior unless `GT5P_LAUNCHER_RESTART=1` is explicitly set.

The build produces the launcher, engine, assets, shortcuts and matching
`pt5-release.ini`. Players need no Python/compiler. The existing release
packager accepts an unpacked destination as well as `--output FILE.zip`:

```powershell
.venv\Scripts\python scripts/release/package_player.py --build-dir build --elf input/EMAIN.ELF --runtime ..\ps3recomp-tourline5 --vc-runtime-dir "PATH\TO\Microsoft.VC143.CRT" --stage-dir build/player
```

Destinations must be new/empty. The strict allowlist includes the launcher,
engine, runtime dependencies/notices, glyph art and shortcuts; it excludes
game files, settings, caches, saves and logs.

The player folder also includes `recomplauncher.json`, which starts the native
launcher and exposes GT5 settings and storage/log folders in RecompLauncher.
See [RecompLauncher integration](recomplauncher.md), including the one-time
launch needed to establish the link for an existing relocated profile.

`scripts/test/player_setup.py` exercises the production launcher with synthetic
file identities and a fixture engine: import, metadata checks, source retention,
copy/commit failures, migration, settings, restart/locks, disconnected storage,
junction refusal and tampering. Production launchers were also checked against
real GT5 files read-only. No game instance was started for this validation.
