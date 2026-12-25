"""The shader pass's marker remembers every finished setup (GT5P_DISC_SETUPS).

Compiles the marker's own code out of src/gt5p_disc_shaders.cpp and changes
settings back and forth. No game, game data or GPU is used.
"""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[2]
source = (root / 'src/gt5p_disc_shaders.cpp').read_text(encoding='utf-8')
start = source.index('struct Setup { std::string tag;')
end = source.index("/* Enter on the game's window or the page stops the pass. */")
work = root / 'scratch/disc-setups-test'
work.mkdir(parents=True, exist_ok=True)
(work / 'test.cpp').write_text('''#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\\n", __LINE__, #c); return 1; } } while (0)
static std::string cache_file(bool) { return "marker.txt"; }
''' + source[start:end] + '''
// One start: what the pass does with the marker. Returns 1 when it has to run.
static int begin(const char* tag, unsigned long long gpu, bool finish = true)
{
    Marker mk = read_marker();
    change_setup(mk, tag, gpu);
    const bool run = !(mk.tag == tag && mk.done);
    if (run) { mk.tag = tag; mk.total = 100; mk.next = finish ? 100 : 40; mk.done = finish; mk.race = finish; mk.profile = (unsigned)strlen(tag); }
    write_marker(mk);
    return run;
}
int main()
{
    DeleteFileA("marker.txt");
    CHECK(begin("off", 7) == 1); CHECK(begin("off", 7) == 0);
    CHECK(begin("dlss", 7) == 1); CHECK(begin("off", 7) == 0); CHECK(begin("dlss", 7) == 0);
    CHECK(begin("raytracing", 7) == 1); CHECK(begin("off", 7) == 0); CHECK(begin("dlss", 7) == 0); CHECK(begin("raytracing", 7) == 0);
    { Marker mk = read_marker(); CHECK(mk.earlier.size() == 2 && mk.profile == 10 && mk.race && mk.total == 100); }
    CHECK(begin("wide", 7, false) == 1);            // stopped half-way: not finished ...
    CHECK(begin("off", 7) == 0); CHECK(begin("wide", 7) == 1);   // ... so it runs again
    CHECK(begin("off", 8) == 1);                    // another driver knows none of them
    CHECK(begin("dlss", 8) == 1); CHECK(begin("off", 8) == 0);
    for (int i = 0; i < 30; i++) { char t[8]; sprintf(t, "s%d", i); CHECK(begin(t, 8) == 1); }
    CHECK(read_marker().earlier.size() == kSetupsMax); CHECK(begin("s20", 8) == 0); CHECK(begin("off", 8) == 1);
    // 0.8.4's marker: the same settings go on, others are not taken for this driver's.
    FILE* f = fopen("marker.txt", "w"); fputs("tag=off\\nnext=5\\ntotal=5\\nprofile=3\\ndone=1\\nrace=1\\n", f); fclose(f);
    CHECK(begin("off", 8) == 0); CHECK(begin("dlss", 8) == 1); CHECK(begin("off", 8) == 0);
    f = fopen("marker.txt", "w"); fputs("tag=off\\nnext=5\\ntotal=5\\nprofile=3\\ndone=1\\nrace=1\\n", f); fclose(f);
    CHECK(begin("dlss", 8) == 1); CHECK(begin("off", 8) == 1);
    _putenv("GT5P_DISC_SETUPS=0"); CHECK(begin("dlss", 8) == 1); CHECK(begin("off", 8) == 1);
    puts("PASS: finished setups are remembered, unfinished ones and another driver's are not");
    return 0;
}
''', encoding='utf-8')
(work / 'build.cmd').write_text('''@echo off
call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul
"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /std:c++20 /EHsc /O1 /D_CRT_SECURE_NO_WARNINGS test.cpp /Fetest.exe || exit /b 1
.\\test.exe
''', encoding='ascii')
subprocess.run(['cmd', '/c', str(work / 'build.cmd')], cwd=work, check=True)
