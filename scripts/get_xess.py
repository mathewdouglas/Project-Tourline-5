"""Fetch the pinned Intel XeSS SDK files the XeSS plug-in builds against.

    python scripts/get_xess.py [--dest third_party/xess] [--src <local SDK checkout>]

Downloads only the files the plug-in needs from the v3.0.2 tag of
github.com/intel/xess (Intel Simplified Software License, LICENSE.txt at the tag):
the xess C/D3D12 headers, Intel's signed libxess.dll, the licence and its third-party notices. Every file
is checked against its pinned SHA-256 and written to third_party/xess/ (gitignored).
With them present CMake builds pt5_upscale_xess.dll and copies libxess.dll beside it.
Without them there is no XeSS plug-in and the renderer reports
"pt5_upscale_xess.dll not found" when XeSS is forced (or falls back to FSR in auto).
"""
import argparse
import hashlib
from pathlib import Path
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
VERSION = 'v3.0.2'
BASE = 'https://raw.githubusercontent.com/intel/xess/' + VERSION + '/'
FILES = {
    'LICENSE.txt': '784be42c39a4a4d03cf85d88e15e59d75828fca773ce45b8dbfffbd7eaf208df',
    'third-party-programs.txt': 'e8d8899dbfc4de0e8ca25560be9358e03c1405d7c956d20a1838c3c709b9b51c',
    'inc/xess/xess.h': '98dc435f5aed252d83a161fc1f86223f20c67eb863214fe3b5cb215a3f6e3319',
    'inc/xess/xess_d3d12.h': 'a582a60c3e39ee6fd6aa4871e23082cfb5ec510f98a19fc04acf7a7edb2f6b6c',
    'bin/libxess.dll': '251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7',
}
MAX_FILE = 128 * 1024 * 1024


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def target(dest, member):
    """Where a member goes: headers keep their xess/ tree under include/, the rest flat."""
    if member.startswith('inc/'):
        return dest / 'include' / member[len('inc/'):]
    return dest / Path(member).name


def installed(dest):
    return all(target(dest, m).is_file() and sha256(target(dest, m).read_bytes()) == d for m, d in FILES.items())


def fetch(member, src):
    if src:
        data = (src / member).read_bytes()
    else:
        req = urllib.request.Request(BASE + member, headers={'User-Agent': 'Project-Tourline-5'})
        with urllib.request.urlopen(req, timeout=180) as r:
            data = r.read(MAX_FILE + 1)
    if len(data) > MAX_FILE:
        raise ValueError(member + ' exceeds the size limit')
    if sha256(data) != FILES[member]:
        raise ValueError(member + ' does not match the pinned ' + VERSION + ' digest')
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dest', type=Path, default=ROOT / 'third_party/xess')
    ap.add_argument('--src', type=Path, help='copy from a local checkout of the tag instead of downloading')
    a = ap.parse_args()
    if installed(a.dest):
        if not (a.dest / 'VERSION.txt').is_file():
            (a.dest / 'VERSION.txt').write_text(f'Intel XeSS SDK {VERSION}\n{BASE}\n', encoding='ascii')
        print('Intel XeSS SDK', VERSION, 'already in', a.dest)
        return 0
    verified = {}
    for member in FILES:
        print('Fetching', member, flush=True)
        verified[member] = fetch(member, a.src)
    for member, data in verified.items():
        out = target(a.dest, member)
        out.parent.mkdir(parents=True, exist_ok=True)
        tmp = out.with_name(out.name + '.tmp')
        tmp.write_bytes(data)
        tmp.replace(out)
    (a.dest / 'VERSION.txt').write_text(f'Intel XeSS SDK {VERSION}\n{BASE}\n', encoding='ascii')
    print('Intel XeSS SDK', VERSION, 'in', a.dest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
