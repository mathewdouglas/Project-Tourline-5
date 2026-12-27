"""Save backups, restore and the update notice, in the production launcher.

Compiles launcher.cpp against synthetic game files and a stand-in engine, with a
local web server in place of GitHub. The launcher's dialogs open on an invisible
desktop (hidden_desktop.py) and are answered by button id. No game data, real
save, user profile or browser is touched. After one build, three independent
parts (saves, dialogs, updates) run at once, each with its own storage. --keep
keeps the work folder and pictures of the dialogs.
"""
import ctypes
from ctypes import wintypes as w
import hashlib
import http.server
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
import launcher_build

ROOT = Path(__file__).resolve().parents[2]
if '--inner' not in sys.argv:
    from hidden_desktop import run as hidden
    sys.exit(hidden([sys.executable, __file__, '--inner', *sys.argv[1:]]))

option = lambda name: next((a.split('=', 1)[1] for a in sys.argv if a.startswith(f'--{name}=')), '')
PART = option('part')
if PART: WORK = Path(option('work'))
else:
    (ROOT / 'scratch').mkdir(exist_ok=True)
    WORK = Path(tempfile.mkdtemp(prefix='launcher-saves-', dir=ROOT / 'scratch'))
ELF = {'104': b'\x7fELF synthetic 01.04\n', '211': b'\x7fELF synthetic 02.11\n'}
sha = lambda b: hashlib.sha256(b).hexdigest()
page_marker = WORK / 'page-opened.txt'
page = WORK / 'page.cmd'; page.write_text(f'@echo opened>>"{page_marker}"\n')
c_path = lambda p: str(p).replace('\\', '\\\\')


def build():
    (WORK / 'pt5_launcher_config.h').write_text(
        f'#define PT5_ELF_SHA256 L"{sha(ELF["104"])}"\n#define PT5_ELF_BYTES {len(ELF["104"])}ull\n'
        f'#define PT5_ELF_211_SHA256 L"{sha(ELF["211"])}"\n#define PT5_ELF_211_BYTES {len(ELF["211"])}ull\n'
        '#define PT5_DISC_PKG_SHA256 L""\n#define PT5_DISC_PKG_BYTES 0ull\n'
        '#define PT5_DISC_PKG_INSTALLED_FILES 0ull\n#define PT5_DISC_PKG_INSTALLED_BYTES 0ull\n'
        '#define PT5_RPCS3_URL L""\n#define PT5_RPCS3_SHA256 L""\n#define PT5_RPCS3_BYTES 0ull\n'
        '#define PT5_SEVENZIP_URL L""\n#define PT5_SEVENZIP_SHA256 L""\n#define PT5_SEVENZIP_BYTES 0ull\n'
        f'#define PT5_VERSION "0.8.1"\n#define PT5_RELEASES_URL L"{c_path(page)}"\n')
    # The stand-in engine counts its runs and can write a save, as the game does.
    (WORK / 'engine.cpp').write_text(r'''
#include <windows.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include "pt5_restart.h"
namespace fs = std::filesystem;
int main() {
    std::ofstream(getenv("T_COUNT"), std::ios::app) << "run\n";
    if (const char* s = getenv("T_SAVE")) std::ofstream(fs::path(getenv("GT5P_ROOT"))/"gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0", std::ios::binary) << s;
    if (const char* p = getenv("T_RESTART")) if (!fs::exists(p)) { std::ofstream(p) << 1; return pt5_restart::exit_code; }
    if (const char* ms = getenv("T_SLEEP")) Sleep(atoi(ms));
}
''')
    version_rc = (ROOT / 'launcher/launcher.rc.in').read_text().replace('@CMAKE_SOURCE_DIR@', ROOT.as_posix())
    for key, value in {'PROJECT_VERSION': '0.8.1', 'PROJECT_VERSION_MAJOR': '0', 'PROJECT_VERSION_MINOR': '8', 'PROJECT_VERSION_PATCH': '1'}.items():
        version_rc = version_rc.replace(f'@{key}@', value)
    (WORK / 'launcher.rc').write_text(version_rc)
    CL = '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /MD /utf-8 /D_CRT_SECURE_NO_WARNINGS'
    (WORK / 'build.cmd').write_text(f'''@echo off
set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1
rc /nologo /fo "{WORK}/launcher.res" "{WORK}/launcher.rc" || exit /b 1
{CL} /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /I"{WORK}" /Fo"{WORK}/" /Fe"{WORK}/tourline5.exe" "{ROOT}/launcher/launcher.cpp" {launcher_build.SOURCES} /link "{WORK}/launcher.res" /SUBSYSTEM:WINDOWS /MANIFEST:NO shell32.lib ole32.lib oleaut32.lib comctl32.lib bcrypt.lib uuid.lib user32.lib winhttp.lib || exit /b 1
{CL} /I"{ROOT}/src" /Fo"{WORK}/engine.obj" /Fe"{WORK}/gt5.exe" "{WORK}/engine.cpp" || exit /b 1
''')
    subprocess.run(['cmd', '/c', str(WORK / 'build.cmd')], check=True)
    shutil.copyfile(WORK / 'gt5.exe', WORK / 'gt5_211.exe')
    engine = sha((WORK / 'gt5.exe').read_bytes())
    (WORK / 'pt5-release.ini').write_text(f'[BCUS98114-v104]\nengine_sha256={engine}\n[BCUS98114-v211]\nengine_sha256={engine}\n')
    (WORK / 'assets/glyphs').mkdir(parents=True); (WORK / 'assets/glyphs/x').write_text('x')


