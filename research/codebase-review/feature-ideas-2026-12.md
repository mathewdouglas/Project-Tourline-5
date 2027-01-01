# Project Tourline 5 — Feature Suggestions & Design Proposals (December 2026)

*Companion document to [codebase-review-2026-12.md](codebase-review-2026-12.md). Every proposal below is grounded in Tourline 5's actual architecture as of v0.8.5 (`BCUS98114-v104` `gt5.exe` and `BCUS98114-v211` `gt5_211.exe`), leverages hooks and subsystems that already exist, respects [ROADMAP.md](../ROADMAP.md)'s 1.0 scope boundaries, and includes a day-1 `01.04` + `02.11` parity plan and rollback switch.*

---

## Executive Summary — Top 12 Highest-Value Features

| Rank | ID | Feature | Scope Tier | Player Impact | Effort | Risk | `01.04` + `02.11` Parity |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | **`FEAT-16`** | **Native Bass-Shaker / Tactile Transducer Output (Zero-Software SimVibe)** | Pre-1.0 / Near | Very High (unique!) | Low (1–2 d) | Very Low | Automatic (host `ds_feel.h` + WASAPI) |
| 2 | **`FEAT-01`** | **Cockpit Seat Adjuster (X/Y/Z + Pitch) + Per-Car Camera Memory** | Pre-1.0 / Near | Very High | Low–Med (2–3 d) | Low | Dual `targets.json` (extends `gt5p_cockpit_fov.cpp`) |
| 3 | **`FEAT-02`** | **Dynamic Look-to-Apex & G-Force Head Physics** | Pre-1.0 / Near | High | Low (1–2 d) | Low | Automatic (extends `gt5p_free_look.cpp` + `PadCar`) |
| 4 | **`FEAT-10`** | **F1 > Visual Patches + Auto Context Profiles (Showroom vs. Race)** | Pre-1.0 / Near | High | Low (1–2 d) | Low | Dual `targets.json` (`PARITY-01`) + host |
| 5 | **`FEAT-04`** | **GT7-Compatible Native UDP Telemetry + Extended Race Fields** | Pre-1.0 / Near | High | Low–Med (2 d) | Low | Dual `targets.json` (`gt5p_cardata.cpp`) |
| 6 | **`FEAT-03`** | **Optional In-Game Sim-Racing Telemetry, Input Bars & Tyre-Slip Overlay** | Pre-1.0 / Near | High | Low–Med (2–3 d) | Very Low | Automatic (extends `gt5p_fpshud.cpp` layered HWND) |
| 7 | **`FEAT-08`** | **Photo Mode / Showroom Multi-Sample Path-Traced Still Accumulation** | Pre-1.0 / Near | Very High (showcase) | Medium (3–5 d) | Low | Automatic (host `rsx_rt_dxr.h`, zero race FPS cost) |
| 8 | **`FEAT-15`** | **Drop-In Custom Soundtrack / BGM Folder (MP3/FLAC/OGG)** | Pre-1.0 / Near | High (nostalgia!) | Medium (3–4 d) | Low | Automatic (host `cellSysutil` / `cellAudio` + FFmpeg) |
| 9 | **`FEAT-17`** | **Launcher One-Click Profile Switcher (`01.04` / `02.11` / Mod Packs) with Isolated Saves** | Pre-1.0 / Near | High | Low–Med (2–3 d) | Low | Automatic (`launcher/` + `save_backups.h`) |
| 10 | **`FEAT-20`** | **Built-In "Auto-Tune My PC" 30-Second Benchmark & Hardware Advisor** | Pre-1.0 / Near | High (onboarding) | Low–Med (2 d) | Very Low | Automatic (`GT5P_AI_DRIVER=2` + `gt5p_fpshud.cpp`) |
| 11 | **`FEAT-06`** | **Native HDR10 / scRGB Output Pipeline** | Post-1.0 | Very High | High (1–2 wk) | Medium | Automatic (host D3D12 swapchain + scene float RT) |
| 12 | **`FEAT-09`** | **NVIDIA DLSS Ray Reconstruction & Intel XeSS 2** | Post-1.0 | High | Medium–High (1 wk) | Medium | Automatic (`pt5_upscale_*.cpp` + `plan-photoreal-rt.md` Stage 2) |

---

## 1. Driving, Camera & Sim-Racing Immersion

### `FEAT-01` — Cockpit Seat Adjuster (Height, Depth, Lateral, Pitch) + Per-Car Memory
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Tourline 5 already ships live Cockpit FOV (`src/gt5p_cockpit_fov.cpp`), which makes a massive difference on ultrawide and triple-screen setups. However, widening FOV without moving the virtual seat forward/up often puts the camera inside the headrest or behind the A-pillar/steering-wheel rim. Every modern PC sim (AC, ACC, AMS2, iRacing) lets players nudge their seat with arrow keys and remembers the offset per car.
- **How it hooks into existing Tourline 5 code:**
  - `src/gt5p_cockpit_fov.cpp` and `src/gt5p_free_look.cpp` already intercept the cockpit camera projection and view transform cleanly on both `01.04` and `02.11` (verified at parity in Section 12 of the codebase review).
  - Adding a local-space translation `(dx, dy, dz)` and pitch offset `(dpitch)` right where `gt5p_free_look.cpp` already rotates the cockpit camera matrix requires no new render passes and zero GPU overhead.
  - Per-car persistence: key an INI/TOML section `[seat.<car_code>]` in `gt5p_settings.toml` (or `gt5p_seats.toml`) by the active player car identifier already readable from the car struct (`gt5p_cardata.cpp`), with a global fallback offset for unknown cars.
  - Hotkeys while in cockpit view (optional, opt-in): e.g., `Ctrl + Arrow Keys / PgUp / PgDn` with a subtle toast (`gt5p_debug_toast`) showing `Seat: +3 cm fwd, +2 cm up`, plus sliders in `F1 > DISPLAY` / `CAMERA`.
