# Project Tourline 5 — v0.4.2 Release Notes (2026-12-10)

## Highlights

- **Dealer car reflections (#93):**
  - Mirror-like paint on standard cars is fixed. The cube map behind the reflections was 2-4 times too bright because compiled shaders used the studio lights' vertex colour (up to 30-40) unclamped; the PS3 and RPCS3 clamp it to 0-1 (`RSX_FP_COLOR_CLAMP=0` rollback). The Viper GTS '99 and Speedster Turbo '00 now match RPCS3 and the reporter's console references.
  - Cube maps sample trilinear instead of 16x anisotropic (`RSX_CUBE_ANISO=1` rollback).
  - Standard cars no longer show rainbow noise or stay black until a pop-in. Both were stale render targets left by the previous car (`RSX_RT_WB_NEWER=0`, `RSX_RT_ALIAS_GUEST=0` rollbacks).
- **Sun glare (#113):** GT5's glare now uses real GPU occlusion counts instead of a fixed "fully visible" answer, so the sky is no longer blown out when the sun is covered (`RSX_ZPASS_QUERY=0` rollback).
- **Split-screen DLSS (#107):** both 2P Battle halves now match; DLSS is bypassed for split targets (`RSX_DLSS_SPLIT_GUARD=0` rollback).
- **Unlock event rules (#104):** F1 > PATCHES > Unlock event rules (off by default) lets you change driving options an event forces, such as ASM in the NASCAR events. Checked on 2.11.
- **Smaller debug reports (#110):** the F3 report's screenshot is downscaled to 1280x720, so 4K reports fit GitHub's 25 MB limit.
- **`cellVideoOutGetDeviceInfo` (#109):** reports the device as ready, with a 59.94 Hz refresh rate.

## Pre-build checks

- 01.04 races on a 0.4.2 runtime test engine (0.4.1 objects plus the six changed runtime files), against the shipped 0.4.1 engine:
  - High Speed Ring: 59.9 FPS on both, the same frames apart from random opponent colours, 0 `CMD_CHECK`, 0 `PSO FAIL`.
  - Eiger Nordwand in rain: 59.5 against 59.6 FPS, the same frames, 0 `CMD_CHECK`, 0 `PSO FAIL`.
- 01.04 dealers and Unlock event rules on 01.04 have not been run.

## Verification Summary

To be filled in from the release build and Release Gate.
