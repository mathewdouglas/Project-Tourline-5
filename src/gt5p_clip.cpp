/* The last seconds of the game as a video for the F8 report, while "Record for a report" is on.
 *
 * The renderer makes a 1280 wide NV12 copy of each finished picture on the graphics card (d3d12/clip.inc) and hands
 * it over some frames later. A thread here gives it to Windows' own H.264 encoder: the one on the graphics card,
 * or with enough CPUs the one in software, at 30 pictures a second. Only the encoded pictures are kept, in memory,
 * and only for KEEP_S seconds. F8 puts them into an MP4 (written here: one track, no sound) in the report's ZIP.
 * Each picture carries the time it was drawn at, so the video stutters where the game did.
 *
 * GT5P_REPORT_VIDEO: 1 (default), 0 none, 2 the software encoder (tests), 3 follows GT5P_AB (tests).
 *
 * GT5P_CLIP_LUMA=<file> (tests, also without the settings page): a line for each picture, its time in ms and how bright
 * it is, 16 to 235. A picture much darker than the one before, and that one, go to <file>_<number>.pgm, the first 24. */
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <icodecapi.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
#include "gt5p_clip.h"
#pragma comment(lib, "mfuuid.lib")

extern "C" {
void rsx_d3d12_clip_start(void (*ready)(int slot, const void* nv12, unsigned w, unsigned h, long long qpc), int live_test);
void rsx_d3d12_clip_done(int slot);
}

