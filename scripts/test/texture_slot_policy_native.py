"""Which texture slot the renderer reuses or fills, by the renderer's own code (texture_slot_policy.c).

No game, game data or GPU. PS3RECOMP_DIR or --runtime names the runtime.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--runtime', type=Path,
                    default=Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5')))
runtime = parser.parse_args().runtime.resolve()
work = root / 'scratch/texture-slot-policy-test'
work.mkdir(parents=True, exist_ok=True)
s = backend_text(runtime)
# The slot is chosen; what follows uploads the texture and needs a device.
at = s.index('    /* RSX_TEXUPSTAT=1:', s.index('    const u32 key_off = off;'))
s = s[:at] + '    return slot >= 0 ? slot : freeslot;\n' + s[at:]
(work / 'backend.inc.c').write_text(s, encoding='utf-8')
cmd = work / 'build.cmd'
cmd.write_text(f'''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /TC /w /O1 /MD /D_CRT_SECURE_NO_WARNINGS /I"{work}" /I"{runtime}/libs/video" /I"{runtime}/include" /I"{runtime}/libs/system" /I"{runtime}/runtime/spu" /I"{runtime}" /Fo"{work}/" /Fe"{work}/test.exe" "{root}/scripts/test/texture_slot_policy.c" "{runtime}/libs/video/rsx_texture_layout.c" /link /FORCE:UNRESOLVED /ERRORLIMIT:0 user32.lib gdi32.lib d3d12.lib dxgi.lib d3dcompiler.lib dxguid.lib uuid.lib
if errorlevel 1 exit /b 1
''', encoding='ascii')
subprocess.run(['cmd', '/c', str(cmd)], cwd=root, check=True, stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
clean = {k: v for k, v in os.environ.items() if not k.startswith(('RSX_', 'GT5P_', 'TEX_'))}
clean.update(RSX_TEX_SLOTS='4', RSX_TEX_WRITE_WATCH='0')
for mode, extra in (('lru', {}), ('first', {'RSX_TEX_LRU': '0'}), ('soft', {'RSX_TEX_SLOTS_SOFT': '3'})):
    subprocess.run([str(work / 'test.exe'), mode], cwd=work, env=dict(clean, **extra), check=True)
print('PASS')
