"""Fetch the pinned AMD FidelityFX SDK files the FSR plug-in builds against.

    python scripts/get_fidelityfx.py [--dest third_party/fidelityfx] [--src <local SDK checkout>]

Downloads only the files the plug-in needs from the v1.1.4 tag of
github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK (MIT, LICENSE.txt at the tag): the ffx-api
headers, AMD's signed amd_fidelityfx_dx12.dll (FSR 3.1.4, upscaling and frame generation) and the licence. Every file is checked
against its pinned SHA-256 and written to third_party/fidelityfx/ (gitignored). With them present
CMake builds pt5_upscale_fsr.dll and copies the AMD DLL beside it. Without them there is no FSR
plug-in and the renderer reports "pt5_upscale_fsr.dll not found" when FSR is chosen.
"""
import argparse
import hashlib
from pathlib import Path
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
VERSION = 'v1.1.4'
BASE = 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/' + VERSION + '/'
FILES = {
    'LICENSE.txt': '82cf74fc23885107c7f69249ac3f1dac55898ff68320eb2c753984cae6b2d78a',
    'PrebuiltSignedDLL/amd_fidelityfx_dx12.dll': '12a5081257ec95b0b53ad51b4a87fb3c03f97fe0bbb59f9496968f8d50ef93a6',
    'ffx-api/include/ffx_api/ffx_api.h': '408b4203545e8299ed188fbb1d9ddfe0932b73ea6e8b14fe10edcf1f45771561',
    'ffx-api/include/ffx_api/ffx_api_types.h': 'dee2782813d22047c068e0fb27d1347324f8ce79d280a4672848b3b294cb12fe',
    'ffx-api/include/ffx_api/ffx_api_loader.h': '7be51b7bf1e640b84c0c7f22a9db50a6816debce3755b51224e56c89501659c3',
    'ffx-api/include/ffx_api/ffx_upscale.h': '1155bcdcea9c10e6a95507bc9422ca062a853ac84250f0b09a637a66836b3ac1',
    'ffx-api/include/ffx_api/ffx_framegeneration.h': '344936dccf49267d4421d1d74dc6db617d0a83c5a9f5991841325e812a38f127',
    'ffx-api/include/ffx_api/dx12/ffx_api_dx12.h': '215804fba316acb81d2c463b6bbce36c53cc63465c15b8c9858554c8111fae24',
}
MAX_FILE = 32 * 1024 * 1024


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def target(dest, member):
    """Where a member goes: headers keep their ffx_api/ tree under include/, the rest flat."""
    if member.startswith('ffx-api/include/'):
        return dest / 'include' / member[len('ffx-api/include/'):]
    return dest / Path(member).name


def installed(dest):
    return all(target(dest, m).is_file() and sha256(target(dest, m).read_bytes()) == d for m, d in FILES.items())


def fetch(member, src):
    if src:
        data = (src / member).read_bytes()
    else:
        with urllib.request.urlopen(BASE + member, timeout=120) as r:
            data = r.read(MAX_FILE + 1)
    if len(data) > MAX_FILE:
        raise ValueError(member + ' exceeds the size limit')
    if sha256(data) != FILES[member]:
        raise ValueError(member + ' does not match the pinned ' + VERSION + ' digest')
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dest', type=Path, default=ROOT / 'third_party/fidelityfx')
    ap.add_argument('--src', type=Path, help='copy from a local checkout of the tag instead of downloading')
    a = ap.parse_args()
    if installed(a.dest):
        print('FidelityFX SDK', VERSION, 'already in', a.dest)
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
    (a.dest / 'VERSION.txt').write_text(f'AMD FidelityFX SDK {VERSION} (FSR 3.1.4)\n{BASE}\n', encoding='ascii')
    print('FidelityFX SDK', VERSION, 'in', a.dest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
