/* The race display, part by part: move it, change its size, leave it out.
 *
 * GT5's race display is a page of its menu system ("OnboardMeterRoot"): one widget for each of the map, the dials, the tires,
 * the fuel, the times and so on. A widget has, apart from its place, a shift and a size factor around a centre of its own, which
 * the page leaves alone (the last lap's is a little smaller from the start). Those are what this writes: the game's own layout,
 * its animations and what it shows and hides stay as they are, and taking a change back restores it exactly.
 *
 * The page's first widget is a race display's own class, drawn every picture through its class's list of functions. That
 * function is taken over (no change to the lifted code): it finds the page as its parent, the parts by their names, writes what
 * the player has chosen and goes on. The names are the same in 01.04 and 02.11.
 *
 * "race_display" in config/targets.json: the function, then a widget's fields: first child, shift, size factor, centre, the word
 * with the "has changed" bit, that bit, place (x, y, width, height), and where the text is from its name's record: 8 bytes in
 * (01.04), or 0 for through the pointer at +4 (02.11), the word and bit for "shown", and the word and bit that say it was changed
 * (0: not needed).
 *
 * The second map is a copy made while the game still has the first one hidden, and the game knows nothing of it: it is shown and
 * hidden with the first.
 *
 * GT5P_HUD = "map:x,y,size,show;tires:..." (pixels of a 1920x1080 page away from the usual place, percent, 0 hides). Unset: the
 * game's display, nothing is written. GT5P_HUD_EDIT=0: not hooked at all. GT5P_HUD_DBG=1: one line with the parts found; 2: now and then the whole page,
 * every widget with its place. */
#include "gt5p_hud.h"
#include "gt5p_hud_text.h"
#include "gt5p_script_patch.h"
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_vm_check.h"

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t function_table_count;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
}

#ifndef GT5P_HUD_AT
#define GT5P_HUD_AT 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
#endif