- **`01.04` + `02.11` Parity Plan:** Piggyback directly on `gt5p_free_look.cpp`'s existing dual-target camera hook (`config/targets.json`). If a car-ID field offset differs between `01.04` and `02.11`, store both in `config/targets.json` and validate via an offline fixture test.
- **Rollback switch:** `GT5P_SEAT_ADJUST=0` (default `1`, 0 offsets = bit-exact no-op).
- **Effort / Risk:** Low–Medium (2–3 days) / Low.

### `FEAT-02` — Dynamic Look-to-Apex & G-Force Head Physics
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** On a single 16:9 monitor, tight hairpins (Eiger, Monaco, Nürburgring) hide the apex behind the A-pillar. A subtle, damped look-to-apex (yawing 6°–15° into the corner proportional to steering angle + lateral acceleration) plus optional braking pitch / kerb vertical micro-shake transforms cockpit driving feel.
- **How it hooks into existing Tourline 5 code:**
  - `src/gt5p_cardata.cpp` already reads live speed, velocity vector, 4-wheel spring velocity, and wheel speeds every frame into `PadCar` (for DualSense haptics and UDP telemetry).
  - `src/gt5p_free_look.cpp` already applies live yaw/pitch to the cockpit camera! Adding a critically-damped spring filter driven by `PadCar` lateral acceleration + steering input (blended cleanly with manual right-stick free-look, which always takes priority) is ~120 lines of pure host C++.
- **`01.04` + `02.11` Parity Plan:** Automatic — both `gt5p_cardata.cpp` and `gt5p_free_look.cpp` already support `01.04` and `02.11`.
- **Rollback switch:** `GT5P_LOOK_TO_APEX=0` (default `0`, opt-in in `F1 > DISPLAY`: Off / Subtle / Strong).
- **Effort / Risk:** Low (1–2 days) / Low.

