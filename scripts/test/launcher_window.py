"""The launcher's window from start to end, with synthetic game files and a stand-in game.

The production launcher opens its real window on an invisible desktop (hidden_desktop.py) and is
moved with key presses; PT5_UI_STATE says what it shows. After one build these parts run at once:
  play   the window closes when the game's window is there, and comes back only after a crash,
         a freeze or an error; safe mode, reports, skipping the window, RecompLauncher
  setup  a new player with a controller, the in-window folder browser, setup from the disc alone,
         a moved disc folder (one step), a setup done by RecompLauncher (no step), a failed setup
  looks  what a chosen folder has wrong is said at once: disc, installation, updates, storage, engine
  stops  one bar over all steps, a question in the middle, closing the window in any step, no internet
  lists  settings, mods, saves, the update notice
  second 02.11: its own setup page, mods from ZIP files, the 01.04 save
No game data, real save, user profile, browser or Explorer window is touched. --keep keeps the
work folder. What the pages look like: launcher_ui.py.
"""
import atexit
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
import zipfile
import launcher_build
from iso_image import iso as make_iso

ROOT = Path(__file__).resolve().parents[2]
if '--inner' not in sys.argv:
    from hidden_desktop import run as hidden
    sys.exit(hidden([sys.executable, __file__, '--inner', *sys.argv[1:]]))
option = lambda name: next((a.split('=', 1)[1] for a in sys.argv if a.startswith(f'--{name}=')), '')
PART = option('part')
if PART: WORK = Path(option('work'))
else:
    (ROOT / 'scratch').mkdir(exist_ok=True)
    WORK = Path(tempfile.mkdtemp(prefix='launcher-window-', dir=ROOT / 'scratch'))
ELF = {'104': b'\x7fELF synthetic 01.04\n', '211': b'\x7fELF synthetic 02.11\n'}
PKG = b'synthetic update package'
sha = lambda b: hashlib.sha256(b).hexdigest()
page_marker = WORK / 'page-opened.txt'
page = WORK / 'page.cmd'
c_path = lambda p: str(p).replace('\\', '\\\\')

def sfo(path, **fields):
    keys = b''; values = b''; table = b''
    for key, value in fields.items():
        value = value.encode() + b'\0'
        table += struct.pack('<HHIII', len(keys), 0x204, len(value), len(value), len(values))
        keys += key.encode() + b'\0'; values += value
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack('<IIIII', 0x46535000, 0x101, 20 + len(table), 20 + len(table) + len(keys), len(fields)) + table + keys + values)


def install_fixture(folder, n, version):   # an installed GT5 as RPCS3 leaves it
    sfo(folder / 'PARAM.SFO', TITLE_ID='BCUS98114', APP_VER=version)
    for name, data in {'PDIPFS/K/4D': b'original volume header', 'PDIPFS/00/00': b'data', 'installed00.dat': b'installed', 'EBOOT.BIN': b'signed',
                       **({'EBOOT.elf': ELF[n]} if n == '211' else {})}.items():
        (folder / 'USRDIR' / name).parent.mkdir(parents=True, exist_ok=True); (folder / 'USRDIR' / name).write_bytes(data)


ENGINE = r'''
#include <windows.h>
#pragma comment(lib, "user32")
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include "pt5_restart.h"
namespace fs = std::filesystem;
int main(int argc, char** argv) {
    while (argc > 1 && (!strcmp(argv[1], "--allow-any-location") || !strcmp(argv[1], "--headless"))) { --argc; ++argv; }
    if (argc == 3 && !strcmp(argv[1], "--installpkg")) {      // as setup's own RPCS3
        const auto to = fs::current_path()/"dev_hdd0/game/BCUS98114"; fs::create_directories(to.parent_path());
        fs::copy(getenv("T_INSTALLED"), to, fs::copy_options::recursive | fs::copy_options::overwrite_existing); return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--decrypt")) {
        if (getenv("T_SLOW")) Sleep(6000);
        fs::path out = argv[2]; out.replace_extension(".elf"); fs::copy_file(getenv("T_ELF"), out); return 0;
    }
    // Each start takes the next line of T_PLAN: "ok", "crash", "freeze", "exit 3", "hold"; none left: ok.
    const fs::path runs = getenv("T_RUNS"); int n = 0; { std::ifstream f(runs); for (std::string l; std::getline(f, l);) ++n; }
    std::string todo; { std::ifstream f(getenv("T_PLAN")); for (int i = 0; std::getline(f, todo) && i < n; ++i) todo.clear(); }
    auto v = [](const char* k) { return std::string(getenv(k) ? getenv(k) : "-"); };
    std::ofstream(runs, std::ios::app) << v("GT5P_GAME_VERSION") << " rt=" << v("RSX_RT") << " fg=" << v("RSX_FG") << " aa=" << v("RSX_AA") << " mod=" << v("GT5P_MOD_ACTIVE")
        << " overlay=" << (getenv("PS3_FS_OVERLAY") ? 1 : 0) << " args=" << argc << " dred=" << v("RSX_DRED") << "\n";
    Sleep(500);
    HWND h = CreateWindowExW(0, L"STATIC", L"stand-in game", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, nullptr, nullptr, nullptr, nullptr);
    const int hold = getenv("T_HOLD") ? atoi(getenv("T_HOLD")) : 10;
    for (int i = 0; i < hold; ++i) { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(100); }
    DestroyWindow(h);
    if (todo == "crash") {
        fprintf(stderr, "[milestone] RaceStart\n\n[GT5P] ACCESS VIOLATION: read at host 0x10 (thread 5)\n[GT5P]   faulting module: gt5.exe+0x1234\n");
        fflush(stderr); ExitProcess(0xC0000005);
    }
    if (todo == "gfx") { fprintf(stderr, "[renderer-fatal] frame 562 Present failed: hr=0x887A0005\n"); fflush(stderr); ExitProcess(0x50543547); }
    if (todo == "freeze") { fprintf(stderr, "[milestone] RaceStart\n[stall] no present for 3001 ms after 900 presents\n[stall] no present for 11007 ms after 900 presents\n"); return 0; }
    if (todo.rfind("exit ", 0) == 0) { fprintf(stderr, "fatal: something went wrong\n"); return atoi(todo.c_str() + 5); }
    return 0;
}
'''


