"""The launcher's window, without a window: every page into PNG files and every button pressed.

launcher_ui.py [--out FOLDER] [--pictures FOLDER]
"""
import argparse, os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
VC = r'"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"'
CLANG = r'"C:\Program Files\LLVM\bin\clang-cl.exe"'
LIBS = 'user32.lib ole32.lib shell32.lib uuid.lib'

def build(folder, main, define='/DPT5_UI_TEST'):
    rc = folder / 'fonts.rc'
    rc.write_text(''.join(f'{n} RCDATA "{(ROOT / "launcher/fonts" / f).as_posix()}"\n' for n, f in ((201, 'Archivo-Text.ttf'), (202, 'Archivo-Medium.ttf'), (203, 'Archivo-Title.ttf'))))
    exe = folder / 'launcher_ui.exe'
    cmd = folder / 'build.cmd'
    cmd.write_text(f'@echo off\r\ncall {VC} >nul || exit /b 1\r\nrc /nologo "{rc}" || exit /b 1\r\n'
        f'{CLANG} /nologo /std:c++20 /EHsc /MD /O1 /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /D_CRT_SECURE_NO_WARNINGS {define} '
        f'/W3 /I"{ROOT / "external/tomlplusplus"}" /Fo"{folder}\\\\" /Fe"{exe}" "{main}" "{ROOT / "launcher/ui/ui.cpp"}" '
        f'"{ROOT / "src/gt5p_settings.cpp"}" "{ROOT / "src/gt5p_keymap.cpp"}" "{folder / "fonts.res"}" /link {LIBS}\r\n')
    r = subprocess.run(['cmd', '/c', str(cmd)], capture_output=True, text=True, cwd=folder)
    out = '\n'.join(l for l in (r.stdout + r.stderr).splitlines() if 'warning' in l or 'error' in l or 'undefined' in l)
    if out: print(out[:6000])
    assert not r.returncode, 'build failed'
    return exe

if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('--out', default=''); p.add_argument('--pictures', default='')
    a = p.parse_args()
    if a.out: os.makedirs(a.out, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='pt5-ui-') as t:
        exe = build(pathlib.Path(t), ROOT / 'scripts/test/launcher_ui.cpp')
        sys.exit(subprocess.run([str(exe), a.out and os.path.abspath(a.out), str(ROOT / 'assets'), a.pictures], timeout=120).returncode)
