# Optional VRR (variable refresh) present path: audit and plan (2026-12-02)

Implemented, default off; see "Integration and live checks". The audit text below describes the code before it. No display or driver setting was changed.
Line numbers are runtime `f843ec7e` (`libs/video/rsx_d3d12_backend.c` unless named) and this repo at `c10d8b7`.

**Verdict:** small and contained (one swap-chain flag, two Present calls, one fallback, one setting). The benefit is even frame display on a VRR monitor and
nothing else. It cannot be confirmed on this machine today: the monitor and driver report no active VRR.

## What the code does now

| | |
|---|---|
| Swap chain (2469-2488) | `CreateSwapChainForHwnd`, `FLIP_DISCARD`, 3 buffers, `R8G8B8A8_UNORM`, **`Flags = 0`**, default scaling (stretch); `IDXGIFactory4`; no feature check. `MakeWindowAssociation(NO_ALT_ENTER)` from the same factory |
| Fullscreen | `SetFullscreenState` is never called. Borderless is a `WS_POPUP` over the primary monitor (1818), swap chain at monitor size (`out_setup`, 17837), so DXGI sees a window in every mode |
| Resize | No `ResizeBuffers` and no `WM_SIZE` handling: a resized window is stretched. The chain lives until exit; settings that change it need a restart, and device loss ends in a restart |
| Real Present | 21912, on the `present-replay` thread: `Present(first_sync, 0)`; `first_sync = fg_gen > 0 ? 0 : s_psync` |
| Generated frames | `fg_present_resource`, 16578: `Present(sync, 0)`; `fg_present_extra` (16584) uses 0 for middle frames and `s_psync` for the real one. Back to back unless `RSX_FG_PACE=1` (off) |
| Present failure | any `FAILED(hr)` goes to `renderer_fail` (fatal screen); `DXGI_STATUS_OCCLUDED` only marks occlusion |
| FG display guard | `fg_refresh_fit` (16319): at most `floor(Hz*1.03/60)-1` generated frames for the window's monitor, read every 2 s |
| Guest timing | `vblank_thread` (`gt5p_present.cpp:911`) ticks 59.94 Hz from QPC on its own thread. Flips are taken by the FIFO walk (`flip_gate`), also independent of Present. GT5 simulates per vblank. Present only back-pressures the replay thread; `RSX_PRESENT_SYNC=0` was measured to change no FPS at Monza |
| Frame cap 30 | `GT5P_FLIP_INTERVAL=2` holds the walker at a flip until its second vblank; not a Present interval |
| Other presenters | `rsx_live_draw.c` (2 sync-1 Presents), Vulkan: not the default path, out of scope |

**Settings:** F1 VIDEO > Vsync (`video.vsync`, `RSX_PRESENT_SYNC`, live through `rsx_d3d12_set_present_sync`), NVIDIA Frame Generation (`video.frame_gen`,
live), Window (restart), PERFORMANCE > frame cap (restart); `launcher/recomplauncher.json:184` mirrors Vsync. Vsync Off is documented as "can tear"; with
`Flags = 0` Microsoft's documents say tearing is not enabled, so that text is probably wrong and, by the same
documents, **neither Vsync value meets the documented requirement** today. That does not establish what the compositor or a driver override does with
these presents; Vsync without the flag is not proof that VRR never runs. Both engines share all of this.

## What Microsoft documents

- VRR displays "require tearing to be enabled, this is also known as 'vsync-off' support" ([VRR displays](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/variable-refresh-rate-displays)).
- Check `IDXGIFactory5::CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING)`; needs Windows 10 1607 or KB3156421; works with `FLIP_*` effects (same page).
- `DXGI_PRESENT_ALLOW_TEARING` needs the chain's `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`, **sync interval 0**, and no exclusive fullscreen; otherwise `DXGI_ERROR_INVALID_CALL` ([DXGI_PRESENT](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/dxgi-present)). Borderless plus `NO_ALT_ENTER` is the recommended fullscreen, which is what this port does.
- `ResizeBuffers` cannot add or remove the flag and must pass it again ([DXGI_SWAP_CHAIN_FLAG](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/ne-dxgi-dxgi_swap_chain_flag)). The port never calls it: the flag is decided at creation, so this first version decides it at creation and needs a restart (an app could recreate its chain; live switching is not impossible).
- Interval 0 "cancels the remaining time on the previously presented frame and discards this frame if a newer one is queued" ([Present1](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgiswapchain1-present1)). "Disabling vsync does not necessarily uncap" the rate.
- **Tearing support is not proof of VRR.** It is an OS/GPU capability. Whether the panel runs variable depends on panel, cable, on-screen menu, driver and whether the window reaches independent flip. None of these pages cover those; an app cannot turn it on.

