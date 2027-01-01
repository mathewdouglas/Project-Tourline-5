/* The F1 page's Modern style: what it looks like and how it moves. Drawn with the launcher's Direct2D helpers
 * (launcher/ui/draw.h) into a picture that holds only the words; the renderer moves the game's own picture aside and
 * darkens it under them (rsx_d3d12_overlay_stage).
 *
 * It knows nothing about settings: gt5p_settings_ui.cpp fills a Host, which lists the rows of a page and carries out
 * what the player does. scripts/test/menu_modern.py draws every page without the game.
 * Units: 720 to the picture's height, as the page's first style. Everything runs on one thread. */
#pragma once
#include "../launcher/ui/draw.h"
#include <algorithm>
#include <functional>
#include "rsx_stage.h"
#include "gt5p_fine_step.h"

namespace gt5p_menu {
using namespace ui;

enum class Kind { list, onoff, key, wheel, text, action };
struct Row {
    Kind kind = Kind::list;
    std::wstring name, sub, help;
    std::wstring state;                    /* what really runs now, under the help */
    std::wstring value;                    /* a key's name, typed text, or what to show instead of the choice */
    std::vector<std::wstring> choices;
    int at = 0, def = 0;                   /* chosen; as the game or the port sets it */
    int many = 0;                          /* hundreds of choices, a slider: how many; `choices` are then the first, the chosen, the usual and the last */
    int count() const { return many ? many : (int)choices.size(); }
    std::wstring chosen() const { const int k = many ? 1 : at; return k < (int)choices.size() ? choices[k] : L""; }
    bool on = false, slider = false, cell = false, unset = false, waiting = false, see = false;
    bool restart = false, changed = false; /* counts after a restart; was changed since the start */
    char load = 0;
    std::wstring needs, locked;            /* "Ray tracing": does nothing until that is on; the variable that wins */
    std::wstring verb;                     /* what A does */
    char symbol = 0;                       /* a key row's own button */
};
struct Host {
    std::function<std::vector<Row>(int page, int group)> rows;
    std::function<std::vector<std::wstring>(int page)> groups;
    std::vector<std::wstring> pages;
    std::function<void(int row)> act;              /* A on a switch, key, wheel button, text or action */
    std::function<void(int row, int choice)> choose;
    std::function<void(int row)> clear, invert;    /* wheel buttons and pedals */
    std::function<void()> cancel, close, restart;
    std::function<int()> pending;
    std::function<bool(float (&)[4])> wheel;       /* steering -1..1, throttle, brake, clutch */
    std::function<std::wstring()> wheel_name;
};
struct Question { std::wstring title, text, yes, no; std::function<void()> f; };
enum class View { closed, menu, peek, ask };

struct Menu {
    Shared2D shared;
    Canvas c{shared};
    Host host;
    std::wstring assets = L"assets";
    int glyphs = 1;                        /* 1 PlayStation, 2 Xbox, 3 Nintendo, 4 keyboard */
    View view = View::closed, after = View::closed;
    Question q; int qsel = 0;
    int page = 0; std::map<int, int> group; std::map<std::pair<int, int>, int> focus;
    std::wstring fps, note, note_key;
    bool dirty = true;

    /* ---- where the player is ---- */
    int groups() const { return (int)host.groups(page).size(); }
    int group_now() { return std::clamp(group[page], 0, std::max(0, groups() - 1)); }
    std::vector<Row> rows() { return host.rows(page, group_now()); }
    int& at() { return focus[{page, group_now()}]; }
    void place(int p, int g, int r) { page = p; group[p] = g; focus[{p, g}] = r; dirty = true; }
    std::wstring where() { return std::to_wstring(page) + L"/" + std::to_wstring(group_now()) + L"/" + std::to_wstring(at()); }
    void say(std::wstring t) { note = std::move(t); note_key = where(); dirty = true; }
    void show(View v) {
        if (v == view) return;
        if (v == View::menu && view == View::closed) info_key.clear();
        view = v; grab = false; dirty = true;
    }
    void ask(Question question) { q = std::move(question); qsel = 0; after = view == View::ask ? after : view; show(View::ask); }
    void answer(int k) {
        const auto f = k == 1 || q.yes.empty() ? q.f : nullptr;   /* only something to read: f follows it */
        show(after);
        if (f) f();
    }
    /* What the renderer does with the game's picture meanwhile. */
    RsxOverlayStage stage() const {
        RsxOverlayStage s{};
        if (view == View::menu) { s.left = .408f; s.up = .09f; s.side = s.low = 1; }
        else if (view == View::ask) { s.ask = 1; s.all = q.text.size() > 120 ? .7f : .22f; }
        return s;
    }

