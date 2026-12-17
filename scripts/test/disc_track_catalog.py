"""Check the real PACB reader and diagnostic mapper against the same synthetic records."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/diag"))
from pair_coverage import fragment_ranges  # noqa: E402


def fixture():
    d = bytearray(0xa00)
    d[:4] = b"PACB"
    model, h = 0x280, 0x380
    d[model:model+4] = b"MDL3"
    d[h:h+4] = b"SHDS"

    def word(at, value):
        struct.pack_into(">I", d, at, value)

    word(0x3c, 17)
    word(0x48, 0x180)
    word(0x4c, 0x500)
    word(0x180 + 6 * 4, model - 0x180)
    # Equal-sized sections. Slot 6 selects section 12, not section 6.
    for i, pos in [(6, 0x700), (12, 0x800)]:
        word(0x48 + 16*i, pos)
        word(0x4c + 16*i, 0x100)
    word(model + 4, 0x500)
    word(h + 0x28, 0x400)
    word(h + 0x18, 1 << 16)
    word(h + 0x34, 1 << 16)
    word(h + 0x20, 0x180)
    word(h + 0x40, 0x1c0)
    word(model + 0x180, 0x200)
    word(model + 0x184, 0x30)
    word(model + 0x210, 0x20)
    word(model + 0x22c, 1)
    word(model + 0x1c4, 0x480)
    word(model + 0x1c8, 16)
    for pos, byte in [(model + 0x480, 1), (0x780, 2), (0x880, 3)]:
        d[pos:pos+2] = bytes([byte, 1])
    return d


def main():
    code = (ROOT / "src/gt5p_disc_shaders.cpp").read_text(encoding="utf8")
    scanner = (code[code.index("inline uint32_t be32"):code.index("/* ---- the volume")] +
               code[code.index("struct Prog {"):code.index("/* Installed update packages")])
    harness = r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
"""
    test = r"""
int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::ifstream in(argv[i], std::ios::binary);
        std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), {});
        Catalog cat;
        scan(b.data(), b.size(), cat);
        assert(cat.vp.size() == 1);
        if (i == 1) {
            assert(cat.fp.size() == 1);
            const auto& f = cat.fp.begin()->second;
            assert(f.track && f.code.size() == 16 && f.code[0] == 3);
        } else assert(cat.fp.empty());
    }
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        files = []
        for i, change in enumerate([None, (0x108, 0xff0), (0x10c, 0x110), (0x198, 0x104),
                                    (0x444, 0x3f0), (0x444, 0x500), (0x448, 0), (0x448, 15)]):
            d = fixture()
            if change:
                struct.pack_into(">I", d, *change)
            record = struct.unpack_from(">II", d, 0x444)
            assert fragment_ranges(d, 0x280, 0x380, [record]) == ([None] if change else [(0x880, 16)])
            files.append(out / f"{i}.bin")
            files[-1].write_bytes(d)
        cpp, exe = out / "reader.cpp", out / "reader.exe"
        cpp.write_text(harness + scanner + test, encoding="utf8")
        cxx = shutil.which("clang++") or r"C:\Program Files\LLVM\bin\clang++.exe"
        subprocess.run([cxx, "-std=c++17", str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe), *files], check=True)
        print("disc_track_catalog: ok")


if __name__ == "__main__":
    main()
