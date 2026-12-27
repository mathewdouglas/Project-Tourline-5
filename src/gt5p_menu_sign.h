/* Messages over the game in the Modern menu's look (gt5p_menu_sign.cpp). */
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string>
#include <vector>

extern "C" extern volatile LONG g_gt5p_menu_shown;   /* the Modern page is over the game: nothing else in its corner */

/* The Modern style is chosen (System > Menus > Menu style). */
bool gt5p_menu_modern();
/* The launcher's typeface for GDI, by name; Segoe UI when it cannot be had. */
const wchar_t* gt5p_menu_gdi_font(bool medium);

/* Paints `text` for a picture `bh` pixels high (`ax`: the factor across). False: the Original style, or no Direct2D;
 * the caller then draws its own. tick: done, else a state (the game's speed). One thread only. */
bool gt5p_menu_sign(const wchar_t* text, bool tick, int bh, double ax, std::vector<uint32_t>& px, int& w, int& h);

/* The "Preparing shaders" page (gt5p_menu_prep.h). key: what Enter and the lower face button do, empty when they do
 * nothing. glyphs: whose button is shown, 1 PlayStation, 2 Xbox, 3 Nintendo, 4 the keyboard's Enter. */
struct PrepPage {
    std::wstring text, step, count, left, key, foot;
    double done = 0;
    int glyphs = 4;
    std::wstring assets = L"assets";
};
/* Paints the page w x h pixels large into px, top row first. 1: painted, the rows from `from` on changed; 0: as it was;
 * -1: no Direct2D, the caller draws its own. One thread only, the one of gt5p_menu_sign. */
int gt5p_menu_prep(const PrepPage& page, int w, int h, std::vector<uint32_t>& px, int& from);
void gt5p_menu_prep_end();   /* gives its memory back */
