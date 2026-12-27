/* Messages over the game in the Modern menu's look (gt5p_menu_sign.cpp). */
#pragma once
#include <windows.h>
#include <stdint.h>
#include <vector>

extern "C" extern volatile LONG g_gt5p_menu_shown;   /* the Modern page is over the game: nothing else in its corner */

/* The Modern style is chosen (System > Menus > Menu style). */
bool gt5p_menu_modern();
/* The launcher's typeface for GDI, by name; Segoe UI when it cannot be had. */
const wchar_t* gt5p_menu_gdi_font(bool medium);

/* Paints `text` for a picture `bh` pixels high (`ax`: the factor across). False: the Original style, or no Direct2D;
 * the caller then draws its own. tick: done, else a state (the game's speed). One thread only. */
bool gt5p_menu_sign(const wchar_t* text, bool tick, int bh, double ax, std::vector<uint32_t>& px, int& w, int& h);
