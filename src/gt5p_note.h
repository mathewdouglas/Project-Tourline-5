/* The port's small signs over the game (messages, the game's speed, the FPS counter), drawn into the game's picture.
 *
 * They were windows of their own over the game window. Whoever takes only the game's picture (Steam Link, game
 * recorders) did not get them. Now they go the way of the F1 page: an image handed to the renderer, which draws it
 * last (rsx_d3d12_overlay_note).
 * GT5P_NOTES_IN_PICTURE=0: windows, as before. They also stay windows while the renderer shows no pictures. */
#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>

extern "C" {
int  rsx_d3d12_overlay_available(void);   /* rsx_d3d12_backend.c */
void rsx_d3d12_backbuffer_size(int* w, int* h);
void rsx_d3d12_overlay_note(int which, const void* bgra, int w, int h, int x, int y);
unsigned long long rsx_d3d12_backend_present_count(void);
}

namespace gt5p_note {

enum { kMessage = 0, kSpeed = 1, kFps = 2 };

/* Are pictures shown right now? Asked every few ms by one thread each, so the state is the caller's. */
struct Alive {
    unsigned long long count = 0;
    ULONGLONG at = 0;
    bool now()
    {
        const unsigned long long c = rsx_d3d12_backend_present_count();
        const ULONGLONG t = GetTickCount64();
        if (c != count) { count = c; at = t; }
        return at && t - at < 400;
    }
};

inline bool wanted()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_NOTES_IN_PICTURE"); on = !(e && e[0] == '0'); }
    return on && rsx_d3d12_overlay_available();
}

/* Pixels of the game's picture per unit (as large as the windows were at 1080p, and the same share of any other
 * size), and the factor across: RSX_ULTRAWIDE=1 shows the picture wider than it is drawn. */
struct Scale { int bw, bh; double y, x; };
inline Scale scale()
{
    static double ax = 0;
    if (ax == 0) { const char* e = getenv("RSX_ULTRAWIDE"); ax = e && e[0] == '1' && !e[1] ? 0.75 : 1.0; }
    Scale s = { 0, 0, 1, 1 };
    rsx_d3d12_backbuffer_size(&s.bw, &s.bh);
    s.y = s.bh / 1080.0;
    if (s.y < 0.8) s.y = 0.8;               /* still readable at 720p */
    s.x = s.y * ax;
    return s;
}

/* A top-down 32-bit picture to paint into with GDI, w x h units at that scale. */
struct Canvas {
    HDC dc = NULL; HBITMAP bm = NULL; HGDIOBJ old = NULL; uint32_t* px = nullptr; int w = 0, h = 0;
    Canvas(int units_w, int units_h, const Scale& s)
    {
        w = (int)(units_w * s.x + 0.5); h = (int)(units_h * s.y + 0.5);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(NULL);
        void* p = nullptr;
        if (dc) bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, NULL, 0);
        if (!bm) return;
        px = (uint32_t*)p;
        old = SelectObject(dc, bm);
        SetGraphicsMode(dc, GM_ADVANCED);
        XFORM m = { (FLOAT)s.x, 0, 0, (FLOAT)s.y, 0, 0 };
        SetWorldTransform(dc, &m);
    }
    ~Canvas()
    {
        if (old) SelectObject(dc, old);
        if (bm) DeleteObject(bm);
        if (dc) DeleteDC(dc);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    /* An opaque painting, shown at one strength. */
    void solid(int alpha)
    {
        GdiFlush();
        for (int i = 0, n = w * h; i < n; i++) {
            const uint32_t c = px[i];
            const uint32_t r = ((c >> 16) & 255) * alpha / 255, g = ((c >> 8) & 255) * alpha / 255, b = (c & 255) * alpha / 255;
            px[i] = (uint32_t)alpha << 24 | r << 16 | g << 8 | b;
        }
    }
};

}  // namespace gt5p_note