if not PART:
    build()
    parts = {n: subprocess.Popen([sys.executable, __file__, '--inner', f'--part={n}', f'--work={WORK}'], stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT) for n in ('saves', 'dialogs', 'updates')}
    failed = []
    for n, p in parts.items():
        try: out = p.communicate(timeout=100)[0]
        except subprocess.TimeoutExpired: p.kill(); out = p.communicate()[0] + b'timed out'
        print(out.decode(errors='replace').strip(), flush=True)
        if p.returncode: failed.append(n)
    if failed: sys.exit(f'FAILED: {failed}; work folder: {WORK}')
    if '--keep' in sys.argv: print('Kept:', WORK)
    else: shutil.rmtree(WORK)   # made by this test; holds no links
    sys.exit(0)

BASE = WORK / PART; BASE.mkdir()


def sfo(path, **fields):
    keys = b''; values = b''; table = b''
    for key, value in fields.items():
        value = value.encode() + b'\0'
        table += struct.pack('<HHIII', len(keys), 0x204, len(value), len(value), len(values))
        keys += key.encode() + b'\0'; values += value
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack('<IIIII', 0x46535000, 0x101, 20 + len(table), 20 + len(table) + len(keys), len(fields)) + table + keys + values)


disc = BASE / 'disc/PS3_GAME'
sfo(disc / 'PARAM.SFO', TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00')
(disc / 'USRDIR').mkdir(); (disc / 'USRDIR/GT.VOL').write_bytes(b'volume')
home = BASE / 'home'
count = BASE / 'runs.txt'
env = {k: v for k, v in os.environ.items() if not k.startswith(('PT5_', 'GT5P_', 'PS3_', 'RSX_', 'RL_'))}
env.update(PT5_LAUNCHER_HOME=str(home), PT5_SETUP_UI='0', PT5_LAUNCHER_UI='0', PT5_DISC_CHECK='0', PT5_VOLMAP='0', PT5_STORAGE_LINK='0',
           PT5_SAVE_COPY='0', PT5_CRASH_REPORT='0', T_COUNT=str(count))


def launch(*args, extra=None):
    return subprocess.Popen([str(WORK / 'tourline5.exe'), *map(str, args)], env={**env, **(extra or {})}, cwd=WORK,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def run(*args, code=0, **extra):
    p = launch(*args, extra=extra); out, err = p.communicate(timeout=20)
    assert p.returncode == code, (args, extra, p.returncode, err.decode(errors='replace'))
    return err.decode(errors='replace')


runs = lambda: count.read_text().count('run') if count.exists() else 0
for n, version in (('104', '01.04'), ('211', '02.11')):
    installed = BASE / f'installed{n}/dev_hdd0/game/BCUS98114'
    sfo(installed / 'PARAM.SFO', TITLE_ID='BCUS98114', APP_VER=version)
    (installed / 'USRDIR/PDIPFS/00').mkdir(parents=True); (installed / 'USRDIR/PDIPFS/00/00').write_bytes(b'data')
    elf = BASE / f'{n}.elf'; elf.write_bytes(ELF[n])
    run(f'--target={version}', '--configure', '--game', disc.parent, '--game-data', installed, '--elf', elf)
ini = lambda text: (home / 'selection.ini').write_text(f'[game]\ntarget={text}\n', encoding='utf-16')
ini('BCUS98114-v104')

# ---- Save backups ----
gamedata = home / 'gamedata'; save = gamedata / 'dev_hdd0/home/00000001/savedata'
root = home / 'backups/saves/BCUS98114-v104'


def write_save(text, folder=save, bkup=True):
    for d in ('BCUS98114-GAME', 'BCUS98114-BKUP')[:2 if bkup else 1]:
        (folder / d).mkdir(parents=True, exist_ok=True)
        (folder / d / 'PARAM.SFO').write_text('TITLE=x'); (folder / d / 'GT5.0').write_text(text + d); (folder / d / 'GT5.1').write_text(text)


tree = lambda p: {str(f.relative_to(p)): f.read_bytes() for f in p.rglob('*') if f.is_file()}
backups = lambda r=None: sorted(p for p in (r or root).iterdir()) if (r or root).exists() else []


def age(folder, days):   # rewrites a backup's time
    text = (folder / 'backup.ini').read_text(encoding='utf-16')
    ticks = int(next(l for l in text.splitlines() if l.startswith('time=')).split('=')[1])
    (folder / 'backup.ini').write_text(text.replace(str(ticks), str(ticks - int(days * 864e9))), encoding='utf-16')


if PART == 'saves':
    run(); assert not backups(), 'no save, no backup'
    write_save('one'); (save / 'OTHER').mkdir(); (save / 'OTHER/file').write_text('not career')
    run(); assert len(backups()) == 1
    first = backups()[0]
    got = tree(first); got.pop('backup.ini')
    assert got == {k: v for k, v in {f'00000001\\{k}': v for k, v in tree(save).items()}.items() if 'OTHER' not in k}
    run(); assert len(backups()) == 1, 'unchanged save: no new backup'
    write_save('two'); run(PT5_SAVE_BACKUPS='0'); assert len(backups()) == 1, 'switched off'
    os.utime(save / 'BCUS98114-GAME/GT5.0', (1, 1))   # same size, old write time: contents decide
    run(); assert len(backups()) == 2
    run(T_SAVE='three', T_RESTART=str(WORK / 'restarted')); assert len(backups()) == 3, 'an F1 restart backs up too'
    print('PASS: made before each start when the save changed; other save folders left out; off switch')

    (save / 'BCUS98114-GAME/GT5.0').write_bytes(b''); before = backups()
    run(); assert backups() == before, 'an emptied save is not backed up'
    assert 'not backed up' in (home / 'logs/save-backups.txt').read_text()
    (root / '.partial-1-1').mkdir(); (root / '.partial-1-1/x').write_text('x'); (root / '.replaced-1-1').mkdir()
    (root / 'mine').mkdir(); (root / 'mine/file').write_text('kept')
    r = first.name
    (gamedata / 'dev_hdd1').mkdir(exist_ok=True); (gamedata / 'dev_hdd1/game1.db').write_text('stale'); (gamedata / 'dev_hdd1/other.db').write_text('keep')
    run(f'--restore-save={r}')
    assert (save / 'BCUS98114-GAME/GT5.0').read_text() == 'oneBCUS98114-GAME' and (save / 'BCUS98114-BKUP/GT5.1').read_text() == 'one'
    assert (save / 'OTHER/file').read_text() == 'not career'
    assert not (gamedata / 'dev_hdd1/game1.db').exists() and (gamedata / 'dev_hdd1/other.db').exists()
    broken = [b for b in backups() if b not in before and (b / 'backup.ini').exists()]
    assert len(broken) == 1 and 'complete=0' in (broken[0] / 'backup.ini').read_text(encoding='utf-16'), 'the replaced save is backed up as it was'
    assert (broken[0] / '00000001/BCUS98114-GAME/GT5.0').read_bytes() == b''
    run(); assert not (root / '.partial-1-1').exists() and (root / '.replaced-1-1').exists() and (root / 'mine/file').exists()
    (root / '.replaced-1-1').rmdir(); shutil.rmtree(root / 'mine')
    print('PASS: restore puts both save folders back, keeps the replaced save, clears stale databases only')

    live = tree(save); n = len(backups())
    assert 'Backups of GT5' in run('--restore-save=nope', code=1) and tree(save) == live
    held = open(save / 'BCUS98114-BKUP/GT5.0', 'rb')   # a file in use: the second folder cannot be moved
    run(f'--restore-save={before[1].name}', code=1); held.close()
    assert tree(save) == live, 'a failed restore puts everything back'
    assert not [b for b in root.iterdir() if b.name.startswith('.')], list(root.iterdir())
    print('PASS: unknown name and a failed restore leave the save as it was')

    # The game was stopped while it put a finished save in place (cellSaveData.c).
    wait = save / '.BCUS98114-GAME.new'; wait.mkdir(); (wait / 'savedata-commit.txt').write_text('END\n'); (wait / 'GT5.0').write_text('newer')
    write_save('mixed'); before = backups(); run()
    assert backups() == before and tree(wait), 'no backup of a save that is not in place yet'
    held = open(save / 'BCUS98114-BKUP/GT5.0', 'rb'); live = tree(save)
    run(f'--restore-save={r}', code=1); held.close(); assert tree(save) == live, 'a failed restore puts it back too'
    run(f'--restore-save={r}')
    assert not wait.exists() and (save / 'BCUS98114-GAME/GT5.0').read_text() == 'oneBCUS98114-GAME'
    assert not [b for b in root.iterdir() if b.name.startswith('.')], list(root.iterdir())
    print('PASS: a save still being put in place is not backed up, and cannot replace a restored one')

    for i in range(6): write_save(f'many{i}'); run(PT5_SAVE_BACKUPS='4')
    kept = backups(); assert len(kept) == 4, kept
    for i, b in enumerate(reversed(kept)): age(b, i)      # one a day, newest first
    write_save('again'); run(PT5_SAVE_BACKUPS='1')
    assert len(backups()) in (4, 5), backups()            # today's older one goes, each earlier day stays
    for i in range(12):
        write_save(f'day{i}'); run(PT5_SAVE_BACKUPS='1')
        for b in backups(): age(b, 1)
    assert len(backups()) == 7, backups()
    print('PASS: keeps the newest backups and one a day for 7 days')

    save211 = home / 'targets/BCUS98114-v211/gamedata/dev_hdd0/home/00000001/savedata'
    write_save('other version', save211); held104 = tree(root)
    ini('BCUS98114-v211'); run()
    root211 = home / 'backups/saves/BCUS98114-v211'
    assert len(backups(root211)) == 1 and tree(root) == held104
    write_save('later', save211); live = tree(save)
    run(f'--restore-save={backups(root211)[0].name}')
    assert (save211 / 'BCUS98114-GAME/GT5.1').read_text() == 'other version' and tree(save) == live
    ini('BCUS98114-v104')
    print('PASS: each version has its own backups')

# ---- Dialogs, on the hidden desktop ----
user = ctypes.WinDLL('user32'); gdi = ctypes.WinDLL('gdi32')
user.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]; user.PostMessageW.argtypes = user.SendMessageW.argtypes
user.GetWindowDC.restype = gdi.CreateCompatibleDC.restype = gdi.CreateCompatibleBitmap.restype = gdi.SelectObject.restype = w.HANDLE
user.GetWindowDC.argtypes = [w.HWND]; gdi.CreateCompatibleDC.argtypes = [w.HANDLE]
gdi.CreateCompatibleBitmap.argtypes = [w.HANDLE, ctypes.c_int, ctypes.c_int]; gdi.SelectObject.argtypes = [w.HANDLE, w.HANDLE]
gdi.GetDIBits.argtypes = [w.HANDLE, w.HANDLE, w.UINT, w.UINT, ctypes.c_void_p, ctypes.c_void_p, w.UINT]
user.PrintWindow.argtypes = [w.HWND, w.HANDLE, w.UINT]
ENUM = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
CLICK_BUTTON, CLICK_RADIO, CLICK_CHECK = 0x400 + 102, 0x400 + 110, 0x400 + 113


def windows(pid):
    found = []

    def one(h, _):
        p = w.DWORD(); user.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user.IsWindowVisible(h):
            t = ctypes.create_unicode_buffer(256); user.GetWindowTextW(h, t, 256); found.append((h, t.value))
        return True
    user.EnumWindows(ENUM(one), 0)
    return found


def dialog(p, title, picture=None):
    end = time.time() + 15
    while time.time() < end:
        for h, t in windows(p.pid):
            if t == title:
                time.sleep(0.4)
                if picture: capture(h, WORK / picture)
                return h
        assert p.poll() is None, ('launcher ended without the dialog', title, p.communicate()[1].decode(errors='replace'))
        time.sleep(0.05)
    raise AssertionError(('no dialog', title, windows(p.pid)))


def capture(h, path):
    r = w.RECT(); user.GetWindowRect(h, ctypes.byref(r)); cx, cy = r.right - r.left, r.bottom - r.top
    dc = user.GetWindowDC(h); mem = gdi.CreateCompatibleDC(dc); bmp = gdi.CreateCompatibleBitmap(dc, cx, cy)
    gdi.SelectObject(mem, bmp); user.PrintWindow(h, mem, 2)
    head = struct.pack('<IiiHHIIiiII', 40, cx, -cy, 1, 32, 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(cx * cy * 4); info = ctypes.create_string_buffer(head, 64)
    gdi.GetDIBits(mem, bmp, 0, cy, buf, info, 0)
    raw = buf.raw; rows = bytearray()
    for y in range(cy):
        line = raw[y * cx * 4:(y + 1) * cx * 4]; rgb = bytearray(cx * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = line[2::4], line[1::4], line[0::4]; rows += b'\0' + rgb
    chunk = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', cx, cy, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))


def finish(p, code=0):
    out, err = p.communicate(timeout=20); assert p.returncode == code, (p.returncode, err.decode(errors='replace'))


UI = {'PT5_SETUP_UI': '1', 'PT5_UPDATE_CHECK': '0', 'PT5_START_STATUS': '0'}
RESTORE = 'Project Tourline 5 - restore a save'
if PART == 'dialogs':
    write_save('v211', home / 'targets/BCUS98114-v211/gamedata/dev_hdd0/home/00000001/savedata'); ini('BCUS98114-v211'); run(); ini('BCUS98114-v104')
    for i in range(3): write_save(f'older{i}'); run()
    write_save('shown'); run()
    for i, b in enumerate(reversed(backups())): age(b, i)
    # The list is newest first; the newest is the save in place, so the second is preselected.
    newest = sorted((b for b in backups()), key=lambda b: int(next(l for l in (b / 'backup.ini').read_text(encoding='utf-16').splitlines() if l.startswith('time=')).split('=')[1]), reverse=True)
    want = (newest[1] / '00000001/BCUS98114-GAME/GT5.1').read_text()
    p = launch('--restore-save', extra=UI)
    h = dialog(p, RESTORE, 'dialog-version.png'); user.SendMessageW(h, CLICK_BUTTON, 104, 0)
    time.sleep(0.5); h = dialog(p, RESTORE, 'dialog-restore.png'); user.SendMessageW(h, CLICK_BUTTON, 100, 0)
    time.sleep(0.5); h = dialog(p, RESTORE, 'dialog-restored.png'); user.PostMessageW(h, 0x10, 0, 0); finish(p)
    assert (save / 'BCUS98114-GAME/GT5.1').read_text() == want != 'shown'
    live = tree(save)
    p = launch('--target=01.04', '--restore-save', extra=UI); h = dialog(p, RESTORE); user.SendMessageW(h, CLICK_RADIO, 1002, 0)
    user.SendMessageW(h, CLICK_BUTTON, 2, 0); finish(p); assert tree(save) == live
    print('PASS: restore dialog: version, list, confirmation; Cancel changes nothing')

# ---- Update notice ----
answer = {'tag': 'v0.8.2', 'status': 200, 'delay': 0}; hits = []


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        hits.append(dict(self.headers)); time.sleep(answer['delay'])
        body = json.dumps({'url': 'x', 'body': 'notes with "tag_name": "v9.9.9" inside', 'tag_name': answer['tag']}).encode()
        self.send_response(answer['status']); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)

    def log_message(self, *a): pass


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Server); threading.Thread(target=server.serve_forever, daemon=True).start()
NET = {'PT5_SETUP_UI': '1', 'PT5_START_STATUS': '0', 'PT5_UPDATE_URL': f'http://127.0.0.1:{server.server_port}/latest', 'T_SLEEP': '1500'}
UPDATE = 'Project Tourline 5 - update'; state = home / 'update.ini'


def fresh(**values):
    state.write_text('[game]\n' + ''.join(f'{k}={v}\n' for k, v in values.items()), encoding='utf-16')


def read():
    return dict(l.split('=', 1) for l in state.read_text(encoding='utf-16').splitlines() if '=' in l)


def play(**extra):   # a start that must show no notice
    before = runs(); p = launch(extra={**NET, **extra}); end = time.time() + 20
    while p.poll() is None:
        assert not [t for _, t in windows(p.pid) if t == UPDATE], 'unexpected notice'
        assert time.time() < end; time.sleep(0.05)
    finish(p); assert runs() == before + 1


if PART == 'updates':
    today = int(time.time())
    run(); assert not hits and not state.exists(), 'no check without UI'
    play(PT5_UPDATE_CHECK='0'); play(RL_SESSION='x'); assert not hits, 'off, and under RecompLauncher'
    answer['delay'] = 0.8; play()   # the answer comes during the game: stored for the next start
    assert len(hits) == 1 and read()['latest'] == 'v0.8.2', (hits, state.exists())
    assert 'Referer' not in hits[0] and hits[0]['User-Agent'] == 'ProjectTourline5-launcher', hits[0]
    answer['delay'] = 0
    before = runs(); p = launch(extra=NET); h = dialog(p, UPDATE, 'dialog-update.png'); assert runs() == before, 'shown before the game starts'
    user.SendMessageW(h, CLICK_BUTTON, 101, 0); finish(p); assert runs() == before + 1 and len(hits) == 1, 'one check a day'
    assert abs(int(read()['remind']) - time.time() - 3 * 86400) < 60
    play()
    fresh(checked=today, latest='v0.8.2', remind=today - 5); p = launch(extra=NET); h = dialog(p, UPDATE); user.SendMessageW(h, CLICK_BUTTON, 102, 0); finish(p)
    assert read()['skip'] == 'v0.8.2'
    fresh(checked=today, latest='v0.8.2', skip='v0.8.2'); play()
    fresh(checked=today, latest='v0.9.0', skip='v0.8.2'); before = runs(); p = launch(extra=NET); h = dialog(p, UPDATE); user.SendMessageW(h, CLICK_BUTTON, 100, 0); finish(p)
    time.sleep(1.5); assert runs() == before and page_marker.exists(), 'the page opens and the game does not start'
    fresh(checked=today, latest='v0.8.2'); p = launch(extra=NET); h = dialog(p, UPDATE); user.SendMessageW(h, CLICK_CHECK, 1, 0)
    user.SendMessageW(h, CLICK_BUTTON, 101, 0); finish(p); assert read()['off'] == '1'
    hits.clear(); fresh(off=1, latest='v0.8.2'); play(); assert not hits, "Don't check stays off"
    for tag in ('v0.8.1', 'v0.8.0', 'v0.7.9', 'nightly', 'v0.8.2-rc1', 'v0.10', ''): fresh(checked=today, latest=tag); play()
    fresh(checked=today, latest='v0.10.0'); p = launch(extra=NET); h = dialog(p, UPDATE); user.SendMessageW(h, CLICK_BUTTON, 101, 0); finish(p)
    fresh(); answer['status'] = 404; play(); assert not read().get('latest') and not read().get('checked')
    answer.update(status=200, tag='<b>odd'); play(); assert not read().get('latest')
    fresh(); play(PT5_UPDATE_URL='http://127.0.0.1:9/none')
    fresh(); answer.update(tag='v0.8.2', delay=30); start = time.time(); play(T_SLEEP='0'); assert time.time() - start < 8, 'a slow server must not hold up a start or the exit'
    answer['delay'] = 0
    print('PASS: update notice: once a day, never waits, play/skip/page/off, version order, failures quiet')

    fresh(off=1, skip='v0.8.2')
    assert '0.8.2 is available' in run('--check-updates', PT5_UPDATE_URL=NET['PT5_UPDATE_URL']) and read()['off'] == '0' and not read()['skip']
    answer['tag'] = 'v0.8.1'; assert 'Up to date' in run('--check-updates', PT5_UPDATE_URL=NET['PT5_UPDATE_URL'])
    run('--check-updates', PT5_UPDATE_URL='http://127.0.0.1:9/none', code=1); run('--check-updates', '--restore-save', code=1)
    answer['tag'] = 'v0.8.2'; p = launch('--check-updates', extra=NET); h = dialog(p, UPDATE, 'dialog-check.png'); user.SendMessageW(h, CLICK_BUTTON, 8, 0); finish(p)
    print('PASS: --check-updates')

server.shutdown()
