"""Exercise the production loose-file lookup without game data."""
from pathlib import Path
import subprocess
import tempfile


def main():
    source = (Path(__file__).resolve().parents[2] / "src/gt5p_disc_shaders.cpp").read_text()
    headers = """
#include <cassert>
#include <cstdint>
#include <cstring>
#include <unordered_map>
"""
    body = source[source.index("const unsigned kW"):source.index("struct Volume {")]
    body += source[source.index("static bool update_name"):source.index("static void update_files")]
    body += source[source.index("struct UpdateIndex {"):source.index("/* Read every model")]
    test = """
int main() {
    assert(update_name("A1") && update_name("00"));
    for (auto name : {"", ".", "..", "1", "ABC", "a1", "A/", "A:"}) assert(!update_name(name));
    const VolKey key{12345, {0x12345679, 0x87654321, 0xabcdef01, 0xdeadbeef}};
    UpdateIndex lookup;
    lookup.init(key);
    for (uint32_t i = 0; i < 65536; ++i) {
        Stream st;
        make_stream(key, i, st);
        for (auto magic : {0xFFF7EEC5u, 0x334C444Du, 0x42434150u}) {
            uint32_t header[] = {magic, 0u - 4096};
            xor_stream(st, (uint8_t*)header, 8, 0);
            Entry e{};
            e.comp = 1024;
            assert(lookup.identify(key, (uint8_t*)header, e));
            assert(e.index == i && e.compressed == (magic == 0xFFF7EEC5u));
            assert(e.size == (e.compressed ? 4096 : 1024));
        }
        for (auto size : {0u, 63u, (512u << 20) + 1, 0x80000000u}) {
            uint32_t header[] = {0xFFF7EEC5u, 0u - size};
            xor_stream(st, (uint8_t*)header, 8, 0);
            Entry e{};
            assert(!lookup.identify(key, (uint8_t*)header, e));
        }
    }
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        cpp = Path(tmp) / "test.cpp"
        exe = Path(tmp) / "test.exe"
        cpp.write_text(headers + body + test)
        subprocess.run(["clang++", "-std=c++17", "-O2", str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS: loose file names, 65536 indices, three formats and invalid sizes")


if __name__ == "__main__":
    main()
