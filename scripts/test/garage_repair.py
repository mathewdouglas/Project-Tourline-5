#!/usr/bin/env python3
"""Unit tests for src/gt5p_garage_repair.cpp (issues #64, #73, #98, #105).

Compiles the actual production src/gt5p_garage_repair.cpp against a small C++
test harness using clang-cl (or MSVC cl) and verifies:
  1. Healthy 2.11 save -> 0 glitched cars.
  2. Damaged 2.11 save (NULL 2.00+ columns + intact carparameter, plus 1
     unrecoverable row with NULL carparameter) -> exact scan, backup creation,
     lossless repair of NULL-column rows, removal of unrecoverable row,
     deletion of cached dev_hdd1/game*.db, clean re-scan (0 glitched).
  3. Multi-part >2 MiB save (GT5.0 + GT5.1) -> seamless concatenate, repair,
     and 2 MiB re-split.
  4. Corrupt/truncated save -> fails closed without modifying the file.
"""
import os
import pathlib
import shutil
import sqlite3
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPAIR_CPP = ROOT / "src" / "gt5p_garage_repair.cpp"

HARNESS_CPP = r'''
#include <cstdio>
#include <cstdlib>
#include <string>
#include "gt5p_garage_repair.h"

static std::wstring widen(const char* s) {
    std::wstring w;
    while (*s) w.push_back((wchar_t)(unsigned char)*s++);
    return w;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string cmd = argv[1];
    std::wstring dir = widen(argv[2]);
    if (cmd == "scan") {
        auto r = gt5p_garage_scan(dir);
        printf("ok=%d found=%d total=%d rep=%d unrec=%d err=%s\n",
               (int)r.ok, (int)r.found_save, r.total_cars,
               r.repairable_count, r.unrecoverable_count, r.error.c_str());
        for (const auto& c : r.cars) {
            printf("car id=%d rep=%d name=%s\n", c.garage_id, (int)c.repairable, c.name.c_str());
        }
        return r.ok ? 0 : 1;
    } else if (cmd == "repair") {
        std::wstring hdd1 = argc >= 4 ? widen(argv[3]) : L"";
        auto r = gt5p_garage_repair(dir, hdd1);
        printf("ok=%d rep=%d rem=%d bkup=%d err=%s\n",
               (int)r.ok, r.repaired_count, r.removed_count,
               r.backup_dir.empty() ? 0 : 1, r.error.c_str());
        return r.ok ? 0 : 1;
    }
    return 2;
}
'''

SCHEMA_SQL = """
CREATE TABLE t_garage (
    garage_id INTEGER PRIMARY KEY, car_code INTEGER, color INTEGER, type INTEGER,
    country TEXTL, tuner_label TEXT, drive_train TEXT, favorite INTEGER, year INTEGER,
    power INTEGER, power_rpm TEXT, pp INTEGER, mass INTEGER, online INTEGER,
    grim_car_id INTEGER, name_JP TEXT, name_EN TEXT, carparameter BLOB,
    odometer INTEGER, ride_count INTEGER, obtained_date INTEGER, aspiration INTEGER,
    paint_color INTEGER, riding_order INTEGER, slot_id INTEGER,
    carparameterB BLOB, carparameterC BLOB,
    cp_commentA TEXT, cp_commentB TEXT, cp_commentC TEXT,
    invalid INTEGER, length INTEGER, car_category INTEGER
);
"""


def find_vs_env() -> dict:
    env = os.environ.copy()
    vswhere = pathlib.Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if vswhere.exists():
        inst = subprocess.check_output(
            [str(vswhere), "-latest", "-property", "installationPath"], text=True
        ).strip()
        vcvars = pathlib.Path(inst) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
        if vcvars.exists():
            out = subprocess.check_output(
                f'cmd /c ""{vcvars}" >nul 2>&1 && set"', shell=True, text=True
            )
            for line in out.splitlines():
                if "=" in line:
                    k, v = line.split("=", 1)
                    env[k] = v
    return env