### `FEAT-03` — Optional In-Game Sim-Racing Telemetry, Input Bars & Tyre-Slip Overlay
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** GT5's stock HUD hides precise pedal linearity, clutch travel, exact steering angle, tyre slip ratio, and per-wheel load. Competitive drivers, wheel users tuning pedal deadzones (`FEAT-11`), and streamers love a crisp minimal input/telemetry widget.
- **How it hooks into existing Tourline 5 code:**
  - `src/gt5p_fpshud.cpp` **already implements a zero-overhead, click-through, per-pixel-alpha Win32 layered window (`WS_EX_LAYERED | WS_EX_TRANSPARENT`)** rendered off-thread onto a DIB section — it touches **zero** D3D12 command lists, never conflicts with DLSS/FSR/FG/RT, and never breaks screenshots when toggled off!
  - Extending that exact layered-window infrastructure (at 30 Hz when enabled, reading an atomic snapshot of `PadCar` + raw pad/wheel inputs) can render modular widgets selectable in `F1 > OVERLAY`:
    1. **Pedal & Steering Trace** (real-time scrolling throttle/brake/clutch sparkline + steering wheel indicator — ideal for coaching & streams).
    2. **4-Corner Tyre Slip & Load Radar** (shows real-time understeer/oversteer, lockup, and kerb load straight from `ds_feel.h`'s already-computed per-wheel slip math!).
    3. **Compact Shift-Light Bar & Digital Speed/Gear** (for players who turn off GT5's cluttered stock HUD or use Hood/Bumper cam).
- **`01.04` + `02.11` Parity Plan:** 100% host-side reading `PadCar` and `cellPad`/`wheel_host` — automatic parity on both versions.
- **Rollback switch:** `GT5P_TELEM_HUD=0` (default `0`, opt-in in `F1 > DISPLAY`).
- **Effort / Risk:** Low–Medium (2–3 days) / Very Low.

### `FEAT-04` — GT7-Compatible Native UDP Telemetry + Extended Race Fields & Lap Recorder
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Tourline 5 already sends DiRT Rally (`extradata 3`, port `20777`) and OutGauge (port `4444`) UDP packets (`docs/dualsense.md`), which is awesome — **but** the Gran Turismo community has built an enormous ecosystem of dashboards, mobile apps (EzioDash, GT7 Dashboard, Sim Dashboard), CrewChief spotter plugins, and telemetry analyzers (Track Titan / MoTeC exporters) specifically for **Gran Turismo 7's native Salsa20-encrypted UDP format** (ports `33739`/`33740`). Also, `docs/dualsense.md` notes that laps, race position, and fuel are not yet sent.
- **How it hooks into existing Tourline 5 code:**
  - Add `GT5P_TELEMETRY=gt7` alongside `dirt` and `outgauge` in `src/gt5p_cardata.cpp` (and expose `Telemetry` directly in `F1 > CONTROLLERS` instead of env-only!).
  - Standard Salsa20-20 packet encryption (~60 lines of public-domain C) wraps the standard 296-byte GT7 Simulator Interface packet, populating RPM, gear, speed, boost, throttle, brake, clutch, 4× wheel speeds, 4× suspension height, 3D position/velocity/rotation, redline, shift light, and — once discovered on both `01.04` and `02.11` — lap count, current/best/last lap ms, race position, fuel, and tyre temps.
  - Bonus: optional `GT5P_TELEM_CSV=<dir>` lap-by-lap CSV recorder for post-race braking/line analysis.
- **`01.04` + `02.11` Parity Plan:** Core GT7 packet works immediately on both `01.04` and `02.11` using existing `PadCar` fields; extended race-state fields (lap/fuel/position) are gated via `config/targets.json` entries discovered on both targets before enabling.
- **Rollback switch:** `GT5P_TELEMETRY=off` (default off; `dirt` and `outgauge` preserved unchanged).
- **Effort / Risk:** Low–Medium (2 days for GT7 packet + F1 row; +2 days for extended lap/fuel/position offsets) / Low.

### `FEAT-05` — Enhanced Telemetry-Blended Wheel FFB & Per-Car Soft-Lock ("TrueForce-Style" Mode)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** GT5's native PS3 Logitech G27 FFB protocol (`wheel_g27.c`) is limited to 4 legacy HID effect slots and a relatively low update rate. Modern direct-drive wheels (Moza, Fanatec, Simagic, Logitech G Pro) and belt wheels (T300, CSL DD) feel noticeably duller in GT5 than in modern sims — especially lacking clear front-tyre understeer drop-off, kerb vibration, and gear-shift jolts.
- **How it hooks into existing Tourline 5 code:**
  - `rtclean/libs/input/ds_feel.h` **already computes exact, tuned per-wheel road/kerb, front understeer slip, rear oversteer slip, wheelspin, brake lockup, and gear-shift impulses** from `PadCar`!
  - `rtclean/libs/hardware/wheel_host_win.c` already drives DirectInput FFB at 1000 Hz (`1 ms` polling). Adding an optional **FFB Detail Blend** (`PS3_WHEEL_FFB_CAR=0..100`, default `0`) mixes lightweight torque modulation into the DirectInput constant-force/periodic channel:
    1. **Understeer torque drop-off:** gently reduces self-aligning constant force when front slip (`feel_wheel[0..1].slide`) exceeds peak grip (`> 1.0`), so drivers literally *feel* front scrub in the wheel.
    2. **Kerb / Surface micro-texture:** adds crisp high-frequency periodic rumble from `c->spring[0..1]` and `c->kerb[0..1]`.
    3. **Automatic Steering Soft-Lock:** enforces a clean spring wall at the user's chosen rotation (e.g., 540° for GT3/F1 cars, 900° for road cars) in `wheel_host_win.c`, independent of G HUB!
  - Also close the two open items in `docs/wheels.md`: verify `02.11` wheel attach (`PARITY-10`) and filter Xbox-mode wheels (G920/G923 Xbox) out of XInput when `PS3_WHEEL` claims them.
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`wheel_host_win.c` + `PadCar`), works identically on both `01.04` and `02.11`.
- **Rollback switch:** `PS3_WHEEL_FFB_CAR=0` (default `0`, restores pure untouched GT5 G27 FFB).
- **Effort / Risk:** Medium (3–4 days, requires testing on real FFB hardware) / Low–Medium.

---

## 2. Visuals, Display & Photo Mode

### `FEAT-06` — Native HDR10 / scRGB Output Pipeline
- **Scope:** Post-1.0 *(ROADMAP explicitly keeps HDR out of 1.0; listed here as the single biggest post-1.0 visual upgrade)*
- **Why it matters:** GT5 was famous on PS3 for its **wide-dynamic-range lighting engine** (Polyphony actually used an internal HDR exposure/iris system with 16-bit scene buffers, bloom, and sun glints — which then had to be crushed down to 8-bit SDR for 2010 TVs). On modern OLED and Mini-LED HDR monitors, letting GT5's highlights breathe up to 800–1000 nits (tail lights in night races, sun reflections off car paint, glowing carbon brake rotors, tunnel-exit iris adaptation) looks genuinely next-generation.
- **How it hooks into existing Tourline 5 code:**
  - `IDEA-03` (from Section 14 of the codebase review) already motivates switching the main scene render target from `DXGI_FORMAT_R16G16B16A16_UNORM` to `DXGI_FORMAT_R16G16B16A16_FLOAT` (same 8 bytes/pixel, eliminates FSR's two conversion passes AND removes the `1.0` clamp flagged as Rank #8 in `docs/plan-photoreal-rt.md`!).
  - Once the scene buffer is `FP16`, the swapchain can be created as `DXGI_FORMAT_R16G16B16A16_FLOAT` (`DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709` scRGB) or `DXGI_FORMAT_R10G10B10A2_UNORM` (`HDR10_ST2084`) when Windows reports HDR enabled on the target monitor (`IDXGIOutput6::GetDesc1`).
  - `RSX_OUTPUT_PASS` (the existing final full-screen output shader) applies an inverse-tonemap / highlight-expansion curve to the 3D scene while keeping the 2D HUD / menus at comfortable user-configurable paper white (e.g., 200 nits) — preventing blinding white GT5 menus!
  - Works seamlessly with DXR ray tracing (`rsx_rt_dxr.h`): unclamped HDR sky/sun/lamp radiance makes traced car reflections and bloom dramatically richer.
- **`01.04` + `02.11` Parity Plan:** 100% host D3D12 renderer (`rsx_d3d12_backend.c`), automatic parity on both versions.
- **Rollback switch:** `RSX_HDR=0` (default `0`, opt-in in `F1 > DISPLAY` with Paper White & Peak Brightness sliders).
- **Effort / Risk:** High (1–2 weeks, requires careful calibration with GT5's auto-exposure, bloom, DLSS/FSR, and HUD compositing) / Medium.

### `FEAT-07` — Enhanced Photo Mode & F12 Capture: HUD-Free Toggle, Super-Resolution Shots & Lossless 16-Bit PNG
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** GT5's Photo Travel and Race Photo Mode are beloved by car photography fans, and Tourline 5 already added `F12` PNG screenshots (`src/gt5p_picture.cpp`). Adding three small renderer hooks turns Tourline 5 into the ultimate GT5 car photography studio:
  1. **Clean HUD-Free Capture (`F12` or `Shift+F12`):** captures the 3D scene buffer *right before* GT5 draws 2D HUD/watermarks (the exact hook point already identified for `RSX_RT` and upscaling at `rsx_d3d12_backend.c:26600`!).
  2. **2× Super-Resolution Still Shot (Photo Mode / Paused):** temporarily renders one single frame at 2× native resolution (e.g., 8K downsampled or saved raw as PNG) on demand when `Ctrl+F12` is pressed, then immediately restores normal resolution — zero gameplay FPS impact!
  3. **Smart Filename Metadata:** optional `GT5_<date>_<track_or_mode>.png` naming + optional copy-to-clipboard toast (`Copied to clipboard & saved`).
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`gt5p_picture.cpp` + `rsx_d3d12_backend.c`), automatic parity.
- **Rollback switch:** `GT5P_PICTURE_CLEAN=0` (default `0`, optional F1 toggle: Include HUD / Clean 3D Scene).
- **Effort / Risk:** Low (1–2 days for HUD-free + clipboard; +2 days for 2× still shot) / Low.

### `FEAT-08` — DXR Photo Mode / Showroom Progressive Path-Traced Still Accumulation
- **Scope:** Pre-1.0 / Near-Term (builds on `plan-photoreal-rt.md` Stage 1 & 2)
- **Why it matters:** `docs/plan-photoreal-rt.md` correctly notes that full multi-bounce path tracing is too heavy for 60+ FPS crowded races. **However**, in **Photo Travel, Dealerships, Garage, and Paused Replays**, the camera and cars are **completely static** — and `plan-photoreal-rt.md` already confirmed that `rsx_rt_dxr.h` reuses its static BVH there!
- **How it hooks into existing Tourline 5 code:**
  - When `RSX_RT` is on and the camera view-projection matrix + dynamic BVH hash haven't moved for `>= 4` frames (detected automatically, zero game addresses needed!), switch `rsx_rt_dxr.h` from its real-time 22% exponential history blend to an **exact progressive Monte Carlo accumulator** (`1 / N` sample weight, up to `N = 128` or `256` frames, Halton/Sobol low-discrepancy jitter per frame):
    - Multi-bounce diffuse GI + crisp soft area shadows + true glossy multi-roughness reflections + specular micro-detail converge to noise-free, film-quality photorealism in ~2–3 seconds of standing still!
    - The instant the user moves the camera or unpauses, `N` resets to `0` and real-time RT resumes instantaneously.
    - Pair with `FEAT-07` (`F12` capture) so pressing `F12` saves the fully converged accumulated frame!
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`rsx_rt_dxr.h`), works identically in both `01.04` and `02.11` showrooms, garages, and Photo Mode.
- **Rollback switch:** `RSX_RT_ACCUM=0` (default `0`, opt-in in `F1 > RAY TRACING`: *Photo/Showroom Accumulation*).
- **Effort / Risk:** Medium (3–5 days, especially impactful once `plan-photoreal-rt.md` Stage 1 fixes and Stage 2 shader-split outputs land) / Low.

### `FEAT-09` — NVIDIA DLSS Ray Reconstruction (RR) & Intel XeSS 2 Support
- **Scope:** Post-1.0 *(depends on `plan-photoreal-rt.md` Stage 2 G-buffer outputs)*
- **Why it matters:**
  - **DLSS Ray Reconstruction (`NVSDK_NGX_D3D12_Feature_RayReconstruction`):** Replaces `rsx_rt_dxr.h`'s hand-tuned 3-pass À-Trous denoiser (which `plan-photoreal-rt.md` flags for ghosting and unfiltered reflections) with NVIDIA's transformer denoiser+upscaler in a single pass — dramatically sharper wet-road & car-paint reflections and cleaner shadows at lower ray counts (fewer rays = higher FPS!).
  - **Intel XeSS 2 (Upscaling + XeSS-FG):** Tourline 5 already has `docs/plan-fsr3-xess.md` and a clean plug-in abstraction (`src/pt5_upscale.h`, `pt5_upscale_dlss.cpp`, `pt5_upscale_fsr.cpp`). Adding `pt5_upscale_xess.cpp` gives Intel Arc GPUs hardware XMX acceleration (far higher image quality than FSR 3.1's shader path on Arc) and gives non-NVIDIA GPUs an alternative when FSR shimmers on thin fences/wires.
- **How it hooks into existing Tourline 5 code:**
  - Plugs directly into `src/pt5_upscale.h` (`pt5_upscale_xess.cpp`) and extends `pt5_upscale_dlss.cpp` once `mv_wrap_hlsl()` emits diffuse albedo, specular albedo, roughness, and world normals (Stage 2 of `plan-photoreal-rt.md`).
- **`01.04` + `02.11` Parity Plan:** 100% host-side, automatic parity.
- **Rollback switch:** `RSX_UPSCALER=xess` / `RSX_DLSS_RR=0`.
- **Effort / Risk:** Medium (XeSS 2: 3–4 days) / Medium–High (DLSS RR: ~1 week after RT Stage 2).

### `FEAT-10` — F1 > Visual Patches Page + Context-Aware Auto Quality Profiles (Showroom vs. Race)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:**
  1. Right now `src/gt5p_patches.cpp` already supports 5 live-toggleable visual/HUD patches (`Disable Dithering`, `Bloom & Lens Flares in All Cameras`, `Analogue Dials in All Cameras`, `CAR5 FOV`, `CAR5 Pitch`) — but they are hidden behind env variables and currently `02.11`-only (`PARITY-01`). Exposing them in `F1 > PATCHES` on **both `01.04` and `02.11`** immediately gives players cleaner 4K gradients (no PS3 ordered dithering pattern!) and analogue dials in bumper/hood cams!
  2. **Context-Aware Profiles (Menu/Showroom vs. Race):** Many mid-range GPUs can easily run **RT Full + 2× Reflections + Native/DLAA** at 60 FPS in Dealerships, Garage, and Photo Mode, while preferring **RT Off (or RT Shadows) + DLSS Quality** during a 16-car Monza race. Tourline 5 *already* knows whether the player is in a menu/showroom vs. a live race (`gt5p_present.cpp`, `gt5p_autodetail.cpp`, `RSX_REFLECTION_MENUS`)! Adding a single setting `RT Scope: Off / Showrooms & Photo Only / Always` lets mid-range GPU owners enjoy ray-traced car showrooms with zero race FPS cost!
- **`01.04` + `02.11` Parity Plan:** Complete `PARITY-01` (`config/patches_bcus98114_v104.json`) first so every F1 patch toggle works identically on `01.04` and `02.11`. `RT Scope` is 100% host-side.
- **Rollback switch:** `RSX_RT_SCOPE=always` / `GT5P_PATCHES=0`.
- **Effort / Risk:** Low (1–2 days) / Very Low.

---

## 3. Controls, Accessibility & Input

### `FEAT-11` — Live Steering Speed-Sensitivity Curve, Deadzone & Pedal Calibration UI
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** On modern gamepads with tight Hall-effect sticks (DualSense Edge, 8BitDo, Xbox Elite) or stiff load-cell sim pedals (Fanatec CSL LC, Moza CRP, Heusinkveld), players often need custom inner/outer deadzones, brake saturation (so 80% physical press = 100% in-game brake without standing on the pedal), and speed-sensitive steering smoothing so the car isn't twitchy at 320 km/h on Le Mans' Mulsanne Straight.
- **How it hooks into existing Tourline 5 code:**
  - `cellPad.c` already has `PAD_TRIGGER_DEADZONE` and `PAD_TRIGGER_CURVE`; `wheel_host_win.c` already maps raw DirectInput pedal/steer axes; `gt5p_cardata.cpp` already exposes live vehicle speed (`PadCar.speed`).
  - Adding an interactive calibration sub-page in `F1 > CONTROLLERS` / `F1 > WHEEL` (drawing live min/max axis bars just like `F1 > WHEEL MAP` already draws live button/axis readouts!) lets players set:
    - **Steer Inner Deadzone** (0–20%) & **Steering Linearity / Speed-Damping Curve** (scales stick gamma smoothly with `PadCar.speed`, zero latency).
    - **Throttle / Brake / Clutch Min & Max Calibration** (critical for load-cell pedals and worn potentiometers!).
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`cellPad.c` / `wheel_host_win.c` / `gt5p_settings_ui.cpp`), automatic parity.
- **Rollback switch:** `PAD_STEER_CURVE=0` / `PS3_WHEEL_PEDAL_CAL=0` (default linear/auto).
- **Effort / Risk:** Low–Medium (2–3 days) / Low.

### `FEAT-12` — Gyroscope Motion Steering (DualSense / DualShock 4 / Switch Pro)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Gran Turismo 7's gyroscope steering on DualSense is shockingly popular — many controller players prefer tilting the controller like a mini steering wheel over thumbstick steering because it gives ~180° of smooth analog travel with zero stick deadzone.
- **How it hooks into existing Tourline 5 code:**
  - `cellPad.c` already opens DualSense, DualShock 4, and Switch Pro controllers directly through **SDL2** (`SDL_GameControllerOpen`), which natively supports `SDL_GameControllerSetSensorEnabled(gc, SDL_SENSOR_ACCEL, SDL_TRUE)` + `SDL_SENSOR_GYRO`!
  - Complementary filter (gyro integration + accel gravity tilt anchor, ~40 lines of C) converts controller roll angle (`±45°` to `±90°`, configurable) directly into the left-stick X axis during races (automatically disabled in menus and pauses via the existing `g_pad_input_blocked` / `in_race` state so menus stay normal!).
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`cellPad.c`), automatic parity.
- **Rollback switch:** `PAD_GYRO_STEER=0` (default `0`, opt-in in `F1 > CONTROLLERS`).
- **Effort / Risk:** Low (1–2 days) / Very Low.

