/* Messages over the game ("Picture saved", "Speed 2x") in the look of the F1 page's Modern style: a dark plate, the
 * launcher's letters. Follows the page's style (GT5P_MENU_STYLE), live. */
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gt5p_menu_sign.h"
#include <memory>
#include <string.h>
#include "gt5p_menu_modern.h"
#include "gt5p_menu_prep.h"
#include "gt5p_settings.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")

extern "C" volatile LONG g_gt5p_menu_shown = 0;
extern "C" volatile LONG g_gt5p_menu_style = -1;   /* the page's choice; -1: as the settings file says */

bool gt5p_menu_modern()
{
    const LONG style = g_gt5p_menu_style;
    return (style < 0 ? gt5p_settings().menu_style : style) != 0;
}

const wchar_t* gt5p_menu_gdi_font(bool medium)
{
    static const bool there = [] {
        int n = 0;
        for (int id : { 201, 202 }) {
            const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
            const HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
            DWORD count = 0;
            n += g && AddFontMemResourceEx(LockResource(g), SizeofResource(nullptr, r), nullptr, &count) && count;
        }
        return n == 2;
    }();
    return !there ? L"Segoe UI" : medium ? L"PT5 Archivo Medium" : L"PT5 Archivo Text";
}

bool gt5p_menu_sign(const wchar_t* text, bool tick, int bh, double ax, std::vector<uint32_t>& px, int& w, int& h)
{
    using namespace gt5p_menu;
    struct State { Shared2D shared; Canvas c{shared}; Sheet sheet; };
    static std::unique_ptr<State> s;
    static bool failed = false;
    if (failed || !gt5p_menu_modern() || bh <= 0) return false;
    if (!s) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        s = std::make_unique<State>();
        if (!s->shared.make()) { s.reset(); failed = true; return false; }
    }
    const float sy = std::max(bh / 720.f, 1.f), sx = sy * (float)ax, units = message_width(s->c, text);
    w = (int)(units * sx + .5f); h = (int)(44 * sy + .5f);
    if (!s->sheet.size(s->shared, s->c, (unsigned)w, (unsigned)h)) { failed = true; return false; }
    px.resize((size_t)w * h);
    return s->sheet.paint(sx, sy, [&] { s->c.rt->Clear(D2D1::ColorF(0, 0)); message(s->c, text, units, tick); },
                          [&](const void* p) { memcpy(px.data(), p, px.size() * 4); });
}

namespace {
struct Prep { gt5p_menu::Shared2D shared; gt5p_menu::Canvas c{shared}; gt5p_menu::Sheet sheet; std::wstring shown; };
std::unique_ptr<Prep> s_prep;
}
void gt5p_menu_prep_end() { s_prep.reset(); }
int gt5p_menu_prep(const PrepPage& page, int w, int h, std::vector<uint32_t>& px, int& from)
{
    using namespace gt5p_menu;
    static bool failed = false;
    if (failed || w <= 0 || h <= 0) return -1;
    if (!s_prep) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        s_prep = std::make_unique<Prep>();
        if (!s_prep->shared.make()) { s_prep.reset(); failed = true; return -1; }
    }
    Prep& s = *s_prep;
    /* A narrow window: as wide as 960 units, and taller. */
    const float u = std::min(h / 720.f, w / 960.f), W = w / u, H = h / u;
    const bool whole = !s.sheet.rt || s.sheet.w != (unsigned)w || s.sheet.h != (unsigned)h || px.size() != (size_t)w * h;
    const std::wstring now = page.text + L"|" + page.step + L"|" + page.count + L"|" + page.left + L"|" + page.key + L"|" + page.foot + L"|" + std::to_wstring(page.glyphs) +
                             L"|" + std::to_wstring((int)(page.done * w)) + L"|" + std::to_wstring((int)(page.done * 100));
    if (!whole && now == s.shown) return 0;
    if (!s.sheet.size(s.shared, s.c, (unsigned)w, (unsigned)h)) { failed = true; return -1; }
    px.resize((size_t)w * h);
    from = whole ? 0 : std::clamp((int)((H - 720 + kPrepTop) * u), 0, h - 1);
    const bool ok = s.sheet.paint(u, u, [&] {
        if (from) s.c.rt->PushAxisAlignedClip({0, from / u, W, H}, D2D1_ANTIALIAS_MODE_ALIASED);
        prep(s.c, page, W, H);
        if (from) s.c.rt->PopAxisAlignedClip();
    }, [&](const void* p) { memcpy(px.data() + (size_t)from * w, (const uint32_t*)p + (size_t)from * w, (size_t)(h - from) * w * 4); });
    if (!ok) { failed = true; return -1; }
    s.shown = now;
    return 1;
}
