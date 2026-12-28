# Running Project Tourline 5 on Linux (Wine / Proton)

Project Tourline 5 targets Windows x86-64 with Direct3D 12. On Linux and
SteamOS / Steam Deck, **Proton** (or standalone **Wine** + **VKD3D-Proton** and
**DXVK**) translates Direct3D 12 directly to Vulkan while preserving all
renderer features (including FSR 3.1, HDR, VRR, async replay, disc shaders, and
DXR ray tracing where supported by your Vulkan driver).

Starting in `0.8.10`, `tourline5.exe`, `gt5.exe`, `gt5_211.exe`, and the
`ps3recomp` runtime detect Wine automatically (`ntdll!wine_get_version`) and
adjust Windows-only paths that Wine stubs or emulates expensively.

## Requirements

- **GPU & driver:** Vulkan 1.3-capable GPU and recent Mesa RADV (AMD), ANV
  (Intel), or NVIDIA proprietary driver.
- **Translation layer:**
  - **Recommended:** **Proton 9+ / Proton Experimental** (bundles VKD3D-Proton,
    DXVK, Steam Input, and Esync/Fsync/NTSync).
  - **Standalone Wine / Lutris / Heroic:** **Wine 9+** with **VKD3D-Proton**
    (`d3d12.dll` + `d3d12core.dll`) and **DXVK** (`dxgi.dll`, `d3d11.dll`).
- **Disk space & memory:** At least 15 GiB free disk space and 8 GiB available
  RAM/swap (same as Windows).

## Recommended setup: Steam / Steam Deck (Proton)

1. Extract the player ZIP to a folder on your Linux filesystem (for example
   `~/Games/Tourline5` or your SD card).
2. In Steam, choose **Games → Add a Non-Steam Game to My Library…** and select
   `tourline5.exe`.
3. Open the shortcut's **Properties → Compatibility**, enable **Force the use
   of a specific Steam Play compatibility tool**, and select **Proton
   Experimental** (or **Proton 9**).
4. Launch `tourline5.exe`:
   - During setup, the controller file browser lists **Linux Home (`Z:\home`)**
     and **Removable / SD Card (`Z:\run\media`)** automatically when running
     under Wine so you can pick your `BCUS98114` disc dump without scrolling
     through `Z:\`.
   - On Steam Deck / `1280×800`, the launcher opens full-screen and is fully
     controller-navigable.
   - Steam Input sets `SteamAppId`/`SteamGameId`, so `PAD_STEAM=1` (default)
     reads the Steam Deck / Steam virtual controller cleanly via XInput.

### Optional Steam Launch Options

```sh
# NVIDIA RTX GPUs: enable DLSS / DLAA under Proton
PROTON_ENABLE_NVAPI=1 %command%

# Optional: skip the launcher window and boot straight into GT5
%command% --play

# Optional: force software Direct2D for the launcher window if your compositor flickers
PT5_UI_D2D_SW=1 %command%
```

Without `PROTON_ENABLE_NVAPI=1` on NVIDIA (or on any AMD/Intel GPU),
`RSX_UPSCALER=auto` automatically falls back to **AMD FSR 3.1**.

## Standalone Wine / Lutris / Heroic

1. Create a 64-bit Wine prefix with **VKD3D-Proton** (`d3d12`, `d3d12core`) and
   **DXVK** (`dxgi`, `d3d11`) installed (Lutris and Heroic enable both by
   default via the **Enable VKD3D** and **Enable DXVK** toggles).
2. If you drop `dxgi.dll`, `d3d12.dll`, and `d3d12core.dll` directly into the
   Tourline 5 folder instead of `system32`, both `gt5.exe` and `tourline5.exe`
   search the application directory for both `dxgi.dll` and `d3d12.dll`
   (`LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`).
3. **Controllers without Steam:** `SDL2.dll` ships beside `tourline5.exe` and
   handles DualSense, DualShock 4, Switch Pro, and generic gamepads directly.
   If a pad is double-read, try `PAD_NO_SDL=1` (XInput only) or `PAD_STEAM=0`.

## Automatic Wine adaptations (`PT5_WINE`)

When `ntdll!wine_get_version` is present, the following adjustments activate
automatically:

| Area | Behaviour under Wine | Rollback / override |
| --- | --- | --- |
| Guest write tracking (`vm.h`, `textures.inc`) | Disables `MEM_WRITE_WATCH` on the 4 GiB guest reservation (Wine emulates it via `PROT_READ` + `SIGSEGV` faults on every write) and uses fast hash comparisons instead | `RSX_TEX_WRITE_WATCH=1` or `PT5_WINE=0` |
| CPU core unparking (`src/gt5p_unpark.cpp`) | Skipped (Linux does not use Windows core parking) | `GT5P_UNPARK=1` or `PT5_WINE=0` |
| Power throttling (`src/main.cpp`) | `SetProcessInformation` loaded dynamically and skipped under Wine | `GT5P_POWER_THROTTLE=0` or `PT5_WINE=0` |
| Crash reports (`launcher/crash_report.h`) | `wevtapi.dll` loaded dynamically (no static import); Windows Event Log polling skipped; Wine + Linux kernel version logged in `system_info` | `PT5_REPORT_WINDOWS_EVENTS=1` or `PT5_WINE=0` |
| Launcher UI (`launcher/ui/ui.cpp`, `draw.h`) | Automatic Direct2D software fallback if hardware `CreateHwndRenderTarget` or `EndDraw` fails; system font fallback probes `Segoe UI` → `Arial` → `Liberation Sans` → `DejaVu Sans` → `Tahoma` → `Noto Sans` when `IDWriteFactory5` is unavailable | `PT5_UI_D2D_SW=0` (disable fallback) or `=1` (force software) |
| Controller file browser (`launcher/file_browser.h`) | Adds `Linux Home (Z:\home)` and `Removable / SD Card (Z:\run\media)` shortcuts when those folders exist | `PT5_WINE=0` |
| DXGI / GPU detection (`gt5p_settings.cpp`, `hub.h`, `window_device.inc`) | Loads `dxgi.dll` with `LOAD_LIBRARY_SEARCH_DEFAULT_DIRS` (matching `d3d12.dll`) and falls back from `IDXGIFactory6` to `IDXGIFactory1::EnumAdapters1` so GPU vendor/VRAM detection works on every DXGI layer | Always on |

Set **`PT5_WINE=0`** to disable all Wine-specific guards and restore stock
Windows behaviour, or **`PT5_WINE=1`** on Windows to exercise the Wine code
paths during testing.

## Troubleshooting

- **Launcher window is blank or fails to open:** Run with `PT5_UI_D2D_SW=1`
  (software Direct2D) or `PT5_LAUNCHER_UI=0` (classic dialogs / direct start).
- **DXC shader compile fails in an older prefix:** Switch to FXC with
  `RSX_SHADER_COMPILER=fxc` (or `F1 → VIDEO → Shader compiler`).
- **Low VRAM / Steam Deck 16 GB unified memory:** Use the **Handheld** preset
  in the launcher or `F1 → DETAIL → Auto detail = On` and `RSX_VRAM_BUDGET=1`.
- **Storage links (`selected-storage`) warning in logs:** Non-fatal; only
  needed for RecompLauncher's static paths. Set `PT5_STORAGE_LINK=0` to silence
  it on filesystems that do not support Wine reparse points.
