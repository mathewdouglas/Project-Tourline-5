"""The race's scan of the game's files gives a large file's memory back (#135, #137).

Compiles the end of RacePredictor::worker() out of src/gt5p_disc_shaders.cpp and
feeds it made-up files on both sides of its memory limit. The log line at the end
once read a file that had just been given back: every race with a model or track
file over 8 MB crashed there, but only with a graphics driver that builds
pipelines slowly, where the scan is on. No game, game data or GPU is used.

  race_scan.py [source.cpp]     another version of the source
"""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
path = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'src/gt5p_disc_shaders.cpp'
source = path.read_text(encoding='utf-8')
start = source.index('struct RacePredictor {')
begin = source.index('            const uint8_t* d = raw.data(); size_t n = raw.size();', start)
end = source.index('\n        }\n    }\n};', begin)

work = root / 'scratch/race-scan-test'
work.mkdir(parents=True, exist_ok=True)
(work / 'test.cpp').write_text(r'''#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <vector>
struct RawPair { uint32_t vp_hash; uint64_t fp_id; bool is_track; uint32_t kind; };
struct FpKeyRec { uint64_t ps_plain, ps_mv; };
struct Entry { uint32_t comp, size; bool compressed; };
struct Task { std::string host_path; int gen; };
struct stbi__zbuf { uint8_t *zbuffer, *zbuffer_end; char *zout, *zout_start; };
static int stbi__do_zlib(stbi__zbuf* a, char* o, int n, int, int)   /* "unpacks" to a model */
{
    memset(o, 1, n); memcpy(o, "MDL3", 4); a->zout_start = o; a->zout = o + n; return 1;
}
static void scan_pairs(const uint8_t* d, size_t n, std::vector<RawPair>& p) { p.push_back({ d[n - 1], 2, d[0] == 'P', 3 }); }
static uint64_t find_vp(uint32_t h) { return h; }
static const FpKeyRec* find_fp(uint64_t) { static FpKeyRec k{ 5, 6 }; return &k; }
static int asked;
static void rsx_d3d12_backend_race_predict_pair(uint64_t, uint64_t, uint64_t, int, uint32_t) { asked++; }
int main()
{
    setvbuf(stderr, nullptr, _IONBF, 0);
    std::vector<uint8_t> raw, out; std::vector<RawPair> pairs; std::set<uint64_t> seen_pairs; std::mutex lk;
    int cur_gen = 1; unsigned logged_files = 0; const uint64_t race_t0 = GetTickCount64();
    struct { const char* tag; uint32_t size; bool compressed, trim; } files[] = {
        { "PACB", 1u << 20, false, true }, { "PACB", 9u << 20, false, true }, { "PACB", 9u << 20, false, false },
        { "PACB", 33u << 20, false, false }, { "MDL3", 1u << 20, true, true }, { "MDL3", 9u << 20, true, true },
        { "MDL3", 33u << 20, true, false } };
    for (const auto& f : files) {
        const bool trim_on = f.trim;
        Task task{ std::string("C:\\a/") + f.tag, 1 };
        Entry e{ f.compressed ? 4096u : f.size, f.size, f.compressed };
        raw.assign(e.comp, 1); if (!f.compressed) memcpy(raw.data(), f.tag, 4);
''' + source[begin:end] + r'''
    }
    fprintf(stderr, "files %u\n", logged_files);
    return logged_files == sizeof files / sizeof *files && asked == 2 ? 0 : 1;
}
''', encoding='utf-8')
(work / 'build.cmd').write_text('''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /D_CRT_SECURE_NO_WARNINGS test.cpp /Fetest.exe || exit /b 1
''', encoding='utf-8')
subprocess.run(['cmd', '/c', str(work / 'build.cmd')], cwd=work, check=True)
r = subprocess.run([str(work / 'test.exe')], cwd=work, capture_output=True, text=True, errors='replace', timeout=30)
names = [(l.split() + [''] * 3)[2] for l in r.stderr.splitlines() if l.startswith('[race-predict-scan]')]
print(r.stderr.strip())
if r.returncode or names != ['PACB'] * 4 + ['MDL3'] * 3:
    sys.exit(f'FAIL: exit code {r.returncode & 0xFFFFFFFF:#x} after {len(names)} of 7 files')
print('PASS: files on both sides of the memory limit are read, logged and given back')
