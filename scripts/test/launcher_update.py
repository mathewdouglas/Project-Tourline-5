"""The launcher updates itself (launcher/updater.h): two real launchers, 0.8.1 and 0.8.2, and a local web server.

Each case has its own launcher folder, storage and answer from the server, and most run at once. Checked: the update from
the notice and "Update by itself", that the player's own files stay, that everything wrong with a download is refused,
that a step that fails or a PC that goes off in the middle leaves a complete version, and every place where the launcher
must not update itself. Dialogs open on an invisible desktop. No game data, user profile, browser or internet. --keep
keeps the work folder.
"""
from concurrent.futures import ThreadPoolExecutor
import ctypes
from ctypes import wintypes as w
import hashlib
import http.server
import io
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
import zipfile
import launcher_build

ROOT = Path(__file__).resolve().parents[2]
if '--inner' not in sys.argv:
    from hidden_desktop import run as hidden
    sys.exit(hidden([sys.executable, __file__, '--inner', *sys.argv[1:]]))
(ROOT / 'scratch').mkdir(exist_ok=True)
WORK = Path(tempfile.mkdtemp(prefix='launcher-update-', dir=ROOT / 'scratch'))
ELF = b'\x7fELF synthetic 01.04\n'
sha = lambda b: hashlib.sha256(b).hexdigest()
page = WORK / 'page.cmd'; page.write_text(f'@echo opened>>"{WORK / "page-opened.txt"}"\n')
OLD, NEW = '0.8.1', '0.8.2'

# ---- the two launchers and their stand-in games ----
VC = '''@echo off
set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1
'''


def build(version):
    d = WORK / version; d.mkdir()
    page_text = str(page).replace('\\', '\\\\')
    (d / 'pt5_launcher_config.h').write_text(
        f'#define PT5_ELF_SHA256 L"{sha(ELF)}"\n#define PT5_ELF_BYTES {len(ELF)}ull\n#define PT5_ELF_211_SHA256 L"{"1" * 64}"\n#define PT5_ELF_211_BYTES 1ull\n'
        '#define PT5_DISC_PKG_SHA256 L""\n#define PT5_DISC_PKG_BYTES 0ull\n#define PT5_DISC_PKG_INSTALLED_FILES 0ull\n#define PT5_DISC_PKG_INSTALLED_BYTES 0ull\n'
        '#define PT5_RPCS3_URL L""\n#define PT5_RPCS3_SHA256 L""\n#define PT5_RPCS3_BYTES 0ull\n#define PT5_SEVENZIP_URL L""\n#define PT5_SEVENZIP_SHA256 L""\n#define PT5_SEVENZIP_BYTES 0ull\n'
        f'#define PT5_VERSION "{version}"\n#define PT5_RELEASES_URL L"{page_text}"\n')
    (d / 'engine.cpp').write_text('''#include <cstdio>
#include <cstdlib>
int main() { FILE* f = fopen(getenv("T_COUNT"), "a"); const char* c = getenv("RSX_SHADER_CACHE"); const char* o = getenv("PS3_FS_OVERLAY");
fprintf(f, "%s|%s|%s\\n", VERSION, c ? c : "", o ? o : ""); fclose(f); }
''')
    rc = (ROOT / 'launcher/launcher.rc.in').read_text().replace('@CMAKE_SOURCE_DIR@', ROOT.as_posix())
    for key, value in zip(('PROJECT_VERSION_MAJOR', 'PROJECT_VERSION_MINOR', 'PROJECT_VERSION_PATCH'), version.split('.')): rc = rc.replace(f'@{key}@', value)
    (d / 'launcher.rc').write_text(rc.replace('@PROJECT_VERSION@', version))
    cl = '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /Od /MD /utf-8 /D_CRT_SECURE_NO_WARNINGS'
    (d / 'build.cmd').write_text(f'''{VC}rc /nologo /fo "{d}/launcher.res" "{d}/launcher.rc" || exit /b 1
{cl} /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /I"{d}" /Fo"{d}/" /Fe"{d}/tourline5.exe" "{ROOT}/launcher/launcher.cpp" {launcher_build.SOURCES} /link "{d}/launcher.res" /SUBSYSTEM:WINDOWS /MANIFEST:NO {launcher_build.LIBS} || exit /b 1
{cl} /DVERSION=\\"{version}\\" /Fo"{d}/engine.obj" /Fe"{d}/gt5.exe" "{d}/engine.cpp" || exit /b 1
''')
    r = subprocess.run(['cmd', '/c', str(d / 'build.cmd')], capture_output=True)
    assert not r.returncode, r.stdout.decode(errors='replace') + r.stderr.decode(errors='replace')