def build():
    from concurrent.futures import ThreadPoolExecutor
    vc = 'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
    cl = '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /MD /w /utf-8 /D_CRT_SECURE_NO_WARNINGS'

    def cmd(name, text):
        (WORK / f'{name}.cmd').write_text('@echo off\n' + vc + text)
        r = subprocess.run(['cmd', '/c', str(WORK / f'{name}.cmd')], capture_output=True, text=True, errors='replace')
        assert not r.returncode, r.stdout + r.stderr
    (WORK / 'engine.cpp').write_text(ENGINE)
    resource = (ROOT / 'launcher/launcher.rc.in').read_text().replace('@CMAKE_SOURCE_DIR@', ROOT.as_posix())
    for key, value in {'PROJECT_VERSION': '0.8.1', 'PROJECT_VERSION_MAJOR': '0', 'PROJECT_VERSION_MINOR': '8', 'PROJECT_VERSION_PATCH': '1'}.items():
        resource = resource.replace(f'@{key}@', value)
    (WORK / 'launcher.rc').write_text(resource)
    ui = f'{cl} /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /I"{WORK}" /I"{ROOT / "external/tomlplusplus"}" /c'
    with ThreadPoolExecutor(4) as pool:   # the parts that need no pinned hashes
        jobs = [pool.submit(cmd, 'engine', f'{cl} /I"{ROOT}/src" /Fo"{WORK}/engine.obj" /Fe"{WORK}/gt5.exe" "{WORK}/engine.cpp"\n')]
        jobs += [pool.submit(cmd, s.stem, f'{ui} /Fo"{WORK}/{s.stem}.obj" "{s}"\n') for s in launcher_build.WINDOW]
        jobs[0].result()
        shutil.copyfile(WORK / 'gt5.exe', WORK / 'gt5_211.exe')
        with zipfile.ZipFile(WORK / 'rpcs3.zip', 'w') as z: z.write(WORK / 'gt5.exe', 'rpcs3.exe')
        rpcs3 = (WORK / 'rpcs3.zip').read_bytes()
        install_fixture(WORK / 'measure', '104', '01.04'); measured = [f.stat().st_size for f in (WORK / 'measure').rglob('*') if f.is_file()]
        (WORK / 'pt5_launcher_config.h').write_text(
            f'#define PT5_ELF_SHA256 L"{sha(ELF["104"])}"\n#define PT5_ELF_BYTES {len(ELF["104"])}ull\n'
            f'#define PT5_ELF_211_SHA256 L"{sha(ELF["211"])}"\n#define PT5_ELF_211_BYTES {len(ELF["211"])}ull\n'
            f'#define PT5_DISC_PKG_SHA256 L"{sha(PKG)}"\n#define PT5_DISC_PKG_BYTES {len(PKG)}ull\n'
            f'#define PT5_DISC_PKG_INSTALLED_FILES {len(measured)}ull\n#define PT5_DISC_PKG_INSTALLED_BYTES {sum(measured)}ull\n'
            f'#define PT5_RPCS3_URL L"https://invalid.example/rpcs3.zip"\n#define PT5_RPCS3_SHA256 L"{sha(rpcs3)}"\n#define PT5_RPCS3_BYTES {len(rpcs3)}ull\n'
            f'#define PT5_SEVENZIP_URL L""\n#define PT5_SEVENZIP_SHA256 L"{"0" * 64}"\n#define PT5_SEVENZIP_BYTES 0ull\n'
            f'#define PT5_VERSION "0.8.1"\n#define PT5_RELEASES_URL L"{c_path(page)}"\n')
        jobs.append(pool.submit(cmd, 'launcher', f'rc /nologo /fo "{WORK}/launcher.res" "{WORK}/launcher.rc" || exit /b 1\n{ui} /Fo"{WORK}/launcher.obj" "{ROOT}/launcher/launcher.cpp"\n'))
        for j in jobs: j.result()
    objects = ' '.join(f'"{WORK}/{n}.obj"' for n in ('launcher', *(s.stem for s in launcher_build.WINDOW)))
    cmd('link', f'"C:\\Program Files\\LLVM\\bin\\lld-link.exe" /nologo /out:"{WORK}/tourline5.exe" {objects} "{WORK}/launcher.res" /SUBSYSTEM:WINDOWS /MANIFEST:NO {launcher_build.LIBS}\n')
    engine = sha((WORK / 'gt5.exe').read_bytes())
    (WORK / 'pt5-release.ini').write_text(f'[BCUS98114-v104]\nengine_sha256={engine}\n[BCUS98114-v211]\nengine_sha256={engine}\n')
    shutil.copytree(ROOT / 'assets/glyphs', WORK / 'assets/glyphs')
    (WORK / 'release.ini').write_text('[release]\nport_version=0.8.1\n'); (WORK / 'player-files.txt').write_text('tourline5.exe\n')   # as an unpacked player ZIP
    page.write_text(f'@echo opened>>"{page_marker}"\n')


