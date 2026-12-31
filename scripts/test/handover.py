"""An engine started without its launcher hands over to tourline5.exe (src/pt5_handover.h, #138), and only then.

    .venv\\Scripts\\python scripts/test/handover.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(tempfile.mkdtemp(prefix='handover-'))
(WORK / 'engine.cpp').write_text(f'''#include "{(ROOT / 'src/pt5_handover.h').as_posix()}"
int main(int argc, char**) {{ int code = 0; if (pt5_handover::run(argc, code)) return code; puts(pt5_handover::launcher_gone(pt5_handover::own_folder()) ? "engine, launcher gone" : "engine"); return 1; }}
''')
# The stand-in launcher notes where it runs and starts the engine again, as a launcher with a fault might.
(WORK / 'launcher.cpp').write_text('''#include <cstdio>
#include <cstdlib>
#include <string>
int main(int argc, char**) {
    FILE* f = fopen("launched.txt", "a"); fprintf(f, "%d %s\\n", argc, getenv("PT5_HANDOVER")); fclose(f);
    if (getenv("AGAIN")) return system("runtime\\\\gt5.exe >nul 2>nul") == 1 ? 77 : 78;
    return 42; }
''')
(WORK / 'b.cmd').write_text('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
    'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
    + ''.join(f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /MT /W4 /D_CRT_SECURE_NO_WARNINGS /Fo"{WORK}/" /Fe"{WORK}/{n}.exe" "{WORK}/{n}.cpp" || exit /b 1\n'
              for n in ('engine', 'launcher')))
r = subprocess.run(['cmd', '/c', str(WORK / 'b.cmd')], capture_output=True, text=True)
assert not r.returncode, r.stdout + r.stderr

clean = {k: v for k, v in os.environ.items() if k.upper() not in ('GT5P_ROOT', 'PT5_HANDOVER', 'AGAIN')}
count = 0


def case(name, engine, launcher, code, launched, files=(), args=(), cwd='.', gone=False, **env):
    """`engine` and `launcher`: where they lie in the package (launcher None: there is none)."""
    global count
    count += 1
    home = WORK / f'c{count}' / 'Spiele (ä)' / 'pt5'
    (home / engine).parent.mkdir(parents=True)
    shutil.copy(WORK / 'engine.exe', home / engine)
    if launcher: shutil.copy(WORK / 'launcher.exe', home / launcher)
    for f in files:
        (home / f).parent.mkdir(parents=True, exist_ok=True); (home / f).write_bytes(b'x')
    p = subprocess.run([str(home / engine), *args], cwd=home / cwd, env={**clean, **env}, capture_output=True, text=True, timeout=60)
    note = (home / launcher).parent / 'launched.txt' if launcher else None
    said = note.read_text().split('\n')[:-1] if note and note.exists() else []
    assert p.returncode == code and said == launched, (name, p.returncode, said, p.stdout, p.stderr)
    assert ('engine' in p.stdout) == (not launched) and ('gone' in p.stdout) == gone, (name, p.stdout)


over = ['1 0']
case('package', 'runtime/gt5.exe', 'tourline5.exe', 42, over)
case('package, started from its own folder', 'runtime/gt5.exe', 'tourline5.exe', 42, over, cwd='runtime')
case('2.11', 'runtime/gt5_211.exe', 'tourline5.exe', 42, over)
case('source build', 'build/gt5.exe', 'build/tourline5.exe', 42, over)
case('no circle', 'runtime/gt5.exe', 'tourline5.exe', 77, over, AGAIN='1')
case('no launcher', 'runtime/gt5.exe', None, 1, [])
case('an antivirus took it', 'runtime/gt5.exe', None, 1, [], files=['pt5-release.ini'], gone=True)
case('a launcher above another folder is not ours', 'bin/gt5.exe', 'tourline5.exe', 1, [])
case('switched off', 'runtime/gt5.exe', 'tourline5.exe', 1, [], PT5_HANDOVER='0')
case('the launcher named the folder', 'runtime/gt5.exe', 'tourline5.exe', 1, [], GT5P_ROOT='.')
case('an argument', 'runtime/gt5.exe', 'tourline5.exe', 1, [], args=['x.elf'])
case('the game lies above', 'build/gt5.exe', 'build/tourline5.exe', 1, [], files=['input/EMAIN.ELF'])
case('the game lies in the current folder', 'runtime/gt5.exe', 'tourline5.exe', 1, [], files=['data/input/EMAIN.ELF'], cwd='data')
shutil.rmtree(WORK)
print(f'handover: {count} cases passed')
