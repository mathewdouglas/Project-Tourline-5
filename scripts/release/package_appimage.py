"""Package a Windows Project Tourline 5 player ZIP into a self-contained Linux x86_64 AppImage.

Bundles the unmodified Windows player ZIP payload alongside pinned upstream
64-bit Wine (Kron4ek staging-tkg-amd64-wow64), VKD3D-Proton (D3D12 -> Vulkan),
DXVK (DXGI/D3D11 -> Vulkan), and the official static AppImage Type 2 runtime.

No game data, decryption keys, or PS3 files ever enter this package.

Usage (on Linux, WSL2, or GitHub Actions ubuntu-22.04):
    python3 scripts/release/package_appimage.py \
        --zip project-tourline-5-v0.8.10-windows-x64.zip \
        --output out/Project-Tourline-5-v0.8.10-x86_64.AppImage

Use --stage-only <dir> to assemble and verify AppDir without mksquashfs
(works on Windows too for offline testing).
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]

# Leading bytes of files that must never be distributed (matches package_player.py).
FORBIDDEN_MAGIC = (b'\x7fELF', b'SCE\x00', b'\x00PSF', b'\x7fPKG', b'SCEUF')

# Pinned immutable upstream Linux runtime components.
COMPONENTS = {
    'wine': {
        'name': 'Wine 11.23 (Kron4ek staging-tkg-amd64-wow64)',
        'version': '11.23-staging-tkg-amd64-wow64',
        'filename': 'wine-11.23-staging-tkg-amd64-wow64.tar.xz',
        'url': 'https://github.com/Kron4ek/Wine-Builds/releases/download/11.23/wine-11.23-staging-tkg-amd64-wow64.tar.xz',
        'sha256': 'ff46fd9db0feeeadef682062eabfece270e3ef5da910a7092725a18505c07ab8',
        'license': 'GNU LGPL-2.1-or-later',
        'source': 'https://github.com/Kron4ek/Wine-Builds/releases/tag/11.23',
    },
    'vkd3d_proton': {
        'name': 'VKD3D-Proton',
        'version': '3.2',
        'filename': 'vkd3d-proton-3.2.tar.zst',
        'url': 'https://github.com/HansKristian-Work/vkd3d-proton/releases/download/v3.2/vkd3d-proton-3.2.tar.zst',
        'sha256': '48c7bec7ce0846d045d97998a66a9d1a34bc7643ef6dae75a3cb81e810d08d9b',
        'license': 'GNU LGPL-2.1-or-later',
        'source': 'https://github.com/HansKristian-Work/vkd3d-proton/releases/tag/v3.2',
    },
    'dxvk': {
        'name': 'DXVK',
        'version': '3.2.1',
        'filename': 'dxvk-3.2.1.tar.gz',
        'url': 'https://github.com/doitsujin/dxvk/releases/download/v3.2.1/dxvk-3.2.1.tar.gz',
        'sha256': '18798917339c189a6b310f7f72a52fb85bbffc3b2c947b7934b5d271e522405c',
        'license': 'zlib License',
        'source': 'https://github.com/doitsujin/dxvk/releases/tag/v3.2.1',
    },
    'runtime': {
        'name': 'AppImage type2-runtime (static x86_64)',
        'version': '20251108',
        'filename': 'runtime-x86_64-20251108',
        'url': 'https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64',
        'sha256': '2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d',
        'license': 'MIT License',
        'source': 'https://github.com/AppImage/type2-runtime/releases/tag/20251108',
    },
}

VKD3D_DLLS = ('d3d12.dll', 'd3d12core.dll')
DXVK_DLLS = ('dxgi.dll', 'd3d11.dll', 'd3d10core.dll')
REQUIRED_ZIP_ENTRIES = ('tourline5.exe', 'gt5.exe', 'release.ini', 'assets/glyphs/textures.txt')

DESKTOP_ENTRY = """[Desktop Entry]
Type=Application
Name=Project Tourline 5
Comment=Gran Turismo 5 PC Recompilation (Linux Wine AppImage)
Exec=AppRun %U
Icon=project-tourline-5
Terminal=false
Categories=Game;Simulation;
StartupNotify=true
"""

APPRUN_TEMPLATE = """#!/bin/sh
set -eu

APPDIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PT5_DIR="$APPDIR/opt/pt5"
WINE_DIR="$APPDIR/opt/wine"
DX_DIR="$APPDIR/opt/dx-layers/x64"

PT5_VERSION="{version}"
DX_STAMP="{dx_stamp}"

# Persistent Linux-native user data (saves, settings, mods, shaders, unpacked game data).
# Honors PT5_DATA_DIR first, then RECOMPLAUNCHER_DATA (when unpacked by RecompLauncher),
# then XDG_DATA_HOME/tourline5. Kept outside WINEPREFIX so resetting the Wine prefix never touches saves.
PT5_DATA_DIR="${{PT5_DATA_DIR:-${{RECOMPLAUNCHER_DATA:-${{XDG_DATA_HOME:-$HOME/.local/share}}/tourline5}}}}"
WINEPREFIX="${{WINEPREFIX:-$PT5_DATA_DIR/prefix}}"
export WINEPREFIX

