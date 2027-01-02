# OpenXR VR Support for Project Tourline 5

This document describes the architecture and implementation plan for native **OpenXR VR** support in Project Tourline 5, supporting both **Gran Turismo 5 Update 02.11 (`BCUS98114-v211` / `gt5_211.exe`)** and **Update 01.04 (`BCUS98114-v104` / `gt5.exe`)** (with 02.11 live-tested first).

All VR functionality is **strictly opt-in** (`GT5P_VR=0` / unset by default) so non-VR gameplay, builds, and release gates remain bit-identical when VR is disabled.

---

## 1. Key Discovery: GT5 02.11 Has a Complete Native Dual-Eye Stereo Pipeline

Static analysis of `BCUS98114-v211` (`EMAIN.ELF`) shows that Gran Turismo 5 already contains a full dual-eye stereoscopic 3D rendering pipeline originally built for HDMI 1.4 3DTVs (`CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING = 0x81`, `1280x1470`):

| Mechanism | GT5 `02.11` Address | Verified Behaviour |
| --- | --- | --- |
| 3DTV capability check | `0x00731568` (OPD `0x01755880`) -> `0x00BB1A4C(0x81, 0)` -> `0x00BB127C` | Scans cached `CellVideoOutDeviceInfo.availableModes[]` (`0x0193A180 + 0x50`) for resolution ID `0x81` (`1280x1470`). |
| 3DTV user enable struct | `0x017E2584` (getter `0x0016C188`, setter `0x0016C1C0`) | Runtime BSS struct (separate from the save-data copy at `r9 + 0x32A19` written by `0x0016C1F0`). Byte `+0x00` enables stereo output; read at `0x00183EF0`, `0x00184044`, and `0x00184894`. |
| Frame-packed display config | `0x00183F20` -> `0x008B3398` / `0x008B3460` | When `0x81` is available and `*(u8*)0x017E2584 != 0`, configures `cellVideoOutConfigure` with resolution `0x81`, aspect 16:9 (`2`), 3 display buffers, stereo flag `1`. Output layout is `1280x1470`: top `1280x720` (`y = 0..719`) = Left Eye, 30 px blanking (`y = 720..749`), bottom `1280x720` (`y = 750..1469`) = Right Eye. |
| Dual-eye scene render loop | `0x001A1CE0` -> `0x00C4E0E4` (loop `0x00C4E348..0x00C4E654`) | Queries `StereoViewState::getEyeCount` (`0x0041E9FC` -> `2`). Loops `r29 = 0, 1`, updates `PDIScene::CameraParallaxAdapter` on the stack (`+0x0C` signed `eye_offset_x`, `+0x10` convergence, `+0x14` scale, `+0x18` y-shift), sets per-eye viewport (`0x008DED58`), and renders the full 3D scene for each eye (`0x004294C4`: cars, track, cockpit, mirrors, shadows, reflections, sky, weather, post-processing, HUD). |
| `PDIScene::CameraParallaxAdapter` | vtable `0x0170B548` | Wraps the active scene camera for each eye pass. |
| `CameraParallaxAdapter::getProjectionMatrix` | Slot 2: OPD `0x0175AF50` -> `0x008A44F4` | Calls wrapped camera slot 2 (`+0x08`), then shifts `M[2][0]` (`+0x20`) and `M[2][1]` (`+0x24`) for off-axis stereo parallax. |
| `CameraParallaxAdapter::getViewMatrix` | Slot 3: OPD `0x0175AF58` -> `0x008A4658` | Calls wrapped camera slot 3 (`+0x0C`), then subtracts `this->eye_offset_x` (`+0x0C`) from `M[3][0]` (`+0x30`). |
| `makePerspective` | `0x00B34514` (constants `0x014B1378..0x014B1384`: `0.5, 1.0, -1.0, -2.0`) | Confirms GT5's exact projection matrix convention (see Section 2). |
| `GTCamera::CameraOnboard::update` | vtable `0x016EADC8`, slot 29 OPD `0x017450E0` -> `0x004885CC` | Already hooked by `src/gt5p_free_look.cpp` (with `gt5p_free_look_chain_camera`). Provides cockpit mount detection (`kind == 1`) and car world transform. |
| `GTRender::CarDriverRenderObj` | vtable `0x016D52E8`, slot 7 OPD `0x01733A08` -> `0x00277350` | Draws the driver body & helmet (enable flags `+0x5900`/`+0x5901`, sub-model indices `+0x5904`/`+0x5908`, cockpit mode `*(u32*)(this + 0x08) == 1`). |

