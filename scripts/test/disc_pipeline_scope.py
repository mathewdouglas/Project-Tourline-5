"""Run the production preload selector with a recording backend and no game files."""
from pathlib import Path
import subprocess
import tempfile


def main():
    src = Path(__file__).resolve().parents[2] / "src"
    code = (src / "gt5p_disc_shaders.cpp").read_text()
    selector = code[code.index("struct DiscPipeline {"):code.index("/* Present thread, before")]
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
std::set<uint64_t> seen;
extern "C" int rsx_d3d12_backend_disc_pipeline(uint64_t h, uint64_t, uint64_t, const uint32_t*) {
    std::lock_guard<std::mutex> guard(lock);
    assert(seen.insert(h).second);
    return 1;
}
"""
    test = r"""
int main() {
    std::set<uint64_t> all, race;
    for (const auto& p : kPipelines) {
        assert(p.scope >= 1 && p.scope <= 3);
        assert(p.state < sizeof kPipelineStates / sizeof *kPipelineStates);
        all.insert(p.hash);
        if (p.scope == 2 || p.scope == 3) race.insert(p.hash);
    }
    assert(!race.empty() && race.size() < all.size());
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
    GT5P_TARGET_KEY = "BCUS98114-v104";
    gt5p_disc_pipelines_run();
    assert(seen.empty());
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        cpp = Path(tmp) / "scope.cpp"
        exe = Path(tmp) / "scope.exe"
        cpp.write_text(harness + selector + test)
        subprocess.run(["clang++", "-std=c++17", "-I", str(src), str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
