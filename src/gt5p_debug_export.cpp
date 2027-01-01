/* Bounded recent logs and a shareable, manually requested diagnostic report.
 * No collection before the settings option is enabled. Standard output still
 * reaches its original console/file/pipe. No guest memory dump or shader data.
 */
#include "gt5p_debug_export.h"
#include "gt5p_clip.h"
#include "gt5p_settings.h"
#include "gt5p_glyphs.h"
#include "gt5p_build_info.h"
#include "pt5_zip.h"

extern "C" volatile int g_pad_device_family;   /* cellPad.c */
extern "C" void pad_host_report(char* out, size_t n);
extern "C" int cellfs_translate_path(const char* ps3_path, char* host_buf, size_t buf_size);
extern "C" int rsx_d3d12_vrr_status(void);          /* rsx_d3d12_backend.c */
extern "C" int rsx_d3d12_rt_status(char* buf, size_t n);   /* rsx_rt_dxr.h */
#include <shellapi.h>
#include <psapi.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" void gt5p_debug_toast(const char* msg);  /* gt5p_shaderbusy.cpp */

namespace {
namespace fs = std::filesystem;
constexpr size_t kLogBytes = 2 * 1024 * 1024;
std::atomic<bool> s_enabled{false};
std::mutex s_control, s_status_lock;
std::atomic<bool> s_started{false};
bool s_capture_ok;
int s_status = 1;
std::string s_message = "Ready";
fs::path s_folder;
std::atomic<ULONGLONG> s_since{0};
std::atomic<LONG> s_busy{0};
std::atomic<unsigned> s_serial{0};
std::mutex s_hitch_lock;
struct Hitch { unsigned frame; double age; ULONGLONG at; std::string state; };
std::vector<Hitch> s_hitches;
std::atomic<bool> s_hitch_busy{false};
std::atomic<unsigned> s_generation{0};
std::atomic<unsigned> s_hitch_frame{0};

struct Log {
    std::mutex lock;
    std::vector<char> ring;
    size_t end = 0, used = 0;
    unsigned long long bytes = 0;
    int read_fd = -1, forward_fd = -1;
    HANDLE thread = nullptr;
    void append(const char* p, size_t n) {
        std::lock_guard<std::mutex> guard(lock);
        if (!s_enabled.load()) return;
        bytes += n;
        for (size_t done = 0; done < n;) {
            size_t take = (std::min)(n - done, kLogBytes - end);
            memcpy(ring.data() + end, p + done, take);
            end = (end + take) % kLogBytes; done += take;
        }
        used = (std::min)(kLogBytes, used + n);
    }
    void clear() {
        std::lock_guard<std::mutex> guard(lock);
        end = used = 0; bytes = 0;
    }
    std::string snapshot() {
        std::lock_guard<std::mutex> guard(lock);
        std::string out = "Recent log; total captured bytes=" + std::to_string(bytes) +
            ", retained=" + std::to_string(used) + "\n";
        size_t start = (end + kLogBytes - used) % kLogBytes;
        size_t first = (std::min)(used, kLogBytes - start);
        if (used) { out.append(ring.data() + start, first); out.append(ring.data(), used - first); }
        return out;
    }
} s_logs[2];

DWORD WINAPI log_reader(void* ptr) {
    Log& log = *static_cast<Log*>(ptr);
    char b[16384];
    for (;;) {
        int n = _read(log.read_fd, b, sizeof b);
        if (n <= 0) break;
        log.append(b, (size_t)n);
        for (int at = 0; log.forward_fd >= 0 && at < n;) {
            int wrote = _write(log.forward_fd, b + at, n - at);
            if (wrote <= 0) { _close(log.forward_fd); log.forward_fd = -1; break; }
            at += wrote;
        }
    }
    return 0;
}

bool start_log(Log& log, FILE* stream) {
    int fds[2];
    if (_pipe(fds, 65536, _O_BINARY | _O_NOINHERIT)) return false;
    log.ring.resize(kLogBytes);
    log.read_fd = fds[0];
    log.forward_fd = _dup(_fileno(stream));
    /* Start the consumer before publishing the pipe to writers. */
    HANDLE h = CreateThread(nullptr, 0, log_reader, &log, 0, nullptr);
    if (!h) { _close(fds[0]); _close(fds[1]); if (log.forward_fd >= 0) _close(log.forward_fd); return false; }
    log.thread = h;
    fflush(stream);
    bool ok = _dup2(fds[1], _fileno(stream)) == 0;
    _close(fds[1]);
    return ok;
}

void status(int code, const std::string& text) {
    std::lock_guard<std::mutex> guard(s_status_lock);
    s_status = code; s_message = text;
}

/* Plain ZIP entries (src/pt5_zip.h). Sizes are bounded by the log rings and
 * the optional game-window image. */
using Entry = pt5_zip::Entry;
bool zip(FILE* f, const std::vector<Entry>& entries) { return pt5_zip::write(f, entries); }

std::string from_file(FILE* f) {
    fflush(f); rewind(f);
    std::string result; char b[8192]; size_t n;
    while ((n = fread(b, 1, sizeof b, f))) result.append(b, n);
    return result;
}

/* Kept in its own function: SEH has no C++ objects to unwind. One damaged
 * guest pointer should not prevent the rest of a report being saved. */
void guarded_snapshot(FILE* out) {
    __try { gt5p_debug_snapshot(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "\nSnapshot interrupted: exception 0x%08lX\n", GetExceptionCode()); }
}
void guarded_profiler(FILE* out) {
    __try { gt5p_pv_export(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "\nProfiler snapshot unavailable\n"); }
}

struct HitchRequest { unsigned frame, generation; double age; ULONGLONG at; };
DWORD WINAPI hitch_worker(void* ptr) {
    HitchRequest* request = static_cast<HitchRequest*>(ptr);
    try {
        FILE* f = tmpfile();
        if (f) {
            guarded_snapshot(f);
            guarded_profiler(f);
            std::string state = from_file(f); fclose(f);
            std::lock_guard<std::mutex> lock(s_hitch_lock);
            if (s_enabled.load() && request->generation == s_generation.load()) {
                if (s_hitches.size() == 8) s_hitches.erase(s_hitches.begin());
                s_hitches.push_back({request->frame, request->age, request->at, std::move(state)});
            }
        }
    } catch (...) { /* A diagnostic failure must not affect the game. */ }
    delete request; s_hitch_busy = false; return 0;
}

std::string hitch_history() {
    std::lock_guard<std::mutex> lock(s_hitch_lock);
    std::string result = "Automatic hitch snapshots: last 8 gaps over 250 ms, sampled while Debug export is On.\n"
        "These are live samples, not proof of a cause; GT5P_HITCH_CAPTURE=0 disables collection.\n";
    for (const auto& h : s_hitches) {
        result += "\n=== frame " + std::to_string(h.frame) + " age_ms=" + std::to_string(h.age) +
            " since_enable_ms=" + std::to_string(h.at) + " ===\n" + h.state;
    }
    if (s_hitches.empty()) result += "No hitch snapshot retained in this capture interval.\n";
    return result;
}

} // namespace