    /* ---- buttons: a down, b right, x left, y top, l r the page, L R the group, u d < > ---- */
    void press(char k) {
        dirty = true;
        if (view == View::closed) return;
        if (view == View::ask) {
            if (k == 'a') answer(qsel); else if (k == 'b') answer(0);
            else if (strchr("<>ud", k) && !q.yes.empty()) qsel ^= 1;
            return;
        }
        auto R = rows();
        if (R.empty()) { if (k == 'b') host.close(); else if (k == 'l' || k == 'r') next_page(k == 'l' ? -1 : 1); return; }
        int& i = at(); i = std::clamp(i, 0, (int)R.size() - 1);
        const Row& r = R[i];
        for (const auto& each : R) if (each.waiting) { if (k == 'b') host.cancel(); return; }
        if (view == View::peek) {
            if (k == 'x' || k == 'b') show(View::menu);
            else if (k == '<' || k == '>') step(i, r, k == '<' ? -1 : 1);
            else if (k == 'a') step(i, r, 1);
            return;
        }
        const int n = (int)R.size();
        switch (k) {
        case 'u': case 'd': {
            const int d = k == 'u' ? -1 : 1;
            int to = i + d;
            if (r.cell) {                  /* two columns */
                to = i + 2 * d;
                if (to < 0 || to >= n || !R[to].cell) {
                    int f = 0, l = n - 1; while (!R[f].cell) ++f; while (!R[l].cell) --l;
                    to = d < 0 ? (f ? f - 1 : n - 1) : l + 1 < n ? l + 1 : 0;
                }
            }
            i = (to + n) % n; break;
        }
        case 'U': case 'D': i = std::clamp(i + (k == 'U' ? -6 : 6), 0, n - 1); break;
        case '<': case '>':
            if (r.cell) { int f = 0; while (!R[f].cell) ++f; const int to = (i - f) & 1 ? i - 1 : i + 1; if (to < n && R[to].cell) i = to; }
            else step(i, r, k == '<' ? -1 : 1);
            break;
        case 'l': next_page(-1); break;
        case 'r': next_page(1); break;
        case 'L': next_group(-1); break;
        case 'R': next_group(1); break;
        case 'a': if (r.kind == Kind::list) step(i, r, 1); else host.act(i); break;
        case 'b': host.close(); break;
        case 'x': if (r.see) show(View::peek); else if (r.kind == Kind::wheel) host.clear(i); break;
        case 'X': if (r.kind == Kind::wheel) host.clear(i); break;
        case 'I': if (r.kind == Kind::wheel) host.invert(i); break;
        case 'y': if (host.pending()) host.restart(); break;
        }
    }
    void step(int i, const Row& r, int d) {
        if (r.kind == Kind::onoff) host.act(i);
        else if (r.kind == Kind::list && !r.choices.empty()) {
            const int n = r.count();
            if (!r.many) host.choose(i, (r.at + d + n) % n);
            else if (const int to = fine.go(page * 10000 + group_now() * 100 + i, r.at, r.def, n, d, GetTickCount64()); to != r.at) host.choose(i, to);
        }
        dirty = true;
    }
    Gt5pFineStep fine;
    void next_page(int d) { const int n = (int)host.pages.size(); page = (page + d + n) % n; }
    void next_group(int d) { const int n = groups(); if (n > 1) group[page] = (group_now() + d + n) % n; }

    /* ---- the mouse, in units ---- */
    float mouse_x = -1, mouse_y = -1;
    bool grab = false; Rect track; int track_n = 0, track_row = 0;
    struct Hit { Rect r; std::function<void()> f; };
    std::vector<Hit> hits; int foot_hit = 0;
    bool over(const Rect& r) const { return r.has(mouse_x, mouse_y); }
    void hit(const Rect& r, std::function<void()> f) { hits.push_back({r, std::move(f)}); }
    int hover() const { for (size_t i = hits.size(); i-- > 0;) if (over(hits[i].r)) return (int)i; return -1; }
    void mouse(float x, float y) {
        const int was = hover(); mouse_x = x; mouse_y = y;
        if (hover() != was) dirty = true;
        if (grab) drag();
    }
    void click() {
        const int i = hover(); if (i < 0) return;
        bool waiting = false; if (view == View::menu) for (const auto& r : rows()) waiting = waiting || r.waiting;
        if (waiting && i < foot_hit) host.cancel(); else { const auto f = hits[i].f; f(); }
        dirty = true;
    }
    void release() { grab = false; }
    void drag() {
        const int n = track_n - 1; if (n < 1) return;
        int to = (int)std::lround(std::clamp((mouse_x - track.x) / track.w, 0.f, 1.f) * n);
        const auto R = rows();
        if (track_row < (int)R.size() && R[track_row].many && std::abs(to - R[track_row].def) <= n / 200) to = R[track_row].def;   /* the usual value is easy to hit */
        if (track_row < (int)R.size() && R[track_row].at != to) { host.choose(track_row, to); dirty = true; }
    }
    void wheel(float notches) { if (view != View::menu) return; scroll_free = true; scroll_to -= notches * 100; dirty = true; }