namespace {
constexpr uint32_t kAt[13] = { GT5P_HUD_AT };
constexpr uint32_t kFirst = kAt[1], kShift = kAt[2], kSize = kAt[3], kCentre = kAt[4], kChanged = kAt[5], kBit = kAt[6],
                   kPlace = kAt[7], kText = kAt[8], kShown = kAt[9], kShownBit = kAt[10], kTold = kAt[11], kToldBit = kAt[12];
constexpr uint32_t kName = 0x18, kParent = 0x48, kNext = 0x50;      /* the same in both versions */

/* A part: the point it grows from (the corner or edge it sits at) and the widgets that belong to it, "container/widget". */
struct Part { float px, py; const char* widgets[6]; };
const Part kParts[GT5P_HUD_PARTS] = {     /* as kGt5pHudNames */
    { 20, 160,   { "MapClip" } },
    { 1888, 1052, { "DivWork/MapClip" } },
    { 960, 1052, { "Panel" } },                          /* the round ones; the digital ones are moved one by one below */
    { 0, 0,      { "Panel/Speedmeter" } },                /* the single dials grow from their own centre; with numbers here from that point of the panel */
    { 380, 106,  { "Panel/DigitalSpeed", "Panel/BaseCenter", "Parette/speed" } },
    { 0, 0,      { "Panel/Tachometer", "Parette/Tacho" } },
    { 0, 0,      { "Panel/Indicator", "Parette/Indicator" } },
    { 380, 106,  { "Panel/input", "Parette/Input" } },
    { 0, 0,      { "Parette/Boost" } },
    { 32, 1052,  { "Parette/Tire" } },
    { 184, 1052, { "Parette/Gas" } },
    { 960, 1066, { "Parette/Gmonitor" } },
    { 32, 32,    { "InfoLeft/RacePosition", "InfoLeft/DriftSection" } },
    { 256, 32,   { "InfoLeft/LapNumber" } },
    { 960, 204,  { "Info/Current", "Info/SectionTime", "Info/DiffTime" } },
    { 1888, 32,  { "InfoRight/TotalTime", "InfoRight/BestLap", "InfoRight/LastLap", "InfoRight/ClearTime", "InfoRight/DriftBestScore", "InfoRight/DriftTotalScore" } },
    { 1888, 591, { "InfoRight/RacerPane" } },
    { 0, 0,      { "DriverName" } },
};
/* The second map is made at the first one's place: at 75% its lower right corner goes from there to the picture's. */
constexpr float kMap2Corner[2] = { 420, 560 }, kMap2Size = 0.75f;
constexpr int kCount = GT5P_HUD_PARTS, kEach = 6;

struct Want { std::atomic<int> x{0}, y{0}, size{100}, show{1}; };
Want s_want[kCount];
std::atomic<bool> s_any{false};
void (*s_draw)(ppu_context*);

struct Wrote { uint32_t w = 0; float shift[2], size[2], by[2], to[2]; };   /* the widget's own values, and what was written */
Wrote s_wrote[kCount][kEach];                                               /* the drawing thread only */

uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
float rf(uint32_t a) { const uint32_t v = rd(a); float f; memcpy(&f, &v, 4); return f; }
void wf(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
void set(uint32_t a, uint32_t bit, bool on) {
    if (on) InterlockedOr((volatile LONG*)(vm_base + a), (LONG)_byteswap_ulong(bit));
    else InterlockedAnd((volatile LONG*)(vm_base + a), (LONG)_byteswap_ulong(~bit));
}
bool there(uint32_t w) { return w >= 0x10000u && !(w & 3) && gt5p_vm::readable(vm_base, w, 0x200); }

bool named(uint32_t w, const char* name, size_t n) {
    uint32_t s = rd(w + kName);
    if (s < 0x10000u || !gt5p_vm::readable(vm_base, s, 8)) return false;
    s = kText ? s + kText : rd(s + 4);
    return s >= 0x10000u && gt5p_vm::readable(vm_base, s, (uint32_t)n + 1) && !memcmp(vm_base + s, name, n) && !vm_base[s + n];
}
uint32_t child(uint32_t of, const char* name, size_t n) {
    uint32_t c = rd(of + kFirst);
    for (int i = 0; i < 64 && there(c) && rd(c + kParent) == of; i++, c = rd(c + kNext))
        if (named(c, name, n)) return c;
    return 0;
}
uint32_t find(uint32_t page, const char* path) {
    const char* slash = strchr(path, '/');
    if (!slash) return child(page, path, strlen(path));
    const uint32_t box = child(page, path, (size_t)(slash - path));
    return box ? child(box, slash + 1, strlen(slash + 1)) : 0;
}

void put(int part, uint32_t w, Wrote& k, bool in_panel) {
    const Part& p = kParts[part];
    const Want& want = s_want[part];
    const bool two = part == GT5P_HUD_MAP2;
    float shift[2], size[2];
    for (int i = 0; i < 2; i++) { shift[i] = rf(w + kShift + 4 * i); size[i] = rf(w + kSize + 4 * i); }
    /* What is there and is not ours is the widget's own: a new page, or the game has set it. */
    if (k.w != w || shift[0] != k.by[0] || shift[1] != k.by[1] || size[0] != k.to[0] || size[1] != k.to[1]) {
        k.w = w;
        memcpy(k.shift, shift, sizeof shift);
        memcpy(k.size, size, sizeof size);
    }
    const auto size_of = [](const Want& v) { return v.show.load(std::memory_order_relaxed) ? v.size.load(std::memory_order_relaxed) / 100.f : 0.f; };
    const float s = size_of(want) * (two ? kMap2Size : 1.f);
    const float move[2] = { (float)want.x.load(std::memory_order_relaxed), (float)want.y.load(std::memory_order_relaxed) }, to[2] = { p.px, p.py };
    /* One of the dials: what is chosen for it, and then what is chosen for all of them together. The round ones are inside
     * the panel that is moved for all, so theirs is done by the game. */
    const bool dial = gt5p_hud_group(part) >= 0;
    const int all = dial && !in_panel ? gt5p_hud_group(part) : -1;
    const float gs = all < 0 ? 1.f : size_of(s_want[all]), ga[2] = { all < 0 ? 0 : kParts[all].px, all < 0 ? 0 : kParts[all].py };
    const float gm[2] = { all < 0 ? 0.f : (float)s_want[all].x.load(std::memory_order_relaxed), all < 0 ? 0.f : (float)s_want[all].y.load(std::memory_order_relaxed) };
    for (int i = 0; i < 2; i++) {
        const float from = two ? kMap2Corner[i] : to[i];
        if (!two && s == 1.f && move[i] == 0.f && gs == 1.f && gm[i] == 0.f) { k.by[i] = k.shift[i]; k.to[i] = k.size[i]; continue; }
        const float centre = rf(w + kPlace + 4 * i) + rf(w + kCentre + 4 * i) * rf(w + kPlace + 8 + 4 * i);
        /* What these two draw is not around their own centre, and their places are pixels in the panel (the plate's are parts of it). */
        const bool point = !dial || (in_panel && to[0] != 0.f && rf(w + kPlace + 8) > 1.5f);
        const float own = point ? to[i] + s * (centre + k.shift[i] - from) + move[i] : centre + k.shift[i] + move[i];
        k.by[i] = ga[i] + gs * (own - ga[i]) + gm[i] - centre;
        k.to[i] = k.size[i] * s * gs;
    }
    if (shift[0] == k.by[0] && shift[1] == k.by[1] && size[0] == k.to[0] && size[1] == k.to[1]) return;
    for (int i = 0; i < 2; i++) { wf(w + kShift + 4 * i, k.by[i]); wf(w + kSize + 4 * i, k.to[i]); }
    set(w + kChanged, kBit, true);
}

void show_as(uint32_t w, uint32_t other) {
    const bool on = (rd(other + kShown) & kShownBit) != 0;
    if (((rd(w + kShown) & kShownBit) != 0) == on) return;
    set(w + kShown, kShownBit, on);
    if (kTold) set(w + kTold, kToldBit, true);
}

/* GT5P_HUD_DBG=2 */
void tell(uint32_t of, int deep) {
    uint32_t c = rd(of + kFirst);
    for (int i = 0; i < 64 && there(c) && rd(c + kParent) == of; i++, c = rd(c + kNext)) {
        char name[40] = "?";
        uint32_t s = rd(c + kName);
        if (s >= 0x10000u && gt5p_vm::readable(vm_base, s, 8)) {
            s = kText ? s + kText : rd(s + 4);
            if (s >= 0x10000u && gt5p_vm::readable(vm_base, s, 40)) { memcpy(name, vm_base + s, 39); name[39] = 0; }
        }
        fprintf(stderr, "[hud]%*s%s %s %.0f,%.0f %.0fx%.0f centre %.2f,%.2f size %.2f shift %.0f,%.0f\n", 2 + 2 * deep, "", name, rd(c + kShown) & kShownBit ? "+" : "-",
                rf(c + kPlace), rf(c + kPlace + 4), rf(c + kPlace + 8), rf(c + kPlace + 12), rf(c + kCentre), rf(c + kCentre + 4), rf(c + kSize), rf(c + kShift), rf(c + kShift + 4));
        if (deep < 5) tell(c, deep + 1);
    }
}

/* r3 the page's first widget. */
void draw_hook(ppu_context* c) {
    const uint32_t me = (uint32_t)c->gpr[3];
    static bool was;                                        /* one more time after the last change is taken back */
    const bool any = s_any.load(std::memory_order_relaxed) || gt5p_script_has_second_map();
    if ((any || was) && there(me)) {
        const uint32_t page = rd(me + kParent);
        if (there(page) && rd(page + kFirst) == me) {
            was = any;
            for (int i = 0; i < kCount; i++)
                for (int j = 0; j < kEach && kParts[i].widgets[j]; j++) {
                    const uint32_t w = find(page, kParts[i].widgets[j]);
                    if (w) put(i, w, s_wrote[i][j], !strncmp(kParts[i].widgets[j], "Panel/", 6)); else s_wrote[i][j].w = 0;
                    if (w && i == GT5P_HUD_MAP2 && s_wrote[0][0].w) show_as(w, s_wrote[0][0].w);      /* 0: the first map */
                }
            static uint32_t told;
            static const bool dbg = [] { const char* e = getenv("GT5P_HUD_DBG"); return e && e[0] >= '1'; }();
            if (dbg && told != page) {
                told = page;
                fprintf(stderr, "[hud] page %08X:", page);
                for (int i = 0; i < kCount; i++)
                    for (int j = 0; j < kEach && kParts[i].widgets[j]; j++) fprintf(stderr, " %s=%08X", kParts[i].widgets[j], s_wrote[i][j].w);
                fprintf(stderr, "\n");
            }
        }
    }
    static const bool whole = [] { const char* e = getenv("GT5P_HUD_DBG"); return e && e[0] == '2'; }();
    static unsigned seen;
    if (whole && seen++ % 1800 == 300 && there(me) && there(rd(me + kParent))) { fprintf(stderr, "[hud] page:\n"); tell(rd(me + kParent), 0); }
    s_draw(c);
}
}

bool gt5p_hud_available(void) { return s_draw != nullptr; }
void gt5p_hud_read(const char* text) {
    GT5PHud h;
    h.read(text);
    bool any = false;
    for (int i = 0; i < kCount; i++) {
        const GT5PHudPart& p = h.part[i];
        s_want[i].x = p.x; s_want[i].y = p.y; s_want[i].size = p.size; s_want[i].show = p.show;
        any |= !(p == GT5PHud::usual(i));
    }
    s_any.store(any);
    gt5p_script_second_map(s_draw && h.part[GT5P_HUD_MAP2].show);
}
void gt5p_hud_install(void) {
    const char* e = getenv("GT5P_HUD_EDIT");
    if (!kAt[0] || (e && e[0] == '0')) return;
    for (uint64_t i = 0; i < function_table_count; i++) if (function_table[i].addr == kAt[0]) s_draw = function_table[i].func;
    if (!s_draw) return;
    gt5p_hud_read(getenv("GT5P_HUD"));
    ppu_register_function(kAt[0], draw_hook);
}