/* What the process heap (every malloc, and the drivers' own allocations) holds:
 * busy bytes by block size, the largest exact sizes, and committed bytes that
 * are free. A heap walk locks the heap, so this runs only for a report or when
 * GT5P_HEAP_LOG=<seconds> asks for it (GT5P_HEAP_REPORT=0 leaves it out of
 * reports). */
void gt5p_heap_summary(FILE* f)
{
    const char* e = getenv("GT5P_HEAP_REPORT");
    if (e && e[0] == '0') return;
    HANDLE h = GetProcessHeap();
    struct Bucket { unsigned long long n, bytes; } b[40] = {};
    static const int kTop = 4096;
    std::vector<unsigned> exact_size(kTop, 0);
    std::vector<unsigned long long> exact_n(kTop, 0);
    int exact_used = 0;
    unsigned long long busy = 0, free_b = 0, uncommitted = 0, big = 0, regions = 0, overhead = 0;
    LARGE_INTEGER t0, t1, fq; QueryPerformanceCounter(&t0); QueryPerformanceFrequency(&fq);
    if (!HeapLock(h)) return;
    PROCESS_HEAP_ENTRY he{};
    while (HeapWalk(h, &he)) {
        if (he.wFlags & PROCESS_HEAP_REGION) { regions += he.Region.dwCommittedSize; uncommitted += he.Region.dwUnCommittedSize; continue; }
        if (he.wFlags & PROCESS_HEAP_UNCOMMITTED_RANGE) continue;
        overhead += he.cbOverhead;
        if (!(he.wFlags & PROCESS_HEAP_ENTRY_BUSY)) { free_b += he.cbData; continue; }
        busy += he.cbData;
        if (he.cbData >= (1u << 20)) big += he.cbData;
        int k = 0; while (k < 39 && (1ull << (k + 1)) <= he.cbData) k++;
        b[k].n++; b[k].bytes += he.cbData;
        if (he.cbData >= 1024) {
            int x = 0; while (x < exact_used && exact_size[x] != he.cbData) x++;
            if (x < exact_used) exact_n[x]++;
            else if (exact_used < kTop) { exact_size[exact_used] = (unsigned)he.cbData; exact_n[exact_used++] = 1; }
        }
    }
    HeapUnlock(h);
    QueryPerformanceCounter(&t1);
    fprintf(f, "Process heap: busy %llu MB, free but committed %llu MB, block overhead %llu MB, "
        "segments committed %llu MB (+%llu MB reserved), blocks >= 1 MB %llu MB; walk %.0f ms\n",
        busy >> 20, free_b >> 20, overhead >> 20, regions >> 20, uncommitted >> 20, big >> 20,
        1e3 * (double)(t1.QuadPart - t0.QuadPart) / (double)fq.QuadPart);
    fprintf(f, "Process heap by block size:");
    for (int k = 0; k < 40; k++)
        if (b[k].bytes >= (1ull << 20))
            fprintf(f, " %llu-%lluB x%llu=%lluMB;", 1ull << k, (2ull << k) - 1, b[k].n, b[k].bytes >> 20);
    fprintf(f, "\nProcess heap, largest exact sizes:");
    for (int r = 0; r < 16; r++) {
        int best = -1; unsigned long long bb = 0;
        for (int x = 0; x < exact_used; x++)
            if ((unsigned long long)exact_size[x] * exact_n[x] > bb) { bb = (unsigned long long)exact_size[x] * exact_n[x]; best = x; }
        if (best < 0 || bb < (1ull << 20)) break;
        fprintf(f, " %u x%llu=%lluMB;", exact_size[best], exact_n[best], bb >> 20);
        exact_n[best] = 0;
    }
    fprintf(f, "\n\n");
}

extern "C" void gt5p_debug_toast(const char* msg);  /* gt5p_shaderbusy.cpp */

namespace {

/* The player's settings, all of them (GT5P_DEBUG_SETTINGS=0: only the list of names in report(), as before 0.8.13). */
bool all_settings() { const char* e = getenv("GT5P_DEBUG_SETTINGS"); return !(e && e[0] == '0'); }

/* Our own variables only: never the rest of the process environment, and not the player's name. */
bool our_switch(const std::string& name) {
    static const char* const prefix[] = {"RSX_", "GT5P_", "GT5_", "PS3_", "SPU_", "SPURS_", "PAD_", "AUDIO_", "HLE_", "GCM_", "FS_", "PT5_"};
    if (name.find("USER_NAME") != std::string::npos) return false;
    for (const char* p : prefix) if (!name.compare(0, strlen(p), p)) return true;
    return false;
}
std::vector<std::string> our_switches() {   /* "NAME=value", sorted, UTF-8 */
    std::vector<std::string> out;
    wchar_t* block = GetEnvironmentStringsW();
    if (!block) return out;
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, p, -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? n - 1 : 0, 0);
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, p, -1, s.data(), n, nullptr, nullptr);
        const size_t eq = s.find('=');
        if (eq == std::string::npos || !eq || !our_switch(s.substr(0, eq))) continue;
        if (s.size() > 600) s = s.substr(0, 600) + "...";
        out.push_back(s);
    }
    FreeEnvironmentStringsW(block);
    std::sort(out.begin(), out.end());
    return out;
}
/* Taken before main: what the launcher or the player set, which wins over the settings file. */
const std::vector<std::string> s_switches_at_start = our_switches();

