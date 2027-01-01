/* The player's race display as text: "map:x,y,size,show;tires:..." with the parts that are not the game's own.
 * Used by gt5p_hud.cpp, the settings and scripts/test/race_display.py; nothing here touches the game. */
#pragma once
#include <stdio.h>
#include <string.h>
#include <string>

enum { GT5P_HUD_PARTS = 18, GT5P_HUD_MAP2 = 1, GT5P_HUD_DIALS = 2, GT5P_HUD_DIAL_PARTS = 6, GT5P_HUD_NAMES = 17 };   /* the names stay over their cars: only shown or not */
struct GT5PHudName { const char* key; const wchar_t* label; };
inline const GT5PHudName kGt5pHudNames[GT5P_HUD_PARTS] = {
    { "map", L"Course map" }, { "map2", L"Map of the whole track" }, { "dials", L"Dials, all together" },
    { "speedo", L"Dials: round speedometer" }, { "speed", L"Dials: speed in numbers" }, { "revs", L"Dials: rev counter" },
    { "gear", L"Dials: gear and lights" }, { "pedals", L"Dials: pedals" }, { "boost", L"Dials: boost" },
    { "tires", L"Tires" }, { "fuel", L"Fuel" }, { "gforce", L"G-force" },
    { "position", L"Position" }, { "lap", L"Lap" }, { "time", L"Lap time, middle" }, { "totals", L"Times, right" },
    { "drivers", L"List of drivers" }, { "names", L"Names over cars" },
};
/* The part that one of the dials moves with besides its own settings; -1: none. */
inline int gt5p_hud_group(int part) { return part > GT5P_HUD_DIALS && part <= GT5P_HUD_DIALS + GT5P_HUD_DIAL_PARTS ? GT5P_HUD_DIALS : -1; }
/* The second map is ours (gt5p_script_patch.cpp) and left out until the player asks for it.
 * x, y: pixels of the game's 1920x1080 page away from the usual place; size: percent; show: 0 leaves it out. */
struct GT5PHudPart {
    int x = 0, y = 0, size = 100, show = 1;
    bool operator==(const GT5PHudPart&) const = default;
};
struct GT5PHud {
    GT5PHudPart part[GT5P_HUD_PARTS];
    static GT5PHudPart usual(int i) { GT5PHudPart p; p.show = i != GT5P_HUD_MAP2; return p; }
    GT5PHud() { read(""); }
    static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
    void read(const char* text) {
        for (int i = 0; i < GT5P_HUD_PARTS; i++) {
            GT5PHudPart v = usual(i);
            const size_t n = strlen(kGt5pHudNames[i].key);
            for (const char* p = text ? text : ""; *p;) {
                const char* end = strchr(p, ';');
                if (!strncmp(p, kGt5pHudNames[i].key, n) && p[n] == ':') {
                    GT5PHudPart r;
                    if (sscanf(p + n + 1, "%d,%d,%d,%d", &r.x, &r.y, &r.size, &r.show) >= 2) v = r;
                }
                if (!end) break;
                p = end + 1;
            }
            part[i].x = within(v.x, -1920, 1920); part[i].y = within(v.y, -1080, 1080);
            part[i].size = within(v.size, 25, 300); part[i].show = v.show != 0;
            if (i == GT5P_HUD_NAMES) { part[i].x = part[i].y = 0; part[i].size = 100; }
        }
    }
    std::string text() const {
        std::string s; char b[64];
        for (int i = 0; i < GT5P_HUD_PARTS; i++) {
            const GT5PHudPart& p = part[i];
            if (p == usual(i)) continue;
            snprintf(b, sizeof b, "%s%s:%d,%d,%d,%d", s.empty() ? "" : ";", kGt5pHudNames[i].key, p.x, p.y, p.size, p.show);
            s += b;
        }
        return s;
    }
};