if not PART:
    began = time.time(); build(); print(f'built in {time.time() - began:.0f} s', flush=True)
    names = option('only').split(',') if option('only') else ['play', 'setup', 'looks', 'stops', 'lists', 'second']
    parts = {n: subprocess.Popen([sys.executable, __file__, '--inner', f'--part={n}', f'--work={WORK}'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for n in names}
    failed = []
    for n, p in parts.items():
        try: out = p.communicate(timeout=110)[0]
        except subprocess.TimeoutExpired: p.kill(); out = p.communicate()[0] + b'timed out'
        print(out.decode(errors='replace').strip(), flush=True)
        if p.returncode: failed.append(n)
    if '--keep' in sys.argv: print('Kept:', WORK)
    else: shutil.rmtree(WORK, ignore_errors=True)   # made by this test; holds no links (PT5_STORAGE_LINK=0)
    sys.exit(f'FAILED: {failed}' if failed else 0)

BASE = WORK / PART; BASE.mkdir()


disc = BASE / 'My GT5 disc/PS3_GAME'
sfo(disc / 'PARAM.SFO', TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00')
(disc / 'USRDIR').mkdir(); (disc / 'USRDIR/GT.VOL').write_bytes(b'volume')
(disc / 'INSDIR').mkdir(); (disc / 'INSDIR/DATA000.PKG').write_bytes(PKG)
installed, elf = {}, {}
for n, version in (('104', '01.04'), ('211', '02.11')):
    installed[n] = BASE / f'installed{n}/dev_hdd0/game/BCUS98114'
    install_fixture(installed[n], n, version)
    elf[n] = BASE / f'{n}.elf'; elf[n].write_bytes(ELF[n])
home = BASE / 'home'; state_file = BASE / 'state.txt'; runs_file = BASE / 'runs.txt'; plan = BASE / 'plan.txt'; opened = BASE / 'opened.txt'
plan.write_text('')
env = {k: v for k, v in os.environ.items() if not k.startswith(('PT5_', 'GT5P_', 'PS3_', 'RSX_', 'RL_'))}
env.update(PT5_LAUNCHER_HOME=str(home), PT5_DISC_CHECK='0', PT5_VOLMAP='0', PT5_STORAGE_LINK='0', PT5_UPDATE_CHECK='0', PT5_UI_STATE=str(state_file),
           PT5_OPEN_LOG=str(opened), PT5_REPORT_WINDOWS_EVENTS='0', PT5_RPCS3_ARCHIVE=str(WORK / 'rpcs3.zip'), PT5_LAUNCHER_SDL='0', GT5P_WEAK_PC='0',
           GT5P_PICTURE_DIR=str(BASE / 'pictures'), T_RUNS=str(runs_file), T_PLAN=str(plan), T_INSTALLED=str(installed['104']), T_ELF=str(elf['104']))
runs = lambda: runs_file.read_text().splitlines() if runs_file.exists() else []
settings = home / 'gt5p_settings.toml'

user = ctypes.WinDLL('user32')
user.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
ENUM = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
KEYS = {'up': 0x26, 'down': 0x28, 'left': 0x25, 'right': 0x27, 'enter': 0x0D, 'esc': 0x1B}
PAD = {'up': 'u', 'down': 'd', 'left': '<', 'right': '>', 'enter': 'a', 'esc': 'b', 'X': 'x', 'Y': 'y', 'Q': 'l', 'E': 'r', 'Z': 'L', 'C': 'R'}


def windows(pid):
    found = []

    def one(h, _):
        p = w.DWORD(); user.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user.IsWindowVisible(h):
            t = ctypes.create_unicode_buffer(64); user.GetClassNameW(h, t, 64); found.append((h, t.value))
        return True
    user.EnumWindows(ENUM(one), 0)
    return found


class Launcher:
    def __init__(self, *args, pad=False, **extra):
        state_file.unlink(missing_ok=True); self.pad = pad; self.seen = []
        self.p = subprocess.Popen([str(WORK / 'tourline5.exe'), *map(str, args)], env={k: v for k, v in {**env, **extra}.items() if v is not None}, cwd=WORK,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        atexit.register(self.stop)

    def stop(self):   # a failed check leaves nothing running
        if self.p.poll() is None: subprocess.run(['taskkill', '/T', '/F', '/PID', str(self.p.pid)], capture_output=True)

    def window(self): return next((h for h, c in windows(self.p.pid) if c == 'PT5Launcher'), None)

    def state(self):
        for _ in range(50):
            try: text = state_file.read_text(encoding='utf-8'); break
            except (FileNotFoundError, PermissionError): text = ''; time.sleep(.01)
        s = dict(l.split('=', 1) for l in text.splitlines() if '=' in l)
        if s.get('rows'): s['rows'] = s['rows'].split('|')
        if s and (not self.seen or self.seen[-1] != s): self.seen.append(s)
        return s

    def until(self, what, test, seconds=20):
        end = time.time() + seconds
        while time.time() < end:
            s = self.state()
            if s and self.window() and test(s): return s
            if self.p.poll() is not None: raise AssertionError((what, 'launcher ended', self.p.returncode, self.p.stderr.read().decode(errors='replace'), self.seen[-3:]))
            time.sleep(.03)
        raise AssertionError((what, self.state(), windows(self.p.pid)))

    def on(self, name): return self.until(f'page {name}', lambda s: s.get('page') == name and s.get('waiting') == '0' and 'ask' not in s)
    def asked(self, part): return self.until(f'question {part}', lambda s: 'ask' in s and part in s['ask'])

    def press(self, *keys):
        for k in keys:
            h = self.window(); assert h, 'no window'
            before = self.state()
            if self.pad: user.PostMessageW(h, 0x8000 + 2, ord(PAD[k]), 2)
            else: user.PostMessageW(h, 0x100, KEYS.get(k, ord(k[0])), 1)
            end = time.time() + .4
            while time.time() < end and self.state() == before and self.p.poll() is None: time.sleep(.01)

    def go(self, label):   # to the row that starts with this
        for _ in range(400):
            s = self.state(); rows = s['rows']; at = next((i for i, r in enumerate(rows) if r.startswith(label)), None)
            assert at is not None, (label, rows)
            if int(s['row']) == at: return s
            self.press('down' if at > int(s['row']) else 'up')
        raise AssertionError(('cannot reach', label, self.state()))

    def pick(self, label, key='enter'): self.go(label); self.press(key)

    def tab(self, name):   # the five pages, from any of them
        for _ in range(6):
            if self.state()['page'] == name: return self.on(name)
            self.press('E'); time.sleep(.05)
        raise AssertionError((name, self.state()))


    def gone(self, seconds=15):   # the window closes while the launcher goes on
        end = time.time() + seconds
        while time.time() < end:
            if not self.window(): return
            time.sleep(.03)
        raise AssertionError(('the window is still there', self.state()))

    def end(self, code=0):
        err = self.p.communicate(timeout=30)[1].decode(errors='replace'); assert self.p.returncode == code, (self.p.returncode, err, self.seen[-3:]); return err


def configured(n, version, where=None):
    r = subprocess.run([str(WORK / 'tourline5.exe'), f'--target={version}', '--configure', '--game', str(disc.parent), '--game-data', str(installed[n]), '--elf', str(elf[n])],
                       env={**env, **({'PT5_LAUNCHER_HOME': str(where)} if where else {})}, cwd=WORK, capture_output=True, timeout=30)
    assert not r.returncode, r.stderr.decode(errors='replace')


def browse(l, to):   # the folder browser, from This PC or where it was last
    for _ in range(14):
        s = l.until('browser', lambda s: 'ask' in s)
        if s['ask'] == 'This PC': break
        l.pick('Up one folder'); time.sleep(.1)
    l.pick(to.anchor); time.sleep(.1)
    for part in to.parts[1:]: l.until(part, lambda s: any(r.startswith(part) for r in s.get('rows', []))); l.pick(part); l.until(part, lambda s: s.get('ask') == part)


def choose(l, label, to, key='enter'):   # a folder for a row of the setup page
    l.pick(label, key); browse(l, to); l.pick('Use this folder'); return l.on('setup')


def finish(l, code=0): user.PostMessageW(l.window(), 0x10, 0, 0); l.end(code)


ini = lambda text: (home / 'selection.ini').write_text(f'[game]\ntarget={text}\n', encoding='utf-16')
logged = lambda: opened.read_text(encoding='utf-8').splitlines() if opened.exists() else []

if PART == 'play':
    configured('104', '01.04'); plan.write_text('ok\ncrash\nok\nfreeze\ncrash\nexit 3\nok\nok\nok\ncrash\nok\ngfx\ngfx\nok\nok\ngfx\nok\n')
    l = Launcher(); s = l.on('play'); assert s['row'] == '0' and s['status'].startswith('Ready'), s
    l.press('enter'); l.until('starting', lambda s: 'start' in s); l.gone()
    assert l.p.poll() is None, 'the launcher waits for the game without a window'
    l.end(0); assert len(runs()) == 1 and 'rt=- fg=- aa=- mod=0' in runs()[0], runs()
    print('PASS: Play is chosen already; the window closes with the game window and the launcher ends with the game')

    l = Launcher(); l.on('play'); l.press('enter'); l.gone(); s = l.on('crash')
    assert s['title'] == 'Gran Turismo 5 crashed' and s['rows'][0] == 'Start in safe mode', s
    l.pick('Save the report only'); l.until('saved', lambda s: 'saved' in s.get('note', ''))
    l.pick('Report this on GitHub'); l.until('report', lambda s: 'Attach' in s.get('note', ''))
    log = logged(); assert len(log) == 3 and all('crash-' in x and '/select,' in x for x in log[:2]) and log[2].startswith('https://github.com/mathewdouglas/Project-Tourline-5/issues/new?title='), log
    l.pick('Start in safe mode'); l.gone(); l.end(0)
    assert 'rt=0 fg=0 aa=off mod=0 overlay=0' in runs()[2], runs()
    print('PASS: a crash brings the window back: reports, safe mode')

    l = Launcher(); l.on('play'); l.press('enter'); l.gone(); s = l.on('crash'); assert s['title'] == 'Gran Turismo 5 froze', s
    l.pick('Start normally'); l.gone(); l.on('crash')            # crashed again
    assert 'rt=- fg=- aa=-' in runs()[4], runs()
    l.press('esc'); l.on('play'); l.press('enter'); l.gone(); s = l.on('crash'); assert 'code 3' in s['title'] + str(l.state()) or 'error' in s['title'], s
    user.PostMessageW(l.window(), 0x10, 0, 0); l.end(1)
    print('PASS: a frozen game that was closed, a second crash and an error exit; back to the launcher; closing it')

    l = Launcher(); l.on('play'); l.go_play = l.press('up'); s = l.state(); assert s['row'] == '3', s
    l.press('enter'); l.until('saved', lambda s: s['row'] == '3' and 'Shift' in s['note']); assert 'skip = true' in settings.read_text()
    l.press('esc'); user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0); assert len(runs()) == 6
    l = Launcher(); l.gone(1); l.end(0); assert len(runs()) == 7 and not state_file.exists(), 'skipped: no window at all'
    l = Launcher('--launcher'); l.on('play'); user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0); assert len(runs()) == 7
    settings.write_text(settings.read_text().replace('skip = true', 'skip = false'))
    l = Launcher('--play'); l.end(0); l = Launcher(RL_SESSION='x'); l.end(0); assert len(runs()) == 9 and not state_file.exists()
    print('PASS: skip, --launcher, --play, and RecompLauncher starts without a window')
    l = Launcher(RL_SESSION='x'); s = l.on('crash'); assert s['rows'][-2] == 'Close', s; l.press('esc'); l.end(1)
    l = Launcher(PT5_LAUNCHER_UI='0'); l.end(0); assert len(runs()) == 11 and not state_file.exists()
    print('PASS: a crash shows the page under RecompLauncher too; PT5_LAUNCHER_UI=0 starts as before')
    for more, want in (({}, '-'), ({}, '1'), ({}, '1'), ({}, '-'), ({}, '-'), ({'PT5_LAUNCHER_DRED': '0'}, '-')):   # gfx, gfx, ok, ok, gfx, ok
        bad = plan.read_text().splitlines()[len(runs())] == 'gfx'
        l = Launcher(RL_SESSION='x', **more)
        if bad: s = l.on('crash'); assert s['title'] == 'Graphics rendering stopped', s; l.press('esc'); l.end(1)
        else: l.end(0)
        assert runs()[-1].endswith(f'dred={want}'), (want, runs()[-1])
    print('PASS: the start after a graphics error keeps notes of what the card draws, until one goes well')

if PART == 'setup':
    l = Launcher(pad=True); s = l.on('setup'); assert s['rows'][0] == 'Your disc [Choose]' and not any(r.startswith('Preset') for r in s['rows']), s
    l.pick('Your disc'); browse(l, disc.parent); s = l.state(); assert s['rows'][0] == 'Use this folder', s
    l.press('enter') if s['row'] == '0' else l.pick('Use this folder')
    s = l.on('setup'); assert s['rows'][0] == 'Your disc [Ready]' and 'Set up' in s['rows'], s
    l.pick('Storage'); (BASE / 'other drive').mkdir(); browse(l, BASE / 'other drive'); l.pick('Use this folder'); l.on('setup')
    l.pick('Set up'); s = l.on('play'); assert 'ready' in s['note'] or s['status'].startswith('Ready'), s
    assert any('busy' in x for x in l.seen), 'progress was shown'
    home = BASE / 'other drive'; settings = home / 'gt5p_settings.toml'
    assert (home / 'input/EMAIN.ELF').read_bytes() == ELF['104'] and not (home / 'tools').exists() and settings.exists(), list(home.iterdir())
    l.press('enter'); l.gone(); l.end(0); assert len(runs()) == 1
    print('PASS: a new player with a controller: disc, storage and picture in one page, 01.04 from the disc alone, then Play')

    moved = BASE / 'Moved disc'; disc.parent.rename(moved)
    l = Launcher('--play', pad=True); s = l.on('setup'); assert [r.split(' [')[0] for r in s['rows'] if r] == ['Your disc'], s
    l.pick('Your disc'); browse(l, moved); l.pick('Use this folder'); l.on('setup'); l.pick('Continue'); l.gone(); l.end(0); assert len(runs()) == 2
    print('PASS: a moved disc folder asks for that one step, and --play goes on to the game')

    rl = BASE / 'rl home'; disc = moved / 'PS3_GAME'
    r = subprocess.run([str(WORK / 'tourline5.exe'), '--recomplauncher-prepare', '--game', str(disc.parent)], env={**env, 'PT5_LAUNCHER_HOME': str(rl)}, cwd=WORK, capture_output=True, timeout=30)
    assert not r.returncode, r.stderr.decode(errors='replace')
    l = Launcher(PT5_LAUNCHER_HOME=str(rl)); s = l.on('play'); assert s['status'].startswith('Ready'), s
    assert all(x['page'] != 'setup' for x in l.seen); l.press('enter'); l.gone(); l.end(0)
    l = Launcher(PT5_LAUNCHER_HOME=str(rl), RL_SESSION='x'); l.end(0); assert not state_file.exists() and len(runs()) == 4
    print('PASS: set up by RecompLauncher: no setup step, with or without RecompLauncher running')

    fresh = BASE / 'fresh'
    l = Launcher(pad=True, PT5_LAUNCHER_HOME=str(fresh), T_INSTALLED=str(BASE / 'nothing')); l.on('setup'); choose(l, 'Your disc', moved); l.pick('Set up')
    s = l.asked('could not continue'); assert any(r.startswith('Report this on GitHub') for r in s['rows']), s
    l.pick('Save a problem report'); l.on('setup'); assert len(logged()) == 1 and 'setup-' in logged()[0], logged()
    user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0)
    print('PASS: a failed setup says why, offers a report and stays on the page')

if PART == 'looks':
    def value(s, label): return next((r.split(' [')[1][:-1] for r in s['rows'] if r.startswith(label + ' [')), None)
    pkg = disc / 'INSDIR/DATA000.PKG'; pkg.unlink()
    l = Launcher(pad=True); l.on('setup'); s = choose(l, 'Your disc', disc.parent)
    assert value(s, 'Your disc') == 'Incomplete' and 'INSDIR' in s['text'] and 'Set up' not in s['rows'], s
    s = choose(l, 'Game data', installed['104'].parents[2]); assert value(s, 'Your disc') == 'Ready' and value(s, 'Game data') == 'Ready' and 'Set up' in s['rows'], s
    s = choose(l, 'Game data', installed['211'].parents[2]); assert value(s, 'Game data') == 'Wrong version' and '02.11' in s['text'] and 'Set up' not in s['rows'], s
    junk = BASE / 'junk'; junk.mkdir(); (junk / 'readme.txt').write_text('x')
    s = choose(l, 'Game data', junk); assert value(s, 'Game data') == 'Not found' and 'Set up' not in s['rows'], s
    l.go('Game data'); l.press('Y'); l.until('disc', lambda s: s.get('page') == 'setup' and value(s, 'Your disc') == 'Incomplete')
    pkg.write_bytes(b'x' * (len(PKG) - 3)); s = choose(l, 'Your disc', disc.parent); assert value(s, 'Your disc') == 'Damaged', s
    pkg.write_bytes(PKG); s = choose(l, 'Your disc', disc.parent); assert value(s, 'Your disc') == 'Ready' and 'Set up' in s['rows'], s
    print('PASS: a disc copy without its update, and a wrong installation, are named when they are chosen')

    l.pick('Version'); s = l.until('02.11', lambda s: s['waiting'] == '0' and value(s, 'Version') == '02.11')
    s = choose(l, 'Game data', junk); assert value(s, 'Game data').startswith('0 of ') and 'no update packages' in s['text'], s
    l.pick('Version'); l.until('01.04', lambda s: s['waiting'] == '0' and value(s, 'Version') == '01.04')
    l.pick('Storage'); browse(l, junk); l.pick('Use this folder'); s = l.asked('already contains files'); l.press('esc'); s = l.on('setup')
    assert 'junk' not in s['text'] and 'Set up' in s['rows'], s
    (junk / 'Tourline 5').mkdir(); (junk / 'Tourline 5/mine.txt').write_text('x')
    l.pick('Storage'); browse(l, junk); l.pick('Use this folder'); s = l.until('refused', lambda s: 'ask' in s and 'already in use' in s['text'] + s['ask'])
    assert s['rows'] == ['OK', ''] or [r for r in s['rows'] if r] == ['OK'], ('no report for a wrong folder', s)
    l.press('enter'); l.on('setup'); finish(l); assert not (home / 'gamedata').exists()
    print('PASS: update packages are counted, and a storage folder is refused when it is chosen, with nothing but OK')

    for id, version, words in (('BCES00569', '01.00', 'European'), ('BCUS98158', '01.00', 'another US disc')):
        sfo(disc / 'PARAM.SFO', TITLE_ID=id, VERSION=version, TITLE='Gran Turismo 5')
        l = Launcher(pad=True); l.on('setup'); s = choose(l, 'Your disc', disc.parent); assert value(s, 'Your disc') == 'Wrong disc' and words in s['text'] and id in s['text'], s; finish(l)
    iso = BASE / 'iso'; iso.mkdir(); (iso / 'gt5.iso').write_text('x')
    l = Launcher(pad=True); l.on('setup'); s = choose(l, 'Your disc', iso); assert value(s, 'Your disc') == 'Not a disc image' and 'gt5.iso' in s['text'], s
    (iso / 'other.iso').write_text('x'); s = choose(l, 'Your disc', iso); assert value(s, 'Your disc') == 'Not extracted' and 'more than one disc image' in s['text'], s
    # A decrypted image, chosen as a file: everything the folder has, read in place.
    files = {'PS3_GAME/' + p.relative_to(disc).as_posix(): p.read_bytes() for p in disc.rglob('*') if p.is_file()}
    files['PS3_GAME/PARAM.SFO'] = (sfo(BASE / 'us.sfo', TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00'), (BASE / 'us.sfo').read_bytes())[1]; volume = files['PS3_GAME/USRDIR/GT.VOL']
    def image(name, first):
        (BASE / 'images').mkdir(exist_ok=True); files['PS3_GAME/USRDIR/GT.VOL'] = first + volume + b'v' * 100; (BASE / 'images' / name).write_bytes(make_iso(files)[0])
    image('encrypted.iso', b'zzzz'); image('gt5.iso', b'\x49\xC1\x69\x50'); image('other.iso', b'')
    def choose_iso(name): l.pick('Your disc', 'X'); browse(l, BASE / 'images'); l.pick(name); return l.on('setup')
    s = choose_iso('encrypted.iso'); assert value(s, 'Your disc') == 'Encrypted' and 'does not decrypt' in s['text'] and 'Set up' not in s['rows'], s
    s = choose_iso('gt5.iso'); assert value(s, 'Your disc') == 'Ready' and 'Set up' in s['rows'], s
    sfo(disc / 'PARAM.SFO', TITLE_ID='BCUS98114', VERSION='04.00', APP_VER='01.00'); s = choose(l, 'Your disc', disc.parent)
    assert value(s, 'Version') == '02.11', s
    s = l.go('Version'); assert 'XL Edition' in s['text'] and '01.04' not in s['actions'], s; finish(l)
    print('PASS: the European disc, an ISO file and the XL Edition are named; the XL Edition is not offered as 01.04')

    sfo(disc / 'PARAM.SFO', TITLE_ID='BCUS98114', VERSION='02.00', APP_VER='01.00'); whole = WORK; WORK = BASE / 'app'; WORK.mkdir()
    for f in ('tourline5.exe', 'pt5-release.ini'): shutil.copyfile(whole / f, WORK / f)
    shutil.copytree(whole / 'assets', WORK / 'assets')
    l = Launcher(pad=True); s = l.on('setup'); assert [r for r in s['rows'] if r] == ['gt5.exe [Missing]'] and 'ZIP' in s['text'] and 'antivirus' in s['text'], s
    l.press('X'); time.sleep(.5); assert any('page.cmd' in x or 'releases' in x for x in logged()), logged(); finish(l)
    (WORK / 'gt5.exe').write_bytes(b'cut off'); l = Launcher(pad=True); s = l.on('setup'); assert s['rows'][0] == 'gt5.exe [Damaged]', s; finish(l)
    shutil.copyfile(whole / 'gt5_211.exe', WORK / 'gt5_211.exe'); (WORK / 'gt5.exe').unlink(); l = Launcher(pad=True); s = l.on('setup'); assert s['rows'][0] == 'Your disc [Choose]' and value(s, 'Game data') == 'Choose', s; finish(l)
    print('PASS: a missing or damaged game program is the first thing the window says')

    WORK = whole; pkg.unlink(); l = Launcher(pad=True, PT5_SETUP_CHECKS='0'); l.on('setup'); s = choose(l, 'Your disc', disc.parent); assert value(s, 'Your disc') == 'Ready' and 'Set up' in s['rows'], s
    finish(l); print('PASS: PT5_SETUP_CHECKS=0 looks later, as before')

if PART == 'stops':
    def told(l, key): return [x[key] for x in l.seen if key in x]
    manifest = BASE / 'manifest.txt'; volume = disc / 'USRDIR/GT.VOL'; reference = b'v' * 300000
    manifest.write_text(f'{len(reference)} {sha(reference)} {sha(reference)} USRDIR/GT.VOL\n'); volume.write_bytes(b'w' * 300000)
    l = Launcher(pad=True, PT5_DISC_CHECK=None, PT5_DISC_MANIFEST=str(manifest)); l.on('setup'); s = choose(l, 'Your disc', disc.parent)
    assert s['rows'][0] == 'Your disc [Has a problem]' and 'GT.VOL' in s['text'] and 'Set up' in s['rows'], s
    l.pick('Set up'); s = l.asked('copy has problems'); l.pick('Cancel setup'); l.on('setup'); assert not (home / 'input').exists()
    l.pick('Set up'); l.asked('copy has problems'); l.pick('Continue setup anyway'); s = l.on('play'); assert s['status'].startswith('Ready') and 'shaders' in s['status'], s; finish(l)
    print('PASS: a damaged disc is named when it is chosen; its question is shown in the middle of the setup')

    volume.write_bytes(reference); env.update(PT5_LAUNCHER_HOME=str(BASE / 'home2')); home = BASE / 'home2'
    l = Launcher(pad=True, T_SLOW='1'); l.on('setup'); choose(l, 'Your disc', disc.parent); l.pick('Set up')
    l.until('decrypting', lambda s: 'Decrypting' in s.get('text', '')); began = time.time(); user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0)
    assert time.time() - began < 2.5 and not (home / 'input/EMAIN.ELF').exists(), (time.time() - began, 'closed while RPCS3 works')
    done = [int(x) for x in told(l, 'done')]; assert done == sorted(done) and done[-1] > 0, done
    part = [int(x.split()[1]) for x in told(l, 'step')]; assert part == sorted(part) and part[-1] == 4 and all(x.endswith(' of 5') for x in told(l, 'step')), told(l, 'step')
    l = Launcher(pad=True, T_SLOW='1'); l.on('setup'); choose(l, 'Your disc', disc.parent); l.pick('Set up'); l.until('decrypting', lambda s: 'Decrypting' in s.get('text', '')); l.press('esc'); l.on('setup')
    l.pick('Set up'); s = l.until('done', lambda s: s.get('page') == 'play' and 'status' in s, 30); assert s['status'].startswith('Ready'), s; finish(l)
    print('PASS: one bar over five steps; closing the window or Stop ends the setup in the middle of a step, and it can be run again')

    downloads = BASE / 'Downloads'; downloads.mkdir(); env.update(PT5_LAUNCHER_HOME=str(BASE / 'home3'), PT5_RPCS3_ARCHIVE='', PT5_DOWNLOADS_DIR=str(downloads)); home = BASE / 'home3'
    l = Launcher(pad=True); l.on('setup'); choose(l, 'Your disc', disc.parent); l.pick('Set up'); s = l.until('question', lambda s: 'could not be downloaded' in s.get('ask', ''), 60)
    assert 'Downloads folder' in s['text'] and s['rows'][0] == 'Try again', s
    l.pick('Open the download page'); l.until('back', lambda s: s.get('row') == '0' and 'ask' in s); assert logged()[-1].startswith('https://invalid.example/rpcs3.zip'), logged()
    shutil.copyfile(WORK / 'rpcs3.zip', downloads / 'rpcs3.zip'); l.pick('Try again'); s = l.until('done', lambda s: s.get('page') == 'play' and 'status' in s, 30); assert s['status'].startswith('Ready'), s; finish(l)
    print('PASS: without internet: try again, or the download page and the file from the Downloads folder')

    env.update(PT5_LAUNCHER_HOME=str(BASE / 'home4'), PT5_SETUP_STEPS='0', PT5_RPCS3_ARCHIVE=str(WORK / 'rpcs3.zip')); home = BASE / 'home4'
    l = Launcher(pad=True); l.on('setup'); choose(l, 'Your disc', disc.parent); l.pick('Set up'); l.until('done', lambda s: s.get('page') == 'play' and 'status' in s, 30); assert not any(told(l, 'step')), told(l, 'step'); finish(l)
    print('PASS: PT5_SETUP_STEPS=0: a bar for every part, as before')

if PART == 'lists':
    class Server(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            body = json.dumps({'tag_name': 'v0.8.2'}).encode(); self.send_response(200); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)

        def log_message(self, *a): pass
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Server); threading.Thread(target=server.serve_forever, daemon=True).start()
    configured('104', '01.04'); settings.write_text('[video]\nresolution = "1080p"\nmsaa = 4\n[keyboard]\ncross = "K"\n')
    net = {'PT5_UPDATE_CHECK': None, 'PT5_UPDATE_URL': f'http://127.0.0.1:{server.server_port}/latest'}
    l = Launcher(**net); l.on('play'); l.until('update shown', lambda s: s['update'] == '0.8.2 is out')
    l.tab('system'); l.pick('Updates'); s = l.asked('0.8.2'); assert any('Later' in r for r in s['rows']) and any('Skip' in r for r in s['rows']), s
    l.pick('Later'); s = l.on('system'); assert s['update'] == '', s
    l.pick('Updates'); l.asked('0.8.2'); l.pick('Open the download page'); end = time.time() + 15   # Windows may look at the .cmd first
    while not page_marker.exists(): assert time.time() < end, 'download page'; time.sleep(.05)
    # Update by itself: only when asked for (what it does: launcher_update.py)
    said = lambda: (home / 'update.ini').read_text(encoding='utf-16')
    l.on('system'); s = l.go('Updates'); assert 'Update by itself' in s['actions'] and 'auto=0' in said() and 'by itself' in s['text'], s
    l.press('Y'); s = l.until('by itself', lambda s: s['waiting'] == '0' and 'Ask me first' in s['actions']); assert 'auto=1' in said()
    l.press('Y'); l.until('ask', lambda s: s['waiting'] == '0' and 'Update by itself' in s['actions']); assert 'auto=0' in said()
    l.press('esc'); l.on('play'); s = l.tab('settings')
    assert s['rows'][0] == 'Preset [Your own]', s
    l.go('Resolution'); l.press('right'); time.sleep(.4)
    text = settings.read_text(); assert 'resolution = "1440p"' in text and 'msaa = 4' in text and 'cross = "K"' in text, text[:3000]
    l.press('left', 'left'); time.sleep(.4); assert 'resolution = "720p"' in settings.read_text()
    print('PASS: update notice with Later and the download page; settings change one value and keep the others')

    def write_save(text):
        for d in ('BCUS98114-GAME', 'BCUS98114-BKUP'):
            f = home / 'gamedata/dev_hdd0/home/00000001/savedata' / d; f.mkdir(parents=True, exist_ok=True)
            (f / 'PARAM.SFO').write_text('TITLE=x'); (f / 'GT5.0').write_text(text)
    live = lambda: (home / 'gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0').read_text()
    user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0)
    for text in ('first', 'second'): write_save(text); l = Launcher(); l.on('play'); l.until('copied', lambda s: 'backed up' in s['status']); user.PostMessageW(l.window(), 0x10, 0, 0); l.end(0)
    assert len(list((home / 'backups/saves/BCUS98114-v104').iterdir())) == 2, 'opening the launcher backs up a changed save'
    l = Launcher(); l.on('play'); s = l.tab('saves'); l.press('down', 'enter'); s = l.asked('Go back to')
    l.press('esc'); l.on('saves'); assert live() == 'second'; l.press('enter'); l.asked('Go back to'); l.pick('Restore'); l.until('restored', lambda s: 'Restored' in s.get('note', '')); assert live() == 'first'
    print('PASS: saves are copied when the launcher opens, listed and restored after a question')
    s = l.tab('mods'); assert s['rows'][0].startswith('Add a mod'), s
    s = l.tab('system'); l.pick('Report a problem'); l.until('report', lambda s: len(logged()) >= 2 or None); time.sleep(.3)
    assert any('report-' in x for x in logged()) and any('issues/new' in x for x in logged()), logged()
    l.pick('Storage'); time.sleep(.3); assert any(str(home).lower() in x.lower() and 'select' not in x for x in logged()), logged()
    l.press('esc'); l.on('play'); l.press('enter'); l.gone(); l.end(0); assert len(runs()) == 1
    print('PASS: a problem can be reported without a crash; storage opens')

