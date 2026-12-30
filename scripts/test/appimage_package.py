"""Offline tests for scripts/release/package_appimage.py without network or Linux."""
import copy
import hashlib
import importlib.util
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('package_appimage', ROOT / 'scripts/release/package_appimage.py')
pkg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pkg)


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def make_pe_x64():
    pe = bytearray(134)
    pe[:2] = b'MZ'
    pe[60:64] = (128).to_bytes(4, 'little')
    pe[128:134] = b'PE\0\0\x64\x86'
    return bytes(pe)


def make_tar_gz(path, files):
    with tarfile.open(path, 'w:gz') as tf:
        for name, data in files.items():
            info = tarfile.TarInfo(name=name)
            info.size = len(data)
            if name.endswith(('/wine', '/wineserver')):
                info.mode = 0o755
            import io
            tf.addfile(info, io.BytesIO(data))


def make_player_zip(path, extra=None):
    pe = make_pe_x64()
    entries = {
        'tourline5.exe': pe,
        'gt5.exe': pe,
        'msvcp140.dll': pe,
        'msvcp140_atomic_wait.dll': pe,
        'vcruntime140.dll': pe,
        'vcruntime140_1.dll': pe,
        'release.ini': b'[release]\nport_version=0.8.10\n',
        'assets/glyphs/textures.txt': b'synthetic\n',
    }
    if extra:
        entries.update(extra)
    with zipfile.ZipFile(path, 'w') as z:
        for name, data in entries.items():
            z.writestr(name, data)


def find_posix_sh():
    for cand in (shutil.which('sh'), r'C:\Program Files\Git\bin\sh.exe', r'C:\Program Files\Git\usr\bin\sh.exe'):
        if cand and Path(cand).is_file():
            return cand
    return None


