# Project Tourline 5 — v0.5.0 Release Notes (2026-12-11)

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

- **Build:** clean lift and fresh profile-guided builds of both engines from `127153a` (01.04 trained on High Speed Ring, Rome and Monza; 2.11 also on the car list).
- **PGO fit (Gate 0):** `0` stale/hash-mismatch functions on both `BCUS98114-v104` (`1,185` unexercised) and `BCUS98114-v211` (`640` unexercised).
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.4.2) — **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches — **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `52.12` | `49.30` | `+5.73%` | `15.05 / 28.57` | `1.34` | `48.28` | `4.29` | `42.3` | **PASS** |
| `solo_tt_104` | `59.94` | `59.88` | `+0.11%` | `4.58 / 10.37` | `0.00` | `7.89` | `5.52` | `0.0` | **PASS** |
| `monza_211` | `45.64` | `47.99` | `-4.88%` | `13.70 / 25.26` | `5.26` | `40.92` | `5.00` | `85.7` | **WAIVED** |

- **`monza_211` waiver (accepted by Mathew): cold shader cache, as in 0.4.2.** The gate's stored 2.11 cache was warmed by 0.4.1, before 0.4.2's colour clamp changed those shaders, so they compile during the runs: `42.57, 45.48, 48.87` FPS, rising run by run. On the warmed cache, alternating 0.5.0/0.4.2 `n=3`: **`51.67` vs `51.74 FPS`** (0.5.0 `49.45, 53.31, 52.25`; 0.4.2 `51.42, 52.04, 51.77`).
- **Unified Player ZIP:** `project-tourline-5-v0.5.0-windows-x64.zip` (`134` files, no game data, SHA-256 `ff41a26bde84903e016fda995fc8c69d8c4d258d2e153db4388c2178c0216a7a`).
- **Windows Defender:** no threats in the unpacked ZIP.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP 1/61, `gt5.exe` 1/67 and `gt5_211.exe` 1/67 (Webroot `W32.Malware.gen`); `tourline5.exe` 1/69 (APEX `Malicious`); every other file 0. The same single-engine heuristics as 0.4.2.