namespace {

constexpr int64_t SEC = 10000000;             /* Media Foundation's clock, 100 ns */
constexpr int KEEP_S = 10;
constexpr UINT32 BITRATE = 8000000;           /* 10 s are 10 MB: GitHub takes 25 MB, and the logs come on top */

struct Pkt { std::vector<uint8_t> d; int64_t t; bool key; };
struct Pic { int slot; const uint8_t* p; unsigned w, h; int64_t t; };

std::mutex s_lock;                            /* the queue, the packets and the headers */
std::condition_variable s_wake;
std::deque<Pic> s_in;
std::deque<Pkt> s_out;
std::vector<uint8_t> s_sps, s_pps;
unsigned s_w, s_h;
std::atomic<bool> s_on{false};
bool s_thread, s_failed;
int s_mode = -1;
char s_state[96] = "off";

template <class T> struct Com {
    T* p = nullptr;
    Com() = default; Com(const Com&) = delete; Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

/* Loaded by hand: Windows' N editions and some Wine set-ups come without it, and the game must start there. */
struct Mf {
    decltype(&MFStartup) startup; decltype(&MFCreateMediaType) type; decltype(&MFCreateSample) sample;
    decltype(&MFCreateMemoryBuffer) buffer; decltype(&MFTEnumEx) list;
    bool load() {
        HMODULE m = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return false;
        startup = (decltype(startup))(void*)GetProcAddress(m, "MFStartup");
        type = (decltype(type))(void*)GetProcAddress(m, "MFCreateMediaType");
        sample = (decltype(sample))(void*)GetProcAddress(m, "MFCreateSample");
        buffer = (decltype(buffer))(void*)GetProcAddress(m, "MFCreateMemoryBuffer");
        list = (decltype(list))(void*)GetProcAddress(m, "MFTEnumEx");
        return startup && type && sample && buffer && list && SUCCEEDED(startup(MF_VERSION, MFSTARTUP_LITE));
    }
} s_mf;

/* H.264 as the encoder gives it (start codes) to what an MP4 holds (lengths). Headers are set aside. */
void take_nals(const uint8_t* p, size_t n, int64_t t)
{
    Pkt k{{}, t, false};
    std::vector<uint8_t> sps, pps;
    size_t i = 0;
    auto start = [&](size_t a) { for (; a + 3 <= n; a++) if (!p[a] && !p[a + 1] && p[a + 2] == 1) return a; return n; };
    for (i = start(0); i < n;) {
        const size_t b = i + 3; size_t e = start(b); i = e;
        while (e > b && p[e - 1] == 0) e--;             /* the zero of a four-byte start code */
        if (e <= b) continue;
        const int type = p[b] & 31;
        if (type == 7) { sps.assign(p + b, p + e); continue; }
        if (type == 8) { pps.assign(p + b, p + e); continue; }
        if (type == 9) continue;
        if (type == 5) k.key = true;
        const uint32_t len = (uint32_t)(e - b);
        const uint8_t l[4] = { (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len };
        k.d.insert(k.d.end(), l, l + 4); k.d.insert(k.d.end(), p + b, p + e);
    }
    std::lock_guard<std::mutex> g(s_lock);
    if (!sps.empty()) s_sps = std::move(sps);
    if (!pps.empty()) s_pps = std::move(pps);
    if (k.d.empty()) return;
    if (s_out.empty() && !k.key) return;
    s_out.push_back(std::move(k));
    /* Whole groups go: what is left always starts with a picture that needs no other. */
    for (;;) {
        size_t next = 1;
        while (next < s_out.size() && !s_out[next].key) next++;
        if (next >= s_out.size() || s_out[next].t > t - KEEP_S * SEC) break;
        s_out.erase(s_out.begin(), s_out.begin() + next);
    }
}

struct Encoder {
    Com<IMFTransform> tf; Com<IMFMediaEventGenerator> ev;
    bool async = false; int need = 0; unsigned w = 0, h = 0, fps = 60; DWORD out_size = 0; bool own = false;
    char name[64] = "";

    HRESULT open(IMFActivate* act, unsigned pw, unsigned ph, bool hw) {
        w = pw; h = ph; fps = hw ? 60 : 30;
        WCHAR* n = nullptr; UINT32 nl = 0;
        if (SUCCEEDED(act->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &n, &nl)) && n) {
            WideCharToMultiByte(CP_UTF8, 0, n, -1, name, sizeof name, nullptr, nullptr); name[sizeof name - 1] = 0; CoTaskMemFree(n);
        }
        HRESULT hr = act->ActivateObject(IID_PPV_ARGS(&tf.p));
        if (FAILED(hr)) return hr;
        Com<IMFAttributes> at;
        if (SUCCEEDED(tf->GetAttributes(&at.p)) && at) {
            UINT32 a = 0;
            if (SUCCEEDED(at->GetUINT32(MF_TRANSFORM_ASYNC, &a)) && a) { async = true; at->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE); }
            at->SetUINT32(MF_LOW_LATENCY, TRUE);
        }
        Com<IMFMediaType> o, in;
        if (FAILED(hr = s_mf.type(&o.p)) || FAILED(hr = s_mf.type(&in.p))) return hr;
        for (IMFMediaType* m : { o.p, in.p }) {
            m->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            MFSetAttributeSize(m, MF_MT_FRAME_SIZE, w, h);
            MFSetAttributeRatio(m, MF_MT_FRAME_RATE, fps, 1);
            MFSetAttributeRatio(m, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            m->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            m->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            m->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            m->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            m->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        }
        o->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        o->SetUINT32(MF_MT_AVG_BITRATE, BITRATE);
        o->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        Com<ICodecAPI> api;
        if (SUCCEEDED(tf->QueryInterface(IID_PPV_ARGS(&api.p))) && api) {
            VARIANT v{}; v.vt = VT_UI4;
            v.ulVal = fps; api->SetValue(&CODECAPI_AVEncMPVGOPSize, &v);          /* a picture to start from every second */
            v.ulVal = 0; api->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount, &v);
        }
        if (FAILED(hr = tf->SetOutputType(0, o.p, 0))) return hr;
        if (FAILED(hr = tf->SetInputType(0, in.p, 0))) return hr;
        if (api) { VARIANT v{}; v.vt = VT_UI4; v.ulVal = fps; api->SetValue(&CODECAPI_AVEncMPVGOPSize, &v); }
        MFT_OUTPUT_STREAM_INFO si{};
        if (FAILED(hr = tf->GetOutputStreamInfo(0, &si))) return hr;
        own = !(si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES));
        out_size = si.cbSize ? si.cbSize : w * h * 2;
        if (async && FAILED(hr = tf->QueryInterface(IID_PPV_ARGS(&ev.p)))) return hr;
        if (FAILED(hr = tf->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))) return hr;
        return tf->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    }
    HRESULT pull() {
        MFT_OUTPUT_DATA_BUFFER b{}; Com<IMFSample> mine; Com<IMFMediaBuffer> mb; DWORD st = 0;
        if (own) {
            HRESULT hr = s_mf.sample(&mine.p);
            if (SUCCEEDED(hr)) hr = s_mf.buffer(out_size, &mb.p);
            if (SUCCEEDED(hr)) hr = mine->AddBuffer(mb.p);
            if (FAILED(hr)) return hr;
            b.pSample = mine.p;
        }
        HRESULT hr = tf->ProcessOutput(0, 1, &b, &st);
        if (b.pEvents) b.pEvents->Release();
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            Com<IMFMediaType> t;
            hr = tf->GetOutputAvailableType(0, 0, &t.p);
            return SUCCEEDED(hr) ? tf->SetOutputType(0, t.p, 0) : hr;
        }
        if (SUCCEEDED(hr) && b.pSample) {
            Com<IMFMediaBuffer> c; LONGLONG t = 0; BYTE* p = nullptr; DWORD n = 0;
            b.pSample->GetSampleTime(&t);
            if (SUCCEEDED(b.pSample->ConvertToContiguousBuffer(&c.p)) && SUCCEEDED(c->Lock(&p, nullptr, &n))) { take_nals(p, n, t); c->Unlock(); }
        }
        if (b.pSample && b.pSample != mine.p) b.pSample->Release();
        return hr;
    }
    HRESULT events() {
        for (;;) {
            Com<IMFMediaEvent> e; MediaEventType t = MEUnknown; HRESULT st = S_OK;
            HRESULT hr = ev->GetEvent(MF_EVENT_FLAG_NO_WAIT, &e.p);
            if (hr == MF_E_NO_EVENTS_AVAILABLE) return S_OK;
            if (FAILED(hr)) return hr;
            e->GetType(&t); e->GetStatus(&st);
            if (FAILED(st)) return st;
            if (t == METransformNeedInput) need++;
            else if (t == METransformHaveOutput && FAILED(hr = pull())) return hr;
        }
    }
    /* S_FALSE: the encoder has no room, the picture is left out. */
    HRESULT put(const Pic& q) {
        HRESULT hr = S_OK;
        if (async) {
            for (int i = 0; SUCCEEDED(hr = events()) && !need && i < 12; i++) Sleep(1);
            if (FAILED(hr)) return hr;
            if (!need) return S_FALSE;
        }
        Com<IMFSample> s; Com<IMFMediaBuffer> b; BYTE* p = nullptr; const DWORD n = w * h * 3 / 2;
        if (FAILED(hr = s_mf.sample(&s.p)) || FAILED(hr = s_mf.buffer(n, &b.p)) || FAILED(hr = b->Lock(&p, nullptr, nullptr))) return hr;
        memcpy(p, q.p, n);
        b->Unlock(); b->SetCurrentLength(n); s->AddBuffer(b.p);
        s->SetSampleTime(q.t); s->SetSampleDuration(SEC / fps);
        if (FAILED(hr = tf->ProcessInput(0, s.p, 0))) return hr;
        if (async) { need--; return events(); }
        while (SUCCEEDED(hr = pull())) {}
        return hr == MF_E_TRANSFORM_NEED_MORE_INPUT ? S_OK : hr;
    }
};