built = time.time()
with ThreadPoolExecutor() as pool: list(pool.map(build, (OLD, NEW)))
built = time.time() - built


def release(version):   # what package_player.py would pack
    exe = (WORK / version / 'gt5.exe').read_bytes()
    files = {'tourline5.exe': (WORK / version / 'tourline5.exe').read_bytes(), 'gt5.exe': exe, 'assets/glyphs/x': b'x', 'README.txt': version.encode(),
             'licenses/A.txt': b'same', 'release.ini': f'[release]\nport_version={version}\n'.encode(),
             'pt5-release.ini': f'[BCUS98114-v104]\nengine_sha256={sha(exe)}\n'.encode()}
    files.update({'only-in-old.txt': b'old', 'licenses/old.txt': b'old'} if version == OLD else {'new folder/added.txt': b'new', 'added.dll': b'new'})
    return listed(files)


def listed(files):
    files = {k: v for k, v in files.items() if k != 'player-files.txt'}
    files['player-files.txt'] = ''.join(f'{n}\n' for n in sorted({*files, 'player-files.txt'})).encode()
    return files


def packed(files):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
        for n, d in files.items(): z.writestr(n, d)
    return b.getvalue()


old, new = release(OLD), release(NEW); good = packed(new)

# ---- the server: /<case>/latest and /<case>/<zip> ----
answers = {}; gets = []


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        case, name = self.path.strip('/').split('/', 1); gets.append((case, name)); a = answers.get(case)
        body = json.dumps(a['json']).encode() if a and name == 'latest' else a['zip'] if a else b''
        self.send_response(200 if a else 404); self.send_header('Content-Length', str(len(body))); self.end_headers()
        if name != 'latest' and a and a['cut']: self.wfile.write(body[:-1000]); self.close_connection = True
        elif name != 'latest' and a and a['slow']:
            for i in range(0, len(body), 20000): self.wfile.write(body[i:i + 20000]); time.sleep(a['slow'])
        else: self.wfile.write(body)

    def log_message(self, *a): pass
    def handle_error(self, *a): pass


class Quiet(http.server.ThreadingHTTPServer):
    def handle_error(self, *a): pass


server = Quiet(('127.0.0.1', 0), Server); threading.Thread(target=server.serve_forever, daemon=True).start()
HOST = f'http://127.0.0.1:{server.server_port}'


def answer(case, data=good, tag='v' + NEW, drop=(), **change):
    name = f'project-tourline-5-{tag}-windows-x64.zip'
    asset = {'name': name, 'size': len(data), 'digest': 'sha256:' + sha(data), 'browser_download_url': f'{HOST}/{case}/{name}', 'n': -1.5e3, 'ok': True, 'none': None}
    asset.update({k: v for k, v in change.items() if k in asset}); [asset.pop(k) for k in drop]
    answers[case] = {'zip': data, 'cut': change.get('cut', 0), 'slow': change.get('slow', 0),
                     'json': {'url': 'x', 'body': 'quoted "tag_name": "v9.9.9" \\ \u20ac {[', 'author': {'assets': []}, 'tag_name': tag,
                              'assets': [{'name': 'other.AppImage', 'size': 5}, asset, {'name': 'SHA256SUMS.txt'}]}}


# ---- one storage that is set up, copied for each case ----
def sfo(path, **fields):
    keys = b''; values = b''; table = b''
    for key, value in fields.items():
        value = value.encode() + b'\0'
        table += struct.pack('<HHIII', len(keys), 0x204, len(value), len(value), len(values)); keys += key.encode() + b'\0'; values += value
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack('<IIIII', 0x46535000, 0x101, 20 + len(table), 20 + len(table) + len(keys), len(fields)) + table + keys + values)