/* gt5p_settings.toml as it is on disk, without the name the player gave themself in the game. */
std::string settings_file() {
    const std::string& name = gt5p_settings_path();
    std::ifstream f(fs::path(std::u8string(name.begin(), name.end())), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text.size() > 256 * 1024) text.resize(256 * 1024);
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const size_t key = text.find_first_not_of(" \t", at);
        if (key < end && !text.compare(key, 11, "player_name")) {
            const char* const left_out = "player_name = \"\" # left out of the report";
            text.replace(at, end - at, left_out);
            end = at + strlen(left_out);
        }
        at = end + 1;
    }
    return text;
}

std::string report(HWND game) {
    FILE* f = tmpfile();
    if (!f) throw std::runtime_error("Could not create report scratch file");
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t exe[32768] = L""; GetModuleFileNameW(nullptr, exe, 32768);
    WIN32_FILE_ATTRIBUTE_DATA attr{}; GetFileAttributesExW(exe, GetFileExInfoStandard, &attr);
    SYSTEM_INFO si; GetNativeSystemInfo(&si);
    MEMORYSTATUSEX mem{}; mem.dwLength = sizeof mem; GlobalMemoryStatusEx(&mem);
    fprintf(f, "GT5P debug report v2\nLocal time: %04u-%02u-%02u %02u:%02u:%02u\n"
        "Source: %s; target: %s; compiled: %s %s\nProcess id: %lu\n"
        "Log capture enabled for: %llu ms\nGame window handle: %p\n"
        "Executable bytes: %llu; last-write FILETIME: %08lX%08lX\n"
        "Logical CPUs: %lu; RAM: %llu MB total, %llu MB available\n"
        "Snapshots are sampled live; they are not an atomic save state.\n\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        GT5P_REPORT_REVISION, GT5P_REPORT_TARGET, __DATE__, __TIME__, GetCurrentProcessId(),
        GetTickCount64() - s_since.load(), game,
        ((unsigned long long)attr.nFileSizeHigh << 32) | attr.nFileSizeLow,
        attr.ftLastWriteTime.dwHighDateTime, attr.ftLastWriteTime.dwLowDateTime,
        si.dwNumberOfProcessors, mem.ullTotalPhys >> 20, mem.ullAvailPhys >> 20);
    /* Whether this process is short of memory: a working set well under the
     * private size, with little RAM available, means pages were trimmed and
     * any thread touching them waits on the disk. */
    PROCESS_MEMORY_COUNTERS_EX pmc{}; pmc.cb = sizeof pmc;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof pmc))
        /* Private includes the page-file backing the driver reserves for
         * every GPU allocation (measured 1:1 on NVIDIA, never resident), so
         * the working set is the RAM actually in use (Phase 104). */
        fprintf(f, "Process memory: working set %llu MB (RAM in use; peak %llu MB), private %llu MB "
            "(includes GPU allocations' backing), page faults %lu; system commit %llu of %llu MB\n\n",
            (unsigned long long)(pmc.WorkingSetSize >> 20), (unsigned long long)(pmc.PeakWorkingSetSize >> 20),
            (unsigned long long)(pmc.PrivateUsage >> 20), pmc.PageFaultCount,
            (mem.ullTotalPageFile - mem.ullAvailPageFile) >> 20, mem.ullTotalPageFile >> 20);
    gt5p_heap_summary(f);
    const auto& s = gt5p_settings();
    fprintf(f, "Loaded settings: resolution=%d ultrawide=%d msaa=%d ray_tracing=%d rt_quality=%d rt_light=%d vsync=%d vrr=%d shader_cache=%d async=%d "
        "sdl=%d keyboard=%d vblank=%d lane_cores=%d warmup=%d warmup_before_start=%d audio_channels=%d\nSettings file: %s\n",
        s.resolution, s.ultrawide, s.msaa, s.ray_tracing, s.rt_quality, s.rt_light, s.vsync, s.vrr, s.shader_cache, s.shader_precompile,
        s.sdl_controllers, s.keyboard, s.vblank_hz100, s.lane_cores, s.shader_warmup, s.shader_warmup_startup,
        s.audio_channels, gt5p_settings_path().c_str());
    fprintf(f, "Button prompts: setting %d, in effect %d (1 PlayStation, 2 Xbox, 3 Nintendo, 4 keyboard); "
        "port 0 device family %d\n", s.button_prompts, gt5p_glyphs_effective(), (int)g_pad_device_family);
    {
        char pads[640];
        pad_host_report(pads, sizeof pads);
        fprintf(f, "Controllers: %s\n", pads);
    }
    {
        static const char* const vrr[] = {"off", "unsupported", "refused at creation", "selected", "idle (generated frames shown)", "fell back to Vsync"};
        char rt[256];
        rsx_d3d12_rt_status(rt, sizeof rt);
        fprintf(f, "Ray tracing: %s\n", rt);
        const int v = rsx_d3d12_vrr_status();
        fprintf(f, "Allow-tearing path (RSX_VRR): %s; not evidence that the monitor runs variable refresh\n", vrr[v >= 0 && v < 6 ? v : 0]);
    }
    /* Names only: never dump the process environment, keys or game files. */
    static const char* names[] = {"GT5P_GAME_VERSION", "GT5P_DISC_CHECK", "PS3_FS_OVERLAY", "PT5_WINE", "PT5_UI_D2D_SW", "RSX_TEX_WRITE_WATCH",
        "GT5P_RESOLUTION", "RSX_MSAA", "RSX_AA", "RSX_FG", "RSX_FG_BACKEND", "RSX_FRAMES_IN_FLIGHT", "RSX_REFLECTION_SCALE", "GT5P_RT_SAVE", "GT5P_RT_SAVE_FACES", "SPU_COH_ACK_STRIPES", "GT5P_SPU_PM_CHAIN", "GT5P_SPU_MERGE", "GT5P_MIRROR_DETAIL", "GT5P_REFLECT_DETAIL", "RSX_SHADOW_SCALE", "RSX_DEPTH_COPY_OWN", "RSX_SCENE_COPY", "RSX_PART_TEX", "RSX_SCENE_PACE", "GT5P_UNLOCK_OWN_DT", "RSX_SCREEN_MARGIN", "RSX_SMOKE_SCALE", "RSX_RT", "RSX_RT_QUALITY", "RSX_RT_OWN_LIGHT", "RSX_RT_OWN_REACH", "RSX_RT_OWN_BOUNCE", "RSX_RT_OWN_LEAST", "RSX_RT_SCALE", "RSX_RT_WET_ROAD", "RSX_RT_MEMORY", "RSX_RT_AO_SKY", "RSX_DLAA", "RSX_DLSS_SCALE", "RSX_DLSS_PRESET", "RSX_SSAA", "RSX_PRESENT_SYNC", "RSX_DISPLAY_LOCK", "RSX_VRR", "RSX_UPSCALER", "RSX_SMAA_PRESET", "RSX_VRAM_BUDGET", "RSX_VRAM_BUDGET_PCT", "RSX_VRAM_REPORT",
        "RSX_SHADER_COMPILER", "RSX_SHADER_CACHE", "RSX_SHADER_ASYNC", "RSX_SHADER_WARMUP", "RSX_SHADER_WARMUP_BACKGROUND", "RSX_SHADER_WARMUP_STARTUP", "RSX_SHADER_WARMUP_THREADS", "RSX_PSO_GPU_STAMP", "RSX_PSO_GPU_STAMP_PRELOAD", "GT5P_PRELOAD_INDICATOR", "RSX_SHADER_INDICATOR_LEGACY", "RSX_PSO_RECIPES", "RSX_PSO_SCOPE_SWAP", "RSX_LOW_RAM_GB", "RSX_PSO_ASYNC", "RSX_RACE_PREWARM", "RSX_RACE_PREWARM_WAIT_MS", "RSX_SHADER_INTERP", "RSX_SHADER_INTERP_VP",
        "RSX_FP_REG_SIZE", "RSX_VFETCH_LOOP", "RSX_FP_SAMPLE_SHARE", "RSX_FP_GAMMA_LAZY", "RSX_FP_MASK_ENCODE", "RSX_TEX_LRU", "RSX_PSO_FAST_LOOKUP", "RSX_TEX_PLACED", "RSX_TEX_RING_MB", "RSX_TEX_HEAP_MB", "RSX_TEX_HEAP_MAX", "RSX_TEX_HEAP_PRE", "PAD_PRESS_FORCE_FULL", "PS3_PPU_JOIN_WAIT_HOST",
        "GT5P_REPORT_VIDEO", "GT5P_REPORT_REPLAY", "PAD_CONTROLS_POLISH", "PAD_MENU_CLICK", "PAD_STEAM", "PAD_SDL_STEAM_HIDAPI", "GT5P_SPEED_PAD", "GT5P_AI_DRIVER_PAD", "GT5P_RT_PAD", "GT5P_RA", "GT5P_RA_KEY", "GT5P_RA_PAD", "PAD_RS_DPAD", "GT5P_FREE_LOOK", "GT5P_NOTES_IN_PICTURE", "GT5P_PICTURE_KEY", "GT5P_PICTURE_PAD", "GT5P_RT_KEY", "PAD_TRIGGER_DEADZONE", "PAD_TRIGGER_CURVE", "PAD_ADAPTIVE_TRIGGERS", "PAD_ADAPTIVE_STRENGTH", "PAD_DS_HAPTICS", "PAD_MENU_HAPTICS", "PAD_DS_LIGHTS", "PAD_DS_CAR", "GT5P_CAR_DATA", "GT5P_TELEMETRY", "PAD_TRIGGER_RUMBLE", "PAD_SDL_RUMBLE", "PAD_CAPABILITY_INFO_FIX", "RSX_DXBC_BUNDLE", "RSX_DXBC_BUNDLE_IMPORT", "GT5P_PRIORITY_CLASS", "PS3_PPU_PRIO_LOW", "PS3_PPU_PRIO_LOW_MAX", "RSX_SHADER_WORKER_PRIO", "RSX_SHADER_WORKER_PRIO_RACE", "RSX_PSO_DEMAND_THREADS",
        "RSX_SHADER_LIBRARY", "RSX_SHADER_LIBRARY_LIMIT", "RSX_SHADER_LIBRARY_PROFILES", "RSX_SHADER_PROFILES",
        "RSX_SHADER_LIBRARY_PROFILE_LIMIT", "RSX_SHADER_LIBRARY_BROAD", "RSX_SHADER_ERRORS", "RSX_SHADER_JOB_SLOTS",
        "RSX_TEX_SLOTS", "RSX_DEPTH_KEEP", "RSX_TEX3D", "RSX_TEX_DIMDBG", "RSX_PSO_HITCH_MS", "RSX_DEPTH_CLEAR_REUSE", "RSX_CLEAR_TRACE", "RSX_TEX_EXPAND",
        "RSX_RT_LOCATION", "RSX_BC_MIP_LIMIT", "RSX_TEX_MIP_VIEWS", "RSX_UNNORM_HI", "RSX_MASK_STATE_RESET", "RSX_FP_SOURCE_RANGE",
        "RSX_VRAM_FRAME", "RSX_GPU_UPLOAD", "SPURS_SINGLE_ASYNC", "GT5P_SPIN_YIELD", "GT5P_SPIN_SLEEP_US", "GT5P_UNPACK", "GT5P_PACE_LOG", "PS3_SOUND_FIRST", "GT5P_SHOW_EARLY", "PAD_READ_LATE", "RSX_TEX_HEAP_AHEAD", "RSX_PICTURE_QUEUE", "RSX_PSO_WAIT_RACE_MS",
        "GT5P_VBLANK_THREAD", "RSX_VPVB_MB", "RSX_SHADER_PACK", "RSX_SHADER_PACK_MB", "RSX_PSO_RACE_EVICT",
        "RSX_DRAW_CAP", "GT5P_FRAME_LOG", "GCM_WALK_FAST", "GT5P_SAMPLE_DLL", "GCM_NOP_PARK", "GCM_NOPRUN_DBG", "GCM_WALK_STATS",
        "GT5P_PACER_PAD", "PS3_USLEEP_SKIP_LR", "PS3_USLEEP_LONG", "GT5P_SAMPLE_WID", "VM_INLINE", "RSX_DRAWPROF", "RSX_REPLAYPROF", "RSX_FRAME_COPY_EARLY", "RSX_REPLAY_SPLIT", "SPU_WRCH_INLINE", "RSX_HOT_METHODS", "RSX_IMM_MASK", "RSX_FPK_FAST",
        "RSX_TEX_UPLOAD_KEEP", "RSX_PSO_RESIDENT_MAX", "RSX_PSO_RETAIN_DEMAND", "RSX_PSO_RECIPE_KEEP_DAYS", "RSX_PSO_RECIPE_PLAY_DAYS", "RSX_PSO_PRUNE_BUDGET_MS", "RSX_MODES_SHARE", "RSX_PSO_PROBE", "GT5P_DISC_PAIRS", "GT5P_DISC_SETUPS", "RSX_SHADER_WARMUP_SCAN",
        "GT5P_VBLANK_HZ", "GT5P_FLIP_INTERVAL", "GT5P_LOW_END", "GT5P_CPU_MASK", "GT5P_FEW_CPUS", "GT5P_SIM_PRIO_BOOST", "GT5P_DEBUG_SHOT_FULL", "PS3_VIDEOOUT_DEVINFO_FIX", "RSX_DLSS_SPLIT_GUARD", "RSX_ZPASS_QUERY", "RSX_ZPASS_QUERY_DBG", "SPU_IB_DIRECT", "PS3_LWC_PROF", "GT5P_SPIN_PROF", "GT5P_GEOTRACE", "GT5P_PPROF", "PS3_CORES_PROCESS_MASK", "GT5P_PRESENT_SLEEP", "GT5P_STALL_DUMP", "GT5P_PROFVIEW",
        "GT5P_DEBUG_EXPORT", "SPURS_LANE_PIN", "SPURS_LANE_PRUNE", "SPURS_READY_GATE",
        "GT5P_COCKPIT_FOV_MODE", "GT5P_COCKPIT_FOV_DEG", "GT5P_COCKPIT_FOV_ADD", "GT5P_COCKPIT_FOV_HOOK", "GT5P_FREE_LOOK",
        "GT5P_HITCH_CAPTURE", "GT5P_MAINSTACK", "GT5P_SAMPLE", "RSX_PRESENT_THREAD", "RSX_WINDOW_THREAD",
        "SPURS_READY_COH", "SPURS_JL_SPU3", "SPURS_PM_ARG64", "PS3_PPU_CORES", "PS3_PPU_PRIO_SCHED", "PS3_PPU_PRIO_LOW", "PS3_PPU_PRIO_REST",
        "PS3_VERBOSE", "PS3_COND_DEFER_GCM", "PS3_COND_TRACE_ID", "PS3_SC_CONTEXT",
        "GT5P_STALL_MS", "GT5P_STALL_STACKS", "SPU_LOCKLINE_SLEEP_US", "SPU_LOCKLINE_WARN_MS",
        "D3D12_DBG", "D3D12_IQ", "PAD_NO_SDL", "PAD_NO_KEYBOARD", "GT5P_MOUSE_POINTER", "GT5P_MOUSE_HW_CURSOR", "GT5P_MOUSE_HOVER_SELECT", "GT5P_MOUSE_SLIDERS", "GT5P_MOUSE_PAGE_SCROLL", "GT5P_MOUSE_PHOTO", "GT5P_MOUSE_PHOTO_SPEED", "RSX_SCISSORED_CLEAR",
        "PAD_HOTPLUG", "PAD_HOLD_MERGE", "SPU_FTZ", "SPU_CHAIN_BACK", "SPU_IRQSTAT", "SPU_EXP_AB", "GT5P_SPU_NATIVE", "GT5P_SPU_NATIVE_STATS", "SPU_IBHIST", "RSX_FP_SATLOG", "RSX_FP_SAT_OPS", "RSX_FP_SAT_PROG", "RSX_FP_SAT_VIS", "RSX_PSO_KEY_RS", "RSX_OVERLAY", "GT5P_SETTINGS_UI_LEGACY", "GT5P_SETTINGS_UI_ALPHA", "GT5P_OPTIONS_HINT", "GT5P_ESC_CONFIRM", "GT5P_QUIT_UI", "GT5P_SETTINGS_PAUSE", "GT5P_SETTINGS_PAUSE_LIVE", "GT5P_LISTBOX_VTABLE", "GT5P_SETTINGS_TOGGLE_AT", "GT5P_MEMSNAP", "GT5P_WATCH", "GT5P_POKE", "GT5P_ULTRAWIDE", "GT5P_ULTRAWIDE_UI", "GT5P_ULTRAWIDE_CAM", "RSX_ULTRAWIDE_PILLAR", "RSX_ULTRAWIDE_ASPECT", "RSX_WINDOW_MODE", "RSX_OUTPUT_SIZE", "RSX_OUTPUT_PASS", "RSX_OUTPUT_FILTER", "RSX_RENDER_HEIGHT", "GT5P_RENDER_NATIVE", "RSX_RACE_FULLWIDTH", "GT5P_UI_MASK_FIX", "RSX_WPOS_NOISE_HOST", "RSX_HIGH_PRECISION", "RSX_GAME_DITHER", "RSX_FINAL_DITHER", "RSX_STENCIL_MASK_ANY", "RSX_STENCIL_ZETA", "RSX_ANISO", "RSX_ULTRAWIDE_EDGES", "RSX_ULTRAWIDE_EDGEDBG", "RSX_ULTRAWIDE", "GT5P_POKE_BOOT", "RSX_CAP_VPFULL", "RSX_RT_OWN_DEPTH", "RSX_BLIT_READBACK", "RSX_BLIT_READBACK_DBG", "RSX_BLIT_READBACK_NOWRITE", "RSX_RT_WB_SIDE", "RSX_SKIPDBG_FP", "RSX_CUBE_RT_ONCE", "GT5P_GLYPHS", "PAD_KEYMAP", "GT5P_GLYPHS_DBG", "GT5P_GLYPHS_CYCLE", "RSX_TEX_REPLACE", "RSX_TEX_REPL_DUMP", "AUDIO_HOTPLUG", "AUDIO_HOTPLUG_POLL", "GT5P_AUDIO_NATIVE", "GT5P_SPU_FMA", "SPU_DRAIN_RET_FAST", "PS3_USLEEP_GCM_WAKE", "SPURS_LANE_STAGGER_MS", "SPURS_LANE_STAGGER_US", "SPURS_LANE_RETRY_MAX", "SPURS_LANE_KICK_WAKE", "SPURS_LANE_PIN_SCOPE", "SPURS_LANE_PIN_MENU", "SPURS_LANE_PIN_RACE", "SPURS_LANE_PIN_AB", "SPURS_LANE_PIN_AB_A", "SPURS_LANE_PIN_AB_B", "GT5P_SPU_REGION", "GT5P_SPU_CAPTURE", "GT5P_SPU_CAPTURE_AFTER_MS", "GT5P_SPU_CAPTURE_GAP_MS", "GT5P_SPU_CAPTURE_N","AUDIO_RATE", "AUDIO_PEAK", "AUDIO_NONFINITE_SCRUB", "PS3_NO_AUDIO", "AUDIO_GAPDBG", "AUDIO_LEADDBG",
        "SPURS_JC_STATS", "SPURS_JC_SAMPLE", "SPURS_JC_NORMAL_PRIO", "SPURS_JG_GAPDBG", "SCREEN_AS_TEX"};
    const bool all = all_settings();
    for (const char* name : names)
        if (const char* value = getenv(name); value && !(all && our_switch(name))) fprintf(f, "%s=%s\n", name, value);
    if (all) {
        const std::vector<std::string> now = our_switches();
        fprintf(f, "\nSWITCHES SET BEFORE THE GAME STARTED (launcher or player; they win over gt5p_settings.toml)\n");
        for (const auto& s : s_switches_at_start) fprintf(f, "%s\n", s.c_str());
        fprintf(f, "\nSWITCHES SINCE THEN (from gt5p_settings.toml, the F1 page and the port's defaults)\n");
        for (const auto& s : now)
            if (!std::binary_search(s_switches_at_start.begin(), s_switches_at_start.end(), s)) fprintf(f, "%s\n", s.c_str());
    }
    fprintf(f, "Video: %s\n", gt5p_clip_state().c_str());
    fprintf(f, "\nCURRENT STATE\n"); guarded_snapshot(f);
    fprintf(f, "\nFRAME AND CPU HISTORY\n"); guarded_profiler(f);
    std::string result = from_file(f); fclose(f); return result;
}