### Independently Verified `BCUS98114-v104` (`gt5.exe`) Addresses
All addresses were located independently on the `01.04` `EMAIN.ELF` and disassembled to confirm identical logic (note that `CarDriverRenderObj` uses **slot 6** and offset **`+0x5800`** on `01.04`, vs slot 7 and `+0x5900` on `02.11`; both are parameterized via `vr_driver_slot` and `vr_driver_enable_off` in `config/targets.json`):

| Key (`config/targets.json`) | `BCUS98114-v104` (`gt5.exe`) | `BCUS98114-v211` (`gt5_211.exe`) |
| --- | --- | --- |
| `vr_stereo_flag` | `0x01994CCC` (via `0x0016AEFC`, TOC `0x018E9B58`, checked at `0x00184F40..0x00184F7C`) | `0x017E2584` (via `0x0016C188`) |
| `vr_parallax_vtable` | `0x018866D0` (`N8PDIScene21CameraParallaxAdapterE`) | `0x0170B548` |
| `vr_parallax_proj_opd` -> `vr_parallax_proj` | `0x018D22D8` -> `0x009FC618` (slot 2) | `0x0175AF50` -> `0x008A44F4` (slot 2) |
| `vr_parallax_view_opd` -> `vr_parallax_view` | `0x018D22E0` -> `0x009FC784` (slot 3) | `0x0175AF58` -> `0x008A4658` (slot 3) |
| `vr_driver_vtable` | `0x018523C8` (`N8GTRender18CarDriverRenderObjE`) | `0x016D52E8` |
| `vr_driver_slot` / `vr_driver_enable_off` | `6` / `0x5800` | `7` / `0x5900` |
| `vr_driver_draw_opd` -> `vr_driver_draw` | `0x018AC778` -> `0x002CE5B8` | `0x01733A08` -> `0x00277350` |

Because GT5 already executes a native two-eye render loop in mode `0x81`, VR does **not** require duplicating RSX draw commands or replaying the scene twice on the host. Instead, we let GT5 drive its own stereo loop while replacing its 3DTV camera math with OpenXR's 6DoF poses and asymmetric frustums, scaling the render targets to the headset's native eye resolution, and presenting both eyes directly to OpenXR D3D12 swapchains.

---

## 2. Verified Matrix Conventions (GT5 `02.11` vs OpenXR)

Disassembly of `makePerspective` (`0x00B34514`) and `CameraParallaxAdapter` (`0x008A44F4`, `0x008A4658`) confirms that GT5 uses **SCE `vectormath` right-handed, column-major 4x4 matrices** (`M[col][row]` stored at guest byte offset `(col * 4 + row) * 4`, big-endian IEEE-754 float), matching OpenXR's coordinate system (`+X` right, `+Y` up, `-Z` forward):

### Projection Matrix (`CameraParallaxAdapter::getProjectionMatrix`)
`makePerspective` produces:

- `M[0][0]` (`+0x00`) = `2 / (tanRight - tanLeft)`
- `M[1][1]` (`+0x14`) = `2 / (tanUp - tanDown)`
- `M[2][0]` (`+0x20`) = `(tanRight + tanLeft) / (tanRight - tanLeft)`
- `M[2][1]` (`+0x24`) = `(tanUp + tanDown) / (tanUp - tanDown)`
- `M[2][2]` (`+0x28`) = `-(zFar + zNear) / (zFar - zNear)`
- `M[2][3]` (`+0x2C`) = `-1.0f`
- `M[3][2]` (`+0x38`) = `-2 * zNear * zFar / (zFar - zNear)`
- All other entries = `0.0f`

Notice that `M[2][2]`, `M[2][3]`, and `M[3][2]` depend **only** on `zNear` and `zFar`, while `M[0][0]`, `M[1][1]`, `M[2][0]`, and `M[2][1]` depend **only** on the FOV tangents (`tan(fov.angleLeft)`, `tan(fov.angleRight)`, `tan(fov.angleUp)`, `tan(fov.angleDown)`). By calling GT5's original `getProjectionMatrix` first and overwriting only those four entries when `M[2][3] == -1.0f` (perspective, not orthographic), GT5's exact near/far planes and Z precision are preserved across cockpit, replays, dealerships, and skyboxes.