Encoder* make_encoder(unsigned w, unsigned h)
{
    const MFT_REGISTER_TYPE_INFO in{ MFMediaType_Video, MFVideoFormat_NV12 }, out{ MFMediaType_Video, MFVideoFormat_H264 };
    for (int soft = s_mode == 2; soft < 2; soft++) {
        /* In software it is about a fifth of a CPU: only where the game does not miss it. */
        if (soft && s_mode != 2 && GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) < 12) break;
        IMFActivate** a = nullptr; UINT32 n = 0;
        const UINT32 fl = soft ? MFT_ENUM_FLAG_SYNCMFT : MFT_ENUM_FLAG_HARDWARE;
        if (FAILED(s_mf.list(MFT_CATEGORY_VIDEO_ENCODER, fl | MFT_ENUM_FLAG_SORTANDFILTER, &in, &out, &a, &n))) continue;
        Encoder* got = nullptr;
        for (UINT32 i = 0; i < n; i++) {
            if (!got) {
                auto* e = new Encoder;
                const HRESULT hr = e->open(a[i], w, h, !soft);
                if (SUCCEEDED(hr)) got = e;
                else { fprintf(stderr, "[clip] %s: 0x%08lX\n", e->name, (unsigned long)hr); delete e; }
            }
            a[i]->Release();
        }
        CoTaskMemFree(a);
        if (got) return got;
    }
    return nullptr;
}

