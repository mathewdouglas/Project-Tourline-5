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

## Self-contained Linux AppImage

Starting in `v0.9.0`, every GitHub Release ships a ready-to-run
`Project-Tourline-5-v<version>-linux-x86_64.AppImage` (plus `.sha256`) alongside
the Windows player ZIP. It packages the unmodified Windows player release with
pinned 64-bit Wine (`Kron4ek/Wine-Builds` `11.23-staging-tkg-amd64-wow64`,
which includes `icuuc.dll` for RPCS3's Qt6 setup tool and Wine 11.3+'s
`std::rethrow_exception` fix), **VKD3D-Proton 3.2**, **DXVK 3.2.1**, and the
static AppImage Type 2 runtime (`20251108`, no legacy `libfuse2` required).

### Running the AppImage

```sh
chmod +x Project-Tourline-5-v0.9.0-linux-x86_64.AppImage

# Optional: verify bundled Wine, VKD3D-Proton, DXVK, and host Vulkan ICDs
./Project-Tourline-5-v0.9.0-linux-x86_64.AppImage --pt5-check

# Launch Tourline 5
./Project-Tourline-5-v0.9.0-linux-x86_64.AppImage
```

- **Persistent user data:** saves, `gt5p_settings.toml`, mods, shaders, and
  unpacked game data are stored in `~/.local/share/tourline5` (override with
  `PT5_DATA_DIR=...`, or `RECOMPLAUNCHER_DATA` when launched by RecompLauncher),
  outside the Wine prefix (`$PT5_DATA_DIR/prefix`).
- **Resetting the Wine prefix safely:** run with `--pt5-reset-prefix` to
  recreate only the Wine prefix while leaving saves, settings, mods, and game
  data untouched.
- **POSIX path arguments:** when Linux callers pass POSIX `/...` paths to
  `--game`, `--game-data`, `--executable`, `--elf`, or `--updates`, `AppRun`
  translates them to Wine `Z:\...` paths automatically (`PT5_APPIMAGE_MAP_ARGS=0`
  disables this).
- **Display driver (X11 / XWayland by default):** when `DISPLAY` is set,
  `AppRun` unsets `WAYLAND_DISPLAY` so Wine 11.23 uses `winex11.drv` (XWayland)
  instead of `winewayland.drv` (which can leave the Direct2D launcher window
  unmapped). Set `PT5_WINE_WAYLAND=1` to opt into Wine's native Wayland driver.
- **Fast first-launch shader preparation (`GT5P_DISC_PAIRS=0`):** `AppRun`
  keeps the single-bundle disc shader pass (`dxbc-bundle`), live shader
  interpreter (`[interp]`), and per-race pipeline prewarming enabled, while
  skipping the 93k-item flat-folder PSO pair pre-build (`GT5P_DISC_PAIRS=0`)
  because tens of thousands of `pso_*.bin` files in one folder trigger
  quadratic case-insensitive directory scans in `wineserver` (3–4 hours).
  Set `GT5P_DISC_PAIRS=1` to opt back in.
- **AppImage diagnostic log:** `AppRun` writes `wineboot -u` output and Wine
  `err:` messages to `$PT5_DATA_DIR/logs/appimage.log` (rotating the previous
  run to `appimage.prev.log`), and problem reports automatically include both
  files. Set `PT5_APPIMAGE_LOG=0` to write directly to stderr instead.
- **Read-only mount & rollback switches:** the AppImage sets `PT5_APPIMAGE=1`
  (hiding Windows `.lnk` desktop shortcuts and tagging crash reports;
  `PT5_APPIMAGE=0` restores Windows behaviour) and `PT5_STORAGE_LINK=0` (skips
  NTFS junctions). Upscaler plug-in logs go to `GT5P_ROOT\logs` instead of the
  read-only install directory (`RSX_UPSCALE_LOGS_IN_EXE=1` restores the old
  path). Setup progress rethrows `Failure`/`Cancelled` directly without
  `std::rethrow_exception` (`PT5_PROGRESS_RETHROW_DIRECT=0` restores the old
  path).

### Building an AppImage from a Windows player ZIP

- **GitHub Actions (automatic on release, no Linux machine needed):**
  `.github/workflows/appimage.yml` (**Build Linux AppImage**) triggers
  automatically whenever a GitHub Release is published, builds
  `Project-Tourline-5-v<version>-linux-x86_64.AppImage` from that release's
  Windows player ZIP, runs `--appimage-extract-and-run --pt5-check`,
  smoke-tests the launcher window under Xvfb + Mesa Lavapipe (both a fresh
  prefix and an in-place Wine 11.0 → 11.23 prefix upgrade), and attaches the
  `.AppImage` and `.sha256` directly to the release. You can also run it
  manually via **Actions → Build Linux AppImage → Run workflow** with a
  `release_tag` or `zip_url` (set `attach_to_release` to `true` to upload to
  an existing release).
- **Locally on Linux / WSL2:**
  ```sh
  python3 scripts/release/package_appimage.py \
      --zip project-tourline-5-v0.9.0-windows-x64.zip \
      --output out/Project-Tourline-5-v0.9.0-linux-x86_64.AppImage
  ```
- **Locally on Windows with Docker Desktop:**
  ```powershell
  .venv\Scripts\python scripts\release\package_appimage.py `
      --zip path\to\project-tourline-5-v0.9.0-windows-x64.zip `
      --output out\Project-Tourline-5-v0.9.0-linux-x86_64.AppImage --docker
  ```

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
| Read-only file size check (`cellFs.c`, v0.9.0+) | Skips `fflush` on read-only `/dev_bdvd/` streams (`GT.VOL`) so Wine's `msvcrt_flush_buffer` does not drop buffered AC3 audio reads | `PS3_FS_READ_FLUSH=1` |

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
