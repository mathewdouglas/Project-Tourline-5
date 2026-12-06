/*
 * Offline deterministic RSX renderer microbenchmark (Step 1 harness).
 *
 * Replays a capture produced by RSX_REPLAY_CAPTURE through the real production
 * rsx_commands.c + cellGcmSys.c + rsx_d3d12_backend.c without PPU/SPU emulation.
 * Reports renderer critical-path ms/frame (walker wall/CPU, GPU timestamp ms),
 * draw/index totals, and a 64-bit determinism digest across all frames.
 */
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "libs/video/rsx_commands.h"
#include "libs/video/rsx_d3d12_backend.h"
#include "libs/video/rsx_replay_cap.h"

extern "C" {
/* Standalone runtime symbols required by ps3recomp_runtime.lib when linking without ppu_loader.cpp */
uint8_t* vm_base = nullptr;
size_t ppu_vm_size = 1ULL << 32;
uint32_t g_ww_lo = 0, g_ww_hi = 0;
volatile int g_resv_store_active = 0;
volatile int g_barrier_sync_watch = 0;
void* g_active_ctx = nullptr;
void* g_ps3_pprof = nullptr;
volatile int g_sc_inflight = 0;
uint32_t g_spu_image_ls_start = 0, g_spu_image_span = 0, g_spu_image_src_ea = 0;
void* function_table = nullptr;
size_t function_table_count = 0;
const char* ppu_vfs_root = "";
uint32_t vm_read32(uint64_t a) { uint32_t v = 0; if (vm_base && a < 0xFFFFFFFCULL) { memcpy(&v, vm_base + a, 4); v = __builtin_bswap32(v); } return v; }
void vm_write32(uint64_t a, uint32_t v) { if (vm_base && a < 0xFFFFFFFCULL) { v = __builtin_bswap32(v); memcpy(vm_base + a, &v, 4); } }
void vm_write8(uint64_t a, uint8_t v) { if (vm_base && a < 0xFFFFFFFFULL) vm_base[a] = v; }
void ps3_ww_report_inline(uint32_t, uint32_t) {}
void ppu_resv_break_store(uint32_t, uint32_t) {}
void ppu_resv_register(void*) {}
void ppu_dump_guest_stack(void*, int) {}
void ppu_dump_bctrl_ring(void) {}
void ppu_guard_page(uint32_t) {}
uint32_t ppu_guest_caller(void) { return 0; }
int ppu_guest_callstack(uint32_t*, int) { return 0; }
void ppu_log_host_chain(void) {}
const char* ppu_prof_resolve_host(uintptr_t) { return ""; }
void lbp_breadcrumb_dump(void) {}
void ps3_gcm_pump_if_present(void) {}
void ps3_hle_register_ctx(void*) {}
uint32_t ps3_spu_image_source_ea(uint32_t) { return 0; }
uint64_t ps3_system_time_us(void) {
    LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    return (uint64_t)((double)q.QuadPart * 1e6 / (double)f.QuadPart);
}

extern volatile double g_rsx_gpu_ms_last;
extern u32 rsx_process_method_run(rsx_state* state, u32 method, const u8* be, u32 n);
extern u32 rsx_process_draw_index_run(rsx_state* state, const u8* be, u32 n);
}

static uint64_t fnv_u64(uint64_t h, uint64_t v)
{
    h ^= v;
    return h * 1099511628211ULL;
}

static void commit_page(uint32_t page_ea)
{
    VirtualAlloc(vm_base + (page_ea & ~4095u), 4096, MEM_COMMIT, PAGE_READWRITE);
}

