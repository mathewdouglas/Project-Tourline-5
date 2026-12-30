"""Every switch the documents promise is read by the code.

    python scripts/test/switches_exist.py

v0.8.12 named RSX_VPIB_MB as the way back from a change, but the line that reads it had never got into the renderer.
Checked: the table "Current defaults" in AGENTS.md and the table "Going back" in the newest release notes. The name has
to be a string in a source file (src/, launcher/, the runtime), a getenv() that a post-lift step (scripts/*.py) writes
into the lifted code, a ${NAME:-...} the AppImage's start script tests, or a CMake option."""
import os
from pathlib import Path
import re
import sys

REPO = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get('PS3RECOMP_DIR') or REPO / 'scratch/runtime')
NAME = re.compile(r'`((?:RSX|GT5P|GT5|PS3|SPU|SPURS|HLE|PAD|AUDIO|PT5|FS|GCM)_[A-Z0-9_]*[A-Z0-9])(?:=[^`]*)?`')


def section(path, title):
    text = path.read_text(encoding='utf-8')
    m = re.search(rf'^## {re.escape(title)}.*?(?=^## |\Z)', text, re.M | re.S)
    if not m:
        sys.exit(f'FAIL: {path} has no section "{title}"')
    return m.group(0)


def main():
    notes = max((REPO / 'docs').glob('release-notes-*.md'), key=lambda p: [int(x) for x in re.findall(r'\d+', p.stem)])
    wanted = {}
    for path, title in ((REPO / 'AGENTS.md', 'Current defaults worth knowing'), (notes, 'Going back')):
        for name in NAME.findall(section(path, title)):
            wanted.setdefault(name, path.name)
    if not (RUNTIME / 'libs/video').is_dir():
        sys.exit(f'FAIL: no runtime in {RUNTIME}; set PS3RECOMP_DIR')
    code = [(REPO / 'CMakeLists.txt').read_text(encoding='utf-8')]
    for top in (REPO / 'src', REPO / 'launcher', RUNTIME / 'libs', RUNTIME / 'runtime', RUNTIME / 'include'):
        code += [p.read_text(encoding='utf-8', errors='replace') for p in top.rglob('*')
                 if p.suffix in ('.c', '.cpp', '.h', '.hpp', '.inc', '.def') and p.is_file()]
    strings = set(re.findall(r'"([A-Z][A-Z0-9_]+)', '\n'.join(code)))
    for p in (REPO / 'scripts').glob('*.py'):       # what the post-lift steps put into generated/
        strings |= set(re.findall(r'getenv\("([A-Z][A-Z0-9_]+)"\)', p.read_text(encoding='utf-8', errors='replace')))
    appimage = (REPO / 'scripts/release/package_appimage.py').read_text(encoding='utf-8')
    strings |= set(re.findall(r'\$\{+([A-Z][A-Z0-9_]+):-', appimage))   # comments and the help text do not count
    options = set(re.findall(r'\b(GT5P_\w+)', code[0]))
    missing = sorted(n for n in wanted if n not in strings and n not in options)
    for n in missing:
        print(f'  {n} ({wanted[n]}): nothing reads it')
    print(f'{"FAIL" if missing else "PASS"}: {len(wanted)} switches named, {len(missing)} not in the code')
    return bool(missing)


if __name__ == '__main__':
    sys.exit(main())
