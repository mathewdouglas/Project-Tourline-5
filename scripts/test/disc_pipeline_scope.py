"""Run the production preload selector and its one-time race profile with a recording backend
and no game files."""
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    src = Path(__file__).resolve().parents[2] / "src"
    code = (src / "gt5p_disc_shaders.cpp").read_text()
    selector = code[code.index("struct DiscPipeline {"):code.index("/* Present thread, before")]
    tags = code[code.index("static std::string disc_tag"):code.index("struct Marker {")]
    harness = r"""
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
const char* GT5P_TARGET_KEY = "BCUS98114-v211";
const char* mode = nullptr;
#define getenv(name) mode
int g_disc_stage, g_disc_total, g_disc_stop;
std::atomic<int> g_disc_done{0};
void InterlockedIncrement(std::atomic<int>* n) { ++*n; }
unsigned long long GetTickCount64() { return 0; }
bool stop_requested() { return false; }
int rsx_d3d12_backend_disc_begin(int) { return 1; }
std::mutex lock;
std::set<uint64_t> seen, registered;
int register_calls, register_ok = 1, marker_writes;
struct Marker { unsigned profile = 0; long next = 0, total = 0; bool done = false, race = false; };
void write_marker(const Marker&) { ++marker_writes; }
extern "C" int rsx_d3d12_backend_disc_register(const uint64_t* h, unsigned n) {
    ++register_calls;
    for (unsigned i = 0; i < n; ++i) assert(registered.insert(h[i]).second);
    return register_ok;
}
unsigned config = 4, adapted, motion;
bool miss = false;
extern "C" unsigned rsx_d3d12_backend_disc_settings() { return config; }
extern "C" int rsx_d3d12_backend_disc_pipeline(uint64_t h, uint64_t vs, uint64_t ps, const uint32_t* state,
                                              uint64_t vd, uint64_t fd, unsigned samples, int mv, uint64_t* actual) {
    std::lock_guard<std::mutex> guard(lock);
    if (miss) return 0;
    assert(vs && ps);
    assert(samples == (state[119] == 4 ? (config & 15) : 1));
    assert(bool(mv) == (state[119] == 4 && (config & 32)));
    assert(bool(vd && fd) == bool((config & 16) || mv || ((config & 64) && state[110] == 11) || samples != state[119]));
    if (vd) ++adapted;
    if (mv) ++motion;
    *actual = vd ? h ^ 1 : h;
    assert(seen.insert(*actual).second);
    return 1;
}
"""
    test = r"""
template <class P, class S>
void sets(const P& pipes, const S& states, std::set<uint64_t>& all, std::set<uint64_t>& race) {
    for (const auto& p : pipes) {
        assert(p.scope >= 1 && p.scope <= 3);
        assert(p.state < sizeof states / sizeof *states);
        all.insert(p.hash);
        if (p.scope == 2 || p.scope == 3) race.insert(p.hash);
    }
    assert(!race.empty() && race.size() < all.size());
}
int main() {
    std::set<uint64_t> all, race, all104, race104;
    sets(profile_v211::kPipelines, profile_v211::kPipelineStates, all, race);
    sets(profile_v104::kPipelines, profile_v104::kPipelineStates, all104, race104);
    gt5p_disc_pipelines_run();
    for (const auto opt : {"0", "3", "20", ""}) {
        mode = opt;
        gt5p_disc_pipelines_run();
    }
    assert(seen.empty());
    mode = "1";
    gt5p_disc_pipelines_run();
    assert(seen == all && g_disc_total == all.size() && g_disc_done == g_disc_total);
    seen.clear();
    mode = "2";
    gt5p_disc_pipelines_run();
    assert(seen == race && g_disc_total == race.size() && g_disc_done == g_disc_total);
    seen.clear();
    // Diagnostic modes never persist.
    assert(registered.empty() && !marker_writes);

    // One-time profile: only after a finished shader pass, only once.
    mode = nullptr;
    Marker mk;
    finish_race_profile(mk);
    assert(seen.empty() && !mk.race);
    mk.done = true;
    finish_race_profile(mk);
    assert(mk.race && seen == race && registered == race && marker_writes == 1);
    seen.clear();
    finish_race_profile(mk);
    assert(seen.empty() && marker_writes == 1);

    // A failed registration leaves the marker for a retry next start.
    Marker retry; retry.done = true;
    registered.clear(); register_ok = 0;
    finish_race_profile(retry);
    assert(!retry.race && marker_writes == 1);
    seen.clear(); register_ok = 1;

    // An explicit diagnostic mode skips the automatic step.
    mode = "2";
    Marker forced; forced.done = true;
    finish_race_profile(forced);
    assert(!forced.race && seen.empty());

    // 01.04 uses its own profile.
    GT5P_TARGET_KEY = "BCUS98114-v104";
    mode = "2";
    gt5p_disc_pipelines_run();
    assert(seen == race104 && g_disc_total == race104.size());
    seen.clear(); registered.clear();
    mode = nullptr;
    Marker m104; m104.done = true;
    finish_race_profile(m104);
    assert(m104.race && seen == race104 && registered == race104);
    seen.clear();

    auto tag = disc_tag(0x1234);
    assert(compatible_tag(tag, tag));
    assert(compatible_tag("0.6.3-0000000000001234", tag));
    assert(compatible_tag("0.6.4-0000000000001234", tag));
    assert(!compatible_tag("0.6.4-0000000000001235", tag));
    assert(!compatible_tag("0.6.2-0000000000001234", tag));
    assert(!compatible_tag(tag, "shader2-0000000000001234"));
    for (auto key : {"BCUS98114-v104", "BCUS98114-v211"}) {
        GT5P_TARGET_KEY = key;
        Marker m; m.done = true;
        for (unsigned opts : {1u, 2u, 8u, 20u, 36u, 49u, 52u, 68u}) {
            config = opts; seen.clear(); registered.clear(); adapted = motion = 0;
            finish_race_profile(m);
            assert(m.race && adapted > 900 && registered == seen);
            assert(!(opts & 32) || motion > 900);
            seen.clear();
            finish_race_profile(m);
            assert(seen.empty());
        }
        miss = true; config = 4;
        finish_race_profile(m);
        assert(!m.race);
        miss = false;
    }

    // Any other executable has none.
    GT5P_TARGET_KEY = "BCUS98114-v217";
    mode = "1";
    gt5p_disc_pipelines_run();
    mode = nullptr;
    finish_race_profile(forced);
    assert(seen.empty() && !forced.race);
    puts("disc_pipeline_scope: ok");
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        cpp = Path(tmp) / "scope.cpp"
        exe = Path(tmp) / "scope.exe"
        cpp.write_text(harness + tags + selector + test)
        cxx = shutil.which("clang++") or r"C:\Program Files\LLVM\bin\clang++.exe"
        subprocess.run([cxx, "-std=c++17", "-I", str(src), str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
