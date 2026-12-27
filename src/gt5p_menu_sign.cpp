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
