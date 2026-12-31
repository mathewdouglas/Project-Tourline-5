/* Feeds made-up pictures to src/gt5p_clip.cpp and reads the MP4 back with Windows' own reader. See report_clip.py. */
#include "gt5p_clip.cpp"
#include <mfreadwrite.h>
#include <math.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "ole32.lib")
static void (*g_ready)(int, const void*, unsigned, unsigned, long long);
static std::atomic<int> g_free[6];
extern "C" void rsx_d3d12_clip_start(void (*r)(int, const void*, unsigned, unsigned, long long), int) { g_ready = r; }
extern "C" void rsx_d3d12_clip_done(int s) { g_free[s] = 1; }
/* argv: out.mp4, pictures, height */
int main(int c, char** v)
{
    const int n = atoi(v[2]); const unsigned W = 1280, H = atoi(v[3]);
    std::vector<std::vector<uint8_t>> p(6, std::vector<uint8_t>(W * H * 3 / 2));
    for (auto& f : g_free) f = 1;
    gt5p_clip_enable(true);
    LARGE_INTEGER f, t0, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    FILETIME x, y, k0, u0, k1, u1; GetProcessTimes(GetCurrentProcess(), &x, &y, &k0, &u0); QueryPerformanceCounter(&a);
    for (int i = 0; i < n; i++) {
        int s = i % 6; while (!g_free[s]) Sleep(1);
        g_free[s] = 0;
        /* Every other picture is brighter (a flicker), with a block that moves; the picture at 1/2 of the way comes 0.5 s late. */
        memset(p[s].data(), i & 1 ? 150 : 90, W * H); memset(p[s].data() + W * H, 128, W * H / 2);
        for (int r = 100; r < 200; r++) memset(&p[s][r * W + i * 7 % 1100], 220, 100);
        const long long t = t0.QuadPart + (long long)i * f.QuadPart / 60 + (i >= n - 60 ? f.QuadPart / 2 : 0);
        for (;;) { QueryPerformanceCounter(&b); if (b.QuadPart - a.QuadPart >= (long long)i * f.QuadPart / 60) break; Sleep(1); }
        if (g_ready) g_ready(s, p[s].data(), W, H, t); else g_free[s] = 1;
    }
    Sleep(300); GetProcessTimes(GetCurrentProcess(), &x, &y, &k1, &u1);
    auto cpu = [](FILETIME q) { return ((uint64_t)q.dwHighDateTime << 32 | q.dwLowDateTime) / 1e7; };
    const std::string m = gt5p_clip_mp4();
    printf("state %s\nbytes %zu\ncpu_ms_per_picture %.3f\n", gt5p_clip_state().c_str(), m.size(), (cpu(k1) + cpu(u1) - cpu(k0) - cpu(u0)) * 1000 / n);
    gt5p_clip_enable(false);
    if (!gt5p_clip_mp4().empty()) { puts("not empty after off"); return 1; }
    if (m.empty()) return 2;
    FILE* o = fopen(v[1], "wb"); fwrite(m.data(), 1, m.size(), o); fclose(o);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); MFStartup(MF_VERSION);
    wchar_t path[MAX_PATH]; MultiByteToWideChar(CP_UTF8, 0, v[1], -1, path, MAX_PATH);
    IMFSourceReader* rd = nullptr; IMFMediaType* mt = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(path, nullptr, &rd); if (FAILED(hr)) { printf("reader 0x%08lX\n", hr); return 3; }
    MFCreateMediaType(&mt); mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt); if (FAILED(hr)) { printf("type 0x%08lX\n", hr); return 4; }
    int frames = 0, swings = 0; LONGLONG first = -1, last = 0, gap = 0; int prev = -1, lo = 255, hi = 0;
    for (;;) {
        DWORD fl = 0; LONGLONG t = 0; IMFSample* s = nullptr;
        if (FAILED(hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &fl, &t, &s))) { printf("read 0x%08lX\n", hr); return 5; }
        if (s) {
            IMFMediaBuffer* q; BYTE* d; DWORD l; s->ConvertToContiguousBuffer(&q); q->Lock(&d, nullptr, &l);
            const int y = d[50 * 1280 + 640]; q->Unlock(); q->Release(); s->Release();
            if (first < 0) first = t; if (frames && t - last > gap) gap = t - last; last = t; frames++;
            if (prev >= 0 && abs(y - prev) > 40) swings++; prev = y; if (y < lo) lo = y; if (y > hi) hi = y;
        }
        if (fl & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    printf("frames %d\nseconds %.3f\ngap_ms %.1f\nswings %d\nlow %d\nhigh %d\n", frames, (last - first) / 1e7, gap / 1e4, swings, lo, hi);
    return 0;
}
