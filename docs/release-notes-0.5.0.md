# Project Tourline 5 — v0.5.0 Release Notes (draft, 2026-12-11)

## Highlights

- **2.11 is no longer experimental.** It is now judged on par with 01.04. 01.04 stays the default engine.
- **Easier 2.11 update import:**
  - Setup recognises the 21 update packages by their contents, so renamed downloads and packages in subfolders (up to three levels down) work.
  - A missing package is named by version, and a cut-short download is called out.
  - The same input also takes an installed or unpacked 2.11 game folder, such as RPCS3's `dev_hdd0\game\BCUS98114`.
  - An imported installation without a decrypted executable is decrypted by setup's own temporary RPCS3.
  - Rollbacks: `PT5_UPDATE_SCAN=0`, `PT5_UPDATES_INSTALLED=0`, `PT5_IMPORT_MANAGED_DECRYPT=0`.
- **Disc dumps split for FAT32:** a dump whose `GT.VOL` was split into `GT.VOL.66600`, `.66601`, ... is joined once into the storage folder and checked as usual (`PT5_SPLIT_VOL=0` rollback).
- **RPCS3 download fallback:** if the pinned RPCS3 or 7-Zip download fails, setup lists each address it tried and why. It then tells you to download the official file in a browser, and uses a saved copy whose SHA-256 matches.
- **Better problem reports:**
  - Setup and update logs are included.
  - Setup errors can be reported the same way as crashes.
  - Crashes name the DLL the fault is in.
  - Reports include Windows' own crash and hang records and any Defender detections or blocks that name the game.
  - A small local crash dump is written to `logs\crashdumps`. Reports name it but never include it (`GT5P_MINIDUMP=0` off).
- **Less memory on 8-16 GB PCs:** below 24 GB, the renderer holds only the menu or the race set of prepared pipelines at a time. This saves about 300-400 MB with unchanged frame times; race loading takes about 1.2 s longer (`RSX_PSO_SCOPE_SWAP=0` rollback).
- **Garbled My Home icons after Photo Travel (#110, 2.11):** fixed (`RSX_RT_EVICT_WW=0` rollback).

## Stability

- A 2-hour soak of High Speed Ring on 01.04 (a 0.5.0 test engine), at 1x speed with the throttle held:
  - 59.93 FPS, race clock 0.999 of real time, p99 frame time 18.95 ms.
  - Longest gap 821 ms, 2 minutes in. No crash or stall.
  - The first and last five minutes measured the same.
- The game then ran on, idle, to 6 h 41 min with the same figures.
- The Monza soaks (01.04 and 2.11) were not run for this release.

## Not in this release

- **Input delay (#72):** moved to a later release.

---

## Verification Summary

To be filled in from the release build and gate.
