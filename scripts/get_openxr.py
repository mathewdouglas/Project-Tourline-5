"""Fetch the pinned Khronos OpenXR SDK C headers used by the VR backend (RSX_VR=1).

    python scripts/get_openxr.py [--dest third_party/openxr] [--src <local OpenXR-SDK checkout>]

Downloads the OpenXR 1.1.67 headers (openxr.h, openxr_platform.h,
openxr_platform_defines.h, openxr_reflection.h) and LICENSE from
github.com/KhronosGroup/OpenXR-SDK at a pinned commit (Apache-2.0). Every file
is checked against its pinned SHA-256. Results go to third_party/openxr/
(gitignored). The OpenXR loader DLL is loaded dynamically at run time only when
RSX_VR=1, so non-VR builds and runs have zero OpenXR runtime dependency.
"""
import argparse
import hashlib
from pathlib import Path
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
RELEASE = 'release-1.1.67'
COMMIT = '955db1688a7e783c24a3a6bf48f9ebef203715b9'
BASE = 'https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK/' + COMMIT + '/'
FILES = {
    'LICENSE': 'cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30',
    'include/openxr/openxr.h': '81966f81935c7a6f48d5215656379cf7c7bd7b87c20d17e8fc3e187009ae5287',
    'include/openxr/openxr_platform.h': '7129703f4448d70c93cba60bb8d9ee32499e8642822f9a824b701d2a8e80958d',
    'include/openxr/openxr_platform_defines.h': 'a458ba5777415f2de518fdcdcc87fcf8651ba0468c9f69a101378672aad80946',
    'include/openxr/openxr_reflection.h': '3820da272d435dc932490212254c84bced81ea1585676cb08d3241bd813a7a99',
}
MAX_FILE = 4 * 1024 * 1024


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def fetch(member, src):
    if src:
        data = (src / member).read_bytes()
    else:
        req = urllib.request.Request(BASE + member, headers={'User-Agent': 'Project-Tourline-5'})
        with urllib.request.urlopen(req, timeout=120) as r:
            data = r.read(MAX_FILE + 1)
    if len(data) > MAX_FILE:
        raise ValueError(member + ' exceeds the size limit')
    if sha256(data) != FILES[member]:
        raise ValueError(member + ' does not match the pinned digest')
    return data


def installed(dest):
    for member, digest in FILES.items():
        p = dest / member
        if not p.is_file() or sha256(p.read_bytes()) != digest:
            return False
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dest', type=Path, default=ROOT / 'third_party/openxr')
    ap.add_argument('--src', type=Path, help='copy from a local checkout of the commit instead of downloading')
    a = ap.parse_args()
    if installed(a.dest):
        print('OpenXR SDK', RELEASE, COMMIT[:12], 'already in', a.dest)
        return 0
    verified = {}
    for member in FILES:
        print('Fetching', member, flush=True)
        verified[member] = fetch(member, a.src)
    for member, data in verified.items():
        out = a.dest / member
        out.parent.mkdir(parents=True, exist_ok=True)
        tmp = out.with_name(out.name + '.tmp')
        tmp.write_bytes(data)
        tmp.replace(out)
    (a.dest / 'VERSION.txt').write_text(f'OpenXR-SDK {RELEASE} ({COMMIT})\n{BASE}\n', encoding='ascii')
    print('OpenXR SDK', RELEASE, COMMIT[:12], 'in', a.dest)
    return 0


if __name__ == '__main__':
    sys.exit(main())
