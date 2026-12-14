"""Compile the production fragment-source table and replay decision paths."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "patches/ps3recomp-5244db9-local.patch"


def source():
    # These blocks are additions to the pinned backend.
    lines = PATCH.read_text(encoding="utf-8", errors="replace").splitlines()
    text = "\n".join(line[1:] for line in lines if line.startswith("+"))

    def section(start, end):
        i = text.index(start)
        return text[i:text.index(end, i)]

    return PRE + section("/* Fragment source reuse across", "/* End fragment source") + FRAME + section(
        "    /* Only the fragment-stage inputs", "    s_perf_pso_miss++"
    ) + "    fp_shc = compiler_key;\n" + section("    /* A literal fallback can bake", "    if (hr == E_PENDING) {") + TEST


PRE = r"""
#define _CRT_SECURE_NO_WARNINGS 1
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
"""

FRAME = r"""
#define DLSS_CMASK_UPRES 0x400
#define MV_CMASK_RT 0x100
#define DXGI_FORMAT_R8G8B8A8_UNORM 1
#define E_PENDING -1
#define SUCCEEDED(h) ((h)>=0)
#define FP_CB_CONSTS 256
static int busy, resident, s_library_fp, s_device_lost;
static int rsx_hp(void) { return 1; }
static int shc_pending(u64 h) { return h==123 && busy; }
static int dxbc_mem_get(u64 h, int* out) { return *out = (resident && h==123); }
static u32 exp32, cube_mask, stencil, unnorm_mask, s_pso_ghi, s_pso_shd, s_pso_unhi;
static u32 cmask, s_pso_border, nrt=1, rtfmt=1, fp_addr=1;
static u64 code_identity=42, samp_key=1;
static int buffered_source=1;
static int request(u64 compiler_key) {
    int memo_pb=0, hr=E_PENDING, pb=0, kbuf=1, nk=0;
    u64 memo_shc=0;
    u32 unnorm=0;
    struct {u32 unnorm;} key={0};
"""

TEST = r"""
    return 0;
fp_shader_pending:
    assert(fp_shc==123);
    return 1;
fp_memo_have_pb:
    assert(memo_pb && memo_shc==123);
    return 2;
}
int main(int argc, char** argv) {
    assert(fp_source_mode()==atoi(argv[1]));
    assert(!request(123));
    busy=1;
    if (fp_source_mode()!=1) {
        assert(!request(123));
        assert(s_src_check==(fp_source_mode()==2) && !s_src_bad);
        if (fp_source_mode()==2) {
            assert(!request(456));
            assert(s_src_check==2 && s_src_bad==1);
        }
        return 0;
    }
    assert(request(0)==1);
    busy=0;
    assert(!request(0));
    resident=1;
    assert(request(0)==2);
#define VARIANT(x,v) do { x^=(v); assert(!request(0)); x^=(v); assert(request(0)==2); } while(0)
    VARIANT(code_identity,1); VARIANT(samp_key,1ull<<60);
    VARIANT(exp32,1); VARIANT(cube_mask,1); VARIANT(stencil,1<<26);
    VARIANT(unnorm_mask,1); VARIANT(s_pso_ghi,1); VARIANT(s_pso_shd,1);
    VARIANT(s_pso_unhi,1); VARIANT(cmask,2); VARIANT(s_pso_border,1);
    VARIANT(cmask,MV_CMASK_RT); VARIANT(cmask,DLSS_CMASK_UPRES);
    VARIANT(s_library_fp,1); VARIANT(s_device_lost,1);
    stencil=1; assert(request(0)==2);
    code_identity++; buffered_source=0;
    assert(!request(123)); assert(!request(0));
    buffered_source=1;
    for (int i=0; i<50000; ++i) {
        code_identity++;
        assert(!request(123)); assert(request(0)==2);
    }
    return 0;
}
"""


def main():
    cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "memo.c"
        path.write_text(source())
        exe = path.with_suffix(".exe")
        subprocess.run([cc, "-O2", str(path), "-o", str(exe)], cwd=tmp, check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("FP_", "RSX_"))}
        for mode, expected, extra in [("", 0, {}), ("1", 1, {}), ("2", 2, {}),
                                      ("1", 0, {"FP_CONSTBUF": "0"}), ("1", 0, {"FP_ONE": "1"})]:
            result = subprocess.run([str(exe), str(expected)], check=True,
                                    env=dict(env, RSX_FP_SOURCE_MEMO=mode, **extra),
                                    stderr=subprocess.PIPE)
            assert result.stderr.count(b"[fp-source] MISMATCH") == (expected == 2)
    print("PASS: fragment source memo modes, variants, fallback, replacement")


if __name__ == "__main__":
    main()
