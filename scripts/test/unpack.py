"""The game's packed files unpacked by the PC (src/gt5p_unpack.cpp, src/gt5p_inflate.h), offline.

1. The decoder against zlib: streams of every kind (stored, fixed and own codes, long and short distances), each also cut off,
   with a byte changed and with too little room. A sound stream must give zlib's bytes; nothing may ever read or write outside
   its buffers (they end at a page that cannot be touched, so a fault ends the test).
2. The two hooks with a made-up game: a job and a file go the new way, in GT5P_UNPACK=0 and with what is not ours (another
   mark, a wrong size, a reserved line, too large a piece) the game's own way, and mode 2 reports a wrong byte.
Usage: python scripts/test/unpack.py   (PS3RECOMP_DIR: the runtime, for ppu_context.h)"""
import os
import pathlib
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
if not (RT / "runtime/ppu/ppu_context.h").is_file():
    RT = ROOT.parent / "ps3recomp-tourline5"
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"

DECODER = r"""
#include <windows.h>
#include <stdio.h>
#include <vector>
#include "gt5p_inflate.h"
static unsigned char* wall(size_t n) {      /* n bytes that end where nothing may be touched */
    const size_t all = (n + 4095) / 4096 * 4096;
    unsigned char* p = (unsigned char*)VirtualAlloc(0, all + 4096, MEM_RESERVE, PAGE_NOACCESS);
    if (all) VirtualAlloc(p, all, MEM_COMMIT, PAGE_READWRITE);
    return p + all - n;
}
int main(int, char** v) {
    FILE* f = fopen(v[1], "rb"); unsigned h[4]; unsigned sound = 0, bad = 0, refused = 0, wrong = 0, n = 0;
    static gt5p_inflate t;
    while (fread(h, 4, 4, f) == 4) {        /* packed, room, bytes expected, 1 if it must work */
        unsigned char *src = wall(h[0]), *dst = wall(h[1]); std::vector<unsigned char> want(h[2] + 1);
        fread(src, 1, h[0], f); fread(want.data(), 1, h[2], f);
        size_t used = 0; const long long made = t.run(src, h[0], dst, h[1], &used);
        if (h[3]) { sound++; if (made != h[2] || memcmp(dst, want.data(), h[2]) || used > h[0]) { wrong++; printf("case %u: %lld of %u\n", n, made, h[2]); } }
        else { bad++; refused += made < 0; }
        VirtualFree((void*)((size_t)src & ~65535ull), 0, MEM_RELEASE); VirtualFree((void*)((size_t)dst & ~65535ull), 0, MEM_RELEASE); n++;
    }
    printf("RESULT %u %u %u %u\n", sound, wrong, bad, refused);
}
"""

HOOKS = r"""
#include "ppu_context.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
int gt5p_unpack_piece(void*); int gt5p_unpack_file(void*);
uint8_t* vm_base; extern const uint32_t g_vm_pages_none = 0;
static uint32_t reserved;
int spu_coh_is_reserved(uint32_t a) { return reserved && (a & ~127u) == (reserved & ~127u); }
void vm_write32(uint64_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
}
static int game, spoil; static unsigned char plain[400000]; static unsigned made;
static uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
static void own(uint32_t dst) { memcpy(vm_base + dst, plain, made); if (spoil) vm_base[dst + made / 2] ^= 1; game++; }
static void piece(ppu_context* c) { if (gt5p_unpack_piece(c)) return; own((uint32_t)c->gpr[4]); vm_write32(rd(rd(rd((uint32_t)c->gpr[3] + 4) + BLOCK) + 4), 1); c->gpr[3] = 1; }
static void file(ppu_context* c) { if (gt5p_unpack_file(c)) return; own((uint32_t)c->gpr[4]); }
extern "C" extern const func_entry function_table[] = { { 0x100, piece, "" }, { 0x200, file, "" } };
extern "C" extern const uint64_t function_table_count = 2;
int main(int, char** v) {
    vm_base = (uint8_t*)VirtualAlloc(0, 0x400000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    FILE* f = fopen(v[1], "rb"); const unsigned n = (unsigned)fread(vm_base + 0x100000, 1, 0xF0000, f); fclose(f);
    f = fopen(v[2], "rb"); made = (unsigned)fread(plain, 1, sizeof plain, f); fclose(f);
    vm_write32(0x20004, 0x21000); vm_write32(0x21000 + BLOCK, 0x22000); vm_write32(0x22004, 0x23000);
    static ppu_context c;
    auto go = [&](const char* what, bool is_file, uint32_t room, uint32_t size, uint32_t header, uint32_t src) {
        memset(vm_base + 0x200000, 0xEE, 0x100000); vm_write32(0x23000, 0xFFFDFAAC); game = 0;
        c.gpr[3] = is_file ? 0x24000 : 0x20000; c.gpr[4] = 0x200000;
        if (is_file) { c.gpr[5] = src; c.gpr[6] = header; file(&c); }
        else { c.gpr[5] = room; c.gpr[6] = src; c.gpr[7] = size; c.gpr[8] = header; piece(&c); }
        const bool right = !memcmp(vm_base + 0x200000, plain, made) && vm_base[0x200000 + made] == 0xEE;
        printf("%s %d %d %d\n", what, game, (int)right, is_file ? 1 : (int)(rd(0x23000) == 1 && c.gpr[3] == 1));
    };
    go("piece", false, made, n - 8, 0, 0x100008); go("piece_header", false, ~0u, n, 1, 0x100000); go("file", true, 0, 0, 1, 0x100000);
    go("small_room", false, made - 1, n - 8, 0, 0x100008); go("large", false, made, 97 * 1024, 0, 0x100008);
    go("no_header", true, 0, 0, 0, 0x100000); go("other_mark", true, 0, 0, 1, 0x100008);
    reserved = 0x200000 + made / 2; go("reserved", true, 0, 0, 1, 0x100000); reserved = 0;
    spoil = 1; go("spoilt", true, 0, 0, 1, 0x100000);
}
"""