base = {k: v for k, v in os.environ.items() if not k.startswith(('PT5_', 'GT5P_', 'PS3_', 'RSX_', 'RL_'))}
base.update(PT5_LAUNCHER_UI='0', PT5_DISC_CHECK='0', PT5_VOLMAP='0', PT5_STORAGE_LINK='0', PT5_SAVE_COPY='0', PT5_CRASH_REPORT='0', PT5_START_STATUS='0', PT5_STORAGE_PICKER='0')
disc = WORK / 'disc/PS3_GAME'; sfo(disc / 'PARAM.SFO', TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00')
(disc / 'USRDIR').mkdir(); (disc / 'USRDIR/GT.VOL').write_bytes(b'volume')
installed = WORK / 'installed/dev_hdd0/game/BCUS98114'; sfo(installed / 'PARAM.SFO', TITLE_ID='BCUS98114', APP_VER='01.04')
(installed / 'USRDIR/PDIPFS/00').mkdir(parents=True); (installed / 'USRDIR/PDIPFS/00/00').write_bytes(b'data')
(WORK / 'e.elf').write_bytes(ELF)


def write(folder, files):
    for n, d in files.items(): (folder / n).parent.mkdir(parents=True, exist_ok=True); (folder / n).write_bytes(d)


write(WORK / 'setup-app', old)
subprocess.run([str(WORK / 'setup-app/tourline5.exe'), '--target=01.04', '--configure', '--game', str(disc.parent), '--game-data', str(installed), '--elf', str(WORK / 'e.elf')],
               env={**base, 'PT5_LAUNCHER_HOME': str(WORK / 'home'), 'PT5_SETUP_UI': '0'}, check=True, timeout=30)
tree = lambda p: {f.relative_to(p).as_posix(): f.read_bytes() for f in p.rglob('*') if f.is_file()}


class Case:
    def __init__(self, name, **ini):
        self.name = name; self.dir = WORK / 'cases' / name; self.app = self.dir / 'my games & more/app'; self.home = self.dir / 'home'
        write(self.app, old); (self.app / 'mine.txt').write_text('mine'); (self.app / 'licenses/mine.txt').write_text('mine')
        shutil.copytree(WORK / 'home', self.home); self.count = self.dir / 'runs.txt'
        ini = {'checked': int(time.time()), 'latest': 'v' + NEW, **ini}
        (self.home / 'update.ini').write_text('[game]\n' + ''.join(f'{k}={v}\n' for k, v in ini.items()), encoding='utf-16')
        self.env = {**base, 'PT5_LAUNCHER_HOME': str(self.home), 'PT5_UPDATE_URL': f'{HOST}/{name}/latest', 'T_COUNT': str(self.count)}

    def start(self, *args, **extra):
        return subprocess.Popen([str(self.app / 'tourline5.exe'), *args], env={**self.env, **extra}, cwd=self.dir, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    def end(self, p, code=0):
        try: err = p.communicate(timeout=20)[1].decode(errors='replace')
        except subprocess.TimeoutExpired: p.kill(); raise AssertionError((self.name, 'still open after 20 s', p.communicate()[1].decode(errors='replace')))
        assert p.returncode == code, (self.name, p.returncode, err); return err

    def runs(self): return [l.split('|') for l in self.count.read_text().splitlines()] if self.count.exists() else []
    def ini(self): return dict(l.split('=', 1) for l in (self.home / 'update.ini').read_text(encoding='utf-16').splitlines() if '=' in l)

    def wait(self, n=1):   # the new launcher is not our child: until its game ran and it cleaned up
        end = time.time() + 30
        while time.time() < end:
            if len(self.runs()) >= n and not (self.app / '.update').exists():
                try: (self.home / 'storage.lock').unlink(); return   # it has ended
                except OSError: pass
            time.sleep(0.05)
        raise AssertionError((self.name, 'the new version did not start', self.runs(), sorted(tree(self.app))[:20]))

    def same(self, files):
        got = tree(self.app); want = {**files, 'mine.txt': b'mine', 'licenses/mine.txt': b'mine'}
        assert got == want, (self.name, sorted(set(got) ^ set(want)), [k for k in got if k in want and got[k] != want[k]])


# ---- cases ----
def updated(c, p, before=0):
    c.end(p); c.wait(before + 1); c.same(new)
    r = c.runs()[before]; assert r[0] == NEW, r
    assert r[1] == str(c.home / 'shadercache') and not r[2], ('the environment is the one of the first start', r)


def automatic(name, **extra):
    answer(name); c = Case(name, auto=1); updated(c, c.start('--play', **extra)); assert c.ini()['auto'] == '1'
    p = c.start('--play'); c.end(p); assert [r[0] for r in c.runs()] == [NEW, NEW]; c.same(new)


def refused(name, args=(), **how):   # nothing changes, this version plays, and it is not tried again today
    answer(name, *args, **how); c = Case(name, auto=1); err = c.end(c.start('--play'))
    c.same(old); assert [r[0] for r in c.runs()] == [OLD], c.runs(); assert '[update] not updated' in err, err
    assert abs(int(c.ini()['failed']) - time.time()) < 60
    n = len([g for g in gets if g[0] == name]); assert n <= 2; c.end(c.start('--play')); assert len([g for g in gets if g[0] == name]) == n, 'waits a day'
    return err


def left_alone(name, ini=None, extra=None, change=None):   # not even asked about
    answer(name); c = Case(name, **{'auto': 1, **(ini or {})}); want = dict(old)
    if change: change(c); want = {k: v for k, v in want.items() if (c.app / k).exists()}
    c.end(c.start('--play', **{'PT5_UPDATE_CHECK': '1', **(extra or {})})); c.same(want); assert [r[0] for r in c.runs()] == [OLD]
    assert not [g for g in gets if g[0] == name and g[1] != 'latest'], gets


def fails_at(file):
    name = 'fail-' + file.replace('/', '-').replace(' ', '-'); answer(name); c = Case(name, auto=1)
    c.end(c.start('--play', PT5_UPDATE_FAIL=file)); c.same(old); assert [r[0] for r in c.runs()] == [OLD]


def power_cut(file):
    name = 'cut-' + file.replace('/', '-').replace(' ', '-'); answer(name); c = Case(name, auto=1)
    c.end(c.start('--play', PT5_UPDATE_FAIL='!' + file), 9); assert tree(c.app) != {**old, 'mine.txt': b'mine', 'licenses/mine.txt': b'mine'} and not c.runs()
    (c.home / 'update.ini').write_text('[game]\nauto=0\n', encoding='utf-16'); c.end(c.start('--play', PT5_UPDATE_CHECK='0'))
    c.same(old); assert [r[0] for r in c.runs()] == [OLD]


def cut_after():   # everything was in place, only the clean-up is missing
    c = Case('cut-after', auto=0); steps = [('R' if n in old else 'A', n) for n in new] + [('D', n) for n in old if n not in new]
    for n in old: (c.app / n).unlink()
    write(c.app, new); write(c.app / '.update/old', old); (c.app / '.update/new').mkdir()
    (c.app / '.update/journal.txt').write_text(''.join(f'{k} {n}\n' for k, n in steps))
    c.end(c.start('--play', PT5_UPDATE_CHECK='0')); c.same(new); assert [r[0] for r in c.runs()] == [NEW]


def bad_journal():   # names that lead out of the folder are not followed
    c = Case('bad-journal'); (c.dir / 'outside.txt').write_text('mine'); up = c.app / '.update'
    (up / 'old').mkdir(parents=True); (up / 'journal.txt').write_text('R ../../outside.txt\nA ../../outside.txt\nA C:/x\nD .update/x\nX y\n')
    c.end(c.start('--play', PT5_UPDATE_CHECK='0')); c.same(old); assert (c.dir / 'outside.txt').read_text() == 'mine'


def in_use():   # a program that holds a file
    answer('in-use'); c = Case('in-use', auto=1); held = open(c.app / 'licenses/A.txt', 'rb')
    err = c.end(c.start('--play')); held.close(); c.same(old); assert 'A.txt' in err, err


def two_at_once():
    answer('two', slow=0.05); c = Case('two', auto=1); p = c.start('--play'); end = time.time() + 20
    while not (c.app / '.update/new.zip').exists(): assert time.time() < end; time.sleep(0.02)
    c.end(c.start('--check'), 1); updated(c, p)


# ---- the notice ----
user = ctypes.WinDLL('user32'); user.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
ENUM = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM); TITLE = 'Project Tourline 5 - update'


def click(p, button, title=TITLE):
    end = time.time() + 20
    while time.time() < end:
        found = []

        def one(h, _):
            pid = w.DWORD(); user.GetWindowThreadProcessId(h, ctypes.byref(pid)); t = ctypes.create_unicode_buffer(256); user.GetWindowTextW(h, t, 256)
            if pid.value == p.pid and user.IsWindowVisible(h) and (t.value == title or title is None and t.value and t.value not in (TITLE, 'Looking for the new version') and user.GetDlgItem(h, 2)): found.append(h)
            return True
        user.EnumWindows(ENUM(one), 0)
        if found: time.sleep(0.4)
        if found and title is None: user.SendMessageW(found[0], 0x111, 2, 0); return   # a plain message: OK
        if found: user.SendMessageW(found[0], 0x400 + 102, button, 0); return
        assert p.poll() is None, p.communicate()[1].decode(errors='replace'); time.sleep(0.05)
    raise AssertionError('no dialog')


def asked(name, *args):
    answer(name); c = Case(name); p = c.start(*args); click(p, 104); updated(c, p)


def sorry():   # said in words, then this version plays
    answer('sorry', digest='sha256:' + '0' * 64); c = Case('sorry'); p = c.start(); click(p, 104); click(p, 0, None); c.end(p); c.same(old); assert [r[0] for r in c.runs()] == [OLD]


def stopped():
    answer('stop', slow=0.2); c = Case('stop'); p = c.start(); click(p, 104)
    while not (c.app / '.update/new.zip').exists(): assert p.poll() is None; time.sleep(0.02)
    click(p, 2, 'Project Tourline 5'); c.end(p); c.same(old); assert not c.runs()


def in_the_window():   # "See what is new" on the System page; the new launcher comes back with its window and says so
    answer('window'); c = Case('window'); said = c.dir / 'state.txt'; user.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
    p = c.start('--play', PT5_LAUNCHER_UI='0', PT5_UPDATE_CHECK='0'); c.end(p)   # a first start, so the window opens on its first page
    p = c.start(PT5_LAUNCHER_UI='1', PT5_UI_STATE=str(said), PT5_LAUNCHER_SDL='0', GT5P_WEAK_PC='0')

    def state():
        try: return dict(l.split('=', 1) for l in said.read_text(encoding='utf-8').splitlines() if '=' in l)
        except OSError: return {}

    def window(other=0):
        found = []

        def one(h, _):
            pid = w.DWORD(); user.GetWindowThreadProcessId(h, ctypes.byref(pid)); t = ctypes.create_unicode_buffer(64); user.GetClassNameW(h, t, 64)
            if t.value == 'PT5Launcher' and user.IsWindowVisible(h) and pid.value != other: found.append(h)
            return True
        user.EnumWindows(ENUM(one), 0); return found[0] if found else None

    def until(test, key=None, seconds=20):
        end = time.time() + seconds
        while time.time() < end:
            s = state()
            if window() and s and test(s): return s
            if key and window() and (s.get('waiting') == '0' or 'ask' in s): user.PostMessageW(window(), 0x100, key, 1)
            time.sleep(.12)
        raise AssertionError(('window', state()))
    until(lambda s: s.get('page') == 'system', ord('E')); until(lambda s: s.get('title') == 'Updates', 0x28); user.PostMessageW(window(), 0x100, 0x0D, 1)
    s = until(lambda s: '0.8.2' in s.get('ask', '')); assert s['rows'].startswith('Update now|Open the download page|Later'), s
    until(lambda s: s['row'] == '0', 0x26); user.PostMessageW(window(), 0x100, 0x0D, 1); c.end(p)
    s = until(lambda s: s.get('note') == 'Updated to version 0.8.2'); assert s['page'] == 'play' and not s['update'], s
    user.PostMessageW(window(p.pid), 0x10, 0, 0); end = time.time() + 15
    while True:
        try: (c.home / 'storage.lock').unlink(); break
        except OSError: assert time.time() < end; time.sleep(.05)
    c.same(new); assert [r[0] for r in c.runs()] == [OLD]


def beside_a_game():   # "Check for updates.cmd" does not change files under it
    answer('running'); c = Case('running'); k = ctypes.WinDLL('kernel32'); k.CreateFileW.restype = w.HANDLE; k.CloseHandle.argtypes = [w.HANDLE]
    h = k.CreateFileW(str(c.home / 'storage.lock'), 0x40000000, 0, None, 4, 0, None); p = c.start('--check-updates'); click(p, 104); click(p, 0, None); c.end(p, 1); k.CloseHandle(h); c.same(old)
    assert not [g for g in gets if g[0] == 'running' and g[1] != 'latest']


def left_alone_offline():
    c = Case('gone', auto=1); err = c.end(c.start('--play')); c.same(old); assert 'could not be found' in err and [r[0] for r in c.runs()] == [OLD], err


broken = {**new, 'gt5.exe': b'another engine'}
missing = {k: v for k, v in new.items() if k != 'added.dll'}
other = listed({**new, 'release.ini': b'[release]\nport_version=0.8.3\n'})
outside = {**new, 'player-files.txt': new['player-files.txt'] + b'../x.txt\n'}
jobs = {
    'by itself': lambda: automatic('auto'),
    'without tar.exe': lambda: automatic('unzip', PT5_UNZIP='1'),
    'wrong hash': lambda: refused('hash', digest='sha256:' + '0' * 64), 'wrong size': lambda: refused('size', size=len(good) + 1),
    'cut-off download': lambda: refused('cutoff', cut=1), 'no hash': lambda: refused('nohash', drop=('digest',)),
    'another address': lambda: refused('address', browser_download_url='http://127.0.0.2/x.zip'),
    'no ZIP': lambda: refused('nozip', drop=('name',)), 'the same version': lambda: refused('same', tag='v' + OLD),
    'not a ZIP': lambda: refused('notzip', (b'not a zip' * 1000,)), 'another engine': lambda: refused('engine', (packed(broken),)),
    'a missing file': lambda: refused('missing', (packed(missing),)), 'another version inside': lambda: refused('inside', (packed(other),)),
    'no server': lambda: (answers.pop('gone', None), left_alone_offline()),
    'switched off': lambda: left_alone('off', extra={'PT5_SELF_UPDATE': '0', 'PT5_UPDATE_CHECK': '0'}),
    'RecompLauncher': lambda: left_alone('rl', extra={'RL_SESSION': 'x'}), 'not a player ZIP': lambda: left_alone('dev', extra={'PT5_UPDATE_CHECK': '0'}, change=lambda c: (c.app / 'player-files.txt').unlink()),
    'skipped version': lambda: left_alone('skip', {'skip': 'v' + NEW}), 'checks off': lambda: left_alone('checks', {'off': 1}),
    **{f'fails at {f}': (lambda f=f: fails_at(f)) for f in ('README.txt', 'added.dll', 'only-in-old.txt', 'tourline5.exe')},
    **{f'PC off at {f}': (lambda f=f: power_cut(f)) for f in ('gt5.exe', 'new folder/added.txt', 'licenses/old.txt', 'tourline5.exe')},
    'PC off at the end': cut_after, 'a changed journal': bad_journal, 'file in use': in_use, 'two at once': two_at_once,
    'Update now before a start': lambda: asked('notice', '--target=01.04'), 'Update now in the check': lambda: asked('check', '--check-updates'),
    'failed, said in words': sorry, 'stopped': stopped, 'in the window': in_the_window, 'beside a running game': beside_a_game,
}


spent = {}


def attempt(item):
    start = time.time()
    if '--times' in sys.argv: print(round(start % 1000, 1), item[0], flush=True)
    try: item[1](); return None
    except BaseException as e: return f'{item[0]}: {type(e).__name__}: {e}'
    finally: spent[item[0]] = time.time() - start


with ThreadPoolExecutor(8) as pool: problems = [p for p in pool.map(attempt, jobs.items()) if p]
if '--times' in sys.argv: print({k: round(v, 1) for k, v in spent.items()})
print('\n'.join(problems) if problems else f'PASS: {len(jobs)} cases: ' + ', '.join(jobs), flush=True)
print(f'build {built:.0f} s, slowest: ' + ', '.join(f'{k} {v:.0f} s' for k, v in sorted(spent.items(), key=lambda x: -x[1])[:4]))
server.shutdown()
if problems: sys.exit(f'FAILED: {len(problems)}; work folder: {WORK}')
if '--keep' in sys.argv: print('Kept:', WORK)
else:
    for _ in range(20):
        shutil.rmtree(WORK, ignore_errors=True)   # made by this test; holds no links
        if not WORK.exists(): break
        time.sleep(0.2)
