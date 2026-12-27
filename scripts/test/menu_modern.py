"""The F1 page's Modern style without the game: every setting has one place, everything fits, input works.

menu_modern.py [--out FOLDER] [--back PICTURE]
Fails when a row of items() (gt5p_settings_ui.cpp) has no place in gt5p_menu_map.h. --out: PNG files of every page.
"""
import argparse, os, pathlib, re, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get('PS3RECOMP_DIR') or ROOT.parent / 'ps3recomp-tourline5')
VC = r'"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"'
CLANG, LINK = r'"C:\Program Files\LLVM\bin\clang-cl.exe"', r'"C:\Program Files\LLVM\bin\lld-link.exe"'
FONTS = ((201, 'Archivo-Text.ttf'), (202, 'Archivo-Medium.ttf'), (203, 'Archivo-Title.ttf'))
SOURCES = ('scripts/test/menu_modern.cpp', 'src/gt5p_settings.cpp', 'src/gt5p_keymap.cpp', 'src/gt5p_menu_sign.cpp')

def run(folder, name, lines):
    (folder / name).write_text(f'@echo off\r\ncall {VC} >nul || exit /b 1\r\n' + '\r\n'.join(lines) + '\r\n')
    r = subprocess.run(['cmd', '/c', str(folder / name)], capture_output=True, text=True, errors='replace', cwd=folder)
    return r.returncode, r.stdout + r.stderr

def build(folder):
    (folder / 'fonts.rc').write_text(''.join(f'{n} RCDATA "{(ROOT / "launcher/fonts" / f).as_posix()}"\n' for n, f in FONTS))
    flags = (f'/nologo /c /std:c++20 /EHsc /MD /O1 /D_CRT_SECURE_NO_WARNINGS /DGT5P_TARGET_ID=0 /W0 /I"{ROOT / "src"}" /I"{ROOT / "external/tomlplusplus"}" '
             f'/I"{RT / "include"}" /I"{RT / "runtime/ppu"}" /I"{RT / "libs/input"}"')
    code, out = run(folder, 'cc.cmd', ['rc /nologo fonts.rc || exit /b 1'] + [f'{CLANG} {flags} "{ROOT / s}" || exit /b 1' for s in SOURCES])
    assert not code, out[-6000:]
    link = (f'{LINK} /nologo /errorlimit:0 /out:menu.exe /subsystem:console ' + ' '.join(pathlib.Path(s).stem + '.obj' for s in SOURCES) +
            ' fonts.res user32.lib gdi32.lib shell32.lib ole32.lib uuid.lib advapi32.lib')
    # What the page calls in the rest of the port and the runtime: functions that do nothing.
    _, out = run(folder, 'l1.cmd', [link + ' /demangle:no'])
    names = sorted(set(re.findall(r'undefined symbol: (\S+)', out)))
    (folder / 'stubs.rsp').write_text('\n'.join(f'/alternatename:{n}=stub_' + ('one' if re.search('has_|available', n) else 'fn') for n in names))
    code, out = run(folder, 'l2.cmd', [link + ' @stubs.rsp'])
    assert not code, out[-6000:]
    return folder / 'menu.exe'

if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('--out', default=''); p.add_argument('--back', default='')
    a = p.parse_args()
    if a.out: os.makedirs(a.out, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='pt5-menu-') as t:
        exe = build(pathlib.Path(t))
        env = {k: v for k, v in os.environ.items() if not k.startswith(('GT5P_', 'RSX_', 'PAD_', 'PS3_', 'PT5_', 'SPURS_'))}
        env.update(GT5P_SETTINGS=str(pathlib.Path(t) / 'settings.toml'), GT5P_MOD_CHOICES='Off|Master Mod 2.0.0', GT5P_VERSION_211_SUPPORTED='1')
        sys.exit(subprocess.run([str(exe), a.out and os.path.abspath(a.out), str(ROOT / 'assets'), a.back and os.path.abspath(a.back)], timeout=170, cwd=t, env=env).returncode)
