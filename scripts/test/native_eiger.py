"""Compare the target's native Eiger grid kernel with its lifted region."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "scripts"))
import target

runtime = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5")).resolve()
folder = Path(tempfile.mkdtemp(prefix="eiger-8298-", dir=root / "scratch"))
v211 = target.NAME == "BCUS98114-v211"
image, entry = ("b014FBC00", "00008248") if v211 else ("b01697100", "00008298")
source = (root / "generated/spu_lifted" / image / "spu_recomp.c").read_text(encoding="utf-8")
head = f"static void gt5p_{image}_region_{entry}(spu_context* ctx) {{"
start = source.index(head)
end = source.index("/* spu_region end */", start)
(folder / "eiger_8298.inc").write_text(source[start:end], encoding="utf-8")

for name, extra in [("sse41", "-msse4.1"), ("fma", "-msse4.1 -mfma")]:
    exe = folder / f"test_{name}.exe"
    batch = folder / f"build_{name}.cmd"
    batch.write_text(
        '@echo off\n'
        'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
        'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
        f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /D_CRT_SECURE_NO_WARNINGS '
        f'/DSPU_LS_NO_PROBES /DSPU_CODEGEN_HELPERS {extra} {" /DEIGER_V211" if v211 else ""} '
        f'/I"{runtime}/runtime/spu" /I"{root}/src" /I"{folder}" '
        f'/Fo"{folder}/" /Fe"{exe}" "{root}/scripts/test/native_eiger.c"\n',
        encoding="utf-8",
    )
    subprocess.run(["cmd", "/c", str(batch)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