if PART == 'second':
    configured('104', '01.04')
    for d in ('BCUS98114-GAME', 'BCUS98114-BKUP'):
        f = home / 'gamedata/dev_hdd0/home/00000001/savedata' / d; f.mkdir(parents=True); (f / 'PARAM.SFO').write_text('TITLE=x'); (f / 'GT5.0').write_text('career')
    l = Launcher(pad=True); l.on('play'); l.press('Y'); s = l.until('02.11', lambda s: s.get('selected') == '1' and s['waiting'] == '0'); assert 'Not set up' in s['status'], s
    l.press('up') if s['row'] != '0' else None; l.press('enter') if l.state()['row'] == '0' else None
    s = l.on('setup'); assert s['rows'][0] == 'Your disc [Ready]' and 'Version [02.11]' in s['rows'] and 'Game data [Choose]' in s['rows'], s
    s = l.go('Game data'); assert s['actions'].startswith('Choose the updates|Use an installation'), s
    l.press('X')
    for _ in range(12):
        s = l.until('browser', lambda s: 'ask' in s)
        if s['ask'] == 'This PC': break
        l.pick('Up one folder'); time.sleep(.1)
    to = installed['211'].parents[2]; l.pick(to.anchor)
    for part in to.parts[1:]: l.until(part, lambda s: any(r.startswith(part) for r in s.get('rows', []))); l.pick(part); l.until(part, lambda s: s.get('ask') == part)
    l.pick('Use this folder'); l.on('setup'); l.pick('Set up'); s = l.on('play'); assert s['selected'] == '1' and s['status'].startswith('Ready'), s
    print('PASS: 02.11 beside 01.04 from a finished installation')

    zips = BASE / 'zips'; zips.mkdir()
    for name, extra in (('Synthetic_Mod_1.0_(US-BCUS98114).zip', {'Camera_Addon/PDIPFS/K/4D': b'addon'}), ('Second_Mod.zip', {})):
        with zipfile.ZipFile(zips / name, 'w') as z:
            for n, d in {'PDIPFS/K/4D': b'modded', 'PDIPFS/9/AA': name.encode(), 'PDIPFS_ORIGINAL/K/4D': b'original volume header', **extra}.items(): z.writestr(n, d)
    l.tab('mods'); l.press('enter')
    for name in ('Synthetic_Mod_1.0_(US-BCUS98114).zip', 'Second_Mod.zip'):
        if name.startswith('Syn'):
            for _ in range(14):
                s = l.until('browser', lambda s: 'ask' in s)
                if s['ask'] == BASE.name: break
                l.pick('Up one folder') if s['ask'] != 'This PC' else l.pick(BASE.anchor); time.sleep(.1)
                if s['ask'] == 'This PC':
                    for part in BASE.parts[1:]: l.until(part, lambda s: any(r.startswith(part) for r in s.get('rows', []))); l.pick(part); l.until(part, lambda s: s.get('ask') == part)
            l.pick('zips'); l.until('zips', lambda s: s.get('ask') == 'zips')
        else: l.pick('Add a mod'); l.until('zips', lambda s: s.get('ask') == 'zips')
        l.pick(name); l.until('installed', lambda s: 'installed' in s.get('note', '') and s['waiting'] == '0')
    s = l.state(); on = [r for r in s['rows'] if r.endswith('[on]')]; off = [r for r in s['rows'] if r.endswith('[off]')]
    assert len(on) == 2 and on[0].startswith('Second') and len(off) == 1, s
    l.pick(on[0], 'X'); s = l.until('moved', lambda s: s['waiting'] == '0' and [r for r in s['rows'] if r.endswith('[on]')][0].startswith('Synthetic'))
    l.pick('Second'); l.until('off', lambda s: s['waiting'] == '0' and any(r.startswith('Second') and r.endswith('[off]') for r in s['rows']))
    l.go('Second'); l.press('Y'); assert 'Press again' in l.state()['actions'], l.state(); l.press('Y'); l.until('removed', lambda s: s['waiting'] == '0' and not any(r.startswith('Second') for r in s['rows']))
    print('PASS: mods from ZIP files, order, off, and remove after a second press')
    l.tab('saves'); l.pick('Copy my 01.04 save here'); l.asked('was copied'); l.press('enter'); l.on('saves')
    assert (home / 'targets/BCUS98114-v211/gamedata/dev_hdd0/home/00000001/savedata/BCUS98114-GAME/GT5.0').read_text() == 'career'
    l.press('esc'); l.on('play'); l.press('enter'); l.gone(); l.end(0); assert runs()[-1].startswith('02.11') or runs()[-1].startswith('2.11'), runs(); assert 'overlay=1' in runs()[-1], runs()
    print('PASS: the 01.04 save is copied; 02.11 starts with the mod')