static LONG CALLBACK fault_commit(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t at = (uintptr_t)er->ExceptionInformation[1];
    if (!vm_base || at < (uintptr_t)vm_base || at >= (uintptr_t)vm_base + 0x100000000ULL)
        return EXCEPTION_CONTINUE_SEARCH;
    void* pg = (void*)(at & ~(uintptr_t)0xFFFF);
    if (VirtualAlloc(pg, 0x10000, MEM_COMMIT, PAGE_READWRITE))
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

static double thread_cpu_ms()
{
    FILETIME cr, ex, kt, ut;
    if (!GetThreadTimes(GetCurrentThread(), &cr, &ex, &kt, &ut)) return 0.0;
    ULARGE_INTEGER k, u;
    k.LowPart = kt.dwLowDateTime; k.HighPart = kt.dwHighDateTime;
    u.LowPart = ut.dwLowDateTime; u.HighPart = ut.dwHighDateTime;
    return (double)(k.QuadPart + u.QuadPart) / 10000.0;
}

static double pct(std::vector<double> v, double p)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t idx = (size_t)(p * (double)(v.size() - 1));
    if (idx >= v.size()) idx = v.size() - 1;
    return v[idx];
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: rsx_replay_bench <capture_dir> [--json <out.json>] [--max-frames N]\n");
        return 2;
    }
    std::string dir = argv[1];
    std::string json_out;
    uint32_t max_frames = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--json") && i + 1 < argc) json_out = argv[++i];
        else if (!strcmp(argv[i], "--max-frames") && i + 1 < argc) max_frames = (uint32_t)strtoul(argv[++i], nullptr, 10);
    }

    /* 1. Reserve 4 GiB guest address space + zero-page commit VEH (matches main.cpp) */
    vm_base = (uint8_t*)VirtualAlloc(nullptr, 1ULL << 32, MEM_RESERVE, PAGE_READWRITE);
    if (!vm_base) {
        fprintf(stderr, "rsx_replay_bench: VirtualAlloc(4 GiB) failed\n");
        return 1;
    }
    AddVectoredExceptionHandler(1, fault_commit);

    /* 2. Load io_map.bin */
    {
        FILE* f = fopen((dir + "/io_map.bin").c_str(), "rb");
        if (!f) { fprintf(stderr, "Missing %s/io_map.bin\n", dir.c_str()); return 1; }
        uint32_t n_io = 0;
        fread(&n_io, 4, 1, f);
        std::vector<rsx_rcap_io_entry> io(n_io);
        if (n_io) fread(io.data(), sizeof(rsx_rcap_io_entry), n_io, f);
        fclose(f);
        cellGcm_replay_set_io_map(io.data(), (int)n_io);
    }

    /* 3. Load mem_init.bin */
    uint32_t init_pages = 0;
    {
        FILE* f = fopen((dir + "/mem_init.bin").c_str(), "rb");
        if (!f) { fprintf(stderr, "Missing %s/mem_init.bin\n", dir.c_str()); return 1; }
        uint32_t hdr[3] = {0, 0, 0};
        fread(hdr, 4, 3, f);
        if (hdr[0] != RSX_RCAP_MAGIC || hdr[1] != RSX_RCAP_VER) {
            fprintf(stderr, "Invalid mem_init.bin header\n");
            fclose(f);
            return 1;
        }
        init_pages = hdr[2];
        std::vector<uint8_t> buf(4096);
        for (uint32_t i = 0; i < init_pages; i++) {
            uint32_t pg = 0;
            if (fread(&pg, 4, 1, f) != 1 || fread(buf.data(), 1, 4096, f) != 4096) break;
            commit_page(pg);
            memcpy(vm_base + pg, buf.data(), 4096);
        }
        fclose(f);
    }

    /* 4. Load state0.bin */
    rsx_state st;
    memset(&st, 0, sizeof(st));
    {
        FILE* f = fopen((dir + "/state0.bin").c_str(), "rb");
        if (!f) { fprintf(stderr, "Missing %s/state0.bin\n", dir.c_str()); return 1; }
        fread(&st, 1, sizeof(rsx_state), f);
        fclose(f);
    }

    /* 5. Load fifo.bin entirely into RAM so disk I/O never perturbs timing */
    std::vector<uint8_t> fifo;
    {
        FILE* f = fopen((dir + "/fifo.bin").c_str(), "rb");
        if (!f) { fprintf(stderr, "Missing %s/fifo.bin\n", dir.c_str()); return 1; }
        _fseeki64(f, 0, SEEK_END);
        int64_t sz = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (sz <= 0) { fprintf(stderr, "Empty or unreadable fifo.bin\n"); fclose(f); return 1; }
        fifo.resize((size_t)sz);
        size_t off_rd = 0;
        while (off_rd < (size_t)sz) {
            size_t chunk = std::min<size_t>((size_t)sz - off_rd, 64u << 20);
            size_t got = fread(fifo.data() + off_rd, 1, chunk, f);
            if (got == 0) break;
            off_rd += got;
        }
        fclose(f);
    }
    if (fifo.size() < 8) { fprintf(stderr, "Empty fifo.bin\n"); return 1; }
    uint32_t fmagic = 0, fver = 0;
    memcpy(&fmagic, fifo.data(), 4);
    memcpy(&fver, fifo.data() + 4, 4);
    if (fmagic != RSX_RCAP_MAGIC || fver != RSX_RCAP_VER) {
        fprintf(stderr, "Invalid fifo.bin header\n");
        return 1;
    }

    /* 6. Init real production D3D12 backend */
    if (rsx_d3d12_backend_init(1280, 720, "GT5 RSX Offline Replay") != 0) {
        fprintf(stderr, "rsx_d3d12_backend_init failed\n");
        return 1;
    }

    LARGE_INTEGER qf, f_q0, f_q1, run_q0, run_q1;
    QueryPerformanceFrequency(&qf);
    QueryPerformanceCounter(&run_q0);
    double run_cpu0 = thread_cpu_ms();

    std::vector<double> frame_wall_ms, frame_cpu_ms, frame_gpu_ms;
    uint64_t digest = 14695981039346656037ULL;
    uint64_t total_methods = 0, total_ix_draws = 0, total_arr_draws = 0, total_indices = 0, total_patches = 0;
    uint32_t f_methods = 0, f_ix_draws = 0, f_arr_draws = 0, f_indices = 0;
    uint32_t frames = 0;

    QueryPerformanceCounter(&f_q0);
    double f_cpu0 = thread_cpu_ms();

    size_t pos = 8;
    while (pos < fifo.size()) {
        uint8_t op = fifo[pos];
        if (op == RSX_RCAP_METHOD) {
            if (pos + 12 > fifo.size()) break;
            uint8_t subch = fifo[pos + 1];
            uint32_t method = 0, data = 0;
            memcpy(&method, fifo.data() + pos + 4, 4);
            memcpy(&data, fifo.data() + pos + 8, 4);
            pos += 12;
            if (subch == 0) {
                if (method == NV4097_DRAW_INDEX_ARRAY) {
                    uint32_t c = ((data >> 24) & 0xFFu) + 1u;
                    f_ix_draws++; f_indices += c;
                    digest = fnv_u64(digest, ((uint64_t)st.shader_program << 32) | data);
                } else if (method == NV4097_DRAW_ARRAYS) {
                    f_arr_draws++;
                    digest = fnv_u64(digest, ((uint64_t)st.shader_program << 32) | data);
                }
                rsx_process_method(&st, method, data);
            } else {
                cellGcm_replay_subch_method(subch, method, data);
            }
            f_methods++;
            total_methods++;
        } else if (op == RSX_RCAP_METHOD_RUN) {
            if (pos + 8 > fifo.size()) break;
            uint16_t nw = 0; uint32_t method = 0;
            memcpy(&nw, fifo.data() + pos + 2, 2);
            memcpy(&method, fifo.data() + pos + 4, 4);
            pos += 8;
            if (pos + (size_t)nw * 4u > fifo.size()) break;
            const uint8_t* be = fifo.data() + pos;
            pos += (size_t)nw * 4u;
            uint32_t done = 0;
            while (done < nw) {
                uint32_t k = rsx_process_method_run(&st, method + done * 4u, be + done * 4u, nw - done);
                if (k) { done += k; }
                else {
                    uint32_t v = 0; memcpy(&v, be + done * 4u, 4); v = __builtin_bswap32(v);
                    rsx_process_method(&st, method + done * 4u, v);
                    done++;
                }
            }
            f_methods += nw;
            total_methods += nw;
        } else if (op == RSX_RCAP_DRAW_IX_RUN) {
            if (pos + 4 > fifo.size()) break;
            uint16_t nw = 0;
            memcpy(&nw, fifo.data() + pos + 2, 2);
            pos += 4;
            if (pos + (size_t)nw * 4u > fifo.size()) break;
            const uint8_t* be = fifo.data() + pos;
            pos += (size_t)nw * 4u;
            for (uint16_t i = 0; i < nw; i++) {
                uint32_t w = 0; memcpy(&w, be + i * 4u, 4); w = __builtin_bswap32(w);
                f_indices += ((w >> 24) & 0xFFu) + 1u;
                digest = fnv_u64(digest, ((uint64_t)st.shader_program << 32) | w);
            }
            f_ix_draws++;
            uint32_t done = 0;
            while (done < nw) {
                uint32_t k = rsx_process_draw_index_run(&st, be + done * 4u, nw - done);
                if (k) { done += k; }
                else {
                    uint32_t w = 0; memcpy(&w, be + done * 4u, 4); w = __builtin_bswap32(w);
                    rsx_process_method(&st, NV4097_DRAW_INDEX_ARRAY, w);
                    done++;
                }
            }
            f_methods += nw;
            total_methods += nw;
        } else if (op == RSX_RCAP_MEM_PATCH) {
            if (pos + 8 + 4096 > fifo.size()) break;
            uint32_t pg = 0;
            memcpy(&pg, fifo.data() + pos + 4, 4);
            commit_page(pg);
            memcpy(vm_base + pg, fifo.data() + pos + 8, 4096);
            pos += 8 + 4096;
            total_patches++;
        } else if (op == RSX_RCAP_FLIP) {
            if (pos + 12 > fifo.size()) break;
            pos += 12;
            uint64_t pc_before = rsx_d3d12_backend_present_count();
            rsx_d3d12_backend_present();
            rsx_d3d12_backend_pump_messages();
            (void)pc_before;
            QueryPerformanceCounter(&f_q1);
            double f_cpu1 = thread_cpu_ms();
            double wms = (double)(f_q1.QuadPart - f_q0.QuadPart) * 1000.0 / (double)qf.QuadPart;
            double cms = f_cpu1 - f_cpu0;
            double gms = g_rsx_gpu_ms_last;
            frame_wall_ms.push_back(wms);
            frame_cpu_ms.push_back(cms);
            if (gms > 0.0) frame_gpu_ms.push_back(gms);
            digest = fnv_u64(digest, ((uint64_t)f_ix_draws << 32) | f_indices);
            total_ix_draws += f_ix_draws;
            total_arr_draws += f_arr_draws;
            total_indices += f_indices;
            f_methods = f_ix_draws = f_arr_draws = f_indices = 0;
            frames++;
            f_q0 = f_q1;
            f_cpu0 = f_cpu1;
            if (max_frames && frames >= max_frames) break;
        } else {
            fprintf(stderr, "Unknown opcode %u at offset %zu\n", op, pos);
            break;
        }
    }

    QueryPerformanceCounter(&run_q1);
    double run_cpu1 = thread_cpu_ms();
    double total_wall_ms = (double)(run_q1.QuadPart - run_q0.QuadPart) * 1000.0 / (double)qf.QuadPart;
    double total_cpu_ms = run_cpu1 - run_cpu0;

    rsx_d3d12_backend_shutdown();

    auto mean = [](const std::vector<double>& v) {
        if (v.empty()) return 0.0;
        double s = 0; for (double x : v) s += x;
        return s / (double)v.size();
    };

    double w_mean = mean(frame_wall_ms), c_mean = mean(frame_cpu_ms), g_mean = mean(frame_gpu_ms);
    printf("[rsx-replay] frames=%u ix_draws=%llu arr_draws=%llu indices=%llu methods=%llu patches=%llu digest=0x%016llX\n",
           frames, (unsigned long long)total_ix_draws, (unsigned long long)total_arr_draws,
           (unsigned long long)total_indices, (unsigned long long)total_methods,
           (unsigned long long)total_patches, (unsigned long long)digest);
    printf("[rsx-replay] walker_wall: mean=%.3f p50=%.3f p95=%.3f p99=%.3f max=%.3f ms/f | walker_cpu: mean=%.3f ms/f | gpu: mean=%.3f p50=%.3f p99=%.3f max=%.3f ms/f (n=%zu)\n",
           w_mean, pct(frame_wall_ms, 0.50), pct(frame_wall_ms, 0.95), pct(frame_wall_ms, 0.99), pct(frame_wall_ms, 1.0),
           c_mean,
           g_mean, pct(frame_gpu_ms, 0.50), pct(frame_gpu_ms, 0.99), pct(frame_gpu_ms, 1.0), frame_gpu_ms.size());

    if (!json_out.empty()) {
        FILE* jf = fopen(json_out.c_str(), "w");
        if (jf) {
            fprintf(jf,
                "{\n"
                "  \"frames\": %u,\n"
                "  \"init_pages\": %u,\n"
                "  \"ix_draws\": %llu,\n"
                "  \"arr_draws\": %llu,\n"
                "  \"indices\": %llu,\n"
                "  \"methods\": %llu,\n"
                "  \"mem_patches\": %llu,\n"
                "  \"digest\": \"0x%016llX\",\n"
                "  \"total_wall_ms\": %.3f,\n"
                "  \"total_cpu_ms\": %.3f,\n"
                "  \"walker_wall_ms\": {\"mean\": %.3f, \"p50\": %.3f, \"p95\": %.3f, \"p99\": %.3f, \"max\": %.3f},\n"
                "  \"walker_cpu_ms\": {\"mean\": %.3f, \"p50\": %.3f, \"p99\": %.3f},\n"
                "  \"gpu_ms\": {\"n\": %zu, \"mean\": %.3f, \"p50\": %.3f, \"p95\": %.3f, \"p99\": %.3f, \"max\": %.3f}\n"
                "}\n",
                frames, init_pages,
                (unsigned long long)total_ix_draws, (unsigned long long)total_arr_draws,
                (unsigned long long)total_indices, (unsigned long long)total_methods,
                (unsigned long long)total_patches, (unsigned long long)digest,
                total_wall_ms, total_cpu_ms,
                w_mean, pct(frame_wall_ms, 0.50), pct(frame_wall_ms, 0.95), pct(frame_wall_ms, 0.99), pct(frame_wall_ms, 1.0),
                c_mean, pct(frame_cpu_ms, 0.50), pct(frame_cpu_ms, 0.99),
                frame_gpu_ms.size(), g_mean, pct(frame_gpu_ms, 0.50), pct(frame_gpu_ms, 0.95), pct(frame_gpu_ms, 0.99), pct(frame_gpu_ms, 1.0));
            fclose(jf);
        }
    }
    return 0;
}