case "${{1:-}}" in
    --pt5-help)
        cat <<'EOF'
Project Tourline 5 Linux AppImage

Special AppImage flags:
  --pt5-check          Verify bundled Wine/VKD3D-Proton/DXVK/Vulkan setup and exit
  --pt5-reset-prefix   Rebuild the Wine prefix (keeps saves, settings, mods, and game data)
  --pt5-help           Show this message

Launcher flags (passed straight to tourline5.exe):
  --play               Start GT5 directly without opening the launcher window
  --launcher           Always open the launcher window
  --setup              Run setup

Useful environment variables:
  PT5_DATA_DIR         Persistent data folder (default: $RECOMPLAUNCHER_DATA or ~/.local/share/tourline5)
  WINEPREFIX           Wine prefix folder (default: $PT5_DATA_DIR/prefix)
  PT5_WINE_WAYLAND=1   Use Wine's native Wayland driver instead of X11/XWayland
  PT5_UI_D2D_SW=1      Force software Direct2D for the launcher window
  PT5_APPIMAGE_LOG=0   Do not redirect AppImage/Wine stderr to logs/appimage.log
  PT5_APPIMAGE_MAP_ARGS=0  Pass path flags verbatim instead of mapping /... to Z:\\...
  PT5_WINE=0           Disable PT5's automatic Wine adaptations
  PROTON_ENABLE_NVAPI=1  (External Proton only; AppImage defaults to FSR 3.1 on auto)
  WINEDEBUG=...        Override Wine debug channels (default: fixme-all,warn-all,trace-all)
EOF
        exit 0
        ;;
    --pt5-check)
        echo "Project Tourline 5 AppImage v$PT5_VERSION"
        echo "APPDIR:       $APPDIR"
        echo "PT5_DATA_DIR: $PT5_DATA_DIR"
        echo "WINEPREFIX:   $WINEPREFIX"
        echo "DX stack:     $DX_STAMP"
        if [ -x "$WINE_DIR/bin/wine" ]; then
            echo "Wine binary:  $("$WINE_DIR/bin/wine" --version 2>&1 || echo 'present (exec failed)')"
        else
            echo "Wine binary:  MISSING ($WINE_DIR/bin/wine)" >&2
            exit 1
        fi
        for f in tourline5.exe gt5.exe msvcp140.dll msvcp140_atomic_wait.dll vcruntime140.dll vcruntime140_1.dll; do
            if [ ! -f "$PT5_DIR/$f" ]; then
                echo "Missing payload file: $PT5_DIR/$f" >&2
                exit 1
            fi
        done
        for f in d3d12.dll d3d12core.dll dxgi.dll d3d11.dll; do
            if [ ! -f "$DX_DIR/$f" ]; then
                echo "Missing Vulkan translation DLL: $DX_DIR/$f" >&2
                exit 1
            fi
        done
        if [ -f "$WINE_DIR/lib/wine/x86_64-windows/icuuc.dll" ] || [ -f "$WINE_DIR/lib64/wine/x86_64-windows/icuuc.dll" ]; then
            echo "Wine ICU DLL: present (icuuc.dll)"
        else
            echo "Wine ICU DLL: MISSING (icuuc.dll; RPCS3 Qt6 setup needs Wine 11.5+)" >&2
            exit 1
        fi
        icd_found=""
        for d in /usr/share/vulkan/icd.d /etc/vulkan/icd.d /run/host/usr/share/vulkan/icd.d; do
            if [ -d "$d" ] && [ -n "$(ls -A "$d" 2>/dev/null || true)" ]; then
                icd_found="$icd_found $d"
            fi
        done
        if [ -n "$icd_found" ]; then
            echo "Vulkan ICDs: $icd_found"
        else
            echo "Vulkan ICDs:  WARNING: no standard ICD folder found (check Mesa/NVIDIA Vulkan driver)"
        fi
        echo "Check passed."
        exit 0
        ;;
    --pt5-reset-prefix)
        case "$WINEPREFIX" in
            ""|"/"|"$HOME"|"$HOME/")
                echo "Refusing to remove unsafe WINEPREFIX: $WINEPREFIX" >&2
                exit 1
                ;;
        esac
        if [ -x "$WINE_DIR/bin/wineserver" ]; then
            "$WINE_DIR/bin/wineserver" -k 2>/dev/null || true
        fi
        rm -rf "$WINEPREFIX"
        echo "Removed Wine prefix: $WINEPREFIX (saves and game data in $PT5_DATA_DIR were untouched)."
        exit 0
        ;;