def main():
    pe = make_pe_x64()
    with tempfile.TemporaryDirectory(prefix='appimage-test-') as td:
        work = Path(td)
        player_zip = work / 'player.zip'
        make_player_zip(player_zip)

        wine_tar = work / 'wine-test.tar.gz'
        make_tar_gz(wine_tar, {
            'wine-11.23-test/bin/wine': b'#!/bin/sh\necho wine-11.23\n',
            'wine-11.23-test/bin/wineserver': b'#!/bin/sh\nexit 0\n',
            'wine-11.23-test/lib/wine/x86_64-unix/ntdll.so': b'stub',
            'wine-11.23-test/lib/wine/x86_64-windows/icuuc.dll': pe,
        })
        vkd3d_tar = work / 'vkd3d-test.tar.gz'
        make_tar_gz(vkd3d_tar, {
            'vkd3d-proton-3.2/x64/d3d12.dll': pe,
            'vkd3d-proton-3.2/x64/d3d12core.dll': pe,
        })
        dxvk_tar = work / 'dxvk-test.tar.gz'
        make_tar_gz(dxvk_tar, {
            'dxvk-3.2.1/x64/dxgi.dll': pe,
            'dxvk-3.2.1/x64/d3d11.dll': pe,
            'dxvk-3.2.1/x64/d3d10core.dll': pe,
        })
        runtime_bin = work / 'runtime-x86_64'
        runtime_bin.write_bytes(b'\x7fELF' + b'\0' * 124)

        comps = copy.deepcopy(pkg.COMPONENTS)
        comps['wine']['sha256'] = sha256(wine_tar)
        comps['vkd3d_proton']['sha256'] = sha256(vkd3d_tar)
        comps['dxvk']['sha256'] = sha256(dxvk_tar)
        comps['runtime']['sha256'] = sha256(runtime_bin)

        # 1. Stage AppDir cleanly and check all outputs.
        appdir = work / 'AppDir'
        with patch.object(pkg, 'COMPONENTS', comps):
            assert pkg.fetch_component('wine', work / 'cache', wine_tar) == wine_tar.resolve()
            ver = pkg.assemble_appdir(appdir, player_zip, wine_tar, vkd3d_tar, dxvk_tar)
        assert ver == '0.8.10', ver

        apprun = appdir / 'AppRun'
        apprun_bytes = apprun.read_bytes()
        assert b'\r\n' not in apprun_bytes, 'AppRun MUST use Unix LF line endings'
        apprun_text = apprun_bytes.decode('utf-8')
        assert apprun_text.startswith('#!/bin/sh\n')
        assert 'PT5_APPIMAGE=' in apprun_text
        assert 'PT5_LAUNCHER_HOME=' in apprun_text
        assert 'PT5_STORAGE_LINK=' in apprun_text
        assert 'msvcp140_atomic_wait.dll' in apprun_text
        assert 'msvcp140,msvcp140_atomic_wait,vcruntime140,vcruntime140_1,concrt140=n,b' in apprun_text
        assert 'icuuc.dll' in apprun_text
        assert 'PT5_APPIMAGE_LOG' in apprun_text and 'appimage.log' in apprun_text
        assert 'PT5_WINE_WAYLAND' in apprun_text and 'unset WAYLAND_DISPLAY' in apprun_text
        assert 'GT5P_DISC_PAIRS=' in apprun_text
        assert 'RECOMPLAUNCHER_DATA' in apprun_text
        assert 'PT5_APPIMAGE_MAP_ARGS' in apprun_text
        assert '.pt5-init.lock' in apprun_text and '.tmp.$$' in apprun_text
        assert '--pt5-check' in apprun_text and '--pt5-reset-prefix' in apprun_text

        sh = find_posix_sh()
        if sh:
            r = subprocess.run([sh, '-n', str(apprun)], capture_output=True, text=True)
            assert r.returncode == 0, f'AppRun syntax check failed:\n{r.stderr}'

        desktop = (appdir / 'project-tourline-5.desktop').read_bytes()
        assert b'\r\n' not in desktop
        assert b'Name=Project Tourline 5\n' in desktop
        assert (appdir / 'project-tourline-5.png').read_bytes().startswith(b'\x89PNG\r\n\x1a\n')
        assert (appdir / '.DirIcon').read_bytes() == (appdir / 'project-tourline-5.png').read_bytes()
        assert (appdir / 'recomplauncher.json').is_file(), 'missing embedded recomplauncher.json at AppDir root'
        for dll in pkg.VKD3D_DLLS + pkg.DXVK_DLLS:
            assert (appdir / 'opt/dx-layers/x64' / dll).is_file(), f'missing {dll}'
        notice = (appdir / 'opt/licenses/APPIMAGE-THIRD-PARTY-NOTICE.txt').read_text(encoding='utf-8')
        assert 'GNU LGPL-2.1' in notice and 'VKD3D-Proton' in notice and 'DXVK' in notice

        # 2. Refusal paths: SHA-256 mismatch, game-format ELF in ZIP, path traversal, non-empty AppDir.
        try:
            pkg.fetch_component('wine', work / 'cache', wine_tar)  # real pinned hash != synthetic tar
            raise AssertionError('Expected SHA-256 mismatch refusal')
        except ValueError as e:
            assert 'SHA-256 mismatch' in str(e), str(e)

        bad_zip = work / 'bad-elf.zip'
        make_player_zip(bad_zip, extra={'sneaky.bin': b'\x7fELF\x02\x02game'})
        try:
            pkg.safe_extract_zip(bad_zip, work / 'out-elf')
            raise AssertionError('Expected FORBIDDEN_MAGIC refusal')
        except ValueError as e:
            assert 'game-format' in str(e), str(e)

        trav_zip = work / 'trav.zip'
        make_player_zip(trav_zip, extra={'../escape.txt': b'nope'})
        try:
            pkg.safe_extract_zip(trav_zip, work / 'out-trav')
            raise AssertionError('Expected path traversal refusal')
        except ValueError as e:
            assert 'Unsafe path' in str(e), str(e)

        try:
            pkg.assemble_appdir(appdir, player_zip, wine_tar, vkd3d_tar, dxvk_tar)
            raise AssertionError('Expected non-empty AppDir refusal')
        except ValueError as e:
            assert 'non-empty' in str(e), str(e)

        bad_wine = work / 'wine-no-icu.tar.gz'
        make_tar_gz(bad_wine, {
            'wine-11.0-test/bin/wine': b'#!/bin/sh\necho wine-11.0\n',
            'wine-11.0-test/bin/wineserver': b'#!/bin/sh\nexit 0\n',
        })
        try:
            pkg.assemble_appdir(work / 'AppDir-no-icu', player_zip, bad_wine, vkd3d_tar, dxvk_tar)
            raise AssertionError('Expected missing icuuc.dll refusal')
        except ValueError as e:
            assert 'icuuc.dll' in str(e), str(e)

        # 3. Synthetic Type 2 AppImage concatenation check (stubbing mksquashfs to emit 'hsqs' header).
        def fake_run(cmd, **kw):
            Path(cmd[2]).write_bytes(b'hsqs' + b'S' * 60)
            return subprocess.CompletedProcess(cmd, 0, '', '')

        out_ai = work / 'Project-Tourline-5-v0.8.10-x86_64.AppImage'
        with patch.object(pkg.shutil, 'which', return_value='mksquashfs'), \
             patch.object(pkg.subprocess, 'run', side_effect=fake_run):
            out_path, digest = pkg.build_appimage_from_appdir(appdir, runtime_bin, out_ai)
        assert out_path == out_ai.resolve()
        blob = out_ai.read_bytes()
        assert blob[:4] == b'\x7fELF' and blob[128:132] == b'hsqs'
        assert (work / (out_ai.name + '.sha256')).read_text(encoding='utf-8').startswith(digest + '  ')

        # 4. Verify all 4 real pinned components have well-formed 64-hex SHA-256s and HTTPS URLs.
        for key, info in pkg.COMPONENTS.items():
            assert info['url'].startswith('https://github.com/'), key
            assert len(info['sha256']) == 64 and all(c in '0123456789abcdef' for c in info['sha256']), key

    print('PASS: AppImage staging, AppRun LF/sh-n syntax, notices, refusal paths, and Type-2 layout')


if __name__ == '__main__':
    main()