/* PrintWindow is allowed to hang on a blocked game window. Give it a separate
 * thread, a two-second budget, and at most one outstanding capture. */
struct Shot { HWND game; std::atomic<int> refs{2}; std::string bmp; };
std::atomic<bool> s_shot_busy{false};
void release(Shot* shot) { if (--shot->refs == 0) delete shot; }
DWORD WINAPI take_shot(void* p) {
    Shot* shot = static_cast<Shot*>(p);
    RECT r{}; GetClientRect(shot->game, &r);
    int w = r.right, h = r.bottom;
    if (w > 0 && h > 0 && w <= 8192 && h <= 8192 && (uint64_t)w * h <= 16 * 1024 * 1024) {
        HDC dc = GetDC(shot->game), mem = CreateCompatibleDC(dc);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (bm && mem) {
            HGDIOBJ old = SelectObject(mem, bm);
            if (PrintWindow(shot->game, mem, 3)) {
                /* Keep debug ZIPs well under GitHub's 25 MB upload limit (#110):
                 * an uncompressed 4K 32-bit BMP is 33.2 MB on its own. Downscale
                 * proportionally to fit 1280x720 (~3.5 MB max); GT5P_DEBUG_SHOT_FULL=1
                 * keeps full window size. */
                const char* full_e = getenv("GT5P_DEBUG_SHOT_FULL");
                const bool full = full_e && full_e[0] == '1';
                int out_w = w, out_h = h;
                if (!full && (w > 1280 || h > 720)) {
                    double s = 1280.0 / w;
                    if (720.0 / h < s) s = 720.0 / h;
                    out_w = (int)(w * s + 0.5);
                    out_h = (int)(h * s + 0.5);
                    if (out_w < 1) out_w = 1;
                    if (out_h < 1) out_h = 1;
                }
                if (out_w != w || out_h != h) {
                    HDC smem = CreateCompatibleDC(dc);
                    BITMAPINFO sbi{}; sbi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    sbi.bmiHeader.biWidth = out_w; sbi.bmiHeader.biHeight = -out_h;
                    sbi.bmiHeader.biPlanes = 1; sbi.bmiHeader.biBitCount = 32; sbi.bmiHeader.biCompression = BI_RGB;
                    void* spixels = nullptr;
                    HBITMAP sbm = CreateDIBSection(dc, &sbi, DIB_RGB_COLORS, &spixels, nullptr, 0);
                    if (sbm && smem) {
                        HGDIOBJ sold = SelectObject(smem, sbm);
                        SetStretchBltMode(smem, HALFTONE);
                        SetBrushOrgEx(smem, 0, 0, nullptr);
                        StretchBlt(smem, 0, 0, out_w, out_h, mem, 0, 0, w, h, SRCCOPY);
                        BITMAPFILEHEADER fh{}; fh.bfType = 0x4D42;
                        fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER); fh.bfSize = fh.bfOffBits + (DWORD)out_w * out_h * 4;
                        shot->bmp.append((const char*)&fh, sizeof fh);
                        shot->bmp.append((const char*)&sbi.bmiHeader, sizeof(BITMAPINFOHEADER));
                        shot->bmp.append((const char*)spixels, (size_t)out_w * out_h * 4);
                        SelectObject(smem, sold);
                    }
                    if (sbm) DeleteObject(sbm); if (smem) DeleteDC(smem);
                } else {
                    BITMAPFILEHEADER fh{}; fh.bfType = 0x4D42;
                    fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER); fh.bfSize = fh.bfOffBits + (DWORD)w * h * 4;
                    shot->bmp.append((const char*)&fh, sizeof fh);
                    shot->bmp.append((const char*)&bi.bmiHeader, sizeof(BITMAPINFOHEADER));
                    shot->bmp.append((const char*)pixels, (size_t)w * h * 4);
                }
            }
            SelectObject(mem, old);
        }
        if (bm) DeleteObject(bm); if (mem) DeleteDC(mem); if (dc) ReleaseDC(shot->game, dc);
    }
    s_shot_busy = false; release(shot); return 0;
}
std::string screenshot(HWND game) {
    if (!game || s_shot_busy.exchange(true)) return {};
    Shot* shot = new Shot; shot->game = game;
    HANDLE h = CreateThread(nullptr, 0, take_shot, shot, 0, nullptr);
    if (!h) { s_shot_busy = false; release(shot); release(shot); return {}; }
    std::string result;
    if (WaitForSingleObject(h, 2000) == WAIT_OBJECT_0) result = shot->bmp;
    CloseHandle(h); release(shot); return result;
}

