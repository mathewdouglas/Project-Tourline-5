# Project Tourline 5 — v0.7.0 Release Notes (2026-12-20)

Upscaling and anti-aliasing for all DirectX 12 GPUs (**AMD FSR 3.1** and **SMAA**), lower CPU usage at the 30 FPS cap, disc-pass and race-profile fixes for ultrawide, Frame Generation and track shadows, opt-in DualSense responsive racing triggers and DXGI video memory budgeting, and improved 2.11 exception logging — for both **01.04** (`gt5.exe`) and **2.11** (`gt5_211.exe`).

## Highlights

- **AMD FSR 3.1 upscaling & Native AA (`F1 > VIDEO > Upscaler`, default Automatic):** automatically selects NVIDIA DLSS on RTX GPUs and AMD FSR 3.1 on all other DirectX 12 GPUs (or when DLSS is unavailable), and can be overridden in F1 (`auto` / `dlss` / `fsr`, restart). Uses the same motion vectors, depth, jitter and texture LOD bias as DLSS, so switching adds no new shader variants. Frame Generation remains DLSS-only.
- **SMAA anti-aliasing (`F1 > VIDEO > Upscaling / AA > SMAA`, live):** lightweight post-process anti-aliasing (`iryoku/smaa`, MIT) on the 3D scene before the HUD, for any GPU without temporal upscaling. Single-sampled scene with no extra shader variants (`RSX_AA=smaa`, `RSX_SMAA_PRESET=low|medium|high|ultra`).
- **Lower CPU use at the 30 FPS cap (`SPU_DEC_WAIT_US=300` default, `=0` off):** SPU lanes waiting on the RSX output ring now sleep briefly instead of burning cores in the decrementer delay loop. On 01.04 Monza at the 30 FPS cap (2–22 s after RaceStart, 3 alternating runs/side): process CPU fell from **5.05 to 4.16 cores** (-0.89 cores), the four busiest lanes dropped from **39.5% to 19.7%**, and p99 improved from **42.7 to 37.4 ms** with matching 30.0 FPS and race clock. Neutral at 60 FPS and on 02.11.
- **Disc shader pass & race-profile fixes:** expanded the per-draw shadow-unit table from 16,384 to 65,536 entries and named track shadow unit 13 during the disc pass (`GT5P_DISC_TRACK_SHADOW=0` off); completed 0.6.3/0.6.4 installs top up only the tail. Saved race profiles now adapt to sample count, ultrawide, motion vectors and colour format.
- **Opt-in DualSense racing triggers & DXGI VRAM budget:** adaptive trigger resistance driven by pedal travel and game vibration; DXGI video memory budget trimming (`F1 > VIDEO > Video memory budget`, `RSX_VRAM_BUDGET=1`).
- **Opt-in per-race pipeline prediction (`GT5P_RACE_PIPELINES=1`, default off):** reads SHDS pairs from opened race `MDL3`/`PACB` files and builds likely D3D12 pipelines in the background. Left off by default because building 6–8 states per pair overran `RaceStart` and cost 3.9–8.0 FPS on NVIDIA; kept opt-in for AMD testing and future pruning.
- **Better 2.11 exception logs (#122):** every C++ throw and rethrow now logs the target handler, return-address chain and `what()` message (`GT5P_GUEST_EH_LOG=0` old).

## Known limits

- AMD FSR 3.1 was verified on an NVIDIA RTX 4060 (with DLSS disabled/hidden); non-NVIDIA adapters and GTX cards have not been tested locally yet.
- Frame Generation remains DLSS-only (FSR Frame Generation is deferred).
- With Frame Generation on, ~200 race pipelines still take over 5 ms to build on first visit.
- Per-race pipeline prediction (`GT5P_RACE_PIPELINES=1`) is opt-in and off by default.

---

## Verification Summary

- **Build:** clean lift and profile-guided builds of both engines (`01.04` and `2.11`) using the 0.6.3 training profiles (`16` modified host/renderer functions stale, `0` lifted PPU/SPU functions stale).
- **Release Gate (`f4141c7`, shipping defaults, Gates 1–4 PASS):**
  - **Gate 1 (60-frame offline replay digest):** `0x97FC2E5D8F8F2BC4`, **PASS**
  - **Gate 2 (600-frame per-frame backbuffer hash):** `600/600` exact (`sha256 = 630752f8fe4d7e1a...`), **PASS**
  - **Gate 3 (B0 MFC golden test, 8,000 mid-race ops):** `mismatches=0`, **PASS**
  - **Gate 4 (live perf, `n=3`):** `monza_104` `59.71 FPS` (`+21.14%` vs `49.30` ref, `QPC>25 = 3.7`), `solo_tt_104` `59.95 FPS` (`+0.12%`, `QPC>25 = 0.3`), `monza_211` `58.69 FPS` (`+22.29%` vs `47.99` ref, `QPC>25 = 11.3`), `0` dropped, `0` disjoint, **PASS**
- **SPU lane decrementer wait (`SPU_DEC_WAIT_US=300`):** 01.04 Monza 30 FPS cap (2–22 s, `n=3` alternating): process CPU `5.05 -> 4.16` cores (`-0.89`), top-4 `spurs-lane` `39.5% -> 19.7%`, p99 `42.7 -> 37.4 ms`, matching `30.0 FPS` and race clock (`0:14.766` vs `0:14.783`); neutral at 60 FPS and on 02.11.
- **Unified Player ZIP:** `project-tourline-5-v0.7.0-windows-x64.zip` (`142` files, `231,454,313` bytes, no game data, built from tag `v0.7.0` / `0204a55`, SHA-256 `e850d849c38adb4e6f50841b67459b59784c6bb9998f9d5eda80b87db89881bc`).
- **Windows Defender:** `0` threats in the extracted contents.
- **VirusTotal (`scripts/release/vt.py scan`):** ZIP `1/64`, `gt5.exe` `1/67`, `gt5_211.exe` `1/54` (`Webroot=W32.Malware.gen`, the same single-engine heuristic as 0.4.2–0.6.4). `tourline5.exe`, `pt5_upscale_fsr.dll`, `amd_fidelityfx_dx12.dll`, `pt5_upscale_dlss.dll`, and all other DLLs were `0` detections.

## Requirements and getting started

Download `project-tourline-5-v0.7.0-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) and [CHANGELOG.md](../CHANGELOG.md).
