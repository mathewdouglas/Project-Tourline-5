"""Which saved shader records a start deletes (RSX_PSO_RECIPE_PLAY_DAYS, RSX_PSO_PRUNE_BUDGET_MS).

Runs the renderer's own pso_recipe_maintain over made-up records: a player who
comes back after a month keeps everything, one who played on 20 other days
loses what those did not use, and a large clean-up is spread over several
starts. No game, game data or GPU is used.
"""
from pathlib import Path
import os
import shutil
import subprocess

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5'))
work = root / 'scratch/recipe-prune-test'
work.mkdir(parents=True, exist_ok=True)
cmd = work / 'build.cmd'
cmd.write_text(f'''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /TC /w /O1 /MD /D_CRT_SECURE_NO_WARNINGS /I"{runtime}/libs/video" /I"{runtime}/include" /I"{runtime}/libs/system" /I"{runtime}/runtime/spu" /I"{runtime}" /Fo"{work}/test.obj" /Fe"{work}/test.exe" "{root}/scripts/test/recipe_prune.c" /link /FORCE:UNRESOLVED /ERRORLIMIT:0 user32.lib gdi32.lib d3d12.lib dxgi.lib d3dcompiler.lib dxguid.lib uuid.lib
if errorlevel 1 exit /b 1
''', encoding='ascii')
subprocess.run(['cmd', '/c', str(cmd)], cwd=root, check=True, stdout=subprocess.DEVNULL)
clean = {k: v for k, v in os.environ.items() if not k.startswith(('RSX_', 'GT5P_'))}
cache = work / 'cache'


def run(what, old=100, fresh=True, **env):
    if fresh:
        shutil.rmtree(cache, ignore_errors=True)
        cache.mkdir()
    out = subprocess.run([str(work / 'test.exe'), cache.as_posix(), what, str(old)], check=True, env={**clean, **env},
                         capture_output=True, text=True)
    return [int(x) for x in out.stdout.split()]


# records, shaders, race list, menu list, days, ms
assert run('new')[:5] == [110, 110, 60, 50, 1], 'first start with the list of days: nothing is deleted'
assert run('break')[:5] == [110, 110, 60, 50, 6], 'back after a month: nothing is deleted'
assert run('break', RSX_PSO_RECIPE_PLAY_DAYS='0')[:4] == [10, 10, 10, 0], 'the old rule loses all of them'
assert run('many')[:5] == [10, 10, 10, 0, 21], '20 days of play without them: deleted'
assert run('many', RSX_PSO_RECIPE_KEEP_DAYS='0')[:4] == [110, 110, 60, 50], 'off'
assert run('wrongclock')[:5] == [110, 110, 60, 50, 1], 'a clock that was ahead'
first = run('many', 6000, RSX_PSO_PRUNE_BUDGET_MS='40')
assert first[0] > 10 and first[2:4] == [10, 0], first      # out of both lists at once, files remain
starts = 1
now = first
while now[:2] != [10, 10]:
    now = run('again', fresh=False, RSX_PSO_PRUNE_BUDGET_MS='40')
    assert now[2:4] == [10, 0], now
    starts += 1
    assert starts < 200, now
shutil.rmtree(cache)
print(f'PASS: a break costs no records; 12,000 old files went in {starts} starts of 40 ms, the first took {first[5]} ms in all')