### View Matrix (`CameraParallaxAdapter::getViewMatrix`)
In `0x008A4658`:
- `eye_offset_x = *(float*)(this + 0x0C)`:
  - `eye_offset_x < -1e-6f` -> **Left Eye (OpenXR view 0)**
  - `eye_offset_x > +1e-6f` -> **Right Eye (OpenXR view 1)**
  - `|eye_offset_x| <= 1e-6f` -> **Mono / center** (untouched)
- GT5 computes `M_orig[3][0] = V_base[3][0] - eye_offset_x`. Adding `eye_offset_x` back to `M_orig[3][0]` recovers the exact un-shifted mono view matrix `V_base`.
- Let the recentered OpenXR eye pose in seated local space be `(R_eye, t_eye)` (from `XrView[eye].pose`, with recenter origin `(R_origin, t_origin)` removed and `t_eye` scaled by `GT5P_VR_WORLD_SCALE`).
- The world-to-eye view matrix is:

  `V_eye = T_eye^{-1} * V_base`

  where `T_eye^{-1} = [ R_eye^T , -R_eye^T * t_eye ; 0 , 1 ]`.

This automatically supports full 6DoF head rotation (yaw/pitch/roll), leaning/translation in the cockpit, exact user IPD, and canted VR displays (such as PSVR2) where Left and Right eyes have slightly distinct orientations.

---

## 3. D3D12 Renderer & OpenXR Integration

### OpenXR Loader Strategy
- Official **Khronos OpenXR SDK** headers (`release-1.1.67`, Apache-2.0) are fetched by `scripts/get_openxr.py` into `third_party/openxr/` (gitignored). License notice is in `third_party_notices/openxr-LICENSE.txt`.
- **Zero link-time dependency**: `openxr_loader.dll` is loaded dynamically at runtime only when `RSX_VR=1`. Search order:
  1. `RSX_VR_LOADER` environment override (full path to DLL)
  2. `openxr_loader.dll` beside the executable or in system `PATH`
  3. `<ActiveRuntime dir>\bin\win64\openxr_loader.dll` (covers SteamVR out of the box)
  4. Direct `xrNegotiateLoaderRuntimeInterface` fallback from `XR_RUNTIME_JSON` / `HKLM\SOFTWARE\Khronos\OpenXR\1\ActiveRuntime` if no loader DLL is installed.

### Runtime Hooks (`scratch/runtime` -> `patches/ps3recomp-5244db9-local.patch`)
1. **`libs/video/cellVideoOut.h` & `cellVideoOut.c`:**
   - Add `CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING = 0x81` (`1280x1470`).
   - Gated by `PS3_VIDEOOUT_3D=1` (or `RSX_VR=1`): advertise `0x81` in `cellVideoOutGetDeviceInfo` and return `1280x1470` from `cellVideoOutGetResolution`.