DWORD WINAPI clip_thread(void*)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Encoder* enc = nullptr; int fails = 0; int64_t last = 0;
    bool ok = s_mf.load();
    if (!ok) { std::lock_guard<std::mutex> g(s_lock); snprintf(s_state, sizeof s_state, "none: Windows' Media Foundation is missing"); s_failed = true; }
    for (;;) {
        Pic q{}; bool have = false;
        {
            std::unique_lock<std::mutex> l(s_lock);
            s_wake.wait_for(l, std::chrono::milliseconds(enc ? 50 : 1000), [] { return !s_in.empty(); });
            if (!s_in.empty()) { q = s_in.front(); s_in.pop_front(); have = true; }
        }
        if (!have) {
            if (enc && enc->async && s_on) enc->events();
            if (!s_on && enc) { delete enc; enc = nullptr; }            /* turned off: nothing is held */
            continue;
        }
        if (ok && s_on && fails < 3) {
            if (enc && (enc->w != q.w || enc->h != q.h)) { delete enc; enc = nullptr; }
            if (!enc) {
                enc = make_encoder(q.w, q.h);
                std::lock_guard<std::mutex> g(s_lock);
                s_out.clear(); s_sps.clear(); s_pps.clear(); s_w = q.w; s_h = q.h; last = 0;
                if (enc) snprintf(s_state, sizeof s_state, "%ux%u, %u a second, %s", q.w, q.h, enc->fps, enc->name);
                else { ok = false; s_failed = true; snprintf(s_state, sizeof s_state, "none: no H.264 encoder for this PC"); }
                fprintf(stderr, "[clip] video for the report: %s\n", s_state);
            }
            /* The renderer hands over 60 a second. For 30, half a picture of slack: they come unevenly. */
            if (enc && (!last || enc->fps == 60 || q.t - last > SEC / enc->fps - SEC / 120)) {
                const HRESULT hr = enc->put(q);
                if (hr == S_OK) { last = q.t; fails = 0; }
                else if (FAILED(hr)) {
                    fprintf(stderr, "[clip] encoder: 0x%08lX\n", (unsigned long)hr);
                    delete enc; enc = nullptr;
                    if (++fails == 3) { std::lock_guard<std::mutex> g(s_lock); s_failed = true; snprintf(s_state, sizeof s_state, "none: the encoder failed (0x%08lX)", (unsigned long)hr); }
                }
            }
        }
        rsx_d3d12_clip_done(q.slot);
    }
}

/* GT5P_CLIP_LUMA. On the renderer's thread: 3600 of a picture's points. */
void luma_log(const uint8_t* p, unsigned w, unsigned h, int64_t t)
{
    static const char* name = getenv("GT5P_CLIP_LUMA");
    static FILE* f; static std::vector<uint8_t> last; static double before = -1; static int64_t t0; static int n, kept;
    if (!name || !*name) return;
    if (!f && !(f = fopen(name, "w"))) { name = nullptr; return; }
    double sum = 0; int c = 0;
    for (unsigned y = h / 90; y < h; y += h / 45) for (unsigned x = w / 160; x < w; x += w / 80) { sum += p[(size_t)y * w + x]; c++; }
    const double l = c ? sum / c : 0;
    if (!t0) t0 = t;
    const bool dark = before > 30 && l - 16 < (before - 16) * 0.5;
    fprintf(f, "%d %.1f %.1f%s\n", n, (double)(t - t0) / 10000.0, l, dark ? " dark" : "");
    if (!(n & 31) || dark) fflush(f);
    if (dark && kept < 24) {
        for (int k = 0; k < 2; k++) {
            char out[600]; snprintf(out, sizeof out, "%s_%d.pgm", name, n - 1 + k);
            const uint8_t* q = k ? p : last.data();
            if (!k && last.size() != (size_t)w * h) continue;
            if (FILE* g = fopen(out, "wb")) { fprintf(g, "P5 %u %u 255\n", w, h); fwrite(q, 1, (size_t)w * h, g); fclose(g); }
        }
        kept++;
    }
    last.assign(p, p + (size_t)w * h); before = l; n++;
}

