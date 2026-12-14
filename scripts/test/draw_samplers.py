"""Exercise the production sampler lowering and replay bindings without a GPU."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "patches/ps3recomp-5244db9-local.patch"


def source():
    lines = PATCH.read_text(encoding="utf-8", errors="replace").splitlines()
    text = "\n".join(line[1:] for line in lines if line.startswith("+"))
    lower = text[text.index("static const char* fp_draw_sampler_text("):text.index("/* End draw sampler lowering.")]
    start = text.index("                if (s_draw_samplers && !use_interp")
    bind = text[start:text.index("                /* Per-draw constants:", start)]
    return HEAD + lower + STUB + bind + TEST


HEAD = r"""
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
typedef uint64_t u64;
typedef struct List ID3D12GraphicsCommandList;
struct Vtable {
    void (*SetGraphicsRootDescriptorTable)(struct List*, int, int);
    void (*SetGraphicsRoot32BitConstants)(struct List*, int, int, const void*, int);
};
struct List { struct Vtable* lpVtbl; };
static int tables, writes, vp;
static u64 packed;
static void table(struct List* cl, int index, int bank) {
    assert(index==(vp?7:5) && bank==77); ++tables;
}
static void constants(struct List* cl, int index, int n, const void* data, int start) {
    assert(index==(vp?8:6) && n==2 && !start);
    memcpy(&packed,data,8); ++writes;
}
"""

STUB = r"""
static struct Vtable vt={table,constants};
static struct List list={&vt};
static struct { struct List* cmd_list; } s_d3d={&list};
static struct { int vs_idx; u64 samp_key; } draw;
static int s_draw_samplers=1, s_draw_bank=77, bank_bound;
static u64 last_slots;
static void bind(int use_interp, int use_vp, int dpso) {
    const typeof(draw)* dr=&draw;
    vp=use_vp;
"""

TEST = r"""
}
int main(void) {
    const char* decl="SamplerState rsx_samp[16] : register(s0);\n";
    for (int i=0; i<16; ++i) {
        char org[1024], want[128];
        snprintf(org,sizeof org,"%sT.Sample(rsx_samp[%d],uv);T.SampleLevel(rsx_samp[%d],uv,0);",decl,i,i);
        const char* src=fp_draw_sampler_text(org);
        assert(src);
        assert(strstr(src,"register(s0, space1)") && strstr(src,"register(b5)") && !strstr(src,"rsx_samp["));
        snprintf(want,sizeof want,"rsx_bank[(rsx_slots.%c>>%d)&15u]",i<8?'x':'y',4*(i%8));
        char* first=strstr(src,want);
        assert(first && strstr(first+1,want));
        for (int reg=0; reg<16; ++reg) {
            draw.samp_key=(0xfedcba9876543210ull & ~(15ull<<(4*i))) | ((u64)reg<<(4*i));
            bind(0,0,1);
            assert(((packed>>(4*i))&15)==reg);
            int previous=writes;
            bind(0,0,1); assert(writes==previous);
        }
    }
    assert(tables==1);
    bank_bound=0;
    int previous=writes;
    bind(1,0,1); bind(1,1,1); bind(0,0,0);
    assert(tables==1 && writes==previous);
    draw.samp_key=0;
    bind(0,1,1);
    assert(tables==2 && writes==previous+1 && packed==0xfedcba9876543210ull);
    char malformed[512];
    snprintf(malformed,sizeof malformed,"%srsx_samp[16]",decl);
    assert(!fp_draw_sampler_text(malformed));
    static char large[131072];
    strcpy(large,decl);
    for (int i=0; i<10000; ++i) strcat(large,"rsx_samp[15]");
    assert(strlen(fp_draw_sampler_text(large)) > sizeof large);
    return 0;
}
"""


if __name__ == "__main__":
    cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "samplers.c"
        path.write_text(source())
        exe = path.with_suffix(".exe")
        subprocess.run([cc, "-std=gnu11", "-O2", str(path), "-o", str(exe)], cwd=tmp, check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS: sampler source, 256 unit/register combinations and binding resets")
