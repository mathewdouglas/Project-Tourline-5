r"""Unit tests for src/gt5p_achievements.cpp against a fake RecompLauncher pipe.

Compiles src/gt5p_achievements.cpp in standalone mode (-DGT5P_ACH_STANDALONE),
builds a synthetic TROPHY.TRP + saved trophy JSON in a scratch directory,
serves a Windows named pipe (\\.\pipe\RecompLauncher-test-<pid>), and verifies:
  - hello (sdk=1, console="ps3", memory=false, game, version)
  - native_list parsed from TROPHY.TRP (platinum omitted, XML entities decoded,
    grade -> gamerscore mapping)
  - earlier unlocks loaded from gamedata/trophies/<commId>.json
  - live native unlock (and platinum id 0 ignored)
  - save_loaded and deduplicated casual ("speedhack")
  - incoming "quiet" message toggles gt5p_achievements_quiet_toasts()
  - GT5P_ACHIEVEMENTS=0 disables connection completely
"""
from __future__ import annotations

import ctypes
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

PIPE_ACCESS_DUPLEX = 0x00000003
PIPE_TYPE_BYTE = 0x00000000
PIPE_READMODE_BYTE = 0x00000000
PIPE_WAIT = 0x00000000
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
ERROR_PIPE_CONNECTED = 535

HARNESS_CPP = r"""
#include "gt5p_achievements.h"
#include <cstdio>
#include <cstdlib>
#include <windows.h>

extern "C" void gt5p_achievements_test_register(const char* comm_id, uint8_t comm_num);
extern "C" void gt5p_achievements_test_unlock(uint32_t trophy_id);
extern "C" void gt5p_achievements_test_save_loaded(void);

int main() {
    gt5p_achievements_install();
    if (!gt5p_achievements_connected()) {
        printf("CONNECTED=0\n");
        return 0;
    }
    printf("CONNECTED=1\n");
    gt5p_achievements_test_register("NPWR00651", 0);
    for (int i = 0; i < 20 && !gt5p_achievements_quiet_toasts(); ++i) {
        gt5p_achievements_frame();
        Sleep(10);
    }
    printf("QUIET=%d\n", gt5p_achievements_quiet_toasts());
    gt5p_achievements_test_save_loaded();
    gt5p_achievements_test_unlock(0);   /* platinum: ignored */
    gt5p_achievements_test_unlock(7);
    gt5p_achievements_casual("speedhack");
    gt5p_achievements_casual("speedhack"); /* deduplicated */
    gt5p_achievements_shutdown();
    return 0;
}
"""


def make_synthetic_trp(path: Path) -> None:
    sfm = (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<trophyconf version="1.1">\n'
        ' <npcommid>NPWR00651_00</npcommid>\n'
        ' <trophy id="000" hidden="no" ttype="P" pid="-1">\n'
        '  <name>Platinum</name>\n'
        '  <detail>All trophies</detail>\n'
        ' </trophy>\n'
        ' <trophy id="001" hidden="no" ttype="G" pid="000">\n'
        '  <name>Gold &amp; Glory</name>\n'
        '  <detail>Win &quot;everything&quot;</detail>\n'
        ' </trophy>\n'
        ' <trophy id="002" hidden="no" ttype="S" pid="000">\n'
        '  <name>Silver Star</name>\n'
        '  <detail>Reach level 40</detail>\n'
        ' </trophy>\n'
        ' <trophy id="007" hidden="no" ttype="B" pid="000">\n'
        '  <name>First Race</name>\n'
        '  <detail>Finish 1 race</detail>\n'
        ' </trophy>\n'
        '</trophyconf>\n'
    ).encode("utf-8")
    esize = 64
    sfm_off = 64 + esize
    fsize = sfm_off + len(sfm)
    hdr = struct.pack(">IIQIII", 0xDCA24D00, 1, fsize, 1, esize, 0) + b"\x00" * 36
    name = b"TROP.SFM" + b"\x00" * (32 - len("TROP.SFM"))
    entry = name + struct.pack(">QQ", sfm_off, len(sfm)) + b"\x00" * 16
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(hdr + entry + sfm)


def find_compiler() -> str:
    llvm = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")
    if llvm.is_file():
        return str(llvm)
    for cand in ("clang-cl", "cl"):
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError("clang-cl or cl not found")


def find_vcvars() -> Path | None:
    for edition in ("Community", "Professional", "Enterprise", "BuildTools"):
        p = Path(rf"C:\Program Files\Microsoft Visual Studio\2022\{edition}\VC\Auxiliary\Build\vcvars64.bat")
        if p.is_file():
            return p
    return None


def compile_harness(work: Path) -> Path:
    harness = work / "harness.cpp"
    harness.write_text(HARNESS_CPP, encoding="utf-8")
    exe = work / "test_achievements.exe"
    cc = find_compiler()
    vcvars = find_vcvars()
    batch = work / "build.cmd"
    lines = ["@echo off"]
    if vcvars:
        lines.append(f'call "{vcvars}" >nul')
    lines.append(
        f'"{cc}" /nologo /O2 /MD /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS '
        f'/DGT5P_ACH_STANDALONE /DGT5P_ACH_VERSION=\\"0.3.2-test\\" '
        f'/I"{ROOT / "src"}" '
        f'"{ROOT / "src" / "gt5p_achievements.cpp"}" "{harness}" '
        f'/Fe:"{exe}"'
    )
    batch.write_text("\n".join(lines) + "\n", encoding="utf-8")
    res = subprocess.run(["cmd.exe", "/c", str(batch)], cwd=work, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"compile failed:\n{res.stdout}\n{res.stderr}")
    return exe


