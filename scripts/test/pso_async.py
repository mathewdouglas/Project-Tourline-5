"""Compile the production PSO queue with a real WARP device and delayed driver calls."""
from pathlib import Path
import re
import shutil
import subprocess
import os
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402
root=Path(__file__).resolve().parents[2]
runtime=Path(os.environ.get('PS3RECOMP_DIR',root.parent/'ps3recomp-tourline5'))
work=root/'scratch/pso-async-test';work.mkdir(exist_ok=True)
data=work/'data'   # recipes of an earlier run would change the counts
if data.exists(): shutil.rmtree(data)
data.mkdir()
s=backend_text(runtime)
# The driver calls and files the test plays itself: their definitions get another
# name, a declaration stays in their place, and pso_async.c has the stand-ins.
for name in ('pso_warm_dir','pso_warm_get','guest_pso_hash','guest_pso_recipe_hash_ok','create_guest_pso_cached',
             'create_guest_pso_job','create_guest_pso_with_blob','pso_warm_read_recipe','pso_warm_read_code'):
    s,n=re.subn(r'^(static [\w *]*?)\b'+name+r'(\([^;{]*?\))(\s*\{)',r'\1'+name+r'\2;\n\1real_'+name+r'\2\3',s,flags=re.M)
    assert n==1,(name,n)
(work/'backend.inc.c').write_text(s,encoding='utf-8')
env={k:v for k,v in os.environ.items() if not k.startswith(('RSX_','GT5P_'))}
# As the game sets it; the last two would add work the test does not count.
env.update(RSX_SHADER_CACHE=str(data),RSX_SHADER_ASYNC='1',RSX_PSO_SCOPE_SWAP='0',RSX_PSO_BAKE='0')
cmd=work/'build.cmd'
cmd.write_text(f'''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /TC /w /O1 /MD /D_CRT_SECURE_NO_WARNINGS /I"{work}" /I"{runtime}/libs/video" /I"{runtime}/include" /I"{runtime}/libs/system" /I"{runtime}/runtime/spu" /I"{runtime}" /Fo"{work}/test.obj" /Fe"{work}/test.exe" "{root}/scripts/test/pso_async.c" /link /FORCE:UNRESOLVED /ERRORLIMIT:0 user32.lib gdi32.lib dxguid.lib d3d12.lib dxgi.lib d3dcompiler.lib uuid.lib
if errorlevel 1 exit /b 1
"{work}/test.exe" "{data}"
''',encoding='ascii')
subprocess.run(['cmd','/c',str(cmd)],cwd=root,check=True,env=env)