/* From the renderer, once the graphics card is done with the picture. */
void ready(int slot, const void* nv12, unsigned w, unsigned h, long long qpc)
{
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    const int64_t t = qpc / f.QuadPart * SEC + qpc % f.QuadPart * SEC / f.QuadPart;
    luma_log((const uint8_t*)nv12, w, h, t);
    { std::lock_guard<std::mutex> g(s_lock); s_in.push_back({slot, (const uint8_t*)nv12, w, h, t}); }
    s_wake.notify_one();
}

/* ---- MP4 ---- */
struct Box {
    std::string d;
    void u8(uint32_t v) { d.push_back((char)v); }
    void u16(uint32_t v) { u8(v >> 8); u8(v); }
    void u32(uint32_t v) { u16(v >> 16); u16(v); }
    void zero(int n) { d.append((size_t)n, '\0'); }
    void raw(const void* p, size_t n) { d.append((const char*)p, n); }
    size_t open(const char* t) { const size_t a = d.size(); u32(0); d.append(t, 4); return a; }
    void close(size_t a) { const uint32_t n = (uint32_t)(d.size() - a); for (int i = 0; i < 4; i++) d[a + i] = (char)(n >> (24 - 8 * i)); }
    void matrix() { const uint32_t m[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 }; for (uint32_t v : m) u32(v); }
};
constexpr uint32_t TS = 90000;

