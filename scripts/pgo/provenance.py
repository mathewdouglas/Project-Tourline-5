"""Which target a PGO profile belongs to (pgo.py and clean_build.py).

merge writes <profile>.json beside the profile: target, executable identity,
source commit and the raw runs. A raw-count folder carries target.txt. Both are
private, like the profile.
"""
import hashlib
import json
import subprocess
import sys
from pathlib import Path


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def sidecar(profile):
    return Path(f'{profile}.json')


def check_elf(root, target):
    """input/EMAIN.ELF must be the target's pinned executable; returns its SHA-256."""
    pin = json.loads((root / 'config/pt5-player.json').read_text(encoding='utf-8')).get('targets', {}).get(target)
    if not pin:
        sys.exit(f'[pgo] config/pt5-player.json has no identity for {target}')
    elf = root / 'input/EMAIN.ELF'
    digest = sha(elf) if elf.is_file() else 'missing'
    if digest != pin['elf_sha256']:
        sys.exit(f'[pgo] {elf} is not the {target} executable ({digest[:12]})')
    return digest


def mark_raw(folder, target):
    """Say whose counts a raw folder holds; refuse one that already holds another target's."""
    if any(folder.glob('*.profraw')) or (folder / 'target.txt').is_file():
        check_raw(folder, target)
    (folder / 'target.txt').write_text(target + '\n', encoding='ascii')


def check_raw(folder, target):
    """Raw counts of another target are refused. Unmarked folders are 01.04's (older runs)."""
    mark = folder / 'target.txt'
    owner = mark.read_text(encoding='ascii').strip() if mark.is_file() else 'BCUS98114-v104'
    if owner != target:
        sys.exit(f'[pgo] {folder} holds counts of {owner}, not {target}')


def write(profile, root, target, raw):
    def git(*args):
        return subprocess.run(['git', '-C', str(root), *args], capture_output=True, text=True).stdout.strip()
    elf = root / 'input/EMAIN.ELF'
    data = {'target': target, 'profile_sha256': sha(profile), 'elf_sha256': sha(elf) if elf.is_file() else None,
            'commit': git('rev-parse', 'HEAD'), 'dirty': bool(git('status', '--porcelain', '--untracked-files=no')),
            'raw': [{'name': f.name, 'bytes': f.stat().st_size, 'sha256': sha(f)} for f in raw]}
    sidecar(profile).write_text(json.dumps(data, indent=1), encoding='utf-8')


def check_profile(profile, target, required):
    """Refuse a profile of another target, or one changed since it was merged. Returns its record."""
    side = sidecar(profile)
    if not side.is_file():
        if required:
            sys.exit(f'[pgo] {profile} has no {side.name}: a {target} profile needs its provenance')
        return None
    data = json.loads(side.read_text(encoding='utf-8'))
    if data.get('target') != target:
        sys.exit(f'[pgo] {profile} is a {data.get("target")} profile, not {target}')
    if data.get('profile_sha256') != sha(profile):
        sys.exit(f'[pgo] {profile} differs from its provenance record')
    return data