/* Scrub local user paths, username, and computer name from debug archives
 * before saving (matches launcher/crash_report.h; GT5P_DEBUG_SCRUB=0 disables). */
void replace_ci(std::string& s, const std::string& from, const char* to) {
    if (from.size() < 2) return;
    const size_t n = from.size();
    std::string lo_from(from);
    for (char& c : lo_from) if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
    size_t pos = 0;
    while (pos + n <= s.size()) {
        bool match = true;
        for (size_t i = 0; i < n; i++) {
            char c = s[pos + i];
            if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
            if (c != lo_from[i]) { match = false; break; }
        }
        if (match) { s.replace(pos, n, to); pos += strlen(to); }
        else pos++;
    }
}
std::string scrub_pii(std::string text) {
    const char* off = getenv("GT5P_DEBUG_SCRUB");
    if (off && off[0] == '0') return text;
    if (const char* up = getenv("USERPROFILE"); up && *up) {
        std::string p(up);
        replace_ci(text, p, "%USERPROFILE%");
        for (char& c : p) if (c == '\\') c = '/';
        replace_ci(text, p, "%USERPROFILE%");
    }
    if (const char* u = getenv("USERNAME"); u && strlen(u) >= 3) {
        replace_ci(text, std::string("\\Users\\") + u + "\\", "\\Users\\<user>\\");
        replace_ci(text, std::string("/Users/") + u + "/", "/Users/<user>/");
    }
    if (const char* pc = getenv("COMPUTERNAME"); pc && strlen(pc) >= 3) {
        replace_ci(text, std::string("\\\\") + pc + "\\", "\\\\<pc>\\");
    }
    return text;
}