    /* ---- motion ---- */
    bool animate = true, moving = false, fresh = true;
    double now = 0; float dt = 0;
    float menu_in = 0, peek_in = 0, ask_in = 0, info_in = 1, hl[4]{}, tab[2]{}, sub[2]{}, scroll = 0, scroll_to = 0;
    bool scroll_free = false;
    int last_row = -1;
    std::map<std::wstring, float> knobs;
    std::wstring info_key, list_key;
    float info_end = 0;                    /* where the words on the left ended (tests) */
    void go_to(float& v, float target, float tau = .055f) {
        if (!animate || fresh) { v = target; return; }
        v += (target - v) * (1 - std::exp(-dt / tau));
        if (std::fabs(target - v) < .002f * std::max(1.f, std::fabs(target))) v = target; else moving = true;
    }

    /* ---- drawing ---- */
    static constexpr float kFoot = 52, kTop = 66, kEdge = 34, kList = 678;
    static constexpr Style kBody{Face::text, 15.5f, 22.5f}, kRow{Face::medium, 16, 23}, kVal{Face::text, 16, 20}, kTab{Face::medium, 16, 23},
                           kGroup{Face::medium, 15.5f, 23}, kSmallest{Face::text, 14, 20}, kKey{Face::medium, 14.5f, 20}, kFootText{Face::text, 14.5f, 21},
                           kNumber{Face::title, 26, 32}, kAsk{Face::title, 46, 50}, kAskText{Face::text, 17, 25}, kAskButton{Face::title, 18, 26};
    static constexpr Color kAmber = hex(0xffc34d), kDot = hex(0xffb000), kText1 = hex(0xbfc2c7), kOff = hex(0x7b7e84);
    const wchar_t* symbol_name(char k, int kind) const { return button_name(k, kind); }
    static const wchar_t* button_name(char k, int kind) {
        static const wchar_t* const names[4][8] = {
            {L"playstation_button_color_cross", L"playstation_button_color_circle", L"playstation_button_color_square", L"playstation_button_color_triangle",
             L"playstation_trigger_l1_alternative", L"playstation_trigger_r1_alternative", L"playstation_trigger_l2_alternative", L"playstation_trigger_r2_alternative"},
            {L"xbox_button_color_a", L"xbox_button_color_b", L"xbox_button_color_x", L"xbox_button_color_y", L"xbox_lb", L"xbox_rb", L"xbox_lt", L"xbox_rt"},
            {L"switch_button_b", L"switch_button_a", L"switch_button_y", L"switch_button_x", L"switch_button_l", L"switch_button_r", L"switch_button_zl", L"switch_button_zr"},
            {L"keyboard_enter", L"keyboard_escape", L"keyboard_x", L"keyboard_y", L"keyboard_q", L"keyboard_e", L"keyboard_z", L"keyboard_c"}};
        static const char order[] = "abxylrLR";
        const char* at = strchr(order, k);
        return k == 'I' ? L"keyboard_i" : names[std::clamp(kind, 1, 4) - 1][at ? at - order : 0];
    }
    void symbol(char k, float cx, float cy, float size, float a = 1, int kind = 0) {
        c.symbol(assets + L"\\glyphs\\kenney", symbol_name(k, kind ? kind : glyphs), cx - size / 2, cy - size / 2, size, a);
    }
    void toggle(const std::wstring& key, float x, float cy, bool on) {
        auto [it, first] = knobs.try_emplace(key, on ? 1.f : 0.f);
        if (!first) go_to(it->second, on ? 1.f : 0.f, .05f);
        const float t = it->second;
        c.fill({x, cy - 11.5f, 40, 23}, white(.2f * (1 - t)), 11.5f);
        c.fill({x, cy - 11.5f, 40, 23}, hex(0x0055ff, t), 11.5f);
        c.circle(x + 11.5f + t * 17, cy, 8.5f, white(1));
    }
    void arrow(const Rect& r, int d) {
        if (over(r)) c.fill(r, white(.14f), 6);
        const float x = r.x + r.w / 2, y = r.y + r.h / 2, s = 2.5f * d;
        c.line(x - s, y - 5, x + s, y, kInk, 1.8f); c.line(x + s, y, x - s, y + 5, kInk, 1.8f);
    }
    /* A row's value with its arrows, ending at right. Returns how far to the left it goes. */
    float value(const Row& r, int i, float right, float cy, bool chosen, bool live) {
        const std::wstring t = r.value.empty() ? r.chosen() : r.value;
        const int n = r.count();
        const float vr = right - 20, w = c.width(t, kVal);
        const Color ink = !r.needs.empty() ? kOff : chosen ? kInk : hex(0xcfd1d4);
        const bool marks = chosen && (r.slider || n <= 10);
        c.text(t, kVal, vr, marks ? cy - 4 : cy, ink, 4000, Align::right);
        if (!chosen) return vr - w;
        float aw = w;
        if (r.slider) {
            const float x = vr - 104, k = n > 1 ? (float)r.at / (n - 1) : 0; aw = std::max(w, 104.f);
            c.fill({x, cy + 11.5f, 104, 2}, white(.28f), 1); c.fill({x + 104 * k - 5, cy + 9.5f, 10, 6}, kInk, 3);
        } else if (marks) {
            aw = std::max(w, n * 14.f - 3);
            for (int k = 0; k < n; ++k) c.fill({vr - (n - k) * 14.f + 3, cy + 11.5f, 11, 2}, k == r.at ? kInk : white(.28f), 1);
        }
        const Rect a{vr - aw - 34, cy - 17, 26, 34}, b{vr + 4, cy - 17, 26, 34};
        arrow(a, -1); arrow(b, 1);
        if (live) for (int d : {-1, 1}) hit(d < 0 ? a : b, [this, i, r, d] { step(i, r, d); });
        return a.x;
    }
    void key_cap(const Row& r, float right, float cy, float max) {
        const std::wstring t = r.waiting && r.kind != Kind::text ? (r.kind == Kind::key ? L"Press a key" : r.value) : r.value;
        const float w = std::min(c.width(t, kKey), max - 20);
        if (r.unset && !r.waiting) { c.text(t, kSmallest, right - 9, cy, kDim, max, Align::right); return; }
        const Rect b{right - std::max(30.f, w + 18), cy - 14, std::max(30.f, w + 18), 28};
        if (r.waiting) c.fill(b, kInk, 6);
        else { c.fill(b, white(.1f), 6); c.frame(b, white(.14f), 6, 1); c.fill({b.x + 4, b.bottom() - 2, b.w - 8, 1.5f}, hex(0, .3f)); }
        c.text(t, kKey, b.x + b.w / 2, cy, r.waiting ? kBack : kInk, max - 18, Align::center);
    }
    void tabs(const std::vector<std::wstring>& names, int chosen, float x, float cy, char l, char r, const Style& st, float pad, float (&bar)[2],
              float under, const Color& rest, std::function<void(int)> f) {
        symbol(l, x + 13, cy, 26, .88f); x += 30;
        for (int i = 0; i < (int)names.size(); ++i) {
            const float w = c.width(names[i], st) + 2 * pad; const Rect b{x, cy - 25, w, 50};
            c.text(names[i], st, x + pad, cy, i == chosen || over(b) ? kInk : rest);
            if (i == chosen) { go_to(bar[0], x + pad); go_to(bar[1], w - 2 * pad); }
            hit(b, [f, i] { f(i); });
            x += w + 2;
        }
        c.fill({bar[0], cy + under, bar[1], 2}, kInk, 1);
        symbol(r, x + 13, cy, 26, .88f);
    }
    struct Key { char symbol; std::wstring label; std::function<void()> f; };
    float keys(const std::vector<Key>& all, float x, float cy, const Style& st) {
        for (const auto& k : all) {
            const float w = c.width(k.label, st) + 48; const Rect r{x, cy - 18, w, 36};
            if (over(r)) c.fill(r, white(.07f), 7);
            symbol(k.symbol, x + 20, cy, 28);
            c.text(k.label, st, x + 38, cy, over(r) ? kInk : kSoft);
            hit(r, k.f); x += w + 4;
        }
        return x;
    }
    static const wchar_t* load_text(char l) {
        return l == 'g' ? L"Load on the graphics card" : l == 'c' ? L"Load on the processor" : l == 'b' ? L"Load on processor and graphics card" : L"";
    }

