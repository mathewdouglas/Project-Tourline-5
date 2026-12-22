"""Park-and-wake for the 2.11 frame-buffer poll. Does not start the game."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5")).resolve()
folder = Path(tempfile.mkdtemp(prefix="syncwait-", dir=root / "scratch"))
srcs = [
    root / "scripts" / "test" / "syncwait.cpp",
    root / "scripts" / "test" / "syncwait_link.c",
]
batch = folder / "build.cmd"
cmd = (
    "@echo off\n"
    "set \"PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%\"\n"
    "call \"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul\n"
    "\"C:\\Program Files\\LLVM\\bin\\clang-cl.exe\" /nologo /O2 /MD /EHsc /D_CRT_SECURE_NO_WARNINGS "
    "/DGT5P_SYNCWAIT_LR=0x00B95280u "
    f"/I\"{runtime}/include\" /I\"{runtime}/runtime/ppu\" /I\"{runtime}/runtime/syscalls\" "
    f"/Fo\"{folder}/\" /Fe\"{folder}/test.exe\" "
    + " ".join(f"\"{s}\"" for s in srcs)
    + "\n"
)
batch.write_text(cmd, encoding="ascii")
subprocess.run(["cmd", "/c", str(batch)], check=True)
exe = str(folder / "test.exe")
subprocess.run([exe, "need"], check=True, timeout=20)
subprocess.run([exe, "park"], check=True, timeout=30)
env = os.environ.copy()
env["PS3_USLEEP_SYNCWAIT"] = "3"
subprocess.run([exe, "dependency"], env=env, check=True, timeout=20)
env["PS3_USLEEP_SYNCWAIT"] = "4"
subprocess.run([exe, "event"], env=env, check=True, timeout=20)
env["PS3_USLEEP_SYNCWAIT"] = "5"
subprocess.run([exe, "event"], env=env, check=True, timeout=20)
env["PS3_USLEEP_SYNCWAIT"] = "0"
subprocess.run([exe, "off"], env=env, check=True, timeout=20)
print("syncwait: count, park, wake and rollback passed")
