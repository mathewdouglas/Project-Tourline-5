"""A decrypted disc image as the player's disc (launcher/disc_iso.h), with the production launcher and made-up images.

A small ISO 9660 writer makes images with and without long names (Joliet), with a file stored in several parts, and with
everything that can be wrong with one. Checked: setup and start from an image, what the launcher keeps of it, the disc check
and the update package through it, and that wrong, encrypted, damaged and hostile images are refused in words and change
nothing. The engine's side is in volmap_fs.py. No game data. --keep keeps the work folder.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import launcher_build
from iso_image import SECTOR, iso

ROOT = Path(__file__).resolve().parents[2]
(ROOT / 'scratch').mkdir(exist_ok=True)
WORK = Path(tempfile.mkdtemp(prefix='disc-iso-', dir=ROOT / 'scratch'))
sha = lambda b: hashlib.sha256(b).hexdigest()
ELF = b'\x7fELF synthetic 01.04\n'
blob = lambda seed, n: (hashlib.sha256(seed.encode()).digest() * (n // 32 + 1))[:n]
PKG = b'\x7fPKG' + blob('package', 9 << 20)
VOLUME = b'\x49\xC1\x69\x50' + blob('volume', (9 << 20) + 777)
MOVIE = blob('movie', (8 << 20) + 5)


def sfo_bytes(**fields):
    keys = b''; values = b''; table = b''
    for key, value in fields.items():
        value = value.encode() + b'\0'
        table += struct.pack('<HHIII', len(keys), 0x204, len(value), len(value), len(values)); keys += key.encode() + b'\0'; values += value
    return struct.pack('<IIIII', 0x46535000, 0x101, 20 + len(table), 20 + len(table) + len(keys), len(fields)) + table + keys + values


GAME = {'PS3_DISC.SFB': b'.SFB', 'PS3_UPDATE/PS3UPDAT.PUP': b'update',
        'PS3_GAME/PARAM.SFO': sfo_bytes(TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00'), 'PS3_GAME/ICON0.PNG': b'icon',
        'PS3_GAME/TROPDIR/NPWR01137_00/TROPHY.TRP': blob('trophy', 5000), 'PS3_GAME/USRDIR/EBOOT.BIN': b'SCE\0' + blob('eboot', 90000),
        'PS3_GAME/USRDIR/GT.VOL': VOLUME, 'PS3_GAME/USRDIR/MOVIE/tv_1.pam': MOVIE, 'PS3_GAME/USRDIR/empty.dat': b'', 'PS3_GAME/INSDIR/DATA000.PKG': PKG}


def made(name, change=None, folder=None, **how):
    d = WORK / (folder or 'images & more'); d.mkdir(exist_ok=True); p = d / f'{name}.iso'
    data, at = iso({k: v for k, v in {**GAME, **(change or {})}.items() if v is not None}, **how); p.write_bytes(data); return p, at


# ---- the launcher, and a stand-in for the game and for RPCS3 ----
(WORK / 'pt5_launcher_config.h').write_text(
    f'#define PT5_ELF_SHA256 L"{sha(ELF)}"\n#define PT5_ELF_BYTES {len(ELF)}ull\n#define PT5_ELF_211_SHA256 L"{"1" * 64}"\n#define PT5_ELF_211_BYTES 1ull\n'
    f'#define PT5_DISC_PKG_SHA256 L"{sha(PKG)}"\n#define PT5_DISC_PKG_BYTES {len(PKG)}ull\n#define PT5_DISC_PKG_INSTALLED_FILES 0ull\n#define PT5_DISC_PKG_INSTALLED_BYTES 0ull\n'
    '#define PT5_RPCS3_URL L""\n#define PT5_RPCS3_SHA256 L""\n#define PT5_RPCS3_BYTES 0ull\n#define PT5_SEVENZIP_URL L""\n#define PT5_SEVENZIP_SHA256 L""\n#define PT5_SEVENZIP_BYTES 0ull\n'
    '#define PT5_VERSION "0.9.0"\n')
(WORK / 'engine.cpp').write_text(r'''
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;
int main(int argc, char** argv) {
    while (argc > 1 && !strcmp(argv[1], "--headless")) { --argc; ++argv; }
    if (argc == 3 && !strcmp(argv[1], "--installpkg")) {
        std::ofstream(getenv("T_LOG")) << argv[2] << "\n" << fs::file_size(argv[2]);
        auto to = fs::current_path() / "dev_hdd0/game/BCUS98114"; fs::create_directories(to.parent_path());
        fs::copy(getenv("T_INSTALL"), to, fs::copy_options::recursive); return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--decrypt")) { auto out = fs::path(argv[2]); out.replace_extension(".elf"); fs::copy_file(getenv("T_ELF"), out); return 0; }
    for (const char* key : {"GT5P_GAME_DIR", "GT5P_DISC_IMAGE", "GT5P_DISC_CHECK", "GT5P_GT_VOL"}) printf("%s=%s\n", key, getenv(key) ? getenv(key) : "");
}
''')
CL = '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /Od /MD /utf-8 /D_CRT_SECURE_NO_WARNINGS'
(WORK / 'build.cmd').write_text(f'''@echo off
set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1
{CL} /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /I"{WORK}" /Fo"{WORK}/" /Fe"{WORK}/tourline5.exe" "{ROOT}/launcher/launcher.cpp" {launcher_build.SOURCES} /link /SUBSYSTEM:WINDOWS "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" /MANIFEST:EMBED {launcher_build.LIBS} || exit /b 1
{CL} /Fo"{WORK}/engine.obj" /Fe"{WORK}/gt5.exe" "{WORK}/engine.cpp" || exit /b 1
''')
r = subprocess.run(['cmd', '/c', str(WORK / 'build.cmd')], capture_output=True)
assert not r.returncode, r.stdout.decode(errors='replace') + r.stderr.decode(errors='replace')
(WORK / 'pt5-release.ini').write_text(f'[BCUS98114-v104]\nengine_sha256={sha((WORK / "gt5.exe").read_bytes())}\n')
(WORK / 'assets/glyphs').mkdir(parents=True); (WORK / 'assets/glyphs/x').write_text('x')
installed = WORK / 'installed/dev_hdd0/game/BCUS98114'; (installed / 'USRDIR/PDIPFS/00').mkdir(parents=True)
(installed / 'PARAM.SFO').write_bytes(sfo_bytes(TITLE_ID='BCUS98114', APP_VER='01.04')); (installed / 'USRDIR/PDIPFS/00/00').write_bytes(b'data')
(installed / 'USRDIR/EBOOT.BIN').write_bytes(b'signed'); elf = WORK / 'e.elf'; elf.write_bytes(ELF)
sys.path.insert(0, str(ROOT / 'scripts'))
from disc_manifest import sample_sha256  # noqa: E402
manifest = WORK / 'manifest.txt'
base = {k: v for k, v in os.environ.items() if not k.startswith(('PT5_', 'GT5P_', 'PS3_', 'RSX_', 'RL_'))}
base.update(PT5_SETUP_UI='0', PT5_LAUNCHER_UI='0', PT5_RPCS3_DOWNLOAD='0', PT5_STORAGE_LINK='0', PT5_SAVE_COPY='0', PT5_CRASH_REPORT='0', PT5_DISC_MANIFEST=str(manifest), PT5_VOLMAP='0')
tree = lambda p: {f.relative_to(p).as_posix(): f.read_bytes() for f in p.rglob('*') if f.is_file()}


class Player:
    def __init__(self, name): self.home = WORK / 'homes' / name

    def run(self, *args, code=0, **extra):
        p = subprocess.run([str(WORK / 'tourline5.exe'), *map(str, args)], env={**base, 'PT5_LAUNCHER_HOME': str(self.home), **extra}, cwd=WORK, capture_output=True, timeout=30)
        err = p.stderr.decode(errors='replace'); assert p.returncode == code, (args, p.returncode, err); return err

    def setup(self, disc, code=0, **extra): return self.run('--configure', '--game', disc, '--game-data', WORK / 'installed', '--elf', elf, code=code, **extra)
    def ini(self): return dict(l.split('=', 1) for l in (self.home / 'setup.ini').read_text(encoding='utf-16').splitlines() if '=' in l)

    def play(self, storage=None, **extra):
        self.run(**extra); return dict(l.split('=', 1) for l in ((storage or self.home) / 'logs/play.out').read_text(errors='replace').splitlines() if '=' in l)

    def stub(self, storage=None):
        found = [d for d in ((storage or self.home) / 'disc-iso').iterdir()]; assert len(found) == 1, found; return found[0]


def check_stub(d, image, at):   # small files are copies, large ones say where they are in the image
    data = image.read_bytes(); got = tree(d / 'PS3_GAME'); want = {k[9:]: v for k, v in GAME.items() if k.startswith('PS3_GAME/')}
    assert {k.lower() for k in got} == {k.lower() for k in want}, sorted(got)
    for k, v in want.items():
        g = next(x for n, x in got.items() if n.lower() == k.lower())
        if len(v) <= 8 << 20: assert g == v, k; continue
        assert len(g) == 256 and g[:8] == b'PT5VMAP1', k
        start, size, crc = struct.unpack_from('<QQQ', g, 16); assert crc == 1 << 32 and size == len(v) and start == at['PS3_GAME/' + k][0][0] * SECTOR and data[start:start + size] == v, k
        assert g[40:56] == v[:16] and g[56:72] == v[-16:] and struct.unpack_from('<Q', g, 72)[0] == len(data) and g[80:].split(b'\0')[0] == b'/dev_bdvd/disc.iso'


def lines(files): return ''.join(f'{len(d)} {sha(d)} {sample(d)} {n}\n' for n, d in files.items())


def sample(d):
    f = WORK / f'sample-{sha(d)[:8]}'; f.write_bytes(d); r = sample_sha256(f, len(d)); f.unlink(); return r


manifest.write_text(lines({'USRDIR/GT.VOL': VOLUME, 'USRDIR/MOVIE/tv_1.pam': MOVIE}))


# ---- cases ----
def works(name, **how):
    image, at = made(name, **how); before = sha(image.read_bytes()); p = Player(name); p.setup(image)
    assert os.path.samefile(p.ini()['directory'], image), 'setup keeps the image, not the folder made from it'
    d = p.stub(); check_stub(d, image, at); times = {f: f.stat().st_mtime_ns for f in d.rglob('*')}
    e = p.play(); assert Path(e['GT5P_GAME_DIR']) == d / 'PS3_GAME' and Path(e['GT5P_DISC_IMAGE']) == image and not e['GT5P_GT_VOL'], e
    assert e['GT5P_DISC_CHECK'] == 'verified', e
    p.play(); assert times == {f: f.stat().st_mtime_ns for f in d.rglob('*')}, 'made once'
    assert sha(image.read_bytes()) == before; p.run('--check'); return p, image


def an_ordinary_folder():   # as before
    disc = WORK / 'extracted'
    for n, d in GAME.items(): (disc / n).parent.mkdir(parents=True, exist_ok=True); (disc / n).write_bytes(d)
    p = Player('folder'); p.setup(disc); e = p.play(); assert Path(e['GT5P_GAME_DIR']) == disc / 'PS3_GAME' and not e['GT5P_DISC_IMAGE']; assert not (p.home / 'disc-iso').exists()


def folder_with_one():
    image, at = made('game', folder='one image'); p = Player('one'); p.setup(image.parent); check_stub(p.stub(), image, at); assert os.path.samefile(p.ini()['directory'], image)
    made('second', folder='one image'); assert 'more than one disc image' in Player('two').setup(image.parent, 1)


def changed():
    p, image = works('changed'); d = p.stub(); old = (d / 'disc-image.ini').read_bytes()
    data, at = iso({**GAME, 'PS3_GAME/AAA.BIN': b'moves everything'}); image.write_bytes(data)
    p.play(); assert (d / 'disc-image.ini').read_bytes() != old and (d / 'PS3_GAME/AAA.BIN').exists() and [x.name for x in (p.home / 'disc-iso').iterdir()] == [d.name]
    image.rename(image.with_suffix('.away')); assert 'Setup is missing' in p.run(code=1); image.with_suffix('.away').rename(image); p.play()


def moved_storage():
    p, image = works('moved'); to = WORK / 'other storage'; to.mkdir(); p.run('--set-storage', to); e = p.play(to)
    assert to in Path(e['GT5P_GAME_DIR']).parents and Path(e['GT5P_DISC_IMAGE']) == image, e


def one_wrong_byte():   # the disc check reads through the image
    image, at = made('flip'); data = bytearray(image.read_bytes()); data[at['PS3_GAME/USRDIR/MOVIE/tv_1.pam'][0][0] * SECTOR + 100] ^= 1; image.write_bytes(data)
    p = Player('flip'); err = p.setup(image, 1); assert 'tv_1.pam' in err, err


def from_the_disc_alone():   # the update on the disc: copied out for RPCS3, then removed
    image, _ = made('package'); p = Player('package'); rpcs3 = WORK / 'rpcs3 folder/rpcs3.exe'; rpcs3.parent.mkdir(); shutil.copyfile(WORK / 'gt5.exe', rpcs3); log = WORK / 'package.log'
    p.run('--configure', '--game', image, '--elf', rpcs3, T_LOG=str(log), T_INSTALL=str(installed), T_ELF=str(elf))
    where, size = log.read_text().split('\n'); assert Path(where) == p.stub() / 'DATA000.PKG' and int(size) == len(PKG), where
    assert not Path(where).exists() and not list(p.stub().glob('*.part')); p.play()


def refused(name, words, change=None, **how):
    image, _ = made(name, change, **how); p = Player(name); err = p.setup(image, 1); assert words in err, (name, err)
    assert not (p.home / 'setup.ini').exists() and not list((p.home / 'disc-iso').glob('*')), 'nothing is left'


def edited(name, words, edit):
    image, at = made(name); data = bytearray(image.read_bytes()); edit(data, at); image.write_bytes(data)
    p = Player(name); err = p.setup(image, 1); assert words in err, (name, err); assert not (p.home / 'setup.ini').exists() and not list((p.home / 'disc-iso').glob('*'))


def switched_off():
    image, _ = made('off'); assert 'turned off' in Player('off').setup(image, 1, PT5_DISC_ISO='0')
    alone, _ = made('game', folder='alone'); assert 'unextracted disc image' in Player('off').setup(alone.parent, 1, PT5_DISC_ISO='0')


def damaged_at_random():   # any damage to the lists of files: refused or read, never a crash or a file elsewhere
    import random
    rnd = random.Random(5); image, _ = made('random', {'PS3_GAME/USRDIR/MOVIE/tv_1.pam': b'x', 'PS3_GAME/INSDIR/DATA000.PKG': b'x'}); clean = image.read_bytes(); outside = {x.name for x in WORK.iterdir()} | {'homes'}

    def one(i):
        data = bytearray(clean); r = random.Random(i)
        for _ in range(r.choice((1, 3, 30))): data[r.randrange(17 * SECTOR, 80 * SECTOR) if r.random() < .3 else r.choice(used)] = r.randrange(256)
        f = image.with_name(f'random-{i}.iso'); f.write_bytes(data)
        p = subprocess.run([str(WORK / 'tourline5.exe'), '--configure', '--game', str(f), '--game-data', str(WORK / 'installed'), '--elf', str(elf)],
                           env={**base, 'PT5_LAUNCHER_HOME': str(WORK / f'homes/r{i}'), 'PT5_DISC_CHECK': '0'}, cwd=WORK, capture_output=True, timeout=30)
        f.unlink(); assert p.returncode in (0, 1, 3), (i, hex(p.returncode & 0xffffffff)); return p.returncode
    used = [i for i in range(16 * SECTOR, 80 * SECTOR) if clean[i]]
    with ThreadPoolExecutor(6) as pool: codes = list(pool.map(one, range(60)))
    assert 0 in codes and 1 in codes, codes; assert {x.name for x in WORK.iterdir() if not x.name.startswith('sample-')} <= outside | {'other storage', 'extracted', 'rpcs3 folder', 'package.log', 'one image', 'alone', 'link'}


other = sfo_bytes(TITLE_ID='BCES00569', TITLE='Another game', VERSION='01.00')
jobs = {
    'long names': lambda: works('joliet'), 'short names only': lambda: works('plain', joliet=False), 'a file in parts': lambda: works('parts', parts=('PS3_GAME/USRDIR/GT.VOL',)),
    'an ordinary folder': an_ordinary_folder, 'a folder with one image': folder_with_one, 'a changed image': changed, 'moved storage': moved_storage, 'one wrong byte': one_wrong_byte,
    'setup from the image alone': from_the_disc_alone, 'switched off': switched_off,
    'parts that do not follow': lambda: refused('gap', 'in pieces that do not follow', parts=('PS3_GAME/USRDIR/GT.VOL',), gap=('PS3_GAME/USRDIR/GT.VOL',)),
    'encrypted PARAM.SFO': lambda: refused('enc1', 'still encrypted', {'PS3_GAME/PARAM.SFO': blob('e', 900)}), 'encrypted EBOOT.BIN': lambda: refused('enc2', 'still encrypted', {'PS3_GAME/USRDIR/EBOOT.BIN': blob('e', 9000)}),
    'encrypted GT.VOL': lambda: refused('enc3', 'still encrypted', {'PS3_GAME/USRDIR/GT.VOL': blob('e', 9 << 20)}),
    'cut off': lambda: refused('cut', 'incomplete', cut=4 << 20), 'another game': lambda: refused_game(), 'no game': lambda: refused('nogame', 'not a PS3 game disc', {k: None for k in GAME if k.startswith('PS3_GAME')}),
    'not an image': lambda: edited('text', 'not a disc image', lambda d, a: d.__setitem__(slice(None), b'text' * 1000)),
    'an empty file': lambda: edited('empty', 'not a disc image', lambda d, a: d.clear()), 'a folder in itself': lambda: refused('loop', 'damaged', loop=True),
    'names that lead out': lambda: refused('dots', 'damaged', names={'PS3_GAME/ICON0.PNG': '..\\..\\x.png'}), 'a name of dots': lambda: refused('dots2', 'damaged', names={'PS3_GAME/USRDIR': '..'}),
    'a drive name': lambda: refused('drive', 'damaged', names={'PS3_GAME/ICON0.PNG': 'C:x'}), 'damaged at random': damaged_at_random,
}


def refused_game():
    image, _ = made('other', {'PS3_GAME/PARAM.SFO': other, 'PS3_GAME/USRDIR/GT.VOL': None}); err = Player('other').setup(image, 1); assert 'This disc image holds another game (BCES00569' in err, err


def attempt(item):
    start = time.time()
    try: item[1](); return None
    except BaseException as e: return f'{item[0]}: {type(e).__name__}: {e}'
    finally: spent[item[0]] = time.time() - start


spent = {}; last = jobs.pop('damaged at random')
with ThreadPoolExecutor(6) as pool: problems = [p for p in pool.map(attempt, jobs.items()) if p]
problems += [p for p in [attempt(('damaged at random', last))] if p]
print('\n'.join(problems) if problems else f'PASS: {len(spent)} cases: ' + ', '.join(spent), flush=True)
print('slowest: ' + ', '.join(f'{k} {v:.0f} s' for k, v in sorted(spent.items(), key=lambda x: -x[1])[:4]))
if problems: sys.exit(f'FAILED: {len(problems)}; work folder: {WORK}')
if '--keep' in sys.argv: print('Kept:', WORK)
else: shutil.rmtree(WORK, ignore_errors=True)   # made by this test; holds no links
