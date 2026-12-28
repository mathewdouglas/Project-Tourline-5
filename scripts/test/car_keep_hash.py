"""Offline verification for GT5P_CAR_KEEP hashing (issue #136):
1. Compiles the real ck_hash_* functions from src/gt5p_native_carkeep.h with clang-cl -msse4.1
   and disassembles them with llvm-objdump to prove ZERO AVX/AVX2/VEX instructions (no vpbroadcastq,
   vaesenc, etc.) are emitted in ck_hash_aes_* or ck_hash_sw_*.
2. Exercises both the AES-NI path and the portable non-AES fallback (GT5P_CAR_KEEP_AES=0) for
   determinism, chunk-boundary sensitivity, tail lengths 0..135, single-bit avalanche, and k1|1.
Usage: python scripts/test/car_keep_hash.py"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
carkeep = (ROOT / "src/gt5p_native_carkeep.h").read_text(encoding="utf-8")
assert 'target("sse4.1,aes")' in carkeep, "Expected target(\"sse4.1,aes\") on CK_AES"
assert 'target("aes,avx2")' not in carkeep, "AVX2 must not be enabled on CK_AES (issue #136)"

start = carkeep.index("/* ---- the key: 128 bits.")
end = carkeep.index("/* ---- the job's input.")
hash_code = carkeep[start:end]

SRC = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include <intrin.h>

""" + hash_code + r"""

static void hash_buf(const uint8_t* buf, uint32_t n, uint64_t* k0, uint64_t* k1) {
    CkHash h;
    ck_hash_start(&h);
    ck_hash(&h, buf, n);
    ck_hash_end(&h, k0, k1);
}

int main(void) {
    uint8_t buf[256];
    for (uint32_t i = 0; i < 256; i++) buf[i] = (uint8_t)(i * 37u + 13u);

    /* 1. Determinism + non-zero k1|1 across all tail lengths 0..135 */
    uint64_t prev0 = 0, prev1 = 0;
    for (uint32_t n = 0; n <= 135; n++) {
        uint64_t a0, a1, b0, b1;
        hash_buf(buf, n, &a0, &a1);
        hash_buf(buf, n, &b0, &b1);
        if (a0 != b0 || a1 != b1) { printf("FAIL nondeterministic n=%u\n", n); return 1; }
        if ((a1 & 1u) == 0) { printf("FAIL k1 LSB not set n=%u\n", n); return 1; }
        if (n > 0 && a0 == prev0 && a1 == prev1) { printf("FAIL collision consecutive n=%u\n", n); return 1; }
        prev0 = a0; prev1 = a1;
    }

    /* 2. Single-bit flip sensitivity across 128 bytes */
    uint64_t base0, base1;
    hash_buf(buf, 128, &base0, &base1);
    for (uint32_t i = 0; i < 128; i++) {
        buf[i] ^= 1u;
        uint64_t f0, f1;
        hash_buf(buf, 128, &f0, &f1);
        buf[i] ^= 1u;
        if (f0 == base0 && f1 == base1) { printf("FAIL bit flip undetected at byte %u\n", i); return 1; }
    }

    /* 3. Chunk-boundary sensitivity */
    CkHash h1, h2;
    uint64_t c10, c11, c20, c21;
    ck_hash_start(&h1); ck_hash(&h1, buf, 40); ck_hash(&h1, buf + 40, 60); ck_hash_end(&h1, &c10, &c11);
    ck_hash_start(&h2); ck_hash(&h2, buf, 50); ck_hash(&h2, buf + 50, 50); ck_hash_end(&h2, &c20, &c21);
    if (c10 == c20 && c11 == c21) { printf("FAIL chunk boundary collision\n"); return 1; }

    printf("PASS aes=%d base=%016llx:%016llx\n", ck_use_aes(),
           (unsigned long long)base0, (unsigned long long)base1);
    return 0;
}
"""

clang_cl = r"C:\Program Files\LLVM\bin\clang-cl.exe"
objdump = r"C:\Program Files\LLVM\bin\llvm-objdump.exe"
VC = ('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
      'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n')

with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    c = d / "ck_hash_test.c"
    obj = d / "ck_hash_test.obj"
    exe = d / "ck_hash_test.exe"
    cmd = d / "build.cmd"
    c.write_text(SRC, encoding="utf-8")
    cmd.write_text(
        VC + f'"{clang_cl}" /nologo /O2 /MD /TC /D_CRT_SECURE_NO_WARNINGS -msse4.1 /c /Fo"{obj}" "{c}" || exit /b 1\n'
             f'"{clang_cl}" /nologo /O2 /MD /TC /D_CRT_SECURE_NO_WARNINGS -msse4.1 /Fe"{exe}" "{obj}" || exit /b 1\n',
        encoding="utf-8",
    )
    subprocess.run(["cmd", "/c", str(cmd)], check=True)

    # Disassemble obj and verify NO AVX/AVX2/VEX instructions appear anywhere in ck_hash_*
    dis = subprocess.check_output([objdump, "-d", str(obj)], text=True)
    vex_hits = []
    cur_fn = ""
    for line in dis.splitlines():
        m = re.match(r"^[0-9a-fA-F]+\s+<([^>]+)>:", line)
        if m:
            cur_fn = m.group(1)
            continue
        if "ck_hash" in cur_fn:
            # VEX-encoded instructions start with opcode bytes c4 or c5, or mnemonic starting with v
            parts = line.split("\t")
            if len(parts) >= 3:
                mnem = parts[2].strip().split()[0]
                if mnem.startswith("v"):
                    vex_hits.append(f"{cur_fn}: {line.strip()}")
    assert not vex_hits, "Found AVX/VEX instruction(s) in ck_hash_*:\n" + "\n".join(vex_hits)
    print("check 1 (disassembly: 0 AVX/VEX instructions in ck_hash_*): OK")

    # Run with default (auto AES-NI) and with GT5P_CAR_KEEP_AES=0 (portable SW fallback)
    for val in ("1", "0"):
        env = dict(os.environ, GT5P_CAR_KEEP_AES=val)
        r = subprocess.run([str(exe)], env=env, capture_output=True, text=True)
        print(f"GT5P_CAR_KEEP_AES={val}: {r.stdout.strip()}")
        if r.returncode != 0:
            print(r.stderr, file=sys.stderr)
            sys.exit(1)
        if val == "0":
            assert "aes=0" in r.stdout, f"Expected aes=0 fallback, got: {r.stdout}"

print("ALL CAR_KEEP HASH CHECKS PASSED")