def ok(cond, what):
    print(("  ok    " if cond else "  FAIL  ") + what)
    if not cond:
        sys.exit(1)


def pack(data, level=6, strategy=zlib.Z_DEFAULT_STRATEGY, window=15):
    c = zlib.compressobj(level, zlib.DEFLATED, -window, 9, strategy)
    return c.compress(data) + c.flush()


def cases():
    rnd = random.Random(5)
    words = [rnd.randbytes(rnd.randint(1, 40)) for _ in range(300)]
    kinds = [lambda n: rnd.randbytes(n), lambda n: bytes(n), lambda n: b"".join(rnd.choice(words) for _ in range(n // 12 + 1))[:n],
             lambda n: bytes(min(255, int(rnd.expovariate(0.08))) for _ in range(n)), lambda n: (rnd.randbytes(rnd.randint(1, 9)) * n)[:n]]
    out = []
    for i in range(1500):
        data = rnd.choice(kinds)(rnd.choice([0, 1, 7, 300, 4000, 33000, 65536, rnd.randint(1, 90000)]))
        p = pack(data, rnd.choice([0, 1, 6, 9]), rnd.choice([zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE]), rnd.choice([9, 12, 15]))
        out.append((p, len(data), data, 1))
        if data:
            out.append((p, len(data) - 1, b"", 0))
        out.append((p[:rnd.randint(0, len(p) - 1)], len(data), b"", 0))
        bad = bytearray(p)
        for _ in range(rnd.randint(1, 3)):
            bad[rnd.randrange(len(bad))] = rnd.randrange(256)
        d = zlib.decompressobj(-15)
        try:
            back = d.decompress(bytes(bad))
            sound = d.eof and len(back) <= len(data)
        except zlib.error:
            sound = False
        out.append((bytes(bad), len(data), back if sound else b"", int(sound)))
    out += [(rnd.randbytes(rnd.randint(0, 400)), 5000, b"", 0) for _ in range(3000)]
    return out


with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    (d / "a.cpp").write_text(DECODER)
    base = [clang, "/nologo", "/O2", "/EHsc", "/std:c++20", "-Wno-everything", "/I", str(ROOT / "src"), "/I", str(RT / "runtime/ppu"), "/I", str(RT / "include")]
    jobs = [subprocess.Popen(base + ["a.cpp", "/Fe:a.exe"], cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)]
    for at in ("0x0", "0x100"):
        (d / f"h{at}.cpp").write_text(HOOKS)
        jobs.append(subprocess.Popen(base + [f"/DBLOCK={at}", f"/DGT5P_UNPACK_ADDRS=0x100u,{at}u,0x200u", f"h{at}.cpp", str(ROOT / "src/gt5p_unpack.cpp"), f"/Fe:h{at}.exe", f"/Fo:{d}/{at}/"],
                                     cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) if (d / at).mkdir() is None else None)
    for j in jobs:
        log = j.communicate()[0]
        if j.returncode:
            sys.exit(log)
    with open(d / "cases", "wb") as f:
        for p, room, want, sound in cases():
            f.write(struct.pack("<4I", len(p), room, len(want), sound) + p + want)
    r = subprocess.run([str(d / "a.exe"), "cases"], cwd=d, capture_output=True, text=True, timeout=120)
    ok(r.returncode == 0 and "RESULT" in r.stdout, "the decoder never touches a byte outside its buffers")
    sound, wrong, bad, refused = map(int, r.stdout.split("RESULT")[1].split())
    ok(sound >= 1500 and wrong == 0, f"{sound} sound streams give zlib's bytes {r.stdout[:200] if wrong else ''}")
    ok(refused > bad * 0.9, f"{refused} of {bad} broken or cut streams refused, none of them harmful")

    rnd = random.Random(1)
    data = b"".join(rnd.choice([b"road", b"grass", b"\0" * 16, rnd.randbytes(6)]) for _ in range(9000))[:65536]
    (d / "packed").write_bytes(struct.pack("<Ii", 0xFFF7EEC5, -len(data)) + pack(data))
    (d / "plain").write_bytes(data)
    for at in ("0x0", "0x100"):
        def go(mode):
            r = subprocess.run([str(d / f"h{at}.exe"), "packed", "plain"], cwd=d, capture_output=True, text=True, timeout=60, env={**os.environ, "GT5P_UNPACK": mode})
            if r.returncode:
                sys.exit(f"ended with {r.returncode}\n{r.stdout}{r.stderr}")
            return {x.split()[0]: tuple(map(int, x.split()[1:])) for x in r.stdout.splitlines()}, r.stderr
        v, _ = go("1")
        ok(all(v[k] == (0, 1, 1) for k in ("piece", "piece_header", "file", "spoilt")), f"block at {at}: pieces and files are unpacked here, the job says done")
        ok(all(v[k] == (1, 1, 1) for k in ("small_room", "large", "no_header", "other_mark", "reserved")), "what is not ours goes the game's own way")
        v, _ = go("0")
        ok(all(x[0] == 1 for x in v.values()), "GT5P_UNPACK=0: the game's own way")
        v, log = go("2")
        ok(all(x[0] == 1 for x in v.values()) and log.count("DIFFERENT") == 1, "2: both, and the one wrong byte is reported")
print("PASS")