2. **`libs/video/rsx_vr.h` & `libs/video/d3d12/vr.inc`:**
   - **Pre-device (`window_device.inc`):** When `RSX_VR=1`, create `XrInstance` with `XR_KHR_D3D12_enable`, query `XrSystemId` (`XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY`), call `xrGetD3D12GraphicsRequirementsKHR` to get `adapterLuid`, and select the matching `IDXGIAdapter1` before `D3D12CreateDevice`. Query `xrEnumerateViewConfigurationViews` for recommended per-eye width/height (scaled by `GT5P_VR_SCALE`%).
   - **Post-device (`window_device.inc`):** Bind `s_d3d.device` and `s_d3d.cmd_queue` via `XrGraphicsBindingD3D12KHR`, create `XrSession`, create `XR_REFERENCE_SPACE_TYPE_LOCAL` space, and create two `XrSwapchain`s (`eye 0`, `eye 1`) at `vr_eye_w x vr_eye_h` (`DXGI_FORMAT_R8G8B8A8_UNORM_SRGB` preferred, fallback `DXGI_FORMAT_R8G8B8A8_UNORM`).
   - **Resolution scaling (`rsx_d3d12_backend.c`):** With `s_gw = 1280, s_gh = 1470`, set host render buffer dimensions to `s_d3d.width = vr_eye_w` and `s_d3d.height = (vr_eye_h * 1470 / 720)` (rounded even) so Left Eye `[0..1280, 0..720]` maps directly to `[0..vr_eye_w, 0..vr_eye_h]` and Right Eye `[0..1280, 750..1470]` maps directly to `[0..vr_eye_w, y_right..y_right+vr_eye_h]`. Also scale per-eye offscreen targets (`1280x720`, `640x720`, etc.) to `vr_eye_w x vr_eye_h` once exact `0x81` guest RT sizes are confirmed on first live boot.
   - **Frame submission (`replay.inc` & `passes.inc`):**
     - Poll OpenXR session events (`READY` -> `xrBeginSession`, `STOPPING` -> `xrEndSession`).
     - Before recording `output_present(fi)`: acquire both OpenXR swapchain images (`xrAcquireSwapchainImage` + `xrWaitSwapchainImage`), record a GPU fullscreen shader pass splitting `s_d3d.render_targets[fi]` top (`v in [0, 720/1470]`) -> Left Eye swapchain and bottom (`v in [750/1470, 1]`) -> Right Eye swapchain.
     - In `output_present(fi)`: render the chosen desktop mirror (`left`, `right`, `both`, or `off`) into the desktop window swapchain `s_out_bufs[fi]`.
     - After `ExecuteCommandLists`: release both OpenXR swapchain images and call `xrEndFrame` with `XrCompositionLayerProjection` carrying the exact `XrPosef` and `XrFovf` that were used to render that frame.
     - Force desktop `swap_present` sync interval to `0` while VR is active so the desktop monitor's VSync never stalls the HMD's refresh cadence.
   - **Shared pose interface (`rsx_vr.h`):** Thread-safe snapshot (`rsx_vr_get_views` / `rsx_vr_recenter` / `rsx_vr_mark_frame_views`) bridging the D3D12/OpenXR runtime and PT5's PPU camera hooks.

---

## 4. Environment Switches (All Default Off / Backward Compatible)