esac

mkdir -p "$PT5_DATA_DIR" "$PT5_DATA_DIR/logs" "$WINEPREFIX"

export PATH="$WINE_DIR/bin:$PATH"
export WINELOADER="$WINE_DIR/bin/wine"
export WINESERVER="$WINE_DIR/bin/wineserver"
export WINEARCH="win64"
export WINEFSYNC="${{WINEFSYNC:-1}}"
export WINEESYNC="${{WINEESYNC:-1}}"
export WINEDEBUG="${{WINEDEBUG:-fixme-all,warn-all,trace-all}}"
export DXVK_LOG_LEVEL="${{DXVK_LOG_LEVEL:-none}}"
export VKD3D_DEBUG="${{VKD3D_DEBUG:-none}}"
export WINEDLLOVERRIDES="${{WINEDLLOVERRIDES:-d3d12,d3d12core,dxgi,d3d11,d3d10core=n;msvcp140,msvcp140_atomic_wait,vcruntime140,vcruntime140_1,concrt140=n,b;mscoree,mshtml=}}"

# Wine 11.23's native Wayland driver can leave the D2D1 launcher window unmapped.
# Prefer X11/XWayland whenever DISPLAY is available (PT5_WINE_WAYLAND=1 opts back in).
PT5_ORIG_WAYLAND="${{WAYLAND_DISPLAY:-}}"
if [ -n "${{DISPLAY:-}}" ] && [ -n "$PT5_ORIG_WAYLAND" ] && [ "${{PT5_WINE_WAYLAND:-0}}" != "1" ]; then
    unset WAYLAND_DISPLAY
fi

# AppImage-aware launcher paths: keep install dir strictly read-only.
export PT5_APPIMAGE="${{PT5_APPIMAGE:-1}}"
export PT5_STORAGE_LINK="${{PT5_STORAGE_LINK:-0}}"
# Skip the 93k-item flat-folder PSO pair pre-build under Wine by default:
# VKD3D-Proton/Mesa keep their own Vulkan caches and live [interp]+[race-prewarm]
# handle gameplay, whereas 70k+ pso_*.bin files in one directory trigger O(N^2)
# case-insensitive scans in wineserver (3-4 hours). GT5P_DISC_PAIRS=1 restores it.
export GT5P_DISC_PAIRS="${{GT5P_DISC_PAIRS:-0}}"
if [ -z "${{PT5_LAUNCHER_HOME:-}}" ]; then
    PT5_WIN_DATA="Z:$(printf '%s' "$PT5_DATA_DIR" | tr '/' '\\')"
    export PT5_LAUNCHER_HOME="$PT5_WIN_DATA"
fi
if [ -z "${{GT5P_PICTURE_DIR:-}}" ] && [ -d "$HOME/Pictures" ]; then
    PT5_WIN_PICS="Z:$(printf '%s' "$HOME/Pictures/Tourline 5" | tr '/' '\\')"
    export GT5P_PICTURE_DIR="$PT5_WIN_PICS"
fi

# Capture wineboot and Wine errors in $PT5_DATA_DIR/logs/appimage.log (PT5_APPIMAGE_LOG=0 off).
APPIMAGE_LOG=""
if [ "${{PT5_APPIMAGE_LOG:-1}}" != "0" ]; then
    APPIMAGE_LOG="$PT5_DATA_DIR/logs/appimage.log"
    if [ -f "$APPIMAGE_LOG" ]; then
        cp -f "$APPIMAGE_LOG" "$PT5_DATA_DIR/logs/appimage.prev.log" 2>/dev/null || true
    fi
    {{
        echo "=== Project Tourline 5 AppImage v$PT5_VERSION ==="
        echo "date: $(date -u '+%Y-%m-%dT%H:%M:%SZ' 2>/dev/null || echo unknown)"
        echo "dx_stamp: $DX_STAMP"
        echo "data_dir: $PT5_DATA_DIR"
        echo "wineprefix: $WINEPREFIX"
        echo "display: DISPLAY=${{DISPLAY:-}} WAYLAND_DISPLAY=${{WAYLAND_DISPLAY:-}} (orig_wayland=$PT5_ORIG_WAYLAND)"
        echo "disc_pairs: $GT5P_DISC_PAIRS"
        echo "overrides: $WINEDLLOVERRIDES"
        echo "winedebug: $WINEDEBUG"
    }} > "$APPIMAGE_LOG" 2>/dev/null || APPIMAGE_LOG=""
fi

