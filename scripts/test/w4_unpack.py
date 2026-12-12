"""Compare W4 unpack loops on private SPUCAP1 snapshots (Windows, AVX2).

python scripts/test/w4_unpack.py <spu_recomp.c> <runtime root> <capture directory>
Supply one file from spu_capture_patch.py for b0196FF40 9500 96A0 9E10 CD30
or a directory of individual states named <hex address>-*.bin.
"""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from cwake_build import CLANG, env_vc
import w4_unpack as gen

DRIVER = r"""
#include <stdio.h>
#include <stdlib.h>
typedef void (*kernel)(spu_context*);
static spu_context a, b;
static unsigned char ls[2][262144], state[2048+262144];
static void reset(spu_context *c, int i) {
    c->ls = ls[i];
    memcpy(c->gpr, state, 2048);
    memcpy(c->ls, state+2048, 262144);
}
static unsigned long long run(kernel fn, spu_context *c, int i) {
    reset(c,i);
    _mm_lfence();
    unsigned long long t = __rdtsc();
    _mm_lfence();
    fn(c);
    _mm_lfence();
    return __rdtsc()-t;
}
static int cmp(const void *a, const void *b) {
    unsigned long long x=*(const unsigned long long*)a, y=*(const unsigned long long*)b;
    return (x>y)-(x<y);
}
__attribute__((target("avx2,no-fma"),noinline))
static int check_vectors(void) {
    u128 x,y,ctl;
    for (int k=0;k<16;k++) {
        x._u8[k]=1+3*k;
        y._u8[k]=91+5*k;
    }
    for (int i=0;i<256;i++) {
        /* Adjacent selectors must not leak into one another. */
        for (int k=0;k<16;k++) ctl._u8[k]=(unsigned char)(i+37*k);
        u128 ref=spu_shufb(x,y,ctl), got=w4_shuffle(x,y,ctl);
        if (memcmp(&ref,&got,16)) return 0;
        ref=spu_shl(x,ctl); got=w4_shl(x,ctl);
        if (memcmp(&ref,&got,16)) return 0;
        ref=spu_rot(y,ctl); got=w4_rot(y,ctl);
        if (memcmp(&ref,&got,16)) return 0;
    }
    return 1;
}
int main(int argc,char **argv) {
    int cpu[4]; __cpuidex(cpu,1,0);
    if ((cpu[2]&0x18000000)!=0x18000000 || (_xgetbv(0)&6)!=6) return 2;
    __cpuidex(cpu,7,0); if (!(cpu[1]&32)) return 2;
    if (!check_vectors()) return 6;
    for (int n=1;n<argc;n++) {
        FILE *f=fopen(argv[n],"rb");
        char magic[8]; unsigned h[4];
        if (!f || fread(magic,1,8,f)!=8 || memcmp(magic,"SPUCAP1",8) ||
            fread(h,4,4,f)!=4 || h[1]!=h[0] ||
            fread(state,1,sizeof state,f)!=sizeof state || fgetc(f)!=EOF) return 3;
        fclose(f);
        kernel ref, simd;
        switch(h[0]) {
            /* SELECT */
            default: return 4;
        }
        unsigned long long x[31], y[31];
        for(int j=0;j<31;++j) {
            if(j&1){ x[j]=run(ref,&a,0); y[j]=run(simd,&b,1); }
            else { y[j]=run(simd,&a,0); x[j]=run(ref,&b,1); }
            if(memcmp(a.gpr,b.gpr,2048)||memcmp(a.ls,b.ls,262144)) {
                fprintf(stderr,"mismatch %s\n",argv[n]); return 5;
            }
        }
        qsort(x,31,sizeof *x,cmp); qsort(y,31,sizeof *y,cmp);
        printf("%04X %llu %llu\n",h[0],x[15],y[15]);
    }
}
"""


def states(path, folder):
    if path.is_dir():
        return [f for pc in gen.LOOPS for f in sorted(path.glob(pc + "-*.bin"))]
    files = []
    with path.open("rb") as stream:
        while record := stream.read(24 + 2048 + 262144):
            if len(record) != 264216 or record[:8] != b"SPUCAP1\0":
                sys.exit("invalid capture record")
            pc = f"{struct.unpack_from('<I', record, 8)[0]:04X}"
            if pc in gen.LOOPS:
                file = folder / f"{pc}-{len(files)}.bin"
                file.write_bytes(record)
                files.append(file)
    return files


def check_patch(source):
    patched = gen.patch(source)
    for pc in gen.LOOPS:
        call = f"if (unpack_enabled()) unpack_{pc}(ctx);"
        if patched.count(call) != int(bool(gen.LOOPS[pc])):
            raise AssertionError(f"wrong hook selection for {pc}")
        _, body, branch = gen.extract(source, pc)
        if body + branch not in patched:
            raise AssertionError(f"lost fallback at {pc}")
    start, _, _ = gen.extract(source, "96A0")
    unexpected = source[:start] + "        spu_wrch(ctx, 0, 0);\n" + source[start:]
    for invalid in (patched, unexpected):
        try:
            gen.patch(invalid)
        except ValueError:
            continue
        raise AssertionError("accepted modified lift")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("lift", "runtime", "captures"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    source = args.lift.read_text(encoding="utf-8")
    check_patch(source)
    blocks = ['#include "spu_helpers.h"', gen.HEADER.read_text()]
    cases = []
    for pc in gen.LOOPS:
        _, body, branch = gen.extract(source, pc)
        loop = body if not gen.LOOPS[pc] else f"loc_0000{pc}:\n{body}{branch}"
        blocks.append(f"static __declspec(noinline) void ref_{pc}(spu_context* ctx) {{\n{loop}\n}}")
        blocks.append(gen.generate(pc, body))
        cases.append(f"case 0x{pc}: ref=ref_{pc}; simd=unpack_{pc}; break;")
    blocks.append(DRIVER.replace("/* SELECT */", "\n".join(cases)))
    with tempfile.TemporaryDirectory() as td:
        inputs = states(args.captures.resolve(), Path(td))
        src = Path(td) / "bench.c"
        src.write_text("\n".join(blocks))
        rt = args.runtime.resolve()
        subprocess.run([CLANG, "/nologo", "/O2", "/std:c17", "-msse4.1", "/clang:-ffp-contract=off",
                        "/DSPU_CODEGEN_HELPERS", "/DSPU_LS_NO_PROBES", "/D_CRT_SECURE_NO_WARNINGS",
                        "/I"+str(rt/"runtime/spu"), "/I"+str(rt/"include"), str(src)],
                       env=dict(os.environ, **env_vc()), cwd=td, check=True)
        rows = ""
        for start in range(0, len(inputs), 64):
            result = subprocess.run([Path(td)/"bench.exe", *inputs[start:start+64]],
                                    text=True, stdout=subprocess.PIPE, timeout=30)
            if result.returncode:
                sys.exit(f"unpack check failed with status {result.returncode} at batch {start}")
            rows += result.stdout
    for pc in gen.LOOPS:
        pairs = [(int(a), int(b)) for name, a, b in map(str.split, rows.splitlines()) if name == pc]
        if not pairs:
            sys.exit(f"Missing {pc} states")
        a, b = map(sum, zip(*pairs))
        print(f"{pc} {len(pairs)} exact, summed median TSC ticks {a} -> {b} ({a/b:.2f}x)")


if __name__ == "__main__":
    main()