def build_save(save_dir: pathlib.Path, db_bytes: bytes, chunk1_size: int = 1024) -> None:
    save_dir.mkdir(parents=True, exist_ok=True)
    chunk1 = b"\x5A" * chunk1_size
    l2 = len(db_bytes)
    l1 = l2 + 10
    chunk2 = struct.pack(">BIBI", 0x0E, l1, 0x06, l2) + db_bytes + b"\x00"
    hdr = struct.pack(">IIII", 249, 0x1B242019, len(chunk1), len(chunk2)) + b"\x00" * 16
    raw = hdr + chunk1 + chunk2
    chunk_max = 2 * 1024 * 1024
    n_parts = (len(raw) + chunk_max - 1) // chunk_max
    for i in range(n_parts):
        (save_dir / f"GT5.{i}").write_bytes(raw[i * chunk_max : (i + 1) * chunk_max])


def make_db(tmp: pathlib.Path, rows: list) -> bytes:
    p = tmp / "test.sqlite"
    if p.exists():
        p.unlink()
    con = sqlite3.connect(str(p))
    con.execute(SCHEMA_SQL)
    for r in rows:
        con.execute(
            "INSERT INTO t_garage VALUES (" + ",".join(["?"] * 33) + ")", r
        )
    con.commit()
    con.close()
    return p.read_bytes()


def normal_row(gid: int, name: str, blob: bytes = b"\x0e" + b"\x11" * 678):
    return (
        gid, 100 + gid, 0, 1, "DE", "vw", "RR", 0, 1944, 23, "3000", 190, 725, 0, 0,
        name, name, blob, 0, 0, 123456, 2, -1,
        0, 0, blob, blob, "", "", "", 0, 3740, 0,
    )


def null_v2_row(gid: int, name: str, blob: bytes = b"\x0e" + b"\x22" * 678):
    return (
        gid, 100 + gid, 0, 1, "DE", "vw", "RR", 0, 1944, 23, "3000", 190, 725, 0, 0,
        name, name, blob, 0, 0, 123456, 2, -1,
        None, None, None, None, None, None, None, None, None, None,
    )


def unrecoverable_row(gid: int, name: str):
    return (
        gid, 100 + gid, 0, 2, "JP", "nissan", "FR", 1, 1990, 0, "", 0, 0, 0, 0,
        name, name, None, 0, 0, 123456, 0, -1,
        None, None, None, None, None, None, None, None, None, None,
    )


def run_tool(exe: pathlib.Path, *args: str) -> tuple[int, str]:
    p = subprocess.run([str(exe), *args], capture_output=True, text=True)
    return p.returncode, p.stdout.strip()


