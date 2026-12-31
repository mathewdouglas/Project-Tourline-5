"""The launcher's own ZIP reader (launcher/unzip.h): sound ZIPs come out right, bad ones are refused and nothing lands outside.

    .venv\\Scripts\\python scripts/test/unzip.py [a.zip ...]     further ZIPs are compared with Python's reader
"""
import hashlib
import io
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(tempfile.mkdtemp(prefix='unzip-'))
(WORK / 'b.cmd').write_text('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
    'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
    f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O2 /MD /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /Fo"{WORK}/" /Fe"{WORK}/unzip.exe" "{ROOT}/scripts/test/unzip.cpp" /link /SUBSYSTEM:CONSOLE\n')
r = subprocess.run(['cmd', '/c', str(WORK / 'b.cmd')], capture_output=True, text=True)
assert not r.returncode, r.stdout + r.stderr
count = 0


def run(data, *extra):
    """Unpacks into <case>/out. Returns (ended well, what it said, the files)."""
    global count
    count += 1
    case = WORK / f'c{count}'; out = case / 'out'; out.mkdir(parents=True)
    if isinstance(data, Path): name = data
    else: name = case / 'a.zip'; name.write_bytes(data)
    p = subprocess.run([str(WORK / 'unzip.exe'), str(name), str(out), *extra], capture_output=True, timeout=600)
    assert p.returncode in (0, 1), ('it crashed', count, hex(p.returncode & 0xFFFFFFFF))
    assert set(os.listdir(case)) <= {'a.zip', 'out'}, ('something landed outside', os.listdir(case))
    files = {f.relative_to(out).as_posix(): hashlib.sha256(f.read_bytes()).hexdigest() for f in out.rglob('*') if f.is_file()}
    shutil.rmtree(out)
    return p.returncode == 0, p.stdout.decode('mbcs', 'replace').strip(), files


def made(files, method=zipfile.ZIP_DEFLATED, tail=b'', **info):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', method) as z:
        for name, data in files.items():
            i = zipfile.ZipInfo(name); i.compress_type = method
            for k, v in info.items(): setattr(i, k, v)
            z.writestr(i, data)
        z.comment = tail
    return b.getvalue()


def refused(what, data):
    ok, said, _ = run(data)
    assert not ok and said, (what, 'was taken')
    print(f'refused: {what}: {said[:110]}')


rng = random.Random(5)
files = {'PDIPFS/A/B1': rng.randbytes(300000), 'PDIPFS/A/B2': b'word and word ' * 90000, 'PDIPFS/empty': b'', 'read me.txt': b'x',
         'names/\u00e9\u65e5.txt': b'utf-8', 'mixed': b''.join(rng.randbytes(50) + bytes([rng.randrange(4)]) * rng.randrange(900) for _ in range(4000))}
want = {k: hashlib.sha256(v).hexdigest() for k, v in files.items()}
for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
    for tail in (b'', b'a comment PK\5\6 with a false end' * 20):
        ok, said, got = run(made(files, method, tail)); assert ok and got == want, (method, said, set(want) ^ set(got))
ok, said, got = run(made({'a\\b\\c': b'1', './d': b'2'})); assert ok and set(got) == {'a/b/c', 'd'}, (said, got)
b = io.BytesIO()
with zipfile.ZipFile(b, 'w') as z:                                                       # ZIP64 numbers in the file's own head
    with z.open(zipfile.ZipInfo('big'), 'w', force_zip64=True) as f: f.write(files['mixed'])
    z.mkdir('folder/inner')
ok, said, got = run(b.getvalue()); assert ok and got == {'big': want['mixed']}, said
ok, said, got = run(made(files), 'cancel'); assert ok and not got, 'cancelled at once'

# ZIP64 in the list of files and at the end: small numbers written the large way
plain = made({'one': b'one one one one one'}, zipfile.ZIP_STORED)
end = plain.rindex(b'PK\5\6'); at = struct.unpack_from('<I', plain, end + 16)[0]
entry = bytearray(plain[at:end]); size = struct.unpack_from('<I', entry, 24)[0]
struct.pack_into('<II', entry, 20, 0xFFFFFFFF, 0xFFFFFFFF); struct.pack_into('<H', entry, 30, 28); struct.pack_into('<I', entry, 42, 0xFFFFFFFF)
entry += struct.pack('<HHQQQ', 1, 24, size, size, 0)
e64 = at + len(entry)
z64 = plain[:at] + bytes(entry) + struct.pack('<IQHHIIQQQQ', 0x06064b50, 44, 45, 45, 0, 0, 1, 1, len(entry), at) + struct.pack('<IIQI', 0x07064b50, 0, e64, 1) + \
    struct.pack('<IHHHHIIH', 0x06054b50, 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0)
ok, said, got = run(z64); assert ok and set(got) == {'one'}, said

for name in ('../out.txt', 'a/../../out.txt', '/out.txt', 'C:/out.txt', 'C:out.txt', 'a:b', '..\\out.txt', 'a/.. /x', 'NUL', 'x/com1.txt', 'dot.', '\\\\host\\share\\x', 'a//b'):
    refused('the name ' + name, made({'fine': b'1', name: b'2'}))
refused('a link', made({'l': b'C:/Windows'}, zipfile.ZIP_STORED, create_system=3, external_attr=0o120777 << 16))
refused('a password', plain[:at + 8] + b'\1' + plain[at + 9:])
refused('another method', made({'a': b'1' * 999}, zipfile.ZIP_BZIP2))
refused('not a ZIP', b'7z\xbc\xaf\x27\x1c' + bytes(200)); refused('nearly nothing', b'PK')
good = made(files)
refused('cut off', good[:len(good) // 2]); refused('its start is missing', good[1000:])
at = good.index(b'PDIPFS/A/B1') + 5000; refused('a byte changed', good[:at] + bytes([good[at] ^ 1]) + good[at + 1:])
bomb = bytearray(made({'a': bytes(100000)})); i = bomb.rindex(b'PK\1\2'); struct.pack_into('<I', bomb, i + 24, 0xFFFFFFF0); refused('a size it cannot have', bytes(bomb))
small = made({'a/b': b'word word word ' * 40, 'c': b'2'}); taken = 0
for n in range(1500):                                                                     # anything may be wrong; it must only never crash or leave its folder
    d = bytearray(small)
    for _ in range(rng.randrange(1, 4)): d[rng.randrange(len(d))] = rng.randrange(256)
    if n % 15 == 0: taken += run(bytes(d))[0]
for path in map(Path, sys.argv[1:]):
    ok, said, got = run(path); assert ok, said
    with zipfile.ZipFile(path) as z: other = {i.filename: hashlib.sha256(z.read(i)).hexdigest() for i in z.infolist() if not i.is_dir()}
    assert got == other, path; print(f'{path.name}: {len(got)} files, as Python reads them')
shutil.rmtree(WORK)
print(f'unzip: {count} cases passed')
