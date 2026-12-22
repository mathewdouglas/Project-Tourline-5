# Project Tourline 5 — v0.8.0 Release Notes (2026-12-22)

Major rendering, input, and performance update for both **01.04** (`gt5.exe`) and **2.11** (`gt5_211.exe`): introduces experimental **Hardware DXR 1.1 Ray Tracing** (`RT Shadows`, `RT Standard`, `RT Full` + screen-space modes and live quality scaling), **live resolution switching** without restart, **4× upscaled rain spray & tire smoke** with fixed rain white dotted lines, **native mouse pointer polish** (wheel-only list scrolling, working Tires popups & Downforce sliders, seamless D-pad hand-back, Top Menu screensaver wake), **F8 anytime debug export** with toast, **SPU W6 coherency & MFC transfer optimizations**, and a new `02.11` guest C++ EH catch site.

## Highlights

- **Experimental Hardware DXR 1.1 Ray Tracing (`F1 > VIDEO > Ray tracing (Experimental)`, `F4` live toggle):**
  - Choose from `Off`, `Contact AO`, `AO + Reflections` (screen-space), **`RT Shadows`** (DXR soft sun shadows + contact AO replacing GT5's cascaded shadow maps), **`RT Standard`** (+ 1-bounce RTGI, dual-lobe metallic car-paint clearcoat/chrome/glass reflections, smooth interpolated per-vertex BLAS normals, SVGF variance-guided 3-pass À-Trous denoiser), and **`RT Full`** (+ 2-bounce RTGI, ReSTIR emissive light sampling, off-screen streetlamps/tunnel lights, showroom softbox reflections, and 1/4-res DXR volumetric god-rays & headlight beams).
  - Live **Ray tracing quality** selector (`Performance 0.5x`, `Balanced 0.75x`, `Ultra 1.0x`) and RecompLauncher parity.
  - Optimized with cached static track BLAS, 4096-slot decoded-mesh cache, `groupshared` sky probe, distance-adaptive ray budgets, C1-smooth `45–75 m` primary-hit fade, and NaN-safe guards.
- **Live resolution switching (`F1 > VIDEO > Resolution`, rollback `RSX_LIVE_RES=0`):** switch between `720p`, `1080p`, `1440p`, and `4K` live in-game without restarting, including automatic DLSS/FSR/FG re-init, window resizing, and native-resolution F1 overlay repaint.
- **Rain spray & tire smoke overhaul (`RSX_OFFRT_REMAP=1`, `RSX_PARTICLE_SCALE=4`):**
  - Fixed the white dotted lines and horizontal dashes in rain by applying `TEXTURE_CONTROL1` component remapping to RGBA8-class offscreen-RT SRVs (restoring proper 24-bit packed depth unpacking for GT5's soft-particle rain spray).
  - Upscaled GT5's `256×144` soft-particle rain spray & tire smoke buffer (and its packed-depth target) **4× to `1024×576`** (16× more pixels), eliminating the blocky pixelated car border in rain and smoke (`RSX_PARTICLE_SCALE=1` restores original PS3 `256×144`).
- **Native mouse pointer polish (`src/gt5p_mouse.cpp`):**
  - Garage and Car lists now scroll **strictly with the mouse wheel** (no more runaway scrolling from small cursor movements), while left-clicking any visible item selects it directly (`GT5P_MOUSE_HOVER_SCROLL=1` rollback).
  - Fixed Pre-Race dropdowns (Tires), Tuning sliders (Downforce, suspension, gears), and switching from mouse back to D-pad without exiting the menu (`GT5P_MOUSE_IDLE_FOLLOW=0` rollback).
  - Moving or clicking the mouse now wakes the Top Menu when its idle screensaver has hidden the icons (`GT5P_MOUSE_WAKE=0` rollback).
- **F8 anytime debug export & toast:** press `F8` anytime (no `F3` required) to save a debug ZIP with a top-right `"Debug report saved"` confirmation badge and full RT settings in `report.txt`.
- **SPU W6 optimizations & `02.11` EH fix:** span-scoped locklines (`SPU_COH_SPAN_STRIPE=0` rollback) and AVX2/cached-guard MFC blocking transfer fast path (`SPU_MFC_FAST_OPT=0` rollback) reduce crowded Monza frame-time spikes; added `02.11` guest C++ EH catch site `0x00585F2C` (`func_00585F3C`, pad `0x00585F64`).

## Verification Summary

- **Build:** *(pending `v0.8.0` tag & `clean_build.py`)*
- **Unified Player ZIP:** *(pending)*
- **Windows Defender:** *(pending)*
- **VirusTotal (`scripts/release/vt.py scan`):** *(pending)*

## Requirements and getting started

Download `project-tourline-5-v0.8.0-windows-x64.zip` from [Releases](https://github.com/mathewdouglas/Project-Tourline-5/releases), extract it, run **tourline5.exe** and follow setup. Existing installs keep their storage, saves and settings. See the [README](../README.md) and [CHANGELOG.md](../CHANGELOG.md).