## This machine (read-only)

| Fact | Value |
|---|---|
| GPU, driver, HAGS | RTX 4060, 32.0.16.1088, HAGS on (`HwSchMode 2`) |
| `PRESENT_ALLOW_TEARING` | **1** (factory5 query) |
| Display | Samsung S34C65xU, DisplayPort, 3440x1440; modes 59.973 and 99.982 Hz (DXGI); HDR colour space 12; hardware composition flags 3 (fullscreen, windowed) |
| EDID | range 50-100 Hz, continuous-frequency bit 0; the CTA block has no AMD or HF vendor entry |
| NVAPI `NvAPI_Disp_GetVRRInfo` (v1) | call succeeded; enabled, possible and requested bits all **0** |
| Windows | `DirectXUserGlobalSettings = AutoHDREnable=1;SwapEffectUpgradeEnable=1` (no `VRROptimizeEnable` value) |

Capability on this PC is therefore "tearing supported, VRR not reported". The panel may have an Adaptive-Sync option in its on-screen menu that was not checked, and
a menu change alters EDID. **VRR was not established here.** NVAPI and EDID are hints, read without a game running, and do not show that this monitor could never support it.

## Design

New, default off: `video.vrr` / `RSX_VRR=1`, F1 VIDEO > "Variable refresh / allow tearing" (it enables the application's path; it cannot confirm the monitor), restart required. Vsync keeps its meaning and is what is used when VRR is not.

**Done as `libs/video/rsx_vrr.h` (runtime `31ea37e5`); wiring is not.** Integration is one `RsxVrr` beside `s_d3d`, `rsx_vrr_init`/`rsx_vrr_create_chain` at creation and `rsx_vrr_present` at the two Present sites.

1. **Create (2403, 2468).** If `RSX_VRR=1`: query `IDXGIFactory5` from the existing factory and check the feature; only if both succeed set `sc_desc.Flags = ALLOW_TEARING`. If creation with the flag is refused (INVALID_CALL, E_INVALIDARG, UNSUPPORTED), retry once with 0; device loss and other errors are returned at once. Off or unsupported: exactly today's description.
2. **Decide per Present**, one pure function: `rsx_vrr_present(v, chain, sync, fg_gen, info)`. Active = the chain has the flag, no latched failure, no frame actually generated for this real frame, and the chain is not exclusive (asked per tearing frame; unknown counts as exclusive). Then `sync 0, ALLOW_TEARING`. Anything else: today's values and flags 0.
3. **Call sites:** 21912 and 16578 (the latter always flags 0 in this version, kept for one shared helper). The port never sets exclusive fullscreen; the helper still refuses it. When the FG guard yields no generated frame, the frame is a plain real frame and the policy applies.
4. **Fallback.** A tearing Present returning `DXGI_ERROR_INVALID_CALL` is retried once with today's values, then latched off for the session with one log line; only a failure of the retry reaches `renderer_fail`. Other errors stay fatal, occlusion handling stays.
5. **Status.** Log `[vrr] on|off|unsupported|fell back` at start and on fallback; F8 report line; F1 help says it needs a VRR monitor and driver setting, that Windows may not enter it under overlays, and that frame generation is not covered.
6. **Not touched:** vblank thread, flip gate, FIFO, timers, affinity, present thread, FG guard, resize, live-draw and Vulkan.

**Frame generation.** With FG producing frames, presents stay on the non-tearing path; FG is neither disabled nor changed, and F1/log say "VRR idle while frame generation is on". The FG guard must stay: VRR does not raise the panel's maximum, and
two unpaced back-to-back tearing presents would show the generated frame for an instant. Paced FG under VRR is a separate project.

**Rates.** Normal game 59.94 and the 30 cap are inside or below this panel's 50-100 range. Below the range, frame multiplication (LFC) depends on the panel and driver and is not guaranteed. Above the maximum (game speed F2 at 2x/3x, 2.11 Unlock FPS) tearing is possible; version 1 says so in the help text and does not cap.

## What it can and cannot give

- A VRR monitor can show each frame when it is ready. With vsync on a 99.98 Hz panel, 59.94 frames a second cannot be evenly spaced: expect alternating 10 and 20 ms screen times (arithmetic, not measured here), and 40-58 FPS scenes land on multiples of 10 ms. VRR would show them at their own spacing.
- **No FPS or CPU saving is claimed**; the race is CPU-limited and the simulation clock is unchanged by design. Latency may drop by removing the vsync queue, unmeasured. Late frames caused by the game stay.
- Without an active VRR display the switch means tearing. Default off, opt-in, and no automatic enabling even when the feature is supported.

## Scope and files

Runtime (both engines, one patch section): `rsx_d3d12_backend.c` (creation, two Present sites, helper, setter not needed) and, if the helper is put in a header, `rsx_vrr.h`. Port: `gt5p_settings.{h,cpp}` (field, TOML, env list, `apply_env`, env readback), `gt5p_settings_ui.cpp` (one row),
`gt5p_debug_export.cpp` (names), `launcher/recomplauncher.json`, `scripts/test/recomplauncher_manifest.py`, docs. No addresses, no launcher rebuild needed beyond the JSON. Roughly 60 runtime and 40 port lines.

## Verification, smallest useful

0. **Done 2026-12-02** (`scripts/test/vrr_policy.py`, `--device`): see Results.
1. **Synthetic (no GPU):** the decision function and fallback state machine, compiled from the real source like `fg_refresh_guard.py`: all of off/unsupported/on x `fg_gen` 0/1/3 x psync 0/1; one INVALID_CALL falls back and stays off; a second failure is fatal; OCCLUDED unchanged; unset env gives today's exact arguments.
2. **Real device, tiny window (no game):** create with the flag, `Present(0, ALLOW_TEARING)` S_OK, `Present(1, ALLOW_TEARING)` INVALID_CALL, plain `Present(1, 0)` on the same chain S_OK; borderless and windowed. Uses the installed GPU, seconds.
3. **Settings:** TOML round trip and restart, `settings_test.ps1`; manifest test.
4. **Game, 01.04 and 02.11, off and on:** boot, menu, 30 s race, F1 page, F3 profiler; windowed and borderless; `RSX_CMD_CHECK=1`; FG on and off where it runs; `RSX_FAIL_TEST`-style injected INVALID_CALL. Clock on the same samples (`ext_clock.py`; 01.04 needs its own word). Pass: race clock ratio and steps unchanged, no new errors, frame log unchanged within run spread. One pair per version, no long campaign.
5. **On a real VRR display only:** the monitor's refresh readout or NVAPI VRR-mode flag while racing. Not possible here until VRR is found on; otherwise say "not verified on hardware".

## Results of steps 1-2 (2026-12-02)

`vrr_policy.py` compiles the runtime's header on fake COM objects; the baseline interval expression and `fg_present_extra` are cut from the backend source. **736 checks pass; 16 of 16 hand-made faults in the header are caught.**
Covered: 0/1/2/3 generated frames x Vsync 0/1 x off, unsupported, unflagged, latched, exclusive, unknown and on (every case but "on, none generated" equals the shipped calls exactly, in order); query and creation failures; retry success, retry failure, device loss and occlusion unchanged, nothing after a fallback; off makes no query.

`--device` on the RTX 4060, real window, queue, cleared backbuffers with barriers and messages pumped, D3D12 debug layer on with 0 messages; about 5 s, no setting changed, no exclusive fullscreen:

| | Windowed | Borderless |
|---|---|---|
| Feature query | 0x00000000, supported 1 | same |
| Off: chain flags; Present(1,0) | 0x0; S_OK | same |
| Legal Present(0, ALLOW_TEARING), flagged chain (0x800) | 60 of 60 S_OK | 60 of 60 S_OK |
| Illegal Present(1, ALLOW_TEARING) | `0x887A0001` INVALID_CALL, buffer index unchanged | same |
| Present(1,0) on that same buffer | S_OK, index +1 | same |
| Present(0 or 1, 0) on the flagged chain | S_OK | same |
| Real refusal: plain chain presented as tearing by the helper | `0x887A0001`, retry (1,0) S_OK, index +1 once, latched; later frames plain | same |

Limits: exclusive fullscreen is tested only on fakes; no game, no FG feature, no HDR swap chain, one GPU and driver; S_OK proves API acceptance, not VRR; the debug layer's zero has no positive control.

## Integration and live checks (2026-12-02)

Runtime `056dd634`, repo `f33e241`, patch `68ccc37f` (fresh apply: 690 files raw-identical, 13 by line endings only, 0 different). Every backend Present goes through `swap_present(sync, fg_gen)`;
generated-frame sites pass the frame's own count. Off: no query, no fullscreen check, today's arguments. `video.vrr = false`, `RSX_VRR` strictly `1`, F1 row, launcher entry, F8 line and one-time `[vrr]` logs (selected / unsupported / refused / idle / fell back).
`RSX_FAIL_TEST=tearing[:frame]` refuses one tearing Present unpresented, to run the fallback.

Tests: `vrr_policy.py` now runs the built backend's own code (832 checks; 16 of 16 helper faults and 11 of 11 wiring faults caught; `--device` PASS again); `debug_export.ps1` 10 file/environment cases with read-back; `recomplauncher_manifest.py`; `settings_test.ps1` (its stale page order was fixed) on both engines,
plus save, Restart from the page, a fresh process reading it, rollback, and `RSX_VRR=0` over a file that says on. Vsync stays as saved.

Live, one executable per target, non-PGO, `D:\pt5-vrr` (01.04 `7e6a7145`, 2.11 `3bf11e5c`), Monza with car 37, profilers off, DXC 1.8.2502 pair, 720p, disposable data copies (originals' names, sizes and times unchanged). Clock words match each HUD (01.04: shot 16.400, word 16533 when the file was written; 2.11: 10.850 and 11316, a 3440x1440 shot).
0 CMD_CHECK reports in the 10 runs that had it on (not the last four FG runs); 0 PSO FAIL, fatal or script errors in all 14.

Race clock / wall over 10 s intervals from the clock's start:

| Run | 0-10 | 10-20 | 20-30 |
|---|---|---|---|
| 01.04 windowed, VRR 0 | 0.970 | 0.992 | 1.000 |
| 01.04 windowed, VRR 1 | 0.992 | 0.998 | 0.999 |
| 01.04 borderless, VRR 1 | 0.982 | 0.999 | - |
| 2.11 borderless, VRR 0 (first, cold shader cache) | 0.992 | 0.956 | 0.980 |
| 2.11 borderless, VRR 1 (first) | 0.942 | 0.984 | 0.995 |
| 2.11 borderless, VRR 1 (repeat, warm) | 0.998 | 0.997 | 0.987 |
| 2.11 borderless, VRR 0 (repeat, warm) | 0.999 | 1.000 | 0.993 |
| 2.11 windowed, VRR 1, injected refusal | 0.998 | 0.999 | - |
| 01.04 FG 2x + DLAA, guarded to 0, VRR 1 / VRR 0 | 0.987 / 0.983 | 0.996 / 0.988 | - |
| 01.04 FG 2x + DLAA, generating, VRR 1 / VRR 0 | 0.983 / 0.997 | 0.991 / 0.996 | - |

- The first 2.11 pair compiled shaders throughout and is confounded; the repeat was declared before it ran. Two earlier VRR 1 FG runs (0.897 and 0.880 in the first 10 s) had `RSX_CMD_CHECK=1` and were the first DLAA runs; the matched repeats above, without it, do not reproduce that large loss. Its cause is not established. The matched actual-FG pair still has a lower clock ratio with VRR requested, so the FG interaction remains unresolved. Identical Present arguments do not establish identical runtime behavior: the swap-chain creation flag differs. These single pairs neither establish nor exclude a clock regression; opponents differ each boot.
- FPS, CPU and pacing are not compared: one run a side, different fields, and the display is fixed at 100 Hz.
- Frame generation really generated (hundreds of evaluations; one `[vrr] idle` line) with the refresh guard off; that run is a test only. With the guard on, 100 Hz gives 0 frames and the tearing path stays selected. The fallback injected at frame 3000 fell back once, the race went on.
- Borderless and windowed both run. Presents' acceptance is the only display-side evidence: no statement about the monitor.

Status for the F8 report (after these runs): the export worker read the presentation state directly. `rsx_d3d12_vrr_status()` now reads an interlocked copy that the presentation path writes at creation and on a change only (runtime `82e0bb00`, patch `c232377f`). The live engines above predate it. `vrr_policy.py`: 852 checks, with three reader threads during 200,000 frames and a fallback; 5 of 5 planted faults caught.

Not covered: an active VRR display, exclusive fullscreen, HDR chain, other GPUs, 3x/4x FG, game speed above 1 or Unlock FPS with it, overlay windows and independent flip, PGO engines (2.11's retained candidate is unchanged, patch `0cc2d897`), packaged builds, the launcher's own UI. No performance claim.

Risk order: windowed/borderless mode interaction with overlays and HDR (compositor path), frame generation wording, then the fallback. Order of work: helper and synthetic test, device test, settings, one game pass per engine.