### `FEAT-13` — Accessibility Suite (Colour-Blind Filters, Audio Tyre-Limit & Shift Cues, High-Contrast F1)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Racing games heavily encode red/green information (racing-line braking zones, shift lights, sector splits, map dots). Low-vision and colour-blind players (and VR/single-screen racers who don't want to look away from the apex to check the tach) benefit enormously from lightweight accessibility tools.
- **How it hooks into existing Tourline 5 code:**
  - **Colour-blind Daltonization (Protanopia / Deuteranopia / Tritanopia):** a single 3×3 matrix multiply inside the existing `RSX_OUTPUT_PASS` pixel shader (~15 lines of HLSL, 0.01 ms GPU cost).
  - **Audio Shift Beep & Tyre-Limit Tone:** optional subtle stereo synth ping mixed cleanly in `cellAudio.c` triggered by `PadCar.shift_light` and peak slip (`ds_feel.h` `slide > 0.95`) — helps both blind/low-vision players and sim racers running without a HUD!
  - **F1 Font Scale (`100% / 125% / 150%`):** helps handheld/TV couch players read `F1` settings from across the room.
- **`01.04` + `02.11` Parity Plan:** 100% host-side, automatic parity.
- **Rollback switch:** `RSX_COLORBLIND=0`, `GT5P_AUDIO_CUES=0` (both default off).
- **Effort / Risk:** Low (1–2 days) / Very Low.