    void left(const Row& r, int i, float W, float H, float a) {
        const std::wstring key = where() + r.name;
        if (key != info_key) { info_key = key; info_in = 0; }
        go_to(info_in, 1, .06f);
        const float w = std::min(W - kList - 26 - kEdge - 56, 540.f);
        const std::wstring title = r.name + (r.sub.empty() ? L"" : L", " + std::wstring(1, (wchar_t)towlower(r.sub[0])) + r.sub.substr(1));
        std::vector<std::pair<std::wstring, Color>> lines;
        if (!r.locked.empty()) lines.push_back({r.locked + L" is set for this start and wins over this.", kAmber});
        if (!r.needs.empty()) lines.push_back({L"Does nothing until " + r.needs + L" is on", kDim});
        else {
            std::wstring t = load_text(r.load);
            if (r.restart) t = std::wstring(L"Changes after a restart") + (t.empty() ? L"" : L"      ") + t;
            if (!t.empty()) lines.push_back({t, r.changed ? kAmber : kDim});
        }
        if (!r.state.empty()) lines.push_back({r.state, kDim});
        if (!note.empty() && note_key == where()) lines.push_back({note, kAmber});
        const int n = r.kind == Kind::list ? r.count() : 0;
        float widest = 0; for (const auto& ch : r.choices) widest = std::max(widest, c.width(ch, kText));
        const int cols = r.slider || n <= 5 ? 1 : n > 10 && widest < w / 3 - 24 ? 3 : widest < w / 2 - 40 ? 2 : 1;
        const float line = cols == 3 ? 26.f : 30.f;
        const int per = (n + cols - 1) / cols;
        float axes[4]{}; std::wstring wheel;
        const bool bars = r.kind == Kind::wheel || (r.kind == Kind::action && r.value == L"wheel");
        const bool moves = bars && host.wheel && host.wheel(axes);
        if (bars && host.wheel_name) wheel = host.wheel_name();
        const float th = c.height(title, kHead, w), hh = c.height(r.help, kBody, w);
        float need = th + 9 + hh;
        for (const auto& l : lines) need += 7 + c.height(l.first, kSmallest, w);
        need += r.slider ? 18 + 32 + 8 + 20 + 4 + 20 : n ? 11 + per * line : 0;
        if (bars) need += 16 + (wheel.empty() ? 0 : 27) + 4 * 28;
        const float old = std::exchange(c.alpha, a * info_in);
        float y = std::max(kTop + 20, std::min(352.f, H - kFoot - 18 - need)) + 6 * (1 - info_in) + 10 * (1 - a);
        c.paragraph(title, kHead, kEdge - 1, y, w, kInk); y += th + 9;
        c.paragraph(r.help, kBody, kEdge, y, w, kText1); y += hh;
        for (const auto& l : lines) { c.paragraph(l.first, kSmallest, kEdge, y + 7, w, l.second); y += 7 + c.height(l.first, kSmallest, w); }
        if (r.slider) {
            y += 18;
            c.text(r.chosen(), kNumber, kEdge, y + 16, kInk); y += 40;
            const Rect t{kEdge, y, w, 20}; const float k = n > 1 ? (float)r.at / (n - 1) : 0, d = n > 1 ? (float)r.def / (n - 1) : 0;
            auto [it, first] = knobs.try_emplace(key + L"track", k); if (!first) go_to(it->second, k, .035f);
            c.fill({t.x, t.y + 8.5f, t.w, 3}, white(.2f), 1.5f); c.fill({t.x, t.y + 8.5f, t.w * it->second, 3}, kInk, 1.5f);
            c.fill({t.x + t.w * d - 1, t.y + 16, 2, 6}, white(.55f), 1);
            c.circle(t.x + t.w * it->second, t.y + 10, 8.8f, hex(0, .35f)); c.circle(t.x + t.w * it->second, t.y + 10, 8, white(1));
            hit({t.x - 10, t.y - 6, t.w + 20, 34}, [this, t, n, i] { grab = true; track = t; track_n = n; track_row = i; drag(); });
            y += 34;
            c.text(r.choices.front(), kSmallest, kEdge, y, kDim); c.text(r.choices.back(), kSmallest, kEdge + w, y, kDim, 4000, Align::right);
        } else if (n) {
            y += 11;
            const float cw = (w + 12) / cols;
            for (int k = 0; k < n; ++k) {
                const Rect b{kEdge - 12 + (k / per) * cw, y + (k % per) * line, cw - (cols > 1 ? 6 : 0), line}; const bool on = k == r.at;
                if (over(b)) c.fill(b, white(.07f), 7);
                c.text(r.choices[k], on ? kMedium : kText, b.x + 12, b.y + line / 2, on || over(b) ? kInk : kDim, b.w - 30);
                if (on) c.shape(shared.tick.p, cols == 1 ? b.right() - 26 : b.x + 12 + c.width(r.choices[k], kMedium) + 9, b.y + line / 2 - 6, 1, kInk, 1.8f);
                hit(b, [this, i, k] { host.choose(i, k); });
            }
        }
        if (bars) {
            y += 16;
            if (!wheel.empty()) { c.text(wheel, kSmallest, kEdge, y + 10, kSoft, w); y += 27; }
            static const wchar_t* const names[] = {L"Steering", L"Throttle", L"Brake", L"Clutch"};
            for (int k = 0; k < 4; ++k, y += 28) {
                const Rect b{kEdge + 86, y + 7, w - 86, 6};
                c.text(names[k], kSmallest, kEdge, y + 10, kDim); c.fill(b, white(.16f), 3);
                if (!moves) continue;
                const float v = k ? std::clamp(axes[k], 0.f, 1.f) * b.w : std::clamp(axes[0], -1.f, 1.f) * b.w / 2;
                const Rect f = k ? Rect{b.x, b.y, v, 6} : v < 0 ? Rect{b.x + b.w / 2 + v, b.y, -v, 6} : Rect{b.x + b.w / 2, b.y, v, 6};
                if (f.w > .5f) c.fill(f, kInk, std::min(3.f, f.w / 2));
            }
        }
        info_end = y;
        c.alpha = old;
    }