| Switch | Default | Purpose |
| --- | --- | --- |
| `GT5P_VR` | `0` | Master switch (`1` enables OpenXR VR, sets `RSX_VR=1` and `PS3_VIDEOOUT_3D=1`, disables desktop upscalers/FG/HDR/ultrawide for VR compatibility). |
| `RSX_VR` | `0` | Enables OpenXR D3D12 runtime session, adapter LUID selection, stereo swapchains, and HMD frame submission. |
| `PS3_VIDEOOUT_3D` | `0` | Advertises `CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING (0x81, 1280x1470)` in `cellVideoOut`. |
| `GT5P_VR_SCALE` | `100` | Per-eye resolution percentage (`50..150`) of OpenXR's recommended eye resolution. |
| `GT5P_VR_MIRROR` | `left` | Desktop window mirror mode: `left`, `right`, `both`, or `off`. |
| `GT5P_VR_6DOF` | `1` | `1`: apply OpenXR 6DoF head rotation + translation + per-eye pose; `0`: keep GT5's stereo IPD only (debug rollback). |
| `GT5P_VR_PROJ` | `1` | `1`: inject OpenXR asymmetric per-eye frustum into `CameraParallaxAdapter::getProjectionMatrix`; `0`: keep GT5's default projection (debug rollback). |
| `GT5P_VR_WORLD_SCALE` | `100` (%) | World-scale percentage (`70..130`, or float `0.7..1.3`) for head translation and IPD. Live in F1. |
| `GT5P_VR_LOCK_HORIZON` | `0` (%) | Cockpit horizon lock comfort (`0..100`): levels car roll against world up and damps pitch bumps by half while preserving exact driver's seat position. Live in F1. |
| `GT5P_VR_COCKPIT_DRIVER` | `0` | Player driver body in cockpit view (`GTRender::CarDriverRenderObj` hook, mode `1` only; AI drivers/mirrors/replays untouched): `0` as the game, `1` hide driver, `2` hide helmet sub-model. Live in F1. |
| `GT5P_VR_SHARPEN` | `0` (%) | Zero-pass contrast-adaptive sharpening (`0..100`) fused into the HMD eye-split shader (clamped inside each eye's vertical bounds so the 30 px frame-packing gap never bleeds). Live in F1. |
| `GT5P_VR_FORCE_3D` | `0` | `1`: skip early OpenXR headset probe and force `0x81` 3D mode even without an HMD connected (debug only). Default `0` falls back cleanly to normal 2D mode when no OpenXR headset is detected. |
| `GT5P_VR_CULL_HEAD` | `0` | Opt-in (`1`): rotates `GTCamera::CameraOnboard`'s non-chase eye copies by the player's recentered head yaw before GT5's SPU/PPU frustum culler runs, then undoes that exact yaw in `CameraParallaxAdapter::getViewMatrix` so 90° side-window head turns never get frustum-culled. |
| `GT5P_VR_MENU_QUAD` | `1` | `1`: world-locked floating 16:9 `XrCompositionLayerQuad` cinema screen in menus/loading and full 3D stereo in races; `2`: floating quad for 2D menus only (stereo in 3D dealership/photo); `0`: native 3D stereo everywhere. F1 settings always float on a crisp quad while open. Live in F1. |
| `GT5P_VR_MENU_DIST` / `_SIZE` | `2.0` / `2.2` m | Distance and width (16:9 height) of the floating cinema quad in front of the player's seated origin. |
| `GT5P_VR_MIRROR_DIV` | `2` | Desktop mirror frame divider (`1..8`): mirrors every Nth VR frame (default `2` = half-rate desktop mirror, cutting DWM composition overhead while keeping full HMD cadence; `1` = every frame). |
| `RSX_VR_HIDDEN_MASK` | `0` | Opt-in (`1`): queries `XR_KHR_visibility_mask` (`HIDDEN_TRIANGLE_MESH_KHR`), transforms tan-angle coordinates to eye NDC, and pre-populates Early-Z (`z = 0.0`) after full frame-packed depth clears so lens-baffle corner pixels skip pixel shading. |
| `GT5P_VR_STATS` | `0` | `1`: logs HMD refresh rate, eye size, stereo/quad mode, `xrWaitFrame` and `xrEndFrame` timings every 600 frames. |
| `GT5P_VR_AUTO_RECENTER` | `1` | Automatically recenters seated origin whenever entering a race. |
| `GT5P_VR_RECENTER_KEY` / `_PAD` | `F6` / off | Keyboard key or controller button chord (hidden from game via `pad_chords.h`) to recenter seated VR position and yaw in both races and menus. Live in F1. |
| `RSX_VR_LOADER` | unset | Optional explicit path to `openxr_loader.dll`. |

### VR-Specific Optimizations
- **Single-pass native stereo:** GT5's `0x81` render loop (`0x00C4E0E4`) renders both eyes natively while passing `r28 = (eye == 0)` to `0x004294C4` (hypothesis to confirm live with `RSX_PASS_LOG=1`: view-independent shadow/reflection work runs once per frame on eye 0).
- **Automatic VR post-FX defaults:** When `GT5P_VR=1`, `GT5P_MOTION_BLUR=0` and `GT5P_DEPTH_OF_FIELD=0` are defaulted when unset (user env overrides still win), avoiding stereo blur mismatch and saving two full-screen per-eye post-FX passes.
- **Throttled / Zero-cost desktop mirror:** `GT5P_VR_MIRROR_DIV` (default `2`) skips desktop blit and DXGI `Present()` on alternate VR frames (`GT5P_VR_MIRROR=off` skips both on every frame), eliminating unnecessary DWM wakeups.
- **OpenXR hidden-area mesh Early-Z (`RSX_VR_HIDDEN_MASK=1`):** Negotiates `XR_KHR_visibility_mask` when supported by the runtime and populates `z = 0.0` in invisible lens baffle corners on frame-packed depth clears.
- **Graceful 2D fallback:** `gt5p_vr_configure_env()` probes OpenXR early (`rsx_vr_early_init()`) before altering `cellVideoOut` or disabling 2D upscalers/HDR. If the headset is unplugged or SteamVR is closed, the game falls back cleanly to normal 2D mode instead of booting into a squished 1280x1470 3DTV window.
- **Zero-pass VR CAS sharpening (`GT5P_VR_SHARPEN=0..100`):** Optional 5-tap AMD CAS-style contrast-adaptive sharpening fused directly into the HMD eye-split pixel shader (strictly clamped to each eye's vertical bounds so the 30 px frame-packing gap never bleeds), sharpening cockpit gauges and braking markers before lens warp with no extra render target or pass.
- **HMD-aware Auto Detail & HUD:** `rsx_d3d12_monitor_cap()` reports the HMD's live refresh rate (`1e9 / predictedDisplayPeriod`), allowing `GT5P_AUTO_DETAIL` to target native HMD Hz when paired with `GT5_PATCH_UNLOCK_FPS=1`. The full FPS bar (`GT5P_FPS_INDICATOR=2`) displays live HMD Hz and `Quad` mode in place of the disabled Frame Generation cell.

### Switching Between VR and Normal (2D) Mode
- **Launcher (`tourline5.exe`):** Toggle **VR mode (OpenXR)** under Picture before starting, or create separate desktop shortcuts with `--play --vr` and `--play --no-vr`. Safe Mode automatically forces `GT5P_VR=0` for recovery.
- **In-game (`F1 > Picture > VR`):** Flip **VR mode (OpenXR)** and select **Restart now** (persisted in `gt5p_settings.toml` `[vr]`). All tuning controls (VR menus, desktop mirror, horizon lock, world scale, and recenter hotkeys) apply live without restarting.
- **F1 Overlay & HUD in VR:** `rsx_d3d12_backbuffer_size()` reports single-eye dimensions (`vr_eye_w x vr_eye_h`) in VR so F1 and HUD badges lay out cleanly inside the top eye instead of splitting across the `1280x1470` top/bottom frame-packed buffer; while F1 is open, the OpenXR compositor switches automatically to a world-locked floating cinema quad. Small HUD badges (FPS, speed, shader status) duplicate into both eyes during 3D stereo races.

---

## 5. Implementation Milestones

1. **Milestone 1 — OpenXR Bootstrap & Native Stereo Plumbing:**
   - `scripts/get_openxr.py` + `third_party_notices/openxr-LICENSE.txt`.
   - Isolated `scratch/runtime` setup + `cellVideoOut` `0x81` (`1280x1470`) support.
   - `libs/video/rsx_vr.h` and `libs/video/d3d12/vr.inc` wired into `window_device.inc`, `passes.inc`, `replay.inc`, `rsx_d3d12_backend.c`.
   - Boot-time forcing of GT5 `02.11`'s stereo flag (`0x017E2584` + `0x0016C1C0` guard) when `GT5P_VR=1`.
2. **Milestone 2 — 6DoF Head Tracking & Asymmetric Projection:**
   - `src/gt5p_vr.h` & `src/gt5p_vr.cpp` hooking `PDIScene::CameraParallaxAdapter` slots 2 and 3 (addresses in `config/targets.json`).
   - Recenter hotkey (`F6`), world scale, exact render-to-submit pose tagging.
   - Offline verification test `scripts/test/vr_math.py` testing the exact C++ projection & 6DoF view matrix math against GT5's conventions.
3. **Milestone 3 — Resolution Scaling, Culling & UI Polish:**
   - Inspect exact guest RT dimensions in `0x81` mode on live boot and extend `rs_guest_scaled` so all per-eye 3D targets render at full native OpenXR resolution.
   - Verify whether 90° head turns trigger SPU/PPU frustum culling; if so, chain head rotation onto `GTCamera::CameraOnboard::update` (`gt5p_free_look_chain_camera`).
   - Optional `XrCompositionLayerQuad` floating cinema layer for 2D menus and F1 menu entries (`src/gt5p_menu_map.h`).
4. **Milestone 4 — Build, Patch Refresh & Live Testing on `gt5_211.exe`:**
   - Refresh `patches/ps3recomp-5244db9-local.patch` cleanly (`core.autocrlf=false`, `setup_runtime.py --check`, fresh apply check).
   - Build `BCUS98114-v211` and run live checks under `D:/pt5-perf/shared/turn.sh` (verify both `GT5P_VR=0` zero-regression and `GT5P_VR=1` under SteamVR OpenXR).

## Current Implementation Status (`feature/vr`)

All four core architectural stages have been implemented, offline-tested (`vr_math.py`, `vr_preflight.py` across `v104` and `v211`, fresh `5244db9` patch apply), and verified in automated 02.11 Arcade race runs (`CLEAN_EXIT rc=0`, steady `90.0 Hz` OpenXR submission):

| Stage | Commit | Summary | Env Switch (Default / Rollback) |
| --- | --- | --- | --- |
| 1 | `8f5d49b3` | Persistent per-eye GPU textures (`eye_keep[3][2]`) + dedicated OpenXR presenter thread (always pairs `xrBeginFrame`/`xrEndFrame`, carries forward undrawn eye + render pose) | `RSX_VR_ASYNC_SUBMIT=1` (`0` = sync present) |
| 2 | `5f220eaa` | Single-origin OpenXR `LOCAL` reference space recenter (yaw-only + position `poseInReferenceSpace`, deferred until `XR_SESSION_STATE_FOCUSED` so boot desk poses are never latched) | `RSX_VR_LOCAL_ORIGIN=1` (`0` = legacy software origin) |
| 3 | `67885fd9` | Deterministic game-code in-race floating HUD: `mRenderContextPS3::render` emits 1-word in-band RSX FIFO markers (`0xFEAE0001`/`0xFEAE0000`), tagging HUD draws (`102/104` display draws per eye in lap 1 with zero opaque post-process leaks) into persistent `hud_keep[3]` -> OpenXR `XrCompositionLayerQuad` | `GT5P_VR_FLOAT_HUD=1` (`0` = off), `GT5P_VR_HUD_HOOK=1` (`0` = disable marker hook) |
| 4 | `9e66aa16` | Exact stereo outer-loop pose latch via existing `gt5p_camera_picture` hook (`0x00186634` v211 / `0x00186BC8` v104, order-independent `L->R` or `R->L`) + fresh camera-hook `xrLocateViews()` predicted forward using measured PPU-to-present latency EMA | `GT5P_VR_LOOP_LATCH=1` (`0` = legacy eye-mask heuristic), `RSX_VR_FRESH_LOCATE=1` (`0` = cached presenter views), `RSX_VR_PREDICT_PERIODS` (optional manual lead in periods) |
| 5 | *(this commit)* | Exact `RSX_PHOTO_SCREEN` (`db_mode`/`s_db_carry`) & `RSX_SPLIT_KEEP` eye tracking in `replay.inc` / `passes.inc` / `vr.inc` (stops black-eye and menu-quad flashes on cut/scratch/HUD-only batches), in-band RSX FIFO per-eye pose ring tagging (`GCM_VR_POSE_MARKER` `0xFEAE0100 \| slot` -> `pose_ring[64]`), tightened auto-prediction anti-overshoot clamp (`<= 1.5` periods), and VR MSAA 2x cap so 4x MSAA settings never starve VR resolution | `RSX_VR_DB_BOUND=1` (`0` = legacy full-batch eye scan), `RSX_VR_POSE_TAG=1` (`0` = side-channel `pose_q` FIFO), `GT5P_VR_ALLOW_MSAA4=0` (`1` = allow 4x MSAA in VR) |

### Static Audit: GT5 3D-TV Parallax (`StereoViewState` `+0x08` / `+0x40`)

Audited every reader of `StereoViewState` (`0x017E2584` on `v211`) across lifted code:
- `+0x08` (`parallax`): read only by `func_0041EBD4` (called solely by `0x00C3C71C` and `0x00C4E45C`, feeding the two hooked camera adapters `CameraParallaxAdapter` and `CameraConfigurable`) and `func_0016C148` (which computes `+0x40`).
- `+0x40` (`0x017E25C4`): zero readers in the executable.
- Result: no sky, particle, or post-effect pass reads GT5's 3D-TV parallax directly.

### Recommended Headset Refresh Rate (PSVR2 / SteamVR)

GT5 runs at up to 60 fps. Running PSVR2 at **90 Hz** against a 60 fps game produces uneven 3:2 frame pacing (alternating 1-frame and 2-frame holds) that feels like micro-judder during head turns.
- **Recommended:** Set SteamVR PSVR2 refresh rate to **120 Hz** so GT5 at 60 fps runs at an exact **2:1** cadence (every game frame held for 2 HMD refreshes with OpenXR reprojection in between).
- **Alternative (90 Hz):** If keeping 90 Hz, cap the game at 45 fps for an even 2:1 cadence.

### Next Queue (Pending Live Headset Check & Design Input)

1. Live-test Stages 1–4 in PSVR2 (`build/gt5_211.exe` in `scratch/vr_test_211/`).
2. Frustum culling FOV union (expand GT5's culling FOV to match the union of both OpenXR eyes).
3. Resolution & aspect ratio choice (internal resolution vs 16:9 vertical trim, since each eye's `1280x720` frame-packed half stretches over an almost square ~105°×106° FOV).
4. Comfort defaults (whether to default Horizon Lock on in VR and offer a rigidly car-locked chase cam).
5. Skip dual-eye stereo rendering during floating quad menus (halving menu GPU cost and removing baked 3D-TV shift in menus).