def serve_pipe(pipe_name: str, received: list[dict], ready: threading.Event) -> None:
    k32 = ctypes.windll.kernel32
    k32.CreateNamedPipeA.restype = ctypes.c_void_p
    h = k32.CreateNamedPipeA(
        pipe_name.encode("ascii"),
        PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        2,
        65536,
        65536,
        0,
        None,
    )
    if h == INVALID_HANDLE_VALUE:
        ready.set()
        raise RuntimeError("CreateNamedPipeA failed")
    ready.set()
    try:
        ok = k32.ConnectNamedPipe(ctypes.c_void_p(h), None)
        if not ok and k32.GetLastError() != ERROR_PIPE_CONNECTED:
            return
        buf = b""
        sent_quiet = False
        chunk = ctypes.create_string_buffer(4096)
        nread = ctypes.c_ulong(0)
        while True:
            ok = k32.ReadFile(ctypes.c_void_p(h), chunk, 4096, ctypes.byref(nread), None)
            if not ok or nread.value == 0:
                break
            buf += chunk.raw[: nread.value]
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("utf-8").strip()
                if not text:
                    continue
                msg = json.loads(text)
                received.append(msg)
                if msg.get("t") == "hello" and not sent_quiet:
                    sent_quiet = True
                    reply = b'{"t":"quiet"}\n'
                    nw = ctypes.c_ulong(0)
                    k32.WriteFile(ctypes.c_void_p(h), reply, len(reply), ctypes.byref(nw), None)
    finally:
        k32.DisconnectNamedPipe(ctypes.c_void_p(h))
        k32.CloseHandle(ctypes.c_void_p(h))


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="pt5-ach-test-") as td:
        work = Path(td)
        exe = compile_harness(work)

        game_dir = work / "disc" / "PS3_GAME"
        make_synthetic_trp(game_dir / "TROPDIR" / "NPWR00651_00" / "TROPHY.TRP")

        trophy_dir = work / "trophies"
        trophy_dir.mkdir(parents=True, exist_ok=True)
        (trophy_dir / "NPWR00651.json").write_text(
            '{\n  "trophies": [\n    { "id": 0, "timestamp": 1 },\n    { "id": 2, "timestamp": 100 }\n  ]\n}\n',
            encoding="utf-8",
        )

        pipe_name = rf"\\.\pipe\RecompLauncher-test-{os.getpid()}-{int(time.time())}"
        received: list[dict] = []
        ready = threading.Event()
        t = threading.Thread(target=serve_pipe, args=(pipe_name, received, ready), daemon=True)
        t.start()
        assert ready.wait(5.0), "pipe server did not start"

        env = os.environ.copy()
        env["RL_SESSION"] = pipe_name
        env["GT5P_GAME_DIR"] = str(game_dir) + os.sep
        env["GT5P_TROPHY_STORAGE"] = str(trophy_dir)
        env.pop("GT5P_ACHIEVEMENTS", None)
        env.pop("GT5P_ACH_NATIVE_LIST", None)

        run = subprocess.run([str(exe)], cwd=work, env=env, capture_output=True, text=True, timeout=15)
        t.join(timeout=5.0)
        assert run.returncode == 0, f"harness failed: {run.stdout}\n{run.stderr}"
        assert "CONNECTED=1" in run.stdout, run.stdout
        assert "QUIET=1" in run.stdout, run.stdout

        by_type = {}
        for m in received:
            by_type.setdefault(m.get("t"), []).append(m)

        hello = by_type["hello"][0]
        assert hello["sdk"] == 1
        assert hello["console"] == "ps3"
        assert hello["memory"] is False
        assert hello["game"] == "project-tourline-5"
        assert hello["version"] == "0.3.2-test"

        nlist = by_type["native_list"][0]["achievements"]
        assert [a["id"] for a in nlist] == [1, 2, 7], nlist
        assert nlist[0]["title"] == "Gold & Glory"
        assert nlist[0]["description"] == 'Win "everything"'
        assert nlist[0]["gamerscore"] == 90
        assert nlist[1]["gamerscore"] == 25
        assert nlist[2]["gamerscore"] == 10

        natives = by_type["native"]
        assert natives[0] == {"t": "native", "id": 2, "earlier": True}
        assert natives[1]["id"] == 7 and "earlier" not in natives[1]
        assert len(natives) == 2

        assert len(by_type["save_loaded"]) == 1
        assert by_type["casual"] == [{"t": "casual", "reason": "speedhack"}]

        # Opt-out switch GT5P_ACHIEVEMENTS=0 must not connect.
        env["GT5P_ACHIEVEMENTS"] = "0"
        run_off = subprocess.run([str(exe)], cwd=work, env=env, capture_output=True, text=True, timeout=15)
        assert run_off.returncode == 0 and "CONNECTED=0" in run_off.stdout, run_off.stdout

    print("achievements bridge tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