    void list(const std::vector<Row>& R, int chosen, float W, float H, float a) {
        const float slide = 40 * (1 - a), lx = W - 26 - kList + slide, lw = kList, ly = kTop + (groups() > 1 ? 54 : 8), room = H - kFoot - ly;
        const auto names = host.groups(page);
        if (names.size() > 1)
            tabs(names, group_now(), lx + 6, kTop + 25, 'L', 'R', kGroup, 12, sub, 14, kDim, [this](int g) { group[page] = g; });
        struct Box { float x, y, w, h; };
        std::vector<Box> at_; float y = 0; int col = 0;
        for (size_t i = 0; i < R.size(); ++i) {
            if (R[i].cell) { at_.push_back({col ? lw / 2 + 5 : 0, y, lw / 2 - 5, 46}); if (col || i + 1 == R.size() || !R[i + 1].cell) y += 46; col = i + 1 < R.size() && R[i + 1].cell ? !col : 0; }
            else { at_.push_back({0, y, lw, 50}); y += 50; col = 0; }
        }
        const float all = y + 10;
        const std::wstring lk = std::to_wstring(page) + L"/" + std::to_wstring(group_now());
        const bool other = lk != list_key;
        if (other) { list_key = lk; scroll = scroll_to = 0; scroll_free = false; }
        if (chosen != last_row) { last_row = chosen; scroll_free = false; }
        const Box& f = at_[chosen];
        if (!scroll_free) {
            const bool last = chosen + 1 == (int)R.size();
            if (f.y < scroll_to + (chosen ? 30 : 0)) scroll_to = f.y - (chosen ? 30 : 0);
            else if (f.y + f.h + (last ? 10 : 40) > scroll_to + room) scroll_to = f.y + f.h + (last ? 10 : 40) - room;
        }
        scroll_to = std::clamp(scroll_to, 0.f, std::max(0.f, all - room));
        if (other) scroll = scroll_to; else go_to(scroll, scroll_to, .05f);
        const float to[4] = {f.x, f.y, f.w, f.h};
        for (int k = 0; k < 4; ++k) if (other) hl[k] = to[k]; else go_to(hl[k], to[k], .042f);
        c.clip({lx - 2, ly - 2, lw + 4, room + 2});
        const Rect h{lx + hl[0], ly + hl[1] - scroll, hl[2], hl[3]};
        c.fill(h, white(.1f), 9); c.frame(h, white(.9f), 9, 1.5f);
        const float old = c.alpha;
        for (int i = 0; i < (int)R.size(); ++i) {
            const Row& r = R[i]; const Box& b = at_[i]; const Rect box{lx + b.x, ly + b.y - scroll, b.w, b.h};
            if (box.bottom() < ly || box.y > ly + room) continue;
            const bool on = i == chosen; const float cy = box.y + b.h / 2, pad = 20;
            /* rows fade where the list goes on below */
            const float end = ly + room - (box.y + b.h / 2); c.alpha = old * (all - scroll > room + 14 ? std::clamp((end + 4) / 34, 0.f, 1.f) : 1.f);
            const bool top = !i || (r.cell && i == 1 && R[0].cell);
            const int above = r.cell && i >= 2 && R[i - 2].cell ? i - 2 : i - 1;
            if (!top && !on && above != chosen) c.fill({box.x + pad, box.y, box.w - 2 * pad, 1}, white(.08f));
            float right = box.right() - pad, tx = box.x + pad;
            if (r.symbol) { symbol(r.symbol, tx + 11, cy, 26, 1, 1); tx += 34; }
            if (on || true) hit({box.x, std::max(box.y, ly), box.w, std::min(box.bottom(), ly + room) - std::max(box.y, ly)}, [this, i, on, r] {
                at() = i;
                if (on && r.kind != Kind::list && r.kind != Kind::onoff && !r.waiting) host.act(i);
            });
            switch (r.kind) {
            case Kind::onoff: {
                toggle(lk + r.name, right - 60, cy, r.on);
                hit({right - 70, cy - 20, 60, 40}, [this, i] { at() = i; host.act(i); });
                right -= 74; break;
            }
            case Kind::list: right = value(r, i, right, cy, on, true) - 14; break;
            case Kind::action: break;
            default: key_cap(r, r.cell ? right : right - 20, cy, r.cell ? 170.f : 300.f); right -= r.cell ? 100 : 200;
            }
            const float room_x = right - tx - (r.changed ? 16 : 0);
            const float w = c.text(r.name, kRow, tx, cy, !r.needs.empty() || !r.locked.empty() ? kOff : kInk, room_x);
            if (!r.sub.empty()) c.text(r.sub, kSmallest, tx + w + 9, cy + .5f, kDim, room_x - w - 9);
            else if (r.changed) c.circle(tx + w + 12, cy, 3, kDot);
        }
        c.alpha = old;
        c.unclip();
        if (all - 10 > room) {
            const float k = room / all;
            c.fill({lx + lw + 9, ly + (room - room * k) * (scroll / std::max(1.f, all - room)), 3, room * k - 6}, white(.2f), 1.5f);
        }
    }