### `FEAT-14` — Progressive Keyboard Steering Assist (Tap-Friendly Speed-Sensitive Steering)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Many PC players first boot Tourline 5 on a keyboard before plugging in a pad or wheel. Digital `0 -> 100%` steering snaps instantly and makes high-speed cars spin out on every tap.
- **How it hooks into existing Tourline 5 code:**
  - `cellPad.c` already maps keyboard keys (`pad_keyboard_vk`) into analog stick values. Adding a smooth ramp-up/counter-steer-return integrator whose max lock and ramp speed scale smoothly with `PadCar.speed` (plus optional smooth throttle/brake feathering keys, e.g., `Shift` = 50% half-throttle/brake) takes ~60 lines of C in `cellPad.c` and makes keyboard driving genuinely playable!
- **`01.04` + `02.11` Parity Plan:** 100% host-side, automatic parity.
- **Rollback switch:** `PAD_KB_SMOOTH=0` (default `1` or opt-in in `F1 > CONTROLLERS`).
- **Effort / Risk:** Very Low (0.5–1 day) / Very Low.

---

## 4. Audio & Soundtrack

### `FEAT-15` — Native Custom Soundtrack / BGM Folder (Drop-In MP3 / FLAC / OGG / WAV)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** On real PS3 hardware, **Custom BGM from the XMB** was one of Gran Turismo 5's signature beloved features — players loaded their own Eurobeat, GT2/GT4 nostalgia playlists, or synthwave directly into Race BGM and Menu BGM! Because Tourline 5 has no XMB, that feature is currently unavailable.
- **How it hooks into existing Tourline 5 code:**
  - Tourline 5 **already links FFmpeg** (`rtclean/libs/codec/codec_ffmpeg.c`) and already owns the final audio mix buffer (`rtclean/libs/audio/cellAudio.c`) and `cellSysutil` BGM playback state (`cellSysutil.c:135` `s_bgm_enabled`, `s_bgm_status`)!
  - Design:
    1. Player drops `.mp3`, `.flac`, `.ogg`, or `.wav` files into `<install>/Music/Race/` and/or `<install>/Music/Menu/`.
    2. When `Custom BGM` is enabled in `F1 > AUDIO`, `cellSysutil` tells GT5 that system BGM is active (`CELL_SYSUTIL_BGMPLAYBACK_STATUS_PLAY` — the exact PS3 API GT5 ALREADY honors to automatically mute its own in-game BGM while keeping engine, tyre, and menu SFX at full volume!).
    3. A lightweight background FFmpeg decoder thread streams PCM into `cellAudio.c`'s final mix with smooth crossfade between Menu and Race playlists, shuffle/repeat, and `Next Track` hotkey + subtle track-title toast (`gt5p_debug_toast`)!
