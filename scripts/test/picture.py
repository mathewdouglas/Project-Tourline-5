"""The picture key (src/gt5p_picture.cpp): writes PNGs from made-up pictures and reads them back. No game.

Checks size, colour order, the padding at the end of each row, the widening for 21:9, names in the same second
and that a failed copy leaves no file."""
import pathlib, shutil, struct, subprocess, sys, tempfile, zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
CLANG = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"

MAIN = r'''
#include "gt5p_picture.cpp"
static int fail_next;
extern "C" void gt5p_key_toast(const char* m) { puts(m); }
extern "C" int rsx_d3d12_request_picture(void (*d)(const void*, unsigned, unsigned, unsigned, unsigned)) {
    static int n; n++;
    const unsigned w = 100, h = 8, pitch = 512, sw = n == 3 ? 133 : w;
    std::vector<uint8_t> p(pitch * h, 0xEE);                     /* the padding must not show */
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
        uint8_t* q = &p[y * pitch + x * 4]; q[0] = (uint8_t)(x * 2); q[1] = (uint8_t)(y * 10); q[2] = 200; q[3] = (uint8_t)x; }
    d(n == 4 ? nullptr : p.data(), w, h, pitch, sw);
    return 1;
}
int main() { for (int i = 0; i < 4; i++) gt5p_picture_take(); }
'''


def png(p):
    b = p.read_bytes()
    assert b[:8] == b"\x89PNG\r\n\x1a\n"
    at, idat = 8, b""
    while at < len(b):
        n, kind = struct.unpack(">I4s", b[at:at + 8])
        d = b[at + 8:at + 8 + n]
        if kind == b"IHDR": w, h, depth, colour = struct.unpack(">IIBB", d[:10])
        if kind == b"IDAT": idat += d
        at += 12 + n
    assert (depth, colour) == (8, 2), "24-bit RGB"
    raw, stride, prev, rows = zlib.decompress(idat), w * 3, bytes(w * 3), []
    for y in range(h):
        f, r = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a, u, c = (r[i - 3] if i > 2 else 0), prev[i], (prev[i - 3] if i > 2 else 0)
            pa, pb, pc = abs(u - c), abs(a - c), abs(a + u - 2 * c)
            r[i] = (r[i] + (0, a, u, (a + u) // 2, a if pa <= pb and pa <= pc else u if pb <= pc else c)[f]) & 255
        rows.append(bytes(r)); prev = bytes(r)
    return w, h, rows


with tempfile.TemporaryDirectory() as d:
    p, out = pathlib.Path(d), pathlib.Path(d) / "a folder" / "pictures"
    (p / "t.cpp").write_text(MAIN, encoding="utf-8")
    subprocess.run([CLANG, "-nologo", "-EHsc", "-w", "-std:c++20", "-I", str(ROOT / "src"), "t.cpp", "-o", "t.exe",
                    "ole32.lib", "shell32.lib", "uuid.lib"], cwd=d, check=True)
    import os
    r = subprocess.run([str(p / "t.exe")], env={**os.environ, "GT5P_PICTURE_DIR": str(out)}, capture_output=True, text=True)
    print(r.stdout.strip())
    files = sorted(out.glob("*.png"), key=lambda f: (f.stat().st_mtime_ns, len(f.name)))
    assert len(files) == 3, f"three pictures, and nothing from the failed one: {[f.name for f in files]}"
    assert "could not be saved" in r.stdout
    seen = [png(f) for f in files]
    for w, h, rows in seen:
        assert h == 8 and w in (100, 133)
        for y, row in enumerate(rows):
            for x in range(w):
                src = (x + .5) * 100 / w - .5
                if 2 <= src <= 97:
                    want = (src * 2, y * 10, 200)
                    assert all(abs(row[x * 3 + c] - want[c]) <= 1 for c in range(3)), (w, x, y, row[x * 3:x * 3 + 3], want)
    assert sorted(s[0] for s in seen) == [100, 100, 133]
print("PASS")
