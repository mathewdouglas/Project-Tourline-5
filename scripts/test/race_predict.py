"""The race pipeline prediction's own rules, compiled from the production backend.

Which drivers count as slow (<cache>/pso-speed-v1.txt, #120), which states are
asked for a shader pair, in what order, and what goes on after the start. No
game, GPU or private inputs.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5')).resolve()
video = runtime / 'libs/video'
s = backend_text(video.parents[1])


def part(begin, end):
    i = s.index(begin); return s[i:s.index(end, i)]


test = r'''
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint8_t u8;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static const char* s_dir; static char s_gpu_stamp[400] = "vendor=1002 one";
static const char* shader_cache_dir(void) { return s_dir; }
static void pso_pred_print(const char* why) { (void)why; }
''' + part('static volatile LONG s_pso_race_active;', '/* RSX_PSO_TIMING') \
    + (part('#define PSO_PRED_Q_MAX', '/* RSX_PSO_PROBE (1;') + part('/* The port decides', 'static int pso_pred_on(void)')).replace('#define PSO_PRED_TAB   16384', '#define PSO_PRED_TAB 16') \
    + part('typedef struct {\n    u8 blend, src, dst', 'static int pso_pred_yield_or_abort') \
    + part('/* The first level with work', '/* The pipeline of a shader pair in one') + r'''
static void race(int n, LONG64 us) { for (int i = 0; i < n; i++) drv_hist_note(us); }
int main(int argc, char** argv)
{
    CHECK(argc == 2); s_dir = argv[1];
    /* The driver's speed: only races count, 100 builds at least, half of them at 8 ms or more. */
    race(500, 50000); pso_speed_save(); CHECK(!rsx_d3d12_backend_slow_pipelines());
    s_pso_race_active = 1;
    race(99, 50000); pso_speed_save(); CHECK(!rsx_d3d12_backend_slow_pipelines());
    race(300, 900); race(200, 60000); pso_speed_save(); CHECK(!rsx_d3d12_backend_slow_pipelines());
    race(100, 900); race(300, 60000); pso_speed_save(); CHECK(rsx_d3d12_backend_slow_pipelines());
    race(20, 900); pso_speed_save(); CHECK(rsx_d3d12_backend_slow_pipelines());   /* too few to change it */
    strcpy(s_gpu_stamp, "vendor=10DE two"); CHECK(!rsx_d3d12_backend_slow_pipelines());   /* another card */
    strcpy(s_gpu_stamp, "vendor=1002 one"); CHECK(rsx_d3d12_backend_slow_pipelines());
    race(150, 7999); pso_speed_save(); CHECK(!rsx_d3d12_backend_slow_pipelines());
    s_dir = "0"; CHECK(!rsx_d3d12_backend_slow_pipelines());
    /* The first start's check answers until a race has; a card it was not made for has none. */
    s_dir = argv[1]; char path[600]; FILE* f; LONG h[8]; int probe;
    CHECK(pso_speed_path(path, sizeof path));
    f = fopen(path, "w"); fprintf(f, "stamp=vendor=1002 one\nprobe_us=52000\n"); fclose(f);
    CHECK(rsx_d3d12_backend_slow_pipelines() && !pso_speed_read(h, &probe) && probe == 1);
    strcpy(s_gpu_stamp, "vendor=10DE two"); CHECK(!rsx_d3d12_backend_slow_pipelines() && !pso_speed_read(h, &probe) && probe == -1);
    strcpy(s_gpu_stamp, "vendor=1002 one");
    race(150, 900); pso_speed_save(); CHECK(!rsx_d3d12_backend_slow_pipelines() && pso_speed_read(h, &probe));
    f = fopen(path, "w"); fprintf(f, "stamp=vendor=1002 one\nprobe_us=1100\n"); fclose(f);
    CHECK(!rsx_d3d12_backend_slow_pipelines() && !pso_speed_read(h, &probe) && probe == 0);
    LONG t[5] = { 60000, 900, 50000, 1000, 70000 }; CHECK(pso_probe_middle(t, 5) == 50000 && !pso_probe_middle(t, 0));
    u8 code[64] = "DXBC"; u32 v = 1; memcpy(code + 28, &v, 4); v = 36; memcpy(code + 32, &v, 4); memcpy(code + 36, "DXIL", 4);
    v = 0x60; memcpy(code + 44, &v, 4); CHECK(pso_probe_is_ps(code, sizeof code));
    v = 0x10060; memcpy(code + 44, &v, 4); CHECK(!pso_probe_is_ps(code, sizeof code) && !pso_probe_is_ps(code, 16));
    printf("driver speed: ok\n");

    /* The table: every row uses known states, likeliest first; both fallbacks exist. */
    const int ns = sizeof k_pred_states / sizeof *k_pred_states, nk = sizeof k_pred_kinds / sizeof *k_pred_kinds;
    for (int i = 0; i < nk; i++) {
        int last = 100;
        CHECK(k_pred_kinds[i].s[0].percent);
        for (int j = 0; j < PSO_PRED_KIND_STATES && k_pred_kinds[i].s[j].percent; j++) {
            CHECK(k_pred_kinds[i].s[j].state < ns && k_pred_kinds[i].s[j].percent <= last);
            CHECK(pso_pred_level(k_pred_kinds[i].s[j].percent) >= 0);
            last = k_pred_kinds[i].s[j].percent;
        }
    }
    for (int t = 0; t < 2; t++) {
        const RacePredKind* any = pso_pred_kind(0xFFFFFFFFu, t);
        CHECK(any && any->track == t && pso_pred_kind(0xDEADBEEFu, t) == any);
    }
    for (int i = 0; i < nk; i++) CHECK(pso_pred_kind(k_pred_kinds[i].kind, k_pred_kinds[i].track) == &k_pred_kinds[i]);
    CHECK(pso_pred_level(100) == 0 && pso_pred_level(50) == 0 && pso_pred_level(49) == 1 && pso_pred_level(10) == 2 && pso_pred_level(9) < 0);
    printf("table: %d states, %d kinds: ok\n", ns, nk);

    /* The likely ones first; after the start one thread, without the unlikely ones. */
    CHECK(pso_pred_next_level(0) == -1);
    s_pred_tail[2] = 1; CHECK(pso_pred_next_level(0) == 2 && pso_pred_next_level(5) == 2);
    s_pred_tail[0] = 1; CHECK(pso_pred_next_level(3) == 0);
    pso_pred_race_start();
    CHECK(pso_pred_next_level(0) == 0 && pso_pred_next_level(1) == -1);
    s_pred_head[0] = 1; CHECK(pso_pred_next_level(0) == -1);
    printf("order: ok\nPASS\n");
    return 0;
}
'''
(root / 'scratch').mkdir(exist_ok=True)
folder = Path(tempfile.mkdtemp(prefix='race-predict-', dir=root / 'scratch'))
(folder / 'cache').mkdir()
(folder / 'test.c').write_text(test, encoding='utf-8')
(folder / 'build.cmd').write_text('@echo off\n'
    'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
    'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
    f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O1 /MD /D_CRT_SECURE_NO_WARNINGS -Wno-unused-function -Wno-unused-variable /I"{video}" '
    f'/Fo"{folder}/" /Fe"{folder}/test.exe" "{folder}/test.c"\n')
subprocess.run(['cmd', '/c', str(folder / 'build.cmd')], check=True)
subprocess.run([str(folder / 'test.exe'), str(folder / 'cache')], check=True, timeout=30)
shutil.rmtree(folder)   # made by this test; holds no links
