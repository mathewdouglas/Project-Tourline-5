# Project Tourline 5 â v0.5.1 Release Notes (2026-12-12)

A bug-fix release on 0.5.0: two runtime fixes, nothing else changed.

## Fixed

- **Opening movie freezing (#102):** the opening movie could stop after a few seconds while the game kept running, on both engines, most often on PCs with 5 to 8 CPUs. It was a deadlock in the runtime's SPU task handling. On the CPU layouts that froze 23 of 30 times before, the movie played through in 10 of 10 runs (`SPURS_TASK_START_FIX=0` rollback).
- **Blank names in race standings:** most rows of the race standings board had no driver name, the player's included (a 0.5.0 regression from the #110 fix). The renderer now keeps each name's image when it frees it (`RSX_RT_EVICT_WW_DRAW=0` rollback).

---

## Verification Summary

- **Build:** clean lift and fresh profile-guided builds of both engines from `59fd5c6` (01.04 trained on High Speed Ring, Rome and Monza; 2.11 also on the car list).
- **PGO fit (Gate 0):** `0` stale/hash-mismatch functions on both `BCUS98114-v104` (`1,185` unexercised) and `BCUS98114-v211` (`640` unexercised).
- **Release Gate (Gates 1-3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` - **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.5.0) - **PASS**
  - **Gate 3 (B0 golden test, shipping defaults):** `8,000` mid-race W6+W4 ops, `0` mismatches - **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `51.00` | `49.30` | `+3.46%` | `15.76 / 34.07` | `1.15` | `49.71` | `4.46` | `56.0` | **PASS** |
| `solo_tt_104` | `59.94` | `59.88` | `+0.11%` | `4.55 / 6.76` | `0.00` | `6.46` | `5.54` | `0.0` | **PASS** |
| `monza_211` | `44.90` | `47.99` | `-6.44%` | `14.39 / 27.55` | `5.13` | `39.70` | `5.08` | `91.7` | **WAIVED** |

- **`monza_211` waiver (accepted by the maintainer): cold shader cache, as in 0.4.2 and 0.5.0.** Runs `42.12, 44.32, 48.26` FPS, rising run by run. On the warmed cache, alternating 0.5.1/0.5.0 `n=3`: **`49.90` vs `51.13 FPS`** (`-2.4%`, inside the gate's `-3%` limit; 0.5.1 `49.82, 51.05, 48.83`; 0.5.0 `51.12, 50.89, 51.40`). Cause of the gap not established (2.11 opponents are random each boot).
- **#102 on the release engine (2.11):** opening movie with priorities mapped, `GT5P_CPU_MASK` 555, 155, 55F, 7F, 3F, 2 runs each: `10/10` played (`3,567-3,598` pictures, longest gap `224 ms`). 0.5.0 froze on these layouts in 23 of 30 runs.
- **#110 route (2.11, release engine):** Photo Travel's preview is still not written back (`guest rewrote all 354 pages`); the My Home icons are correct.
- **Unified Player ZIP:** `project-tourline-5-v0.5.1-windows-x64.zip` (`134` files, no game data, SHA-256 `2922d7a3942abae515a96de49e583060c5aa149b13bf6182674f561fa3d36242`).
- **Windows Defender:** no threats in the ZIP or its contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP 1/60 and `gt5.exe` 1/67 (Webroot `W32.Malware.gen`); `tourline5.exe` 1/69 (APEX `Malicious`); `gt5_211.exe` 1/66 (Webroot `W32.Malware.gen`); every other file 0. The same single-engine heuristics as 0.5.0.