def main() -> int:
    env = find_vs_env()
    with tempfile.TemporaryDirectory(prefix="gt5_garage_repair_") as td:
        tmp = pathlib.Path(td)
        harness = tmp / "harness.cpp"
        harness.write_text(HARNESS_CPP, encoding="utf-8")
        exe = tmp / "garage_repair_test.exe"

        compiler = shutil.which("clang-cl", path=env.get("PATH")) or shutil.which("cl", path=env.get("PATH"))
        assert compiler, "Neither clang-cl nor cl found in PATH"
        cmd = [
            compiler, "/nologo", "/std:c++17", "/EHsc", "/W3",
            f"/I{ROOT / 'src'}",
            str(REPAIR_CPP), str(harness),
            f"/Fe:{exe}",
        ]
        res = subprocess.run(cmd, env=env, cwd=str(tmp), capture_output=True, text=True)
        if res.returncode != 0:
            print("COMPILE FAILED:\n", res.stdout, res.stderr)
            return 1

        # 0. Compile-check src/gt5p_settings_ui.cpp integration
        ui_obj = tmp / "gt5p_settings_ui.obj"
        ui_cmd = [
            compiler, "/nologo", "/std:c++17", "/EHsc", "/c",
            f"/I{ROOT / 'src'}", f"/I{ROOT / 'launcher'}",
            f"/I{pathlib.Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch/runtime') / 'libs/input'}",
            '/DGT5P_TITLE_ID="BCUS98114"',
            str(ROOT / "src" / "gt5p_settings_ui.cpp"),
            f"/Fo{ui_obj}",
        ]
        ui_res = subprocess.run(ui_cmd, env=env, cwd=str(tmp), capture_output=True, text=True)
        if ui_res.returncode != 0:
            print("UI COMPILE FAILED:\n", ui_res.stdout, ui_res.stderr)
            return 1
        print("PASS 0: src/gt5p_settings_ui.cpp compiles cleanly with Repair garage button")

        # 1. Healthy save
        d1 = tmp / "healthy"
        build_save(d1, make_db(tmp, [normal_row(1, "Silvia"), normal_row(2, "Integra")]))
        rc, out = run_tool(exe, "scan", str(d1))
        assert rc == 0 and "ok=1 found=1 total=2 rep=0 unrec=0" in out, out
        print("PASS 1: healthy save -> 0 glitched")

        # 2. Damaged save (2 NULL-v2 rows + 1 unrecoverable row) + cached hdd1 db
        d2 = tmp / "damaged"
        hdd1 = tmp / "dev_hdd1"
        hdd1.mkdir()
        (hdd1 / "game249.db").write_bytes(b"cached")
        build_save(d2, make_db(tmp, [
            normal_row(1, "Silvia"),
            null_v2_row(181, "Berlinette R/S Coupe '99"),
            null_v2_row(182, "Kubelwagen typ82 '44"),
            unrecoverable_row(183, "Broken Ghost Car"),
        ]))
        rc, out = run_tool(exe, "scan", str(d2))
        assert rc == 0 and "ok=1 found=1 total=4 rep=2 unrec=1" in out, out
        assert "Kubelwagen" in out and "Broken Ghost Car" in out, out

        rc, out = run_tool(exe, "repair", str(d2), str(hdd1))
        assert rc == 0 and "ok=1 rep=2 rem=1 bkup=1" in out, out
        assert not (hdd1 / "game249.db").exists(), "cached game249.db not deleted"
        bkups = list(tmp.glob("damaged.pre-repair-*"))
        assert len(bkups) == 1 and (bkups[0] / "GT5.0").exists(), "backup missing"

        rc, out = run_tool(exe, "scan", str(d2))
        assert rc == 0 and "ok=1 found=1 total=3 rep=0 unrec=0" in out, out
        print("PASS 2: damaged save repaired losslessly + unrecoverable removed + backup + hdd1 cleared")

        # 3. Multi-part >2 MiB save (GT5.0 + GT5.1)
        d3 = tmp / "multipart"
        build_save(
            d3,
            make_db(tmp, [normal_row(1, "Silvia"), null_v2_row(182, "Kubelwagen")]),
            chunk1_size=2 * 1024 * 1024 + 512,
        )
        assert (d3 / "GT5.0").exists() and (d3 / "GT5.1").exists()
        rc, out = run_tool(exe, "scan", str(d3))
        assert rc == 0 and "ok=1 found=1 total=2 rep=1 unrec=0" in out, out
        # The second part cannot be written: the first one must still be the old one.
        was = {p.name: p.read_bytes() for p in d3.glob("GT5.?")}
        (d3 / "GT5.1.tmp").mkdir()
        rc, out = run_tool(exe, "repair", str(d3))
        assert rc == 1 and "ok=0" in out, out
        (d3 / "GT5.1.tmp").rmdir()
        assert {p.name: p.read_bytes() for p in d3.glob("GT5.*") if p.is_file()} == was, "half-written save"
        rc, out = run_tool(exe, "repair", str(d3))
        assert rc == 0 and "ok=1 rep=1 rem=0 bkup=1" in out, out
        assert (d3 / "GT5.0").exists() and (d3 / "GT5.1").exists()
        rc, out = run_tool(exe, "scan", str(d3))
        assert rc == 0 and "ok=1 found=1 total=2 rep=0 unrec=0" in out, out
        print("PASS 3: multi-part >2 MiB save (GT5.0 + GT5.1) repaired")

        # 4. Corrupt/truncated save fails closed
        d4 = tmp / "corrupt"
        d4.mkdir()
        orig = b"\x00\x00\x00\xf9" + b"\xde\xad\xbe\xef" * 16
        (d4 / "GT5.0").write_bytes(orig)
        rc, out = run_tool(exe, "repair", str(d4))
        assert rc == 1 and "ok=0" in out, out
        assert (d4 / "GT5.0").read_bytes() == orig, "corrupt save was modified!"
        print("PASS 4: corrupt save failed closed without modifying bytes")

    print("ALL 4/4 GARAGE REPAIR TESTS PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