std::string mp4(const std::deque<Pkt>& k, const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps, unsigned w, unsigned h)
{
    std::vector<uint32_t> dur(k.size());
    uint64_t total = 0, bytes = 0;
    auto at = [&](size_t i) { return (uint64_t)(k[i].t - k[0].t) * TS / SEC; };
    for (size_t i = 0; i < k.size(); i++) {
        dur[i] = i + 1 < k.size() ? (uint32_t)(at(i + 1) - at(i)) : TS / 60;
        total += dur[i]; bytes += k[i].d.size();
    }
    Box b;
    size_t a = b.open("ftyp"); b.d += "isom"; b.u32(512); b.d += "isomiso2avc1mp41"; b.close(a);
    const size_t moov = b.open("moov");
    a = b.open("mvhd"); b.u32(0); b.u32(0); b.u32(0); b.u32(TS); b.u32((uint32_t)total); b.u32(0x10000); b.u16(0x100); b.zero(10); b.matrix(); b.zero(24); b.u32(2); b.close(a);
    const size_t trak = b.open("trak");
    a = b.open("tkhd"); b.u32(3); b.u32(0); b.u32(0); b.u32(1); b.u32(0); b.u32((uint32_t)total); b.zero(16); b.matrix(); b.u32(w << 16); b.u32(h << 16); b.close(a);
    const size_t mdia = b.open("mdia");
    a = b.open("mdhd"); b.u32(0); b.u32(0); b.u32(0); b.u32(TS); b.u32((uint32_t)total); b.u16(0x55C4); b.u16(0); b.close(a);
    a = b.open("hdlr"); b.u32(0); b.u32(0); b.d += "vide"; b.zero(12); b.d += "Tourline 5"; b.u8(0); b.close(a);
    const size_t minf = b.open("minf");
    a = b.open("vmhd"); b.u32(1); b.zero(8); b.close(a);
    a = b.open("dinf"); { const size_t c = b.open("dref"); b.u32(0); b.u32(1); const size_t u = b.open("url "); b.u32(1); b.close(u); b.close(c); } b.close(a);
    const size_t stbl = b.open("stbl");
    a = b.open("stsd"); b.u32(0); b.u32(1);
    { const size_t c = b.open("avc1"); b.zero(6); b.u16(1); b.zero(16); b.u16(w); b.u16(h); b.u32(0x480000); b.u32(0x480000); b.u32(0); b.u16(1); b.zero(32); b.u16(24); b.u16(0xFFFF);
      size_t v = b.open("avcC"); b.u8(1); b.u8(sps[1]); b.u8(sps[2]); b.u8(sps[3]); b.u8(0xFF); b.u8(0xE1); b.u16((uint32_t)sps.size()); b.raw(sps.data(), sps.size());
      b.u8(1); b.u16((uint32_t)pps.size()); b.raw(pps.data(), pps.size()); b.close(v);
      v = b.open("colr"); b.d += "nclx"; b.u16(1); b.u16(1); b.u16(1); b.u8(0); b.close(v); b.close(c); }
    b.close(a);
    a = b.open("stts"); b.u32(0); b.u32((uint32_t)k.size()); for (uint32_t d : dur) { b.u32(1); b.u32(d); } b.close(a);
    a = b.open("stss"); b.u32(0); { const size_t n = b.d.size(); uint32_t c = 0; b.u32(0);
      for (size_t i = 0; i < k.size(); i++) if (k[i].key) { b.u32((uint32_t)i + 1); c++; }
      for (int i = 0; i < 4; i++) b.d[n + i] = (char)(c >> (24 - 8 * i)); } b.close(a);
    a = b.open("stsc"); b.u32(0); b.u32(1); b.u32(1); b.u32((uint32_t)k.size()); b.u32(1); b.close(a);
    a = b.open("stsz"); b.u32(0); b.u32(0); b.u32((uint32_t)k.size()); for (const auto& p : k) b.u32((uint32_t)p.d.size()); b.close(a);
    a = b.open("stco"); b.u32(0); b.u32(1); const size_t where = b.d.size(); b.u32(0); b.close(a);
    b.close(stbl); b.close(minf); b.close(mdia); b.close(trak); b.close(moov);
    const uint32_t first = (uint32_t)b.d.size() + 8;
    for (int i = 0; i < 4; i++) b.d[where + i] = (char)(first >> (24 - 8 * i));
    b.d.reserve(b.d.size() + 8 + (size_t)bytes);
    a = b.open("mdat"); for (const auto& p : k) b.raw(p.d.data(), p.d.size()); b.close(a);
    return std::move(b.d);
}

}  // namespace

void gt5p_clip_enable(bool on)
{
    if (s_mode < 0) { const char* e = getenv("GT5P_REPORT_VIDEO"); s_mode = e && *e ? atoi(e) : 1; }
    if (!s_mode) return;
    std::lock_guard<std::mutex> g(s_lock);
    if (on == s_on.load()) return;
    s_on = on;
    if (on && !s_failed) {
        snprintf(s_state, sizeof s_state, "starting");
        if (!s_thread) { HANDLE t = CreateThread(nullptr, 0, clip_thread, nullptr, 0, nullptr); if (t) { CloseHandle(t); s_thread = true; } }
        if (s_thread) rsx_d3d12_clip_start(ready, s_mode == 3);
    }
    if (!on) { rsx_d3d12_clip_start(nullptr, 0); s_out.clear(); s_out.shrink_to_fit(); if (!s_failed) snprintf(s_state, sizeof s_state, "off"); }
}

std::string gt5p_clip_mp4()
{
    std::deque<Pkt> k; std::vector<uint8_t> sps, pps; unsigned w, h;
    { std::lock_guard<std::mutex> g(s_lock); k = s_out; sps = s_sps; pps = s_pps; w = s_w; h = s_h; }
    if (k.size() < 2 || sps.size() < 4 || pps.empty() || !k[0].key) return {};
    return mp4(k, sps, pps, w, h);
}

std::string gt5p_clip_state() { std::lock_guard<std::mutex> g(s_lock); return s_state; }