# Initialize or refresh prefix on first run / AppImage upgrade, then install pinned VKD3D-Proton + DXVK DLLs.
# Serialize with a lock directory and atomic renames so rapid double-clicks never race wineboot or truncate DLLs.
SYS32="$WINEPREFIX/drive_c/windows/system32"
STAMP_FILE="$WINEPREFIX/.pt5-dx-stamp"
INIT_LOCK="$WINEPREFIX/.pt5-init.lock"
if [ ! -f "$WINEPREFIX/system.reg" ] || [ ! -f "$STAMP_FILE" ] || [ "$(cat "$STAMP_FILE" 2>/dev/null || true)" != "$DX_STAMP" ]; then
    waited=0
    while ! mkdir "$INIT_LOCK" 2>/dev/null; do
        if [ "$waited" -ge 60 ]; then
            rmdir "$INIT_LOCK" 2>/dev/null || true
            break
        fi
        sleep 1
        waited=$((waited + 1))
    done
    if [ ! -f "$WINEPREFIX/system.reg" ] || [ ! -f "$STAMP_FILE" ] || [ "$(cat "$STAMP_FILE" 2>/dev/null || true)" != "$DX_STAMP" ]; then
        if [ -n "$APPIMAGE_LOG" ]; then
            echo "[AppRun] running wineboot -u" >> "$APPIMAGE_LOG"
            "$WINE_DIR/bin/wineboot" -u >> "$APPIMAGE_LOG" 2>&1 || echo "[AppRun] wineboot -u exited $?" >> "$APPIMAGE_LOG"
        else
            "$WINE_DIR/bin/wineboot" -u || true
        fi
        "$WINE_DIR/bin/wineserver" -w 2>/dev/null || true
        mkdir -p "$SYS32"
        for dll in "$DX_DIR"/*.dll; do
            [ -f "$dll" ] || continue
            base="$(basename "$dll")"
            cp -f "$dll" "$SYS32/$base.tmp.$$" && mv -f "$SYS32/$base.tmp.$$" "$SYS32/$base"
        done
        printf '%s\n' "$DX_STAMP" > "$STAMP_FILE.tmp.$$" && mv -f "$STAMP_FILE.tmp.$$" "$STAMP_FILE"
    fi
    rmdir "$INIT_LOCK" 2>/dev/null || true
fi

# Map POSIX /... paths passed to launcher path flags (e.g. from RecompLauncher's
# prepare step) into Wine Z:\\... paths. PT5_APPIMAGE_MAP_ARGS=0 passes args verbatim.
pt5_to_win() {{
    case "$1" in
        /*) printf 'Z:%s' "$(printf '%s' "$1" | tr '/' '\\')" ;;
        *)  printf '%s' "$1" ;;
    esac
}}

if [ "${{PT5_APPIMAGE_MAP_ARGS:-1}}" != "0" ] && [ "$#" -gt 0 ]; then
    pt5_next_path=0
    pt5_argc=$#
    while [ "$pt5_argc" -gt 0 ]; do
        arg="$1"
        shift
        pt5_argc=$((pt5_argc - 1))
        if [ "$pt5_next_path" -eq 1 ]; then
            pt5_next_path=0
            set -- "$@" "$(pt5_to_win "$arg")"
            continue
        fi
        case "$arg" in
            --game|--game-data|--executable|--elf|--updates)
                pt5_next_path=1
                set -- "$@" "$arg"
                ;;
            --game=/*|--game-data=/*|--executable=/*|--elf=/*|--updates=/*)
                key="${{arg%%=*}}"
                val="${{arg#*=}}"
                set -- "$@" "$key=$(pt5_to_win "$val")"
                ;;
            *)
                set -- "$@" "$arg"
                ;;
        esac
    done
fi

set +e
if [ -n "$APPIMAGE_LOG" ]; then
    echo "[AppRun] launching tourline5.exe $*" >> "$APPIMAGE_LOG"
    "$WINE_DIR/bin/wine" "$PT5_DIR/tourline5.exe" "$@" >> "$APPIMAGE_LOG" 2>&1
    rc=$?
    echo "[AppRun] tourline5.exe exited $rc" >> "$APPIMAGE_LOG"
else
    "$WINE_DIR/bin/wine" "$PT5_DIR/tourline5.exe" "$@"
    rc=$?
fi
# Wait for Wine background helpers to release the read-only AppImage mount.
"$WINE_DIR/bin/wineserver" -w 2>/dev/null || true
exit $rc
"""

THIRD_PARTY_NOTICE = """Project Tourline 5 — Linux AppImage Third-Party Components
==========================================================

This AppImage bundles the unmodified Project Tourline 5 Windows player release
with the following unmodified upstream open-source runtime components so the
game can run on Linux without manual Wine/Vulkan-layer setup:

1. {wine_name}
   Version: {wine_version}
   Licence: {wine_license}
   Archive: {wine_url}
   SHA-256: {wine_sha256}
   Source:  {wine_source}

2. {vkd3d_name}
   Version: {vkd3d_version}
   Licence: {vkd3d_license}
   Archive: {vkd3d_url}
   SHA-256: {vkd3d_sha256}
   Source:  {vkd3d_source}

3. {dxvk_name}
   Version: {dxvk_version}
   Licence: {dxvk_license}
   Archive: {dxvk_url}
   SHA-256: {dxvk_sha256}
   Source:  {dxvk_source}

4. {runtime_name}
   Version: {runtime_version}
   Licence: {runtime_license}
   Binary:  {runtime_url}
   SHA-256: {runtime_sha256}
   Source:  {runtime_source}

These components are owned by their respective authors and are not covered by
Project Tourline 5's licence. Under the GNU LGPL-2.1, you may extract this
AppImage (--appimage-extract), replace the Wine or VKD3D-Proton files with your
own compatible builds, and run AppRun directly.
"""


def sha256_file(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def verify_pe_x64(path):
    p = Path(path)
    if not p.is_file():
        raise ValueError(f'Missing PE binary: {p}')
    with p.open('rb') as f:
        dos = f.read(64)
        if len(dos) != 64 or dos[:2] != b'MZ':
            raise ValueError(f'Expected a Windows binary: {p}')
        f.seek(int.from_bytes(dos[60:64], 'little'))
        if f.read(6) != b'PE\0\0\x64\x86':
            raise ValueError(f'Expected an x64 PE binary: {p}')
    return p


def fetch_component(key, cache_dir, override=None):
    info = COMPONENTS[key]
    expected = info['sha256']
    if override is not None:
        path = Path(override).resolve()
        if not path.is_file():
            raise ValueError(f'Missing override for {key}: {path}')
        got = sha256_file(path)
        if got != expected:
            raise ValueError(f'{key} SHA-256 mismatch for {path}: got {got}, expected {expected}')
        return path
    cache_dir.mkdir(parents=True, exist_ok=True)
    dst = cache_dir / info['filename']
    if dst.is_file():
        got = sha256_file(dst)
        if got == expected:
            return dst
        raise ValueError(f'Cached {dst} SHA-256 mismatch: got {got}, expected {expected}')
    tmp = dst.with_suffix(dst.suffix + '.partial')
    print(f'[appimage] downloading {info["name"]} ({info["filename"]})...', flush=True)
    req = urllib.request.Request(info['url'], headers={'User-Agent': 'Project-Tourline-5-AppImageBuilder'})
    try:
        with urllib.request.urlopen(req, timeout=180) as r, tmp.open('wb') as f:
            shutil.copyfileobj(r, f, 1 << 20)
        got = sha256_file(tmp)
        if got != expected:
            raise ValueError(f'Downloaded {info["filename"]} SHA-256 mismatch: got {got}, expected {expected}')
        tmp.replace(dst)
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise
    return dst


def safe_extract_zip(zip_path, dest_dir):
    dest = Path(dest_dir).resolve()
    dest.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(zip_path) as z:
        names = set(z.namelist())
        for req in REQUIRED_ZIP_ENTRIES:
            if req not in names:
                raise ValueError(f'Player ZIP missing required entry: {req}')
        for info in z.infolist():
            name = info.filename
            if name.startswith('/') or name.startswith('\\') or '..' in Path(name).parts:
                raise ValueError(f'Unsafe path in player ZIP: {name}')
            if info.is_dir():
                (dest / name).mkdir(parents=True, exist_ok=True)
                continue
            with z.open(info) as src:
                head = src.read(8)
                if any(head.startswith(m) for m in FORBIDDEN_MAGIC):
                    raise ValueError(f'Refusing game-format file in player ZIP: {name}')
                target = (dest / name).resolve()
                if dest not in target.parents:
                    raise ValueError(f'ZIP entry escapes destination: {name}')
                target.parent.mkdir(parents=True, exist_ok=True)
                with target.open('wb') as out:
                    out.write(head)
                    shutil.copyfileobj(src, out, 1 << 20)


def extract_tar(archive_path, dest_dir):
    """Extract .tar, .tar.gz, .tar.xz, or .tar.zst safely into dest_dir."""
    archive = Path(archive_path)
    dest = Path(dest_dir).resolve()
    dest.mkdir(parents=True, exist_ok=True)
    if archive.name.endswith('.tar.zst'):
        # Python's stdlib tarfile does not natively decode zstd; use tar --zstd or zstd pipe.
        zstd = shutil.which('zstd')
        tar_bin = shutil.which('tar')
        if tar_bin and zstd:
            p1 = subprocess.Popen([zstd, '-dc', str(archive)], stdout=subprocess.PIPE)
            try:
                r = subprocess.run([tar_bin, '-xf', '-', '-C', str(dest)], stdin=p1.stdout, check=False)
                p1.stdout.close()
                rc1 = p1.wait()
            except BaseException:
                p1.kill()
                p1.wait()
                raise
            if rc1 != 0 or r.returncode != 0:
                raise ValueError(f'Failed to extract zstd tarball {archive} (zstd={rc1}, tar={r.returncode})')
            return
        try:
            import zstandard  # type: ignore
        except ImportError as exc:
            raise ValueError(f'Cannot extract {archive.name}: install zstd + tar (or Python zstandard)') from exc
        with archive.open('rb') as raw, zstandard.ZstdDecompressor().stream_reader(raw) as zr:
            with tarfile.open(fileobj=zr, mode='r|*') as tf:
                _extract_tarfile_safe(tf, dest)
        return
    with tarfile.open(archive, 'r:*') as tf:
        _extract_tarfile_safe(tf, dest)


def _extract_tarfile_safe(tf, dest):
    for m in tf:
        p = Path(m.name)
        if p.is_absolute() or '..' in p.parts:
            raise ValueError(f'Unsafe tar member path: {m.name}')
        if m.issym() or m.islnk():
            if Path(m.linkname).is_absolute():
                raise ValueError(f'Unsafe absolute link in tar: {m.name} -> {m.linkname}')
        if hasattr(tarfile, 'data_filter'):
            tf.extract(m, dest, filter='tar')
        else:
            tf.extract(m, dest)


def single_top_dir(path):
    entries = [p for p in Path(path).iterdir() if not p.name.startswith('.')]
    if len(entries) == 1 and entries[0].is_dir():
        return entries[0]
    return Path(path)


def version_from_release_ini(pt5_dir):
    ini = Path(pt5_dir) / 'release.ini'
    if ini.is_file():
        m = re.search(r'^port_version\s*=\s*(\S+)', ini.read_text(encoding='utf-8', errors='replace'), re.M)
        if m:
            return m.group(1)
    cmake = ROOT / 'CMakeLists.txt'
    if cmake.is_file():
        m = re.search(r'project\(\s*\S+\s+VERSION\s+(\d+\.\d+\.\d+)', cmake.read_text(encoding='utf-8'))
        if m:
            return m.group(1)
    return '0.0.0'


def collect_dx_dlls(src_root, dll_names, dst_dir):
    root = single_top_dir(src_root)
    x64 = root / 'x64'
    if not x64.is_dir():
        raise ValueError(f'Expected x64/ folder inside {root}')
    dst_dir.mkdir(parents=True, exist_ok=True)
    for name in dll_names:
        src = verify_pe_x64(x64 / name)
        shutil.copy2(src, dst_dir / name)


def assemble_appdir(appdir, player_zip, wine_archive, vkd3d_archive, dxvk_archive):
    appdir = Path(appdir).resolve()
    if appdir.exists() and any(appdir.iterdir()):
        raise ValueError(f'Refusing to populate non-empty AppDir: {appdir}')
    appdir.mkdir(parents=True, exist_ok=True)

    pt5_dir = appdir / 'opt' / 'pt5'
    safe_extract_zip(player_zip, pt5_dir)
    version = version_from_release_ini(pt5_dir)

    with tempfile.TemporaryDirectory(prefix='pt5-ai-unpack-') as td:
        tmp = Path(td)

        # Wine (x86_64 portable).
        wine_tmp = tmp / 'wine'
        extract_tar(wine_archive, wine_tmp)
        wine_src = single_top_dir(wine_tmp)
        wine_dst = appdir / 'opt' / 'wine'
        shutil.move(str(wine_src), str(wine_dst))
        if not (wine_dst / 'bin' / 'wine').exists() or not (wine_dst / 'bin' / 'wineserver').exists():
            raise ValueError(f'Extracted Wine archive lacks bin/wine or bin/wineserver: {wine_dst}')
        if not ((wine_dst / 'lib/wine/x86_64-windows/icuuc.dll').is_file() or (wine_dst / 'lib64/wine/x86_64-windows/icuuc.dll').is_file()):
            raise ValueError(f'Extracted Wine archive lacks x86_64-windows/icuuc.dll (required by RPCS3 Qt6 setup): {wine_dst}')

        # VKD3D-Proton & DXVK x64 DLLs.
        dx_dst = appdir / 'opt' / 'dx-layers' / 'x64'
        vkd3d_tmp = tmp / 'vkd3d'
        extract_tar(vkd3d_archive, vkd3d_tmp)
        collect_dx_dlls(vkd3d_tmp, VKD3D_DLLS, dx_dst)

        dxvk_tmp = tmp / 'dxvk'
        extract_tar(dxvk_archive, dxvk_tmp)
        collect_dx_dlls(dxvk_tmp, DXVK_DLLS, dx_dst)

    # Embed recomplauncher.json at the AppDir root (RecompLauncher reads /recomplauncher.json from type-2 AppImages).
    rl_src = pt5_dir / 'recomplauncher.json'
    if not rl_src.is_file():
        rl_src = ROOT / 'launcher' / 'recomplauncher.json'
    if rl_src.is_file():
        shutil.copy2(rl_src, appdir / 'recomplauncher.json')

    # Icon + .desktop entry.
    icon_src = ROOT / 'assets' / 'branding' / 'pt5-logo.png'
    if not icon_src.is_file():
        raise ValueError(f'Missing branding icon: {icon_src}')
    shutil.copy2(icon_src, appdir / 'project-tourline-5.png')
    shutil.copy2(icon_src, appdir / '.DirIcon')
    (appdir / 'project-tourline-5.desktop').write_bytes(DESKTOP_ENTRY.replace('\r\n', '\n').encode('utf-8'))

    # Third-party notices for bundled Linux components.
    lic_dir = appdir / 'opt' / 'licenses'
    lic_dir.mkdir(parents=True, exist_ok=True)
    notice = THIRD_PARTY_NOTICE.format(
        wine_name=COMPONENTS['wine']['name'], wine_version=COMPONENTS['wine']['version'],
        wine_license=COMPONENTS['wine']['license'], wine_url=COMPONENTS['wine']['url'],
        wine_sha256=COMPONENTS['wine']['sha256'], wine_source=COMPONENTS['wine']['source'],
        vkd3d_name=COMPONENTS['vkd3d_proton']['name'], vkd3d_version=COMPONENTS['vkd3d_proton']['version'],
        vkd3d_license=COMPONENTS['vkd3d_proton']['license'], vkd3d_url=COMPONENTS['vkd3d_proton']['url'],
        vkd3d_sha256=COMPONENTS['vkd3d_proton']['sha256'], vkd3d_source=COMPONENTS['vkd3d_proton']['source'],
        dxvk_name=COMPONENTS['dxvk']['name'], dxvk_version=COMPONENTS['dxvk']['version'],
        dxvk_license=COMPONENTS['dxvk']['license'], dxvk_url=COMPONENTS['dxvk']['url'],
        dxvk_sha256=COMPONENTS['dxvk']['sha256'], dxvk_source=COMPONENTS['dxvk']['source'],
        runtime_name=COMPONENTS['runtime']['name'], runtime_version=COMPONENTS['runtime']['version'],
        runtime_license=COMPONENTS['runtime']['license'], runtime_url=COMPONENTS['runtime']['url'],
        runtime_sha256=COMPONENTS['runtime']['sha256'], runtime_source=COMPONENTS['runtime']['source'],
    )
    (lic_dir / 'APPIMAGE-THIRD-PARTY-NOTICE.txt').write_bytes(notice.replace('\r\n', '\n').encode('utf-8'))

    # AppRun (MUST be Unix LF and executable).
    dx_stamp = f'vkd3d-proton-{COMPONENTS["vkd3d_proton"]["version"]}+dxvk-{COMPONENTS["dxvk"]["version"]}+wine-{COMPONENTS["wine"]["version"]}'
    apprun_text = APPRUN_TEMPLATE.format(version=version, dx_stamp=dx_stamp).replace('\r\n', '\n')
    apprun = appdir / 'AppRun'
    apprun.write_bytes(apprun_text.encode('utf-8'))
    try:
        os.chmod(apprun, 0o755)
    except OSError:
        pass
    return version


def build_appimage_from_appdir(appdir, runtime_bin, output_path):
    mksquashfs = shutil.which('mksquashfs')
    if not mksquashfs:
        raise ValueError('mksquashfs not found in PATH (install squashfs-tools on Linux/WSL2, or use --stage-only)')
    rt = Path(runtime_bin).resolve()
    rt_bytes = rt.read_bytes()
    if rt_bytes[:4] != b'\x7fELF':
        raise ValueError(f'Expected ELF AppImage runtime: {rt}')

    output = Path(output_path).resolve()
    if output.exists():
        raise ValueError(f'Refusing to overwrite existing output: {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_suffix(output.suffix + '.partial')
    if partial.exists():
        raise ValueError(f'Previous partial AppImage exists: {partial}')

    with tempfile.TemporaryDirectory(prefix='pt5-ai-sqfs-') as td:
        sqfs = Path(td) / 'appdir.squashfs'
        # Prefer zstd compression (smaller + faster mount); fall back to gzip if mksquashfs lacks zstd.
        cmd = [mksquashfs, str(appdir), str(sqfs), '-root-owned', '-noappend', '-comp', 'zstd', '-Xcompression-level', '15']
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            cmd = [mksquashfs, str(appdir), str(sqfs), '-root-owned', '-noappend', '-comp', 'gzip']
            r2 = subprocess.run(cmd, capture_output=True, text=True)
            if r2.returncode != 0:
                raise ValueError(f'mksquashfs failed:\n{r.stderr}\n{r2.stderr}')

        try:
            with partial.open('wb') as out:
                out.write(rt_bytes)
                with sqfs.open('rb') as src:
                    shutil.copyfileobj(src, out, 1 << 20)
            # Sanity-check final Type 2 AppImage layout: ELF at 0, SquashFS 'hsqs' at len(runtime).
            with partial.open('rb') as check:
                if check.read(4) != b'\x7fELF':
                    raise ValueError('Generated AppImage missing ELF header')
                check.seek(len(rt_bytes))
                if check.read(4) != b'hsqs':
                    raise ValueError('Generated AppImage missing SquashFS superblock at runtime offset')
            os.chmod(partial, stat.S_IRWXU | stat.S_IRGRP | stat.S_IXGRP | stat.S_IROTH | stat.S_IXOTH)
            partial.rename(output)
        except BaseException:
            partial.unlink(missing_ok=True)
            raise

    digest = sha256_file(output)
    (output.parent / (output.name + '.sha256')).write_text(f'{digest}  {output.name}\n', encoding='utf-8')
    print(f'Created {output}: {output.stat().st_size:,} bytes')
    print(f'SHA-256 {digest}')
    return output, digest


def build_in_docker(args):
    """Run this script inside an ubuntu:22.04 container so Windows hosts can build .AppImage."""
    docker = shutil.which('docker')
    if not docker:
        raise ValueError('docker not found in PATH (start Docker Desktop or run on Linux/WSL2)')
    if not args.output:
        raise ValueError('--docker requires --output')
    player_zip = args.zip.resolve()
    if not player_zip.is_file():
        raise ValueError(f'Missing player ZIP: {player_zip}')
    output = args.output.resolve()
    if output.exists():
        raise ValueError(f'Refusing to overwrite existing output: {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    cache = args.cache_dir.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    inner_cmd = (
        'set -eu; '
        'apt-get update -qq && '
        'DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends '
        'python3 squashfs-tools zstd xz-utils ca-certificates >/dev/null && '
        f'python3 /repo/scripts/release/package_appimage.py '
        f'--zip /in/{player_zip.name} '
        f'--cache-dir /cache '
        f'--output /out/{output.name}'
    )
    cmd = [
        docker, 'run', '--rm',
        '-v', f'{ROOT}:/repo:ro',
        '-v', f'{player_zip.parent}:/in:ro',
        '-v', f'{cache}:/cache',
        '-v', f'{output.parent}:/out',
        'ubuntu:22.04', 'sh', '-c', inner_cmd,
    ]
    r = subprocess.run(cmd)
    if r.returncode != 0:
        raise ValueError(f'Docker AppImage build failed with exit code {r.returncode}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--zip', required=True, type=Path, help='Completed Windows player ZIP')
    ap.add_argument('--output', type=Path, help='Output .AppImage path')
    ap.add_argument('--stage-only', type=Path, help='Assemble AppDir here and stop (no mksquashfs required)')
    ap.add_argument('--docker', action='store_true', help='Run the Linux packaging step in an ubuntu:22.04 Docker container')
    ap.add_argument('--cache-dir', type=Path, default=ROOT / 'scratch' / 'appimage-cache',
                    help='Cache folder for downloaded pinned upstream archives')
    ap.add_argument('--wine-archive', type=Path, help='Local pinned Wine tar.xz override')
    ap.add_argument('--vkd3d-archive', type=Path, help='Local pinned VKD3D-Proton tar.zst override')
    ap.add_argument('--dxvk-archive', type=Path, help='Local pinned DXVK tar.gz override')
    ap.add_argument('--runtime-bin', type=Path, help='Local pinned AppImage type2-runtime override')
    args = ap.parse_args()

    if args.docker:
        build_in_docker(args)
        return

    if not args.output and not args.stage_only:
        ap.error('Supply --output and/or --stage-only')

    player_zip = args.zip.resolve()
    if not player_zip.is_file():
        raise ValueError(f'Missing player ZIP: {player_zip}')

    wine = fetch_component('wine', args.cache_dir, args.wine_archive)
    vkd3d = fetch_component('vkd3d_proton', args.cache_dir, args.vkd3d_archive)
    dxvk = fetch_component('dxvk', args.cache_dir, args.dxvk_archive)

    if args.stage_only:
        ver = assemble_appdir(args.stage_only, player_zip, wine, vkd3d, dxvk)
        print(f'Staged AppDir for v{ver} at {args.stage_only.resolve()}')
        if not args.output:
            return
        runtime = fetch_component('runtime', args.cache_dir, args.runtime_bin)
        build_appimage_from_appdir(args.stage_only, runtime, args.output)
        return

    runtime = fetch_component('runtime', args.cache_dir, args.runtime_bin)
    with tempfile.TemporaryDirectory(prefix='pt5-appdir-') as td:
        appdir = Path(td) / 'AppDir'
        assemble_appdir(appdir, player_zip, wine, vkd3d, dxvk)
        build_appimage_from_appdir(appdir, runtime, args.output)


if __name__ == '__main__':
    try:
        main()
    except ValueError as e:
        sys.exit(f'package_appimage.py: {e}')