/* The game writes the race being driven into replay2.dat as it goes, and Replay Theater plays an unfinished one, also with
 * another player's save: put it over a replay that save lists. Only one written since this start. GT5P_REPORT_REPLAY=0: not. */
std::string race_replay() {
    const char* e = getenv("GT5P_REPORT_REPLAY");
    char path[1024];
    if ((e && *e == '0') || cellfs_translate_path("/dev_hdd0/game/BCUS98114/USRDIR/replay/replay2.dat", path, sizeof path) != 0) return {};
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    FILETIME w{}, born{}, x{}, y{}, z{}; LARGE_INTEGER n{};
    std::string d;
    if (GetFileTime(f, nullptr, nullptr, &w) && GetProcessTimes(GetCurrentProcess(), &born, &x, &y, &z) && CompareFileTime(&w, &born) > 0 &&
        GetFileSizeEx(f, &n) && n.QuadPart > 0 && n.QuadPart <= 24 * 1000 * 1000) {
        d.resize((size_t)n.QuadPart); DWORD got = 0;
        if (!ReadFile(f, &d[0], (DWORD)d.size(), &got, nullptr)) got = 0;
        d.resize(got);
    }
    CloseHandle(f); return d;
}
/* GitHub takes 25 MB. The window's picture goes first (the video shows more), then the replay. */
void fit(std::vector<Entry>& entries) {
    for (const char* drop : { "game-window.bmp", "race-replay.dat", "last-seconds.mp4" }) {
        size_t n = 0; for (const auto& e : entries) n += e.data.size() + 200;
        if (n <= 24u * 1000 * 1000) return;
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.name == drop; }), entries.end());
    }
}

