"""Offline tests for the production draw queue, material guards and scene list."""
import os
from pathlib import Path
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

root = Path(__file__).resolve().parents[2]
rt = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5")).resolve()
video = rt / "libs/video"
backend = backend_text(video.parents[1])


def region(start, end):
    a = backend.index(start)
    return backend[a:backend.index(end, a)]


def record(name):
    end = backend.index("} " + name + ";")
    return backend[backend.rindex("typedef struct {", 0, end):end + len(name) + 3]


with tempfile.TemporaryDirectory(dir=root / "scratch") as tmp:
    out = Path(tmp)
    sections = [
        record("D3D12DrawRecord"), record("VPFPEntry"),
        record("SceneGeometry"), record("BoundMasks"), record("PreparedDraw"),
        region("static inline u32 srv_table_of(", "/* Shader interpreters"),
        '#include "scene_stubs.h"',
        region("static int fp_key_eq(", "/* RSX_PSO_TIMING=1:"),
        region("typedef struct {\n    int valid;\n    u32 owner, mask", "static void srv_share_apply("),
        region("/* Scene spans exactly one replay.", "static void srv_share_report("),
    ]
    (out / "production.h").write_text("\n".join(sections), encoding="utf8")
    src = Path(__file__).with_suffix(".c").resolve()
    batch = out / "build.cmd"
    batch.write_text(
        '@echo off\n'
        'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
        'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
        '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /std:c17 /D_CRT_SECURE_NO_WARNINGS '
        f'/I"{rt}/include" /I"{video}" /I"{out}" /I"{src.parent}" "{src}" /Fe:check.exe\n',
        encoding="ascii")
    subprocess.run(["cmd", "/c", str(batch)], cwd=out, check=True)
    for mode in ("0", "1", "2", "3", "4"):
        env = dict(os.environ, RSX_PREP_DELTA=mode, RSX_MATERIAL=mode, RSX_SCENE_LIST=mode)
        subprocess.run([str(out / "check.exe"), mode], cwd=out, env=env, check=True, timeout=45)
