"""Fetch the pinned ccache, a compile cache for faster rebuilds. Optional.

    python scripts/get_ccache.py [--zip <already downloaded release zip>] [--dest third_party/ccache]

Downloads the official Windows release from github.com/ccache/ccache (GPL 3, a build tool only: nothing of it goes
into a player package), checks its SHA-256, and extracts ccache.exe into third_party/ccache/ (gitignored). CMake uses
it from the next configure on (-DGT5P_CCACHE=OFF turns it off). The cache is shared by every checkout on the PC, so a
new worktree or a repeated clean build takes the lifted code from it instead of compiling it again. It lives in
%LOCALAPPDATA%\\ccache, 6 GB at most (CCACHE_DIR and CCACHE_MAXSIZE change that); it holds compiled game code, so it
must never be uploaded.
"""
import argparse
import hashlib
from pathlib import Path
import urllib.request
import zipfile
import io

ROOT = Path(__file__).resolve().parents[1]
VERSION = '4.14.4'
NAME = f'ccache-{VERSION}-windows-x86_64'
URL = f'https://github.com/ccache/ccache/releases/download/v{VERSION}/{NAME}.zip'
ZIP_SHA256 = 'e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--zip', type=Path)
    ap.add_argument('--dest', type=Path, default=ROOT / 'third_party/ccache')
    a = ap.parse_args()
    stamp = a.dest / 'version.txt'
    if (a.dest / 'ccache.exe').is_file() and stamp.is_file() and stamp.read_text().strip() == VERSION:
        print(f'ccache {VERSION} is already in {a.dest}')
        return
    data = a.zip.read_bytes() if a.zip else urllib.request.urlopen(URL, timeout=60).read(16 << 20)
    if hashlib.sha256(data).hexdigest() != ZIP_SHA256:
        raise SystemExit(f'ccache zip does not match the pinned {VERSION} digest')
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        exe = z.read(f'{NAME}/ccache.exe')
    a.dest.mkdir(parents=True, exist_ok=True)
    (a.dest / 'ccache.exe').write_bytes(exe)
    stamp.write_text(VERSION + '\n')
    print(f'ccache {VERSION} -> {a.dest}')


if __name__ == '__main__':
    main()