DWORD WINAPI export_worker(void* ptr) {
    try {
        if (!s_enabled.load()) { s_busy = 0; return 0; }
        HWND game = static_cast<HWND>(ptr);
        std::vector<Entry> entries;
        std::string video = gt5p_clip_mp4(), replay = race_replay();      /* before anything that takes time */
        entries.push_back({"report.txt", scrub_pii(report(game))});
        entries.push_back({"hitches.txt", scrub_pii(hitch_history())});
        if (all_settings()) entries.push_back({"gt5p_settings.toml", scrub_pii(settings_file())});
        std::string bmp = screenshot(game);
        if (!bmp.empty()) entries.push_back({"game-window.bmp", std::move(bmp)});
        entries.push_back({"stdout.log", scrub_pii(s_logs[0].snapshot())});
        entries.push_back({"stderr.log", scrub_pii(s_logs[1].snapshot())});
        entries.push_back({"README.txt", "Attach this ZIP and describe the track, screen, actions and wait time.\r\n"
            "Logs contain only recent output since Debug export was enabled (up to 2 MiB per stream).\r\n"
            "hitches.txt retains up to eight live state samples taken during gaps over 250 ms while enabled.\r\n"
            "gt5p_settings.toml holds your settings, without the player name; report.txt also lists the port's switches.\r\n"
            "No game files, shader code, full memory dump or save data are included.\r\n"
            "The optional image is only the game client window; it may be unavailable or blank on a hung renderer.\r\n"
            "last-seconds.mp4 is the game's picture before you pressed F8, without sound (about 10 seconds; GT5P_REPORT_VIDEO=0 leaves it out).\r\n"
            "race-replay.dat is the game's own replay of the race so far, with your driver name (GT5P_REPORT_REPLAY=0 leaves it out).\r\n"
            "What would make the ZIP too large for GitHub is left out.\r\n"
            "The snapshot does not pause the game; fields may change while being sampled.\r\n"});
        if (!video.empty()) entries.push_back({"last-seconds.mp4", std::move(video)});
        if (!replay.empty()) entries.push_back({"race-replay.dat", std::move(replay)});
        fit(entries);
        /* Serialize the final write with Off: once the setting is off, a
         * pending request cannot publish a new archive. */
        std::lock_guard<std::mutex> control(s_control);
        if (!s_enabled.load()) { status(1, "Cancelled: Debug export was switched off"); s_busy = 0; return 0; }
        std::error_code ec; fs::create_directories(s_folder, ec);
        if (ec) throw std::runtime_error("Cannot create reports folder: " + ec.message());
        SYSTEMTIME t; GetLocalTime(&t); char name[100];
        snprintf(name, sizeof name, "gt5p-debug-%04u%02u%02u-%02u%02u%02u-%03u-%lu-%u.zip",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
            GetCurrentProcessId(), ++s_serial);
        fs::path path = s_folder / name, partial = path; partial += L".partial";
        FILE* f = _wfopen(partial.c_str(), L"wb");
        if (!f) throw std::runtime_error("Cannot write reports folder");
        bool ok = zip(f, entries); if (fclose(f)) ok = false;
        if (!ok) { fs::remove(partial, ec); throw std::runtime_error("Could not finish ZIP (disk full or write error)"); }
        fs::rename(partial, path, ec);
        if (ec) { fs::remove(partial); throw std::runtime_error("Cannot finish report: " + ec.message()); }
        status(3, std::string("Saved: ") + name);
        gt5p_debug_toast("Debug report saved");
        fprintf(stderr, "[debug-export] saved logs/debug/%s\n", name);
    } catch (const std::exception& e) { status(-1, e.what()); gt5p_debug_toast("Debug export failed"); }
    catch (...) { status(-1, "Could not save debug report"); gt5p_debug_toast("Debug export failed"); }
    s_busy = 0; return 0;
}
} // namespace

