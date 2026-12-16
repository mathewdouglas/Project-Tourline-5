# Project Tourline 5 — v0.6.2 Release Notes (2026-12-16)

Input and fixes update for both **01.04** and **2.11**: the **mouse works in menus** (Master Mod included), **gears can be bound to any device** (#82), the 2.11 **"exited with code 1"** crash is fixed (#119), the **opening movie no longer gets stuck** after skipping it, and the FPS indicator is restyled.

## Highlights

- **Mouse in menus (`01.04` and `2.11`, Master Mod included; `F1 > CONTROLLERS > Mouse pointer in menus`, default on):** GT5's menu arrow follows the PC mouse and the focus moves to the item under it. Left click is Cross, right click is Circle. Any controller or keyboard button hands the arrow back to the focused item. `GT5P_MOUSE_POINTER=0` turns it off.
- **Gears on any device (#82):** `F1 > WHEEL MAP` binds Gear 1-6 and Reverse to a button of the wheel, a separate shifter, a button box or a USB adapter. A shifter adapter that Windows lists as a gamepad can be named in `[wheel] aux_devices` (`PS3_WHEEL_AUX`).
- **2.11 "exited with code 1" fixed (#119):** when the game threw a C++ exception from a function it called through a pointer, the port's exception search stopped early and the game ended. Lifted indirect calls now set the return address, so the game's own error handling catches it, as on a console.
- **Opening movie stuck after a skip fixed:** about 1 boot in 10 with vsync off, the game stayed on the opening movie screen after skipping it. The video decoder waited for room for pictures the game no longer took, so the movie never finished. It now drops the remaining pictures once the movie's end is queued (`VDEC_END_UNBLOCK=0` restores the old behaviour). 40 of 40 test boots were clean after the fix, against about 7 stuck boots in 77 before it.
- **FPS indicator restyled (`F1 > VIDEO > FPS indicator`):** a rounded, slightly see-through black panel with white text, like the PS3's own overlays (`GT5P_FPS_INDICATOR_ALPHA` sets the opacity, default 166). Frame Generation now reads Paused (with the display rate) instead of Off when the renderer pauses it on a display under 117 Hz.
- **Smaller CPU-side changes (on by default):** per-line SPU lock lines, reused DXC compilers, more of the car-geometry pass done natively, and vectorised SPU helpers. Each one is within boot-to-boot noise at Monza. See `CHANGELOG.md` for the switches that turn them off.

## Known limits

- #119 was checked against the game's code and with a test, but not yet on the reporter's exact Master Mod time-trial route.
- #82 (gears on any device) has not been tested on shifter hardware yet.
- The mouse pointer on 2.11 was checked by driving the menus with synthetic input. It has not yet been tried with a real mouse on 2.11.
- `monza_211` (crowded Monza start on 2.11) averaged 52.6 FPS in this gate, below 0.6.1's 55.2. Its three runs were 51.5, 51.4 and 54.9 FPS. Opponents are random each boot on 2.11, so part of this is the field. It passes the gate (reference 48.0) but is noted here.

---

## Verification Summary

- **Build:** clean lift and fresh profile-guided builds of both engines from `c28349a` (01.04 and 2.11).
- **PGO fit (Gate 0):** `0` `hash_mismatch` and `0` `hot_stale` functions on both engines (`1,245` unexercised) — **PASS**.
- **Release Gate (Gates 1–3 bit-exact):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4` — **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`, identical to 0.5.1–0.6.1) — **PASS**
  - **Gate 3 (B0 MFC golden test, shipping defaults):** **PASS**
- **Release Gate (Gate 4, 3-scene live perf suite, shipping defaults, `n=3`, `0` drops, `0` disjoints):**

| Scene | FPS | Ref FPS | Delta | wa mean/p99.9 | ws mean | rw p99.9 | gpu_ms | QPC>25/run | Status |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `monza_104` | `59.68` | `49.30` | `+21.07%` | `6.18 / 21.03` | `1.24` | `46.05` | `3.94` | `5.0` | **PASS** |
| `solo_tt_104` | `59.95` | `59.88` | `+0.13%` | `3.34 / 6.26` | `0.02` | `8.01` | `5.19` | `0.3` | **PASS** |
| `monza_211` | `52.61` | `47.99` | `+9.64%` | `7.26 / 25.85` | `6.60` | `39.40` | `4.85` | `53.0` | **PASS** |

- **Unified Player ZIP:** `project-tourline-5-v0.6.2-windows-x64.zip` (`134` files, `228,985,594` bytes, no game data, SHA-256 `7f1c46db4a0168a5364eb086b4173a6e722dc25a62b352b4c2c7fae5fbd2644b`).
- **Windows Defender:** `0` threats in the ZIP or its extracted contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/60` and `gt5.exe` `1/59` (Webroot `W32.Malware.gen`, the same single-engine heuristic as 0.4.2–0.6.1); all 12 DLLs with results `0`. `tourline5.exe`, `gt5_211.exe` and `pt5_upscale_dlss.dll` were known to VirusTotal with no analysis yet (`0/0`); fresh analyses were requested.

## Requirements

- Windows 10 or 11, 64-bit, with a DirectX 12 GPU.
- **CPU:** 6-core / 12-thread or better for the 60 FPS tier; 4-core CPUs can use the 30 FPS cap (**F1 > SYSTEM > Frame cap**).
- Your own copy of Gran Turismo 5 (BCUS98114), extracted from your disc.
- **Internet connection during first-time setup** (to fetch the pinned official RPCS3 build used only to unpack your disc's update). No game files, firmware, or keys are included, and your disc folder is never modified.

## Getting started

Unchanged from 0.6.1: download `project-tourline-5-v0.6.2-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) for the full steps, including RecompLauncher.