    void menu(float W, float H, float a) {
        const float old = std::exchange(c.alpha, a);
        const float cy = kTop / 2, k = 54.f / 1048;
        for (int i = 0; i < 3; ++i) c.shape(shared.logo[i].p, kEdge - 88 * k, cy - 10.4f - 432 * k, k, i == 0 ? hex(0x0a5bff) : i == 1 ? hex(0xe60014) : kInk);
        tabs(host.pages, page, 118, cy, 'l', 'r', kTab, 15, tab, 14, hex(0xf6f6f4, .7f), [this](int p) { page = p; });
        if (!fps.empty()) {
            const float w = c.text(L"FPS", kSmallest, W - 30, cy + 1, kDim, 100, Align::right);
            c.text(fps, kRow, W - 30 - w - 7, cy, kInk, 100, Align::right);
        }
        const auto R = rows();
        if (!R.empty()) {
            int& i = at(); i = std::clamp(i, 0, (int)R.size() - 1);
            const Row& r = R[i];
            left(r, i, W, H, a);
            list(R, i, W, H, a);
            const float fy = H - kFoot / 2;
            c.fill({kEdge, H - kFoot, W - 2 * kEdge, 1}, white(.08f));
            bool waiting = false; for (const auto& each : R) waiting = waiting || each.waiting;
            std::vector<Key> ks;
            foot_hit = (int)hits.size();
            if (waiting) {
                if (r.kind == Kind::text) ks.push_back({'a', L"Keep it", [this, i] { host.act(i); }});
                ks.push_back({'b', L"Cancel", [this] { host.cancel(); }});
            }
            else {
                ks.push_back({'a', r.verb, [this] { press('a'); }});
                ks.push_back({'b', L"Close", [this] { press('b'); }});
                if (r.see) ks.push_back({'x', L"See the picture", [this] { press('x'); }});
                if (r.kind == Kind::wheel) {
                    ks.push_back({'x', L"Clear", [this] { press('X'); }});
                    if (r.load == 'p') ks.push_back({'I', L"Other direction", [this] { press('I'); }});
                }
            }
            keys(ks, 24, fy, kFootText);
            if (const int n = host.pending()) {
                const std::wstring t = L"Restart now", s = n == 1 ? L"1 change needs a restart" : std::to_wstring(n) + L" changes need a restart";
                const float w = c.width(t, kFootText) + 48, x = W - 28 - w;
                keys({{'y', t, [this] { host.restart(); }}}, x, fy, kFootText);
                const float sw = c.text(s, kFootText, x - 10, fy, kSoft, 600, Align::right);
                c.circle(x - 10 - sw - 11, fy, 3, kDot);
            }
        }
        c.alpha = old;
    }
    /* The whole picture with the chosen setting under it. */
    void peek(float W, float H, float a) {
        const auto R = rows(); if (R.empty()) return;
        const int i = std::clamp(at(), 0, (int)R.size() - 1); const Row& r = R[i];
        const float old = std::exchange(c.alpha, a), cy = H - 26 - 31 + 20 * (1 - a);
        const std::wstring back = L"Back to the menu";
        const float bw = c.width(back, kFootText) + 48, nw = c.width(r.name, kRow);
        float vw = 40; if (r.kind == Kind::list) { vw = 104; for (const auto& t : r.choices) vw = std::max(vw, c.width(t, kVal)); vw += 76; }
        const float w = 26 + nw + 34 + vw + 20 + bw + 14, x = (W - w) / 2;
        c.fill({x, cy - 31, w, 62}, hex(0x0b0c0e, .86f), 12); c.frame({x, cy - 31, w, 62}, white(.1f), 12, 1);
        c.text(r.name, kRow, x + 26, cy, kInk);
        const float right = x + 26 + nw + 34 + vw;
        if (r.kind == Kind::onoff) { toggle(L"peek" + r.name, right - 40, cy, r.on); hit({right - 50, cy - 20, 60, 40}, [this, i] { host.act(i); }); }
        else if (r.kind == Kind::list) value(r, i, right - 8, cy, true, true);
        keys({{'x', back, [this] { show(View::menu); }}}, right + 20, cy, kFootText);
        c.alpha = old;
    }
    void question(float W, float H, float a) {
        const float old = std::exchange(c.alpha, a), w = std::min(W - 2 * kEdge, 900.f);
        const float text = q.text.empty() ? 0 : c.height(q.text, kAskText, 640), title = c.height(q.title, kAsk, w);
        float y = H - 88 - 56 - 24 - text - 10 - title + 12 * (1 - a);
        c.paragraph(q.title, kAsk, kEdge - 2, y, w, kInk); y += title + 10;
        if (text) c.paragraph(q.text, kAskText, kEdge, y, 640, kSoft);
        y = H - 88 - 56 + 12 * (1 - a);
        float x = kEdge;
        for (int k = 0; k < 2; ++k) {
            const std::wstring& t = k ? q.yes : q.no; if (t.empty()) continue;
            const Rect b{x, y, std::max(190.f, c.width(t, kAskButton) + 48), 56};
            c.fill(b, k ? white(over(b) ? .2f : .13f) : over(b) ? hex(0x1a66ff) : kBlue, 10);
            c.text(t, kAskButton, b.x + 24, b.y + 28, white(1));
            if (k == qsel) c.frame(b.inset(-6), kInk, 16, 2);
            if (view == View::ask) hit(b, [this, k] { answer(k); });
            x += b.w + 16;
        }
        c.alpha = old;
    }

