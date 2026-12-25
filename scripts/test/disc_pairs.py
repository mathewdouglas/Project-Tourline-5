"""The pass over all shader pairs of the disc (GT5P_DISC_PAIRS): its list and its place in it.

Compiles the list's and the cursor's own code out of src/gt5p_disc_shaders.cpp.
No game, game data or GPU is used.
"""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[2]
source = (root / 'src/gt5p_disc_shaders.cpp').read_text(encoding='utf-8')


def part(begin, end):
    i = source.index(begin); return source[i:source.index(end, i)]


work = root / 'scratch/disc-pairs-test'
work.mkdir(parents=True, exist_ok=True)
(work / 'test.cpp').write_text('''#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\\n", __LINE__, #c); return 1; } } while (0)
static const char* rsx_d3d12_backend_disc_cache_dir() { return "."; }
static const char* s_catalog_suffix = "-test";
''' + part('struct RawPair {', '/* cat, pairs: either may be left out. */') + part('struct PairRec {', '// FPDYN_N in the 0.6.3/0.6.4 renderer') + '''
// A "file" here is a list of small numbers, each a pair.
void scan_pairs(const uint8_t* d, size_t n, std::vector<RawPair>& out)
{
    for (size_t i = 0; i < n; i++) out.push_back({ d[i] * 10u, d[i] * 100ull, d[i] > 5, d[i] });
}
int main()
{
    PairSet set; std::vector<PairRec> v;
    const uint8_t a[] = { 1, 2, 2, 2 }, b[] = { 2, 7 }, c[] = { 7, 2, 9 };
    set.add(a, 4); set.add(b, 2); set.add(c, 3);
    CHECK(save_pairs(set, 5, 6) && load_pairs(v, 5, 6) && v.size() == 4);
    CHECK(v[0].vp == 20 && v[0].fp == 200 && v[0].refs == 3 && !v[0].track);      // three files, not five uses
    CHECK(v[1].vp == 70 && v[1].refs == 2 && v[1].track && v[1].kind == 7 && v[3].refs == 1);
    CHECK(!load_pairs(v, 5, 7) && v.empty() && !load_pairs(v, 4, 6));              // another disc or executable
    DeleteFileA(pairs_file(".txt").c_str());
    CHECK(pairs_cursor(1, 100) == 0);
    save_pairs_cursor(1, 40, 100); CHECK(pairs_cursor(1, 100) == 40);
    CHECK(pairs_cursor(2, 100) == 0 && pairs_cursor(1, 90) == 0);                  // another card or setup, another list
    save_pairs_cursor(0xFFFFFFFFFFFFFFFFull, 100, 100); CHECK(pairs_cursor(0xFFFFFFFFFFFFFFFFull, 100) == 100);
    puts("PASS: the list keeps the commonest pairs first, and the place in it belongs to one setup");
    return 0;
}
''', encoding='utf-8')
(work / 'build.cmd').write_text('''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /D_CRT_SECURE_NO_WARNINGS test.cpp /Fetest.exe || exit /b 1
''', encoding='utf-8')
subprocess.run(['cmd', '/c', str(work / 'build.cmd')], cwd=work, check=True)
subprocess.run([str(work / 'test.exe')], cwd=work, check=True, timeout=30)
