#!/usr/bin/env python3
"""Offline tests for the texture-state experiment (no game, no GPU).

Compiles tex_unit_memo_test.c with clang into a temporary directory and runs
the memo as built (must be exact) and the mutants (1, 2, 4 must be caught;
3 and 5 report whether those exclusions are needed in the model).
Run through the shared lock: python scratch/serial-test.py python run_tests.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CLANG = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"


def main():
    tmp = tempfile.mkdtemp(prefix="texstate-")
    try:
        exe = os.path.join(tmp, "tum_test.exe")
        cmd = [CLANG, "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
               "-o", exe, os.path.join(HERE, "tex_unit_memo_test.c")]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            print("FAIL: compile")
            return 1
        ok = True
        for mutant in (0, 1, 2, 3, 4, 5):
            r = subprocess.run([exe, str(mutant), "400"], capture_output=True, text=True)
            sys.stdout.write(r.stdout + r.stderr)
            if r.returncode:
                ok = False
                print("FAIL: mutant %d" % mutant)
        print("ALL PASSED" if ok else "FAILED")
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