    /* Draws into c's target; W and H in units. True: something still moves. */
    bool draw(float W, float H, double time) {
        dt = (float)std::clamp(time - now, 0., .1); now = time; moving = false; hits.clear(); dirty = false;
        go_to(menu_in, view == View::menu ? 1.f : 0.f, view == View::menu ? .1f : .05f);
        go_to(peek_in, view == View::peek ? 1.f : 0.f, .07f);
        go_to(ask_in, view == View::ask ? 1.f : 0.f, .08f);
        c.alpha = 1;
        c.rt->Clear(D2D1::ColorF(0, 0));
        if (menu_in > .004f) menu(W, H, menu_in);
        if (view != View::menu) hits.clear();
        if (peek_in > .004f) { const size_t n = hits.size(); peek(W, H, peek_in); if (view != View::peek) hits.resize(n); }
        if (ask_in > .004f) question(W, H, ask_in);
        fresh = false;
        if (view == View::closed) {
            menu_in = menu_in > .004f ? menu_in : 0; peek_in = peek_in > .004f ? peek_in : 0; ask_in = ask_in > .004f ? ask_in : 0;
            moving = menu_in + peek_in + ask_in > 0;
        }
        return moving;
    }
    bool gone() const { return view == View::closed && menu_in + peek_in + ask_in <= 0; }
};

/* A message over the game: a dark plate as wide as its words, w x 44 units. */
inline float message_width(Canvas& c, const std::wstring& t) { return std::min(900.f, 14 + 16 + 10 + c.width(t, kMedium) + 18); }
inline void message(Canvas& c, const std::wstring& t, float w, bool tick) {
    c.fill({0, 0, w, 44}, hex(0x0b0c0e, .88f), 10); c.frame({0, 0, w, 44}, white(.1f), 10, 1);
    if (tick) c.shape(c.s.tick.p, 15, 16, 1.05f, kInk, 1.8f); else c.circle(22, 22, 3.5f, hex(0xffb000));
    c.text(t, kMedium, 40, 22, kInk, w - 54);
}

/* Pixels to draw into: 32 bits, the colour already multiplied by the strength, as the renderer takes them. */
struct Sheet {
    Ref<IWICImagingFactory> wic; Ref<IWICBitmap> bitmap; Ref<ID2D1RenderTarget> rt;
    unsigned w = 0, h = 0;
    bool size(Shared2D& s, Canvas& c, unsigned nw, unsigned nh) {
        if (rt && nw == w && nh == h) return true;
        c.target(nullptr); rt.reset(); bitmap.reset(); w = h = 0;
        if (!wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())))) return false;
        if (FAILED(wic->CreateBitmap(nw, nh, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put()))) return false;
        if (FAILED(s.d2d->CreateWicBitmapRenderTarget(bitmap.p, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), rt.put())) &&
            FAILED(s.d2d->CreateWicBitmapRenderTarget(bitmap.p, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), rt.put()))) return false;
        w = nw; h = nh;
        c.target(rt.p);
        return true;
    }
    /* f(pixels) after drawing. False when the target was lost; the next call makes a new one. */
    template <class D, class F> bool paint(float sx, float sy, D draw, F f) {
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Scale(sx, sy));
        draw();
        if (FAILED(rt->EndDraw())) { w = h = 0; return false; }
        const WICRect all{0, 0, (INT)w, (INT)h}; Ref<IWICBitmapLock> lock; UINT n = 0, stride = 0; BYTE* px = nullptr;
        if (FAILED(bitmap->Lock(&all, WICBitmapLockRead, lock.put())) || FAILED(lock->GetStride(&stride)) || stride != w * 4 ||
            FAILED(lock->GetDataPointer(&n, &px))) return false;
        f(px);
        return true;
    }
};
}  // namespace gt5p_menu