void gt5p_debug_init()
{
    gt5p_debug_enable(gt5p_settings_file().debug_export ? 1 : 0);
    if (getenv("GT5P_CLIP_LUMA")) gt5p_clip_enable(true);      /* tests */
}
void gt5p_debug_enable(int on) {
    std::lock_guard<std::mutex> control(s_control);
    const char* kill = getenv("GT5P_DEBUG_EXPORT");
    bool enabled = on && gt5p_settings_enabled() && gt5p_settings_file().debug_export && !(kill && *kill == '0');
    if (!enabled) {
        s_enabled = false;
        gt5p_clip_enable(false);
        ++s_generation;
        for (auto& log : s_logs) log.clear();
        { std::lock_guard<std::mutex> lock(s_hitch_lock); s_hitches.clear(); }
        return;
    }
    if (s_enabled.load()) return;
    s_hitch_frame = 0;
    if (!s_started.load()) {
        s_folder = fs::absolute("logs/debug");
        /* Logs only go to the player's reports folder. No env value can opt in. */
        s_started = true;
        bool out = start_log(s_logs[0], stdout), err = start_log(s_logs[1], stderr);
        s_capture_ok = out && err;
        atexit(gt5p_debug_shutdown);
    }
    if (!s_capture_ok) { status(-1, "Could not start recent-log capture"); return; }
    s_since = GetTickCount64(); s_enabled = true;
    gt5p_clip_enable(true);
    status(1, "Ready - recent logs are being kept");
}
bool gt5p_debug_enabled() { return s_enabled.load(); }
bool gt5p_debug_logs_active() { return s_enabled.load(); }
void gt5p_debug_watchdog(unsigned frames, double age) {
    const unsigned generation = s_generation.load();
    const char* e = getenv("GT5P_HITCH_CAPTURE");
    if (!s_enabled.load() || (e && *e == '0') || frames < 200 || age < 250.0) return;
    /* Called on one owner thread; do not take any game/renderer locks. */
    if (s_hitch_frame == frames || s_hitch_busy.exchange(true)) return;
    s_hitch_frame = frames;
    auto* r = new (std::nothrow) HitchRequest{frames, generation, age, GetTickCount64() - s_since.load()};
    if (!r) { s_hitch_busy = false; return; }
    HANDLE h = CreateThread(nullptr, 0, hitch_worker, r, 0, nullptr);
    if (h) CloseHandle(h); else { delete r; s_hitch_busy = false; }
}
void gt5p_debug_shutdown() {
    std::lock_guard<std::mutex> control(s_control);
    if (!s_started.load()) return;
    s_enabled = false;
    fflush(stdout); fflush(stderr);
    for (int i = 0; i < 2; i++) {
        Log& log = s_logs[i];
        if (log.forward_fd >= 0) _dup2(log.forward_fd, i + 1);
        /* Closing the pipe's final writer lets the reader forward its tail.
         * A blocked original output must not hold up closing the game. */
        if (log.thread) { WaitForSingleObject(log.thread, 500); CloseHandle(log.thread); log.thread = nullptr; }
    }
    s_started = false;
}
void gt5p_debug_request(HWND game) {
    if (!s_enabled.load()) {   /* F8 did nothing at all here (#127) */
        gt5p_debug_toast("Turn on F1 > System > Record for a report first");
        return;
    }
    if (s_busy.exchange(1)) return;
    status(2, "Saving debug report...");
    HANDLE h = CreateThread(nullptr, 0, export_worker, game, 0, nullptr);
    if (h) CloseHandle(h); else { status(-1, "Could not start export worker"); s_busy = 0; }
}
int gt5p_debug_status(char* text, size_t size) {
    if (!s_enabled.load()) {
        const char* kill = getenv("GT5P_DEBUG_EXPORT");
        snprintf(text, size, "%s", kill && *kill == '0' ? "Debug export disabled by GT5P_DEBUG_EXPORT=0" :
            "Enable Debug export in F1 settings");
        return 0;
    }
    std::lock_guard<std::mutex> guard(s_status_lock);
    snprintf(text, size, "%s", s_message.c_str()); return s_status;
}
void gt5p_debug_open_folder() {
    if (!s_enabled.load()) return;
    std::error_code ec; fs::create_directories(s_folder, ec);
    if (ec || (INT_PTR)ShellExecuteW(nullptr, L"open", s_folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        status(-1, "Could not open logs/debug");
}
