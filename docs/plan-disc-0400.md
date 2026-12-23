# Plan: the 04.00 disc (US XL Edition), set up as 02.11

Status: built on `feature/0.8.3` (2026-12-24, `launcher/disc_0400.h`); no 04.00 disc has been examined.
Decided by the user: the player provides the update packages, setup downloads none (step 4 below is dropped).
Goal (user): a player picks their extracted 04.00 disc and setup brings it to 02.11.

## What is known

| Fact | Source |
| --- | --- |
| US "Gran Turismo 5: XL Edition", disc version 04.00, serial BCUS-98394, January 2012 | Redump's list and GameTDB, through a search |
| Its internal title ID is **BCUS98114** | SerialStation, through a search; not confirmed on a disc |
| Sony has no update list for BCUS98394 (404); BCUS98114's covers 01.05 to 02.17 | Sony's server, read 2026-12-23 |
| The bundled update is 02.00, 02.01 or 02.02 | Player posts disagree |
| Our 02.00 disc is **not** the XL Edition: it asks for firmware 3.56 and carries 01.04 | Its PARAM.SFO files |

Launcher text (`game_folder()`), the 0.7.1 notes and an answer on issue #126 call 02.00 the
XL Edition. That is wrong and would confuse an owner of the real one.

## Updates only add to each other (measured on our packages)

02.11 is 21,664 files. Every package from 01.05 to 02.11 still owns some of them, except 01.12;
02.00 replaces only 389 earlier files. So no late package can stand in for the chain.
133 files (29.6 MB) come only from the 01.04 package on the 02.00 disc. An XL disc must supply
these itself, in its bundled package or in its own `GT.VOL`.

| If the disc carries | Packages left to 02.11 | Download |
| --- | --- | --- |
| 02.00 | 11 | 1.66 GB |
| 02.01 | 10 | 1.55 GB |
| 02.02 | 9 | 1.29 GB |
| (02.00 disc, 01.04) | 21 | 4.44 GB |

The first three rows assume that the bundled package holds everything up to its version.

## Work

The engine should need no change: 02.11's executable and data come from the updates, and the
volume code (`volmap`, shader build) reads any `GT.VOL`. This is to be tested, not assumed.

1. **Disc table in the launcher.** Version, `GT.VOL` and movie hashes, bundled package pin and
   its version, in place of the single 02.00 set: `game_folder()`, `disc_check.h`,
   `join_split_volume()`, `disc_update()`, `config/gt5-disc.json`, `config/pt5-player.json`.
2. **02.11 only.** A 04.00 disc selects 02.11 by itself in native and Easy Setup. It holds no
   01.04, so F1 must not offer that version.
3. **Start the chain at the bundled version** in `install_updates()`. The file count and size
   pins per step assume a 01.04 base; 04.00 needs its own.
4. **Fetch the updates.** The launcher downloads Sony's own packages from Sony's server
   (still up: 02.00 and 02.11 answered 200 with the pinned sizes), resumable, each checked
   against the SHA-1 pins in `config/gt5-updates.json`. A folder of packages stays possible.
   This also gives 02.00 discs a one-click 02.11. Today setup promises that no game files are
   downloaded, so this is the user's decision.
5. Correct the XL wording. Switches for the old behaviour; tests in `player_setup.py`.

## Needed from a real 04.00 disc

- `PS3_GAME/PARAM.SFO` and `INSDIR/PARAM.SFO`; the file list with sizes.
- `INSDIR/DATA000.PKG`: size, SHA-256, and its file list (`pkg_extract.py --list`).
- SHA-256 of `GT.VOL` and the movies (`scripts/disc_manifest.py`).

Then one full setup and first start, menus, a race, the shader build and Master Mod.

**What could make it bigger:** the 133 files are in neither place; a different title ID; or
`GT.VOL` laid out so that the first-start install or the shader build trips over it. Consoles
updated these discs from the same Sony list, which speaks against all three.
