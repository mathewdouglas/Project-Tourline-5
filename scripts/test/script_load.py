"""Handing the game its changed scripts (src/gt5p_script_load.cpp), offline, with both versions' fields.

A stand-in for the game's stream read gives 4 KB at a time and, like the game's, says 4096 even for the last piece; asked for
more after it the game would wait forever, here that is an error. Scripts made up as in script_patch.py, of sizes around the
4 KB steps, and other files are read in odd pieces through the hook: the bytes must be those of the script changed in one
piece, or the file's, and no copy may stay behind. A stream given up half-way must not disturb the next one at its address.
Usage: PS3RECOMP_DIR=<runtime> python scripts/test/script_load.py [FILE.adc ...]   (files: read as well, the end must be found)"""
import json, os, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
if not (RT / "runtime/ppu/ppu_context.h").is_file(): RT = ROOT.parent / "ps3recomp-tourline5"
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
make = {"__file__": str(ROOT / "scripts/test/script_patch.py")}      # its scripts, without its test
exec((ROOT / "scripts/test/script_patch.py").read_text().split("class Reader")[0], make)
MAIN = r'''
#include <algorithm>
#include "gt5p_script_load.cpp"
extern "C" { uint8_t* vm_base; PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); }
static std::vector<uint8_t> file; static size_t raw; static int hung;
static void game(ppu_context* c) {                   /* what the game's read does */
    if (gt5p_script_read(c)) return;
    const uint32_t s = (uint32_t)c->gpr[3], dst = (uint32_t)c->gpr[4], n = (uint32_t)c->gpr[5]; uint32_t done = 0;
    while (done < n) {
        uint32_t used = rd32(s + kUsed), have = rd32(s + kFilled), k = n - done;
        if (used >= have) {
            const size_t in = std::min<size_t>(kPage, file.size() - raw);
            if (!in) { hung++; break; }
            memset(vm_base + rd32(s + kBuffer), 0xEE, kPage); memcpy(vm_base + rd32(s + kBuffer), file.data() + raw, in); raw += in; have = kPage; used = 0;
            wr32(s + kFilled, have); wr32(s + kUsed, 0); if (kTaken) wr32(s + kTaken, rd32(s + kTaken) + have);
        }
        if (used + k >= have) k = have - used;
        memcpy(vm_base + dst + done, vm_base + rd32(s + kBuffer) + used, k); done += k; wr32(s + kUsed, used + k);
    }
    c->gpr[3] = done;
}
extern "C" const func_entry function_table[] = { { kAt[0], game, "read" } };
extern "C" const uint64_t function_table_count = 1;

static int bad; static const char* now;
static void check(bool ok, const char* what) { if (!ok && bad++ < 20) printf("WRONG: %s, %s (%zu bytes)\n", now, what, file.size()); }
static void open(uint32_t s) { raw = 0; memset(vm_base + s, 0, 0x200); wr32(s + kBuffer, 0x4000); }
static uint32_t read(uint32_t s, uint32_t n) { static ppu_context c; c = {}; c.gpr[3] = s; c.gpr[4] = 0x8000; c.gpr[5] = n; game(&c); return (uint32_t)c.gpr[3]; }
static void whole(uint32_t s, bool script, uint32_t first) {
    open(s);
    std::vector<uint8_t> want = file, got; uint32_t step = first;
    if (script && first == 8) gt5p_script_patch(want.data(), want.size());
    while (got.size() < want.size()) {
        const uint32_t n = (uint32_t)std::min<size_t>(step, want.size() - got.size()), k = read(s, n);
        got.insert(got.end(), vm_base + 0x8000, vm_base + 0x8000 + k); step = 1 + (step * 13 + 5) % 5000;
        if (kTaken) check(rd32(s + kTaken) - rd32(s + kFilled) + rd32(s + kUsed) == got.size(), "its place");
        if (k != n) break;
    }
    check(got == want, "the bytes"); check(!hung, "asked for more than there is"); check(s_copies.empty() && !s_count, "a copy stayed"); hung = 0;
}
int main(int n, char** v) {
    vm_base = (uint8_t*)calloc(1, 0x20000); gt5p_script_second_map(true); int changed = 0;
    for (int i = 1; i < n; i++) {
        now = strrchr(v[i], '\\') ? strrchr(v[i], '\\') + 1 : v[i];
        FILE* f = fopen(v[i], "rb"); fseek(f, 0, 2); file.resize(ftell(f)); rewind(f); fread(file.data(), 1, file.size(), f); fclose(f);
        const bool script = file.size() >= 8 && !memcmp(file.data(), "ADCH012", 8);
        std::vector<uint8_t> w = file; changed += gt5p_script_patch(w.data(), w.size()) > 0;
        for (uint32_t first : { 8u, 5u, 4096u }) whole(0x1000, script, first);
        if (script && file.size() > 200) { open(0x1000); read(0x1000, 8); read(0x1000, 100); check(s_copies.size() == 1, "one copy"); whole(0x1000, script, 8); }
    }
    printf(bad ? "%d wrong\n" : "ok, %d files, %d changed\n", bad ? bad : n - 1, changed);
    return bad != 0;
}
'''
code = 0
for name in ("BCUS98114-v104", "BCUS98114-v211"):
    at = json.loads((ROOT / "config/targets.json").read_text())[name]["script_read"]
    with tempfile.TemporaryDirectory() as d:
        files = []
        def put(what, b): p = pathlib.Path(d, what); p.write_bytes(b); files.append(str(p))
        base = len(make["script"](0)[0])
        for k in (0, 5, 400, 3000): put(f"list{k}", make["script"](k)[0])
        for k in range(590, 720, 3): put(f"around{k}", make["script"](k)[0])                 # 4 KB more or less
        put("race", make["race"](40)[0]); put("odd", make["script"](900, odd=True)[0])
        for size in (4096, 8192):                                                            # exactly one and two pieces
            for k in range(size):
                b = make["script"](k)[0]
                if len(b) >= size: break
            for pad in range(80):
                b = make["script"](k - 8, name="get_tire_list" + "x" * pad)[0]
                if len(b) == size: put(f"exact{size}", b)
        for size in (8, 100, 4096, 9000): put(f"other{size}", bytes(i * 7 % 251 for i in range(size)))
        pathlib.Path(d, "main.cpp").write_text(MAIN)
        inc = [f"/I{ROOT / 'src'}", *(f"/I{RT / x}" for x in ("", "include", "runtime/ppu"))]
        r = subprocess.run([clang, "/nologo", "/std:c++20", "/EHsc", "/O1", "/W3", "/D_CRT_SECURE_NO_WARNINGS", "/DGT5P_SCRIPT_READ_AT=" + ",".join(a + "u" for a in at), *inc,
                            "main.cpp", str(ROOT / "src/gt5p_script_patch.cpp"), "/Fe:t.exe"], cwd=d, capture_output=True, text=True)
        if r.returncode: print(r.stdout[-3000:], r.stderr[-2000:]); raise SystemExit(1)
        r = subprocess.run([str(pathlib.Path(d, "t.exe")), *files, *sys.argv[1:]], capture_output=True, text=True, timeout=60)
        print(name + ":", r.stdout.strip()[-1500:], "" if "exact4096" in " ".join(files) and "exact8192" in " ".join(files) else "NO EXACT SIZES"); code |= r.returncode
raise SystemExit(code)
