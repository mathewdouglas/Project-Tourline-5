#!/usr/bin/env python3
"""Regression test for #103 (2.11 headless RPCS3 GUI-parent teardown 0xC0000409).

Verifies:
1. launcher/launcher.cpp compiles and links cleanly as a WIN32 GUI executable.
2. When headless RPCS3 exits 0xC0000409 with installed=1 and empty stderr
   (GUI-subsystem parent, no console to attach to), log/RPCS3.log's
   "GUI: Successfully installed ... title_id=BCUS98114" signature is accepted
   when PT5_RPCS3_HEADLESS_TEARDOWN_FIX != "0" and rejected when "=0".
3. Incomplete installs, missing RPCS3.log success markers, wrong title_id,
   and non-0xC0000409 exit codes are still rejected.
"""
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import launcher_build

ROOT = pathlib.Path(__file__).resolve().parents[2]
LAUNCHER_CPP = ROOT / "launcher" / "launcher.cpp"
CONFIG_IN = ROOT / "launcher" / "pt5_launcher_config.h.in"
PLAYER_JSON = ROOT / "config" / "pt5-player.json"


def make_config_header(out_dir: pathlib.Path) -> None:
    cfg = json.loads(PLAYER_JSON.read_text(encoding="utf-8"))
    t211 = cfg["targets"]["BCUS98114-v211"]
    text = CONFIG_IN.read_text(encoding="utf-8")
    subs = {
        "@PT5_ELF_SHA256@": cfg["elf_sha256"],
        "@PT5_ELF_BYTES@": str(cfg["elf_bytes"]),
        "@PT5_ELF_211_SHA256@": t211["elf_sha256"],
        "@PT5_ELF_211_BYTES@": str(t211["elf_bytes"]),
        "@PT5_DISC_PKG_SHA256@": cfg["disc_pkg_sha256"],
        "@PT5_DISC_PKG_BYTES@": str(cfg["disc_pkg_bytes"]),
        "@PT5_DISC_PKG_INSTALLED_FILES@": str(cfg["disc_pkg_installed_files"]),
        "@PT5_DISC_PKG_INSTALLED_BYTES@": str(cfg["disc_pkg_installed_bytes"]),
        "@PT5_RPCS3_URL@": cfg["rpcs3_url"],
        "@PT5_RPCS3_SHA256@": cfg["rpcs3_sha256"],
        "@PT5_RPCS3_BYTES@": str(cfg["rpcs3_bytes"]),
        "@PT5_SEVENZIP_URL@": cfg["sevenzip_url"],
        "@PT5_SEVENZIP_SHA256@": cfg["sevenzip_sha256"],
        "@PT5_SEVENZIP_BYTES@": str(cfg["sevenzip_bytes"]),
        "@PT5_ISSUES_URL@": "https://github.com/mathewdouglas/Project-Tourline-5/issues/new",
        "@PT5_UPDATE_API@": "",
        "@PT5_RELEASES_URL@": "https://github.com/mathewdouglas/Project-Tourline-5/releases/latest",
        "@PROJECT_VERSION@": "0.4.0",
    }
    for k, v in subs.items():
        text = text.replace(k, v)
    (out_dir / "pt5_launcher_config.h").write_text(text, encoding="utf-8")


def test_source_and_compile():
    src = LAUNCHER_CPP.read_text(encoding="utf-8")
    assert "PT5_RPCS3_HEADLESS_TEARDOWN_FIX" in src, "missing kill-switch env flag"
    assert "fs::remove(rpcs3_log, ignored);" in src, "must remove stale RPCS3.log before launch"
    assert 'rlog.find("GUI: Successfully installed ")' in src, "must check RPCS3.log success line"
    assert 'rlog.find("title_id=BCUS98114")' in src, "must check BCUS98114 title_id in RPCS3.log"

    with tempfile.TemporaryDirectory(prefix="pt5_103_") as td:
        work = pathlib.Path(td)
        make_config_header(work)
        (work / "build.cmd").write_text(
            "@echo off\n"
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            "if errorlevel 1 exit /b 1\n"
            '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /EHsc /utf-8 /std:c++20 /O2 '
            "/DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 /D_CRT_SECURE_NO_WARNINGS "
            f'/I"{work}" /I"{ROOT / "launcher"}" /Fo"{work.as_posix()}/" /Fe"{work / "tourline5.exe"}" '
            f'"{LAUNCHER_CPP}" {launcher_build.SOURCES} /link /SUBSYSTEM:WINDOWS '
            "shell32.lib ole32.lib oleaut32.lib comctl32.lib bcrypt.lib uuid.lib user32.lib winhttp.lib\n",
            encoding="ascii",
        )
        r = subprocess.run(["cmd", "/c", str(work / "build.cmd")], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr)
            raise AssertionError(f"launcher.cpp failed to build (rc={r.returncode})")
        assert (work / "tourline5.exe").is_file(), "tourline5.exe not produced"
    print("[PASS] launcher/launcher.cpp compiles and links cleanly as WIN32 tourline5.exe")


def eval_teardown(code: int, installed: bool, err_text: str, rpcs3_log: str, fix_on: bool) -> int:
    if code == 0xC0000409 and installed:
        if ("Emulation object is unavailable (process teardown)" in err_text
                and "fixed_typemap.hpp:220" in err_text):
            code = 0
        elif err_text == "" and fix_on:
            if ("GUI: Successfully installed " in rpcs3_log
                    and "title_id=BCUS98114" in rpcs3_log):
                code = 0
    return 0 if (code == 0 and installed) else (code if code else 1)


def test_decision_matrix():
    ok_log = "·S 0:00:02.004686 GUI: Successfully installed DATA000.PKG (title_id=BCUS98114, title=Gran Turismo 5, version=01.04).\n"
    console_err = "RPCS3: Verification failed\nfixed_typemap.hpp:220\nEmulation object is unavailable (process teardown)\n"

    # Case A: GUI parent (empty stderr) + valid RPCS3.log + installed=1
    assert eval_teardown(0xC0000409, True, "", ok_log, fix_on=True) == 0, "GUI parent ON must accept"
    assert eval_teardown(0xC0000409, True, "", ok_log, fix_on=False) == 0xC0000409, "GUI parent OFF rollback must reject"

    # Case B: Console parent (stderr signature)
    assert eval_teardown(0xC0000409, True, console_err, ok_log, fix_on=True) == 0
    assert eval_teardown(0xC0000409, True, console_err, ok_log, fix_on=False) == 0

    # Case C: Incomplete install (installed=0) must ALWAYS reject
    assert eval_teardown(0xC0000409, False, "", ok_log, fix_on=True) == 0xC0000409

    # Case D: Crash without RPCS3.log success line must reject
    assert eval_teardown(0xC0000409, True, "", "·E 0:00:01.000 PKG: failed\n", fix_on=True) == 0xC0000409

    # Case E: Wrong title_id in RPCS3.log must reject
    bad_title = "·S 0:00:02.004 GUI: Successfully installed FOO.PKG (title_id=NPUA80075).\n"
    assert eval_teardown(0xC0000409, True, "", bad_title, fix_on=True) == 0xC0000409

    # Case F: Non-0xC0000409 crash code must reject
    assert eval_teardown(0xC0000005, True, "", ok_log, fix_on=True) == 0xC0000005

    print("[PASS] #103 teardown decision matrix (6 cases, ON & OFF rollback)")


if __name__ == "__main__":
    test_source_and_compile()
    test_decision_matrix()
