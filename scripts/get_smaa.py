"""Fetch the pinned SMAA files the renderer's SMAA pass (RSX_AA=smaa) loads at run time.

    python scripts/get_smaa.py [--dest third_party/smaa] [--src <local smaa checkout>]

Downloads SMAA.hlsl, the precomputed area and search textures (AreaTex.h, SearchTex.h) and the
licence from github.com/iryoku/smaa at a pinned commit (MIT). Every file is checked against its
pinned SHA-256. The texture headers are converted to raw bytes: AreaTex.bin (160x560 R8G8) and
SearchTex.bin (64x16 R8). Results go to third_party/smaa/ (gitignored); the build copies them to
<build>/smaa/ beside the exe, where the renderer reads them. Without them SMAA reports
"missing beside the exe" and the scene keeps MSAA.
"""
import argparse
import hashlib
from pathlib import Path
import re
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
COMMIT = '71c806a838bdd7d517df19192a20f0c61b3ca29d'
BASE = 'https://raw.githubusercontent.com/iryoku/smaa/' + COMMIT + '/'
FILES = {
    'LICENSE.txt': '2b848b67ba50ac40b53e11cf1ccdaee2a190ca83b4652cba695a5f1ce81f52ae',
    'SMAA.hlsl': '4db53d92ef0b45661f8450303589ffabce93c352cae4282a6f32dd2b80efbeb9',
    'Textures/AreaTex.h': '1933bf43ce86ba71f7ed5f0fa94b148610c634dc3395b9bc67a817d51ee73af2',
    'Textures/SearchTex.h': '1fac315ab5f87b60083c9b8387af17f056204d3d1bf21500f2acc5b3e8c1a37a',
}
SIZES = {'AreaTex.bin': 160 * 560 * 2, 'SearchTex.bin': 64 * 16}
MAX_FILE = 4 * 1024 * 1024


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def fetch(member, src):
    if src:
        data = (src / member).read_bytes()
    else:
        with urllib.request.urlopen(BASE + member, timeout=120) as r:
            data = r.read(MAX_FILE + 1)
    if len(data) > MAX_FILE:
        raise ValueError(member + ' exceeds the size limit')
    if sha256(data) != FILES[member]:
        raise ValueError(member + ' does not match the pinned digest')
    return data


def table_bytes(header, name, size):
    """The bytes of `static const unsigned char <name>[] = { 0x.., ... };` in a pinned header."""
    text = header.decode('ascii')
    m = re.search(r'\b' + name + r'\s*\[\s*\]\s*=\s*\{(.*?)\};', text, re.S)
    if not m:
        raise ValueError(name + ' table not found')
    out = bytes(int(t, 16) for t in re.findall(r'0x([0-9a-fA-F]{1,2})', m.group(1)))
    if len(out) != size:
        raise ValueError(f'{name}: {len(out)} bytes, expected {size}')
    return out


def outputs(verified):
    return {
        'LICENSE.txt': verified['LICENSE.txt'],
        'SMAA.hlsl': verified['SMAA.hlsl'],
        'AreaTex.bin': table_bytes(verified['Textures/AreaTex.h'], 'areaTexBytes', SIZES['AreaTex.bin']),
        'SearchTex.bin': table_bytes(verified['Textures/SearchTex.h'], 'searchTexBytes', SIZES['SearchTex.bin']),
    }


def installed(dest):
    if not all((dest / n).is_file() for n in ('LICENSE.txt', 'SMAA.hlsl', 'AreaTex.bin', 'SearchTex.bin')):
        return False
    return (sha256((dest / 'SMAA.hlsl').read_bytes()) == FILES['SMAA.hlsl'] and
            sha256((dest / 'LICENSE.txt').read_bytes()) == FILES['LICENSE.txt'] and
            all((dest / n).stat().st_size == s for n, s in SIZES.items()))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dest', type=Path, default=ROOT / 'third_party/smaa')
    ap.add_argument('--src', type=Path, help='copy from a local checkout of the commit instead of downloading')
    a = ap.parse_args()
    if installed(a.dest):
        print('SMAA', COMMIT[:12], 'already in', a.dest)
        return 0
    verified = {}
    for member in FILES:
        print('Fetching', member, flush=True)
        verified[member] = fetch(member, a.src)
    a.dest.mkdir(parents=True, exist_ok=True)
    for name, data in outputs(verified).items():
        out = a.dest / name
        tmp = out.with_name(out.name + '.tmp')
        tmp.write_bytes(data)
        tmp.replace(out)
    (a.dest / 'VERSION.txt').write_text(f'SMAA (iryoku/smaa) {COMMIT}\n{BASE}\n', encoding='ascii')
    print('SMAA', COMMIT[:12], 'in', a.dest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
