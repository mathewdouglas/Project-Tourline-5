/* FIFO subchannel histogram (diagnostic; default off; private builds only, never in CMakeLists).
 * Hooks for the patched cellGcmSys.c copy (scripts/diag/subhist_rt_patch.py, -DGT5P_SUBHIST_RT); counters and their
 * meaning in src/gt5p_subhist_core.h. Switched on with GT5P_SUBHIST=1; unset, every hook is one load and a return.
 * No clock reads, no allocation, no lock, no OS call on the walker. A separate thread prints cumulative counters
 * every GT5P_SUBHIST_MS (default 1000) with UTC: "[subhist] unix_ms ... peek ... copies ... bytes ... wrap ...
 * z<s> <n> ... p<s> <n> ... h<s>.<t>.<mmmm> <headers> <words> ... w<s>.<mmmm> <n> ... x<s>.<mmmm> <n>"; subchannel 0
 * is printed as totals (h0, w0, x0). scripts/diag/subhist_read.py differences them over clock-aligned windows. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_subhist_core.h"

extern "C" volatile int g_sh_on = 0;
static ShHist s_h;

extern "C" void gt5p_sh_hdr(uint32_t type, uint32_t subch, uint32_t method, uint32_t count)
{
    if (g_sh_on) sh_hdr(&s_h, type, subch, method, count);
}
extern "C" void gt5p_sh_word(uint32_t type, uint32_t subch, uint32_t method, uint32_t i)
{
    if (g_sh_on) sh_word(&s_h, type, subch, method, i);
}
extern "C" void gt5p_sh_x2d(uint32_t subch, uint32_t m)
{
    if (g_sh_on) sh_x2d(&s_h, subch, m);
}
extern "C" void gt5p_sh_peek(const void* p)
{
    if (!g_sh_on) return;
    uint32_t w; memcpy(&w, p, 4);
    sh_peek(&s_h, _byteswap_ulong(w));
}
extern "C" void gt5p_sh_copy(uint32_t len, uint32_t count)
{
    if (g_sh_on) sh_copy(&s_h, len, count);
}

namespace {
char s_buf[1 << 20];
bool s_dump_bad;
int put(int o, const char* f, ...)
{
    if (s_dump_bad) return o;
    if (o < 0 || (size_t)o >= sizeof s_buf - 1) {
        s_dump_bad = true;
        return 0;
    }
    const size_t room = sizeof s_buf - (size_t)o - 1; // leave room for the final newline
    va_list a; va_start(a, f);
    const int n = vsnprintf(s_buf + o, room, f, a);
    va_end(a);
    // vsnprintf returns the size it needed, which can exceed the bytes written.
    // Reject the whole snapshot instead of advancing past the buffer or publishing partial counters.
    if (n < 0 || (size_t)n >= room) {
        s_dump_bad = true;
        return o;
    }
    return o + n;
}
DWORD WINAPI dumper(void*)
{
    const char* e = getenv("GT5P_SUBHIST_MS");
    const DWORD ms = e && atoi(e) >= 100 ? (DWORD)atoi(e) : 1000;
    for (;;) {
        Sleep(ms);
        FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
        const double unix_ms = (((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000ull) / 1e4;
        const volatile ShHist* h = &s_h;
        s_dump_bad = false;
        int o = put(0, "[subhist] unix_ms %.3f peek %llu copies %llu bytes %llu wrap %llu", unix_ms,
                    (unsigned long long)h->peek, (unsigned long long)h->copies, (unsigned long long)h->copy_bytes,
                    (unsigned long long)h->word_wrap);
        for (int s = 0; s < 8; s++) o = put(o, " z%d %llu", s, (unsigned long long)h->hdr_zero[s]);
        for (int s = 1; s < 8; s++) o = put(o, " p%d %llu", s, (unsigned long long)h->peek_sub[s]);
        unsigned long long h0 = 0, hw0 = 0, w0 = 0, x0 = 0;
        for (int t = 0; t < 2; t++)
            for (unsigned m = 0; m < SH_NM; m++) { h0 += h->hdr[0][t][m]; hw0 += h->hdr_words[0][t][m]; }
        for (unsigned m = 0; m < SH_NM; m++) { w0 += h->word[0][m]; x0 += h->x2d[0][m]; }
        o = put(o, " h0 %llu %llu w0 %llu x0 %llu", h0, hw0, w0, x0);
        for (int s = 1; s < 8; s++)
            for (int t = 0; t < 2; t++)
                for (unsigned m = 0; m < SH_NM; m++)
                    if (h->hdr[s][t][m])
                        o = put(o, " h%d.%d.%04X %llu %llu", s, t, m << 2, (unsigned long long)h->hdr[s][t][m],
                                (unsigned long long)h->hdr_words[s][t][m]);
        for (int s = 1; s < 8; s++)
            for (unsigned m = 0; m < SH_NM; m++)
                if (h->word[s][m]) o = put(o, " w%d.%04X %llu", s, m << 2, (unsigned long long)h->word[s][m]);
        for (int s = 1; s < 8; s++)
            for (unsigned m = 0; m < SH_NM; m++)
                if (h->x2d[s][m]) o = put(o, " x%d.%04X %llu", s, m << 2, (unsigned long long)h->x2d[s][m]);
        if (s_dump_bad) {
            fputs("[subhist-error] output truncated or formatting failed\n", stderr);
            fflush(stderr);
            continue;
        }
        s_buf[o++] = '\n';
        fwrite(s_buf, 1, (size_t)o, stderr); fflush(stderr);
    }
}
struct Start {
    Start()
    {
        const char* m = getenv("GT5P_SUBHIST");
        if (!m || !*m || !strcmp(m, "0")) return;
        if (strcmp(m, "1")) { fprintf(stderr, "[subhist] invalid, off: GT5P_SUBHIST must be 0 or 1\n"); return; }
        g_sh_on = 1;
        fprintf(stderr, "[subhist] on\n");
        HANDLE h = CreateThread(nullptr, 0, dumper, nullptr, 0, nullptr);
        if (h) { SetThreadDescription(h, L"subhist-dump"); CloseHandle(h); }
    }
} g_start;
}