- **`01.04` + `02.11` Parity Plan:** Verify `cellSysutilGetBgmPlaybackStatus` behavior in both `01.04` and `02.11` (both use standard PS3 SDK `cellSysutil` BGM hooks — zero game addresses needed!).
- **Rollback switch:** `GT5P_CUSTOM_BGM=0` (default `0`, automatic no-op when `Music/` is empty).
- **Effort / Risk:** Medium (3–4 days) / Low.

### `FEAT-16` — Native Dedicated Bass-Shaker / Tactile Transducer Output (Zero-Software SimVibe)
- **Scope:** Pre-1.0 / Near-Term *(Rank #1 bang-for-buck standout feature!)*
- **Why it matters:** Sim racers spend $50–$100 on SimHub/SimVibe licenses plus clunky USB sound-card routing just to send kerb bumps, gear shifts, engine idle, and tyre slip to a Dayton puck or ButtKicker bolted to their chair/rig. **Tourline 5 ALREADY synthesizes a bespoke, stereo, 4-wheel tactile waveform from GT5's real suspension, tyre slip, gear shift, kerb, and engine telemetry in `rtclean/libs/input/ds_feel.h`!** Today it only sends that waveform to a DualSense over USB/Bluetooth.
- **How it hooks into existing Tourline 5 code:**
  - `ds_feel.h` is **100% controller-agnostic** (literally says at line 5: *"Nothing here knows about controllers, threads or Windows"*), outputting clean stereo float samples (`feel_render()`, 3000 Hz — trivially upsampled 16× with linear/cubic interpolation to 48 kHz for any standard Windows WASAPI output device!).
  - Add a **Bass Shaker Audio Device** selector in `F1 > AUDIO` (enumerates Windows WASAPI render endpoints, e.g. `"USB Audio Device (ButtKicker)"`), a Gain slider, and an optional low-pass filter (e.g. 20–120 Hz for sub-bass transducers).
  - Runs on its own tiny low-CPU WASAPI event-driven thread (~0.1% CPU) — works simultaneously whether the player drives with a **steering wheel, Xbox controller, DualSense, or keyboard**!
- **`01.04` + `02.11` Parity Plan:** 100% host-side (`ds_feel.h` + `PadCar`), automatic parity on both versions.
- **Rollback switch:** `GT5P_SHAKER_DEVICE=""` (default off).
- **Effort / Risk:** Low (1–2 days) / Very Low.

---

## 5. Launcher, Mod Ecosystem & Quality of Life

### `FEAT-17` — Launcher Profile Switcher (`01.04` Vanilla / `02.11` Master Mod / Custom Packs) with Isolated Saves
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Right now `tourline5.exe` ships both `01.04` (`gt5.exe`) and `02.11` (`gt5_211.exe`) in one package and supports stacked mod overlays (`launcher/mods.h`), which is fantastic — **but** switching between `01.04`, `02.11`, and major overhaul mods like GT5 Master Mod risks save-version mismatches (`02.11` saves cannot be loaded back into `01.04`, and modded garage cars can break vanilla saves).
- **How it hooks into existing Tourline 5 code:**
  - `launcher/launcher.cpp` already passes `PS3_HDD0_ROOT` / `PS3_FS_OVERLAY` and selects `gt5.exe` vs. `gt5_211.exe`.
  - Add lightweight named **Profiles** in `tourline5.exe` (e.g., `Default (01.04)`, `Update 02.11`, `Master Mod`, `+ New Profile`), each storing:
    - Target version (`01.04` or `02.11`)
    - Enabled mod list & load order
    - Isolated save subdirectory (`saves/<profile>/` mapped via `PS3_SAVEDATA_ROOT` or `PS3_HDD0_ROOT` junction, with one-click *"Copy save from another profile"*)
    - Optional per-profile `gt5p_settings.toml` override
- **`01.04` + `02.11` Parity Plan:** Native to `launcher/`, explicitly designed to treat `01.04` and `02.11` as first-class equals.
- **Rollback switch:** Default single profile preserves exact existing directory layout for upgrading users.
- **Effort / Risk:** Low–Medium (2–3 days) / Low (must preserve existing user saves untouched — zero migration risk if default profile keeps current path).

### `FEAT-18` — Mod Conflict Inspector & `volmap` Health Check in `tourline5.exe`
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** When players stack 3–6 mods (e.g., Master Mod + sound mod + physics mod + HUD mod), silent file collisions and `volmap` install mismatches (`BUG-13` in the codebase review) are the #1 support headache.
- **How it hooks into existing Tourline 5 code:**
  - Extend `launcher/mods.h` with a fast read-only scan that builds a map `vfs_path -> [mod_A, mod_B, ...]` and shows a yellow badge next to any mod with overridden files, plus a **"View Conflicts"** drawer showing which mod wins and letting users drag/reorder priority.
  - Also validates optional `mod.json` metadata (`"target": "2.11"` / `"01.04"` / `"both"`) and warns if a `02.11`-only mod (like Master Mod) is enabled on a `01.04` profile!
- **`01.04` + `02.11` Parity Plan:** Directly prevents `01.04`/`02.11` mod mix-ups.
- **Rollback switch:** Purely UI/validation in `tourline5.exe`.
- **Effort / Risk:** Low (1–2 days) / Very Low.

### `FEAT-19` — Named Save Snapshots, Pre-Mod Auto-Backups & Replay/Ghost Manager
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** `launcher/save_backups.h` already takes rolling backups and `src/gt5p_garage_repair.cpp` fixes broken car references. Adding named snapshots (*"Before Endurance Series"*, *"100% Gold License"*) and automatic pre-mod-change snapshots gives players total peace of mind, while a simple **"Open Replays / Ghosts Folder"** + import/export button lets the community share Time Trial ghost laps!
- **How it hooks into existing Tourline 5 code:** Extends `launcher/save_backups.h` directly with pinned/named backup metadata (never auto-pruned by the rolling retention cap).
- **`01.04` + `02.11` Parity Plan:** Automatic (shared save subsystem).
- **Effort / Risk:** Low (1–2 days) / Very Low.

### `FEAT-20` — Built-In 30-Second "Auto-Tune My PC" Benchmark & Hardware Advisor
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Tourline 5 has an incredible depth of PC settings (resolution, DLSS/FSR quality, Frame Generation, RT tiers, reflection scale, shadow scale, smoke scale, auto-detail, unlock FPS). New players often either leave performance on the table or crank RT Full + 4K on an 8 GB GPU and hit VRAM thrashing or 35 FPS.
- **How it hooks into existing Tourline 5 code:**
  - Tourline 5 **already ships every building block**:
    - `GT5P_AI_DRIVER=2` (`src/gt5p_ai_driver.cpp`) drives the car deterministically!
    - `src/gt5p_fpshud.cpp` + `rsx_d3d12_backend.c` already measure exact CPU frame time, GPU frame time, 1% lows, and VRAM usage!
    - `launcher/launcher.cpp` already detects GPU model, VRAM budget, CPU core count, and NVIDIA vs. AMD/Intel!
  - Adding an **"Auto-Tune Settings"** button in `tourline5.exe` (Tier 1: instant hardware-tier preset recommendation based on CPU thread count + DXGI adapter VRAM + vendor; Tier 2: optional 30-second standardized Monza AI benchmark that reports CPU-bound vs. GPU-bound + 1% low FPS and applies the best 60 FPS / 120 FPS preset with one click) dramatically lowers support burden and gives players an immediate apples-to-apples benchmark score to share.
- **`01.04` + `02.11` Parity Plan:** Works on both `gt5.exe` and `gt5_211.exe` (`GT5P_AI_DRIVER` is already at parity).
- **Rollback switch:** Purely opt-in launcher action; never overwrites user settings without confirmation.
- **Effort / Risk:** Low–Medium (2 days for Tier 1 + Tier 2) / Very Low.

### `FEAT-21` — F1 Menu UX Polish: Search/Filter, Reset-to-Default per Row & Shareable Config Presets
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** `gt5p_settings_ui.cpp` has grown to >3,100 lines and dozens of settings across tabs. Adding three small QoL touches makes it feel like a AAA PC port menu:
  1. **Per-row `Delete` / `Reset` key** to reset any single setting back to default (with a subtle dot indicating non-default rows).
  2. **Built-in Performance/Visual Presets** (*Low-End / Handheld*, *Balanced 60 FPS*, *High Fidelity*, *Ray Tracing Showcase*) that set sensible coordinated combinations of resolution, upscaler, shadow/reflection scale, and RT tier.
  3. **Live Mini Frame-Time Sparkline** inside `F1 > DISPLAY` / `RAY TRACING` so players immediately see the FPS/ms impact as they flip RT or reflection scale live!
- **`01.04` + `02.11` Parity Plan:** 100% shared in `src/gt5p_settings_ui.cpp`.
- **Effort / Risk:** Low (1–2 days) / Very Low.

---

## 6. Replays, Content Creators & Engineering Foundations

### `FEAT-22` — Replay Director & Free-Roam Camera Suite (Smooth Orbit/Drone Cam + Slow-Mo)
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** GT5 replays with Tourline 5's 4K/ultrawide rendering and ray tracing are jaw-dropping — yet GT5's stock replay cameras only cycle fixed trackside/car angles. Creators making YouTube showcases, livery reveals, and comparisons want smooth drone/free-cam movement and 0.25× / 0.5× slow-motion.
- **How it hooks into existing Tourline 5 code:**
  - `src/gt5p_free_look.cpp` already overrides the active camera matrix! Extending it in Replay mode with a WASD/left-stick drone camera (smooth exponential damping, speed wheel on mouse/triggers, car-lock vs. world-free toggle) + `src/gt5p_guest_timing.cpp` time-scale multiplier (`0.25×`, `0.5×`, `1.0×`, `2.0×`) + single-key HUD hide (`FEAT-07`) creates a complete cinematic director toolkit!
- **`01.04` + `02.11` Parity Plan:** Dual-target camera hook in `config/targets.json` (extends `gt5p_free_look.cpp`).
- **Rollback switch:** `GT5P_REPLAY_DIRECTOR=0` (default `0`, opt-in).
- **Effort / Risk:** Medium (3–4 days) / Low.

### `FEAT-23` — Incremental Shader Cache Versioning & Background Menu Pre-Warming
- **Scope:** Pre-1.0 / Near-Term
- **Why it matters:** Right now (`AGENTS.md`), any tweak to compiled shader text, root signature, or pipeline key forces every player to rebuild their entire disc shader cache from scratch on the next update.
- **How it hooks into existing Tourline 5 code:**
  - Split `disc_tag` into **two independent version hashes**:
    1. **Base shader IR tag** (only changes when `rsx_vp_decompiler.c`, `rsx_fp_decompiler.c`, or `mv_wrap_hlsl` changes) — covers 95%+ of DXC compile time!
    2. **Post-process / RT / Root-sig tag** (changes frequently during RT/upscaler iteration) — only re-compiles the ~15–30 built-in host shaders (< 0.5 seconds!), keeping the player's entire 20,000-shader game DXIL cache intact!
  - Combine with fixing `BUG-26` (removing static buffers from `rsx_vp_decompiler.c`) so `build_key_map_from_progs()` can run on a low-priority background thread during menus instead of blocking startup.
- **`01.04` + `02.11` Parity Plan:** Automatic (shared shader cache pipeline).
- **Rollback switch:** `RSX_SHC_SPLIT_TAG=0`.
- **Effort / Risk:** Low–Medium (2 days) / Low (must be conservative on base-tag invalidation whenever any game-shader HLSL changes).

### `FEAT-24` — Formal `01.04` + `02.11` Dual-Target Parity Contract & Automated CI Check
- **Scope:** Pre-1.0 / Immediate *(Directly addresses the user's goal of keeping `01.04` and `02.11` 100% feature-identical!)*
- **Why it matters:** Section 12 of [codebase-review-2026-12.md](codebase-review-2026-12.md) uncovered 10 concrete `01.04` vs. `02.11` drift items (`PARITY-01`–`PARITY-10`) that crept in over time purely because no automated test enforces feature symmetry between the two targets.
- **Concrete design:**
  1. **Add `scripts/test/target_parity.py`** (runs in <1 second, offline, no game needed — wire into `.githooks/pre-commit` or CI):
     - Parses `config/targets.json` for `BCUS98114-v104` and `BCUS98114-v211`.
     - Asserts identical feature-key sets (or requires an explicit `"parity_waiver": "<reason + issue>"` annotation on any temporary asymmetry — e.g., `guest_eh`, `early_geometry`, `options_project`, `script_error_patch`).
     - Asserts `config/patches_bcus98114_v104.json` and `config/patches_bcus98114_v211.json` expose the exact same patch names/IDs.
     - Asserts `src/` contains zero bare `strcmp(GT5P_TARGET_KEY, ...)` feature-enable branches without an explicit waiver comment.
  2. **Unify post-lift into `scripts/post_lift.py`** (`IDEA-01`): one command runs all 13 required post-lift steps identically for whichever target is active, and CMake configure fails fast if any post-lift marker is missing (`BUG-17`).
- **Effort / Risk:** Low (1 day) / Zero risk.

### `FEAT-25` — Post-1.0 Horizon Notes: Steam Deck / Linux Path & Split-Screen Polish
- **Scope:** Post-1.0 *(Explicitly out of scope for 1.0 per `ROADMAP.md`, recorded here so architectural choices made today don't block it)*
- **Key architectural takeaways from the codebase review:**
  1. **Proton / Wine compatibility first (cheaper than native Vulkan):** Because Tourline 5 already ships clean D3D12 (SM 6.5 / DXC) + SDL2 + WASAPI, the single cheapest way to reach Steam Deck / Linux post-1.0 is ensuring clean **VKD3D-Proton** compatibility (fixing D3D12 UB `BUG-01`/`BUG-02`/`BUG-07`–`BUG-09` and `VirtualQuery` / `GetWriteWatch` assumptions in `ARCH-01` benefits Windows stability AND Proton simultaneously!).
  2. **2-Player Local Split-Screen Polish:** GT5 already has native 2-player Arcade split-screen! On PC, verifying dual-controller (or Wheel + Pad) port assignment (`cellPad.c` port 0 + port 1), dual-DualSense haptics (or Pad 1 DualSense + Pad 2 Xbox), and 21:9/32:9 side-by-side split-screen aspect ratio (`gt5p_ultrawide`) is a huge couch-multiplayer win with minimal engineering effort.

---

## Recommended Implementation Order

If picking features after the high-priority bug fixes (`BUG-01..28`) and `01.04`/`02.11` parity closure (`PARITY-01..10`) from [codebase-review-2026-12.md](codebase-review-2026-12.md):

1. **Wave 1 — Quick Wins & Parity Foundation (1–2 weeks total):**
   - `FEAT-24` (Parity CI guardrail + `post_lift.py`)
   - `FEAT-10` (F1 Visual Patches on both versions + `RT Scope: Showrooms & Photo Only`)
   - `FEAT-16` (Native Bass-Shaker WASAPI output from `ds_feel.h`)
   - `FEAT-01` + `FEAT-02` (Cockpit Seat Adjuster + Look-to-Apex)
   - `FEAT-11` + `FEAT-14` (Steering/Pedal calibration UI + Smooth Keyboard steering)
2. **Wave 2 — Community & Sim-Racer Crowd-Pleasers (2–3 weeks):**
   - `FEAT-04` (GT7-compatible UDP telemetry + F1 row)
   - `FEAT-03` (In-game Telemetry & Input Trace layered overlay)
   - `FEAT-15` (Drop-in Custom Soundtrack / BGM folder)
   - `FEAT-17` + `FEAT-18` (Launcher Profile Switcher with isolated saves + Mod Conflict Inspector)
   - `FEAT-20` ("Auto-Tune My PC" 30s benchmark & hardware advisor)
3. **Wave 3 — Visual Showstoppers & Post-1.0 (3+ weeks):**
   - `FEAT-08` + `FEAT-07` (DXR Photo Mode / Showroom Progressive Path-Traced Still Accumulation + HUD-free/2× Capture)
   - `FEAT-22` (Replay Director Free-Cam & Slow-Mo)
   - `FEAT-06` (Native HDR10 / scRGB Output) & `FEAT-09` (DLSS Ray Reconstruction + Intel XeSS 2)
