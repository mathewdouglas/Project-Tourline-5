// What the launcher's window shows and what the buttons do (ui.cpp owns the window). All of it runs on one thread.
#pragma once
#include "draw.h"
#include "settings_list.h"
#include "ui.h"

namespace ui {
struct Picture { Pixels pixels; std::wstring date; Ref<ID2D1Bitmap> bitmap; };

struct App {
    static constexpr float kTop = 68, kFoot = 52;
    Shared2D shared;
    Canvas c{shared};
    Options options;
    Model m;
    Gt5pSettings s;
    std::function<void(Command)> send;           // a command for the launcher's code
    std::function<void(Answer)> answer;
    std::function<void()> minimise, close;
    int sent = 0;                                // commands and answers handed on

    Page page = Page::play;
    int focus[7]{};
    int group = 0;
    int glyphs = 1;                              // 1 PlayStation, 2 Xbox, 3 Nintendo, 4 keyboard
    bool asking = false; Question q; int qfocus = 0;
    bool busy = false; Step busy_step; std::wstring busy_title, busy_text; double busy_done = -1; bool can_stop = false, stopping = false;
    bool start = false; std::wstring start_title, start_detail; int start_steps = 0; double start_at = 0;
    bool waiting = false;                        // a command is being carried out
    bool sure = false;                           // Remove was pressed once
    std::wstring note; double note_until = 0;
    bool pictures_known = false;                 // the folder has been looked through
    std::vector<Picture> pictures; size_t picture = 0, picture_before = 0;

    // ---- motion ---------------------------------------------------------------------------------
    bool animate = true, moving = false, fresh = true;   // fresh: take every target at once (first picture, new size)
    double now = 0; float dt = 0;
    float at_page = 0, info_in = 1, picture_in = 1, grey = 0, hl_y = 0, hl_h = 54, tab_x = 0, tab_w = 0, sub_x = 0, sub_w = 0, scroll = 0, info_scroll = 0, start_bar = 0, busy_bar = 0;
    std::map<std::wstring, float> knobs;
    std::wstring info_key, list_key;
    float mouse_x = -1, mouse_y = -1;
    struct Hit { Rect r; std::function<void()> f; };
    std::vector<Hit> hits;

    void go_to(float& v, float target, float tau = .07f) {
        if (!animate || fresh) { v = target; return; }
        v += (target - v) * (1 - std::exp(-dt / tau));
        if (std::fabs(target - v) < .002f * std::max(1.f, std::fabs(target))) v = target; else moving = true;
    }
    bool over(const Rect& r) const { return r.has(mouse_x, mouse_y); }
    void hit(const Rect& r, std::function<void()> f) { hits.push_back({r, std::move(f)}); }
    void say(std::wstring t) { note = std::move(t); note_until = now + 6; }

    // ---- what the current page lists ------------------------------------------------------------
    struct Line { std::wstring label, note, value; int on = -1; int steps = 0, at = -1; };
    struct Key { char symbol; std::wstring label; std::function<void()> f; };
    struct View {
        std::wstring head, end; std::vector<std::wstring> tabs; int tab = 0;
        std::vector<Line> lines;
        std::wstring title, text;
        std::vector<std::wstring> choices; int choice = -1;
        std::vector<std::wstring> actions;
        std::vector<Key> keys;
        std::wstring button, button_note;        // the block under the list
        bool alone = false;                      // no page tabs
    };
    const List* list() const {
        switch (page) {
        case Page::mods: return &m.mods[m.selected];
        case Page::saves: return &m.saves[m.selected];
        case Page::system: return &m.system;
        case Page::setup: return &m.setup;
        case Page::crash: return &m.crash;
        default: return nullptr;
        }
    }
    int& row() { return asking ? qfocus : focus[(int)page]; }
    std::wstring maker_name() const {
        const int u = s.upscaler ? s.upscaler : m.gpu_maker == 1 ? 1 : m.gpu_maker == 3 ? 3 : 2;
        return u == 1 ? L"DLSS" : u == 3 ? L"XeSS" : L"FSR";
    }
    View view() {
        View v;
        if (asking) {
            v.alone = true; v.head = q.head; v.title = q.title; v.text = q.text;
            for (const auto& ch : q.choices) v.lines.push_back({ch.label, ch.note, ch.value});
            v.keys.push_back({'a', L"Select", [this] { choose_answer(false); }});
            if (q.cancel) v.keys.push_back({'b', L"Cancel", [this] { cancel_answer(); }});
            if (q.x) v.keys.push_back({'x', q.x_label, [this] { choose_answer(true); }});
            return v;
        }
        if (page == Page::settings) {
            const auto& g = groups()[group];
            for (const auto& each : groups()) v.tabs.push_back(each.name);
            v.tab = group;
            const int preset = preset_of(s, m.recommended, m.monitor_lines), first = preset_row(), n = focus[1];
            if (first) v.lines.push_back({L"Preset", L"", preset < 0 ? L"Your own" : presets()[preset].name, -1, (int)presets().size(), preset});
            for (const auto& each : g.settings) {
                const int value = each.get(s); Line l{each.label};
                if (each.on_off) l.on = value ? 1 : 0;
                else {
                    l.steps = (int)each.choices.size(); l.value = L"Custom";
                    for (int i = 0; i < l.steps; ++i) if (each.choices[i].first == value) { l.at = i; l.value = each.choices[i].second; }
                }
                v.lines.push_back(l);
            }
            if (n < first) {
                v.title = preset < 0 ? L"Your own settings" : presets()[preset].name;
                v.text = preset < 0 ? L"You changed something by hand. Pick a preset to go back to a known set."
                       : preset ? presets()[preset].text
                       : m.gpu.empty() ? L"Chosen for your graphics card and monitor." : L"Chosen for your " + m.gpu + (m.monitor.empty() ? L"." : L" and " + m.monitor + L" monitor.");
                for (const auto& p : presets()) v.choices.push_back(p.name);
                v.choice = preset;
            } else {
                const auto& each = g.settings[n - first];
                v.title = each.label; v.text = each.help;
                if (each.label == std::wstring(L"Upscaler")) v.text += L" Here that is " + std::wstring(m.gpu_maker == 1 ? L"DLSS." : m.gpu_maker == 3 ? L"XeSS." : L"FSR.");
                if (!each.on_off) { for (const auto& ch : each.choices) v.choices.push_back(ch.second); v.choice = v.lines[n].at; }
            }
            v.keys = {{'a', n >= first && g.settings[n - first].on_off ? L"Switch" : L"Next choice", [this] { step(1); }}, {'b', L"Back", [this] { turn(Page::play); }}};
            return v;
        }
        const List& l = *list();
        v.head = l.head; v.end = l.end; v.alone = page == Page::setup || page == Page::crash;
        if (page == Page::mods || page == Page::saves) { v.tabs = {L"02.11", L"01.04"}; v.tab = m.selected ? 0 : 1; }
        for (const auto& r : l.rows) v.lines.push_back({r.label, r.note, r.value, r.on});
        const int n = focus[(int)page];
        if (page == Page::setup && !m.setup_button.empty()) { v.button = m.setup_button; v.button_note = m.setup_note; }
        if (n < (int)l.rows.size()) {
            const auto& r = l.rows[n];
            v.title = r.title.empty() ? r.label : r.title; v.text = r.text; v.actions = r.actions;
            if (sure) for (auto& a : v.actions) if (a == L"Remove") a = L"Press again to remove";
        } else if (!v.button.empty()) {
            v.title = L"Ready"; v.text = m.setup_text;
            v.keys = {{'a', v.button, [this] { act(0); }}};
        }
        const char symbols[] = {'a', 'x', 'y'};
        for (size_t i = 0; i < v.actions.size() && i < 3; ++i) {
            if (!v.actions[i].empty()) v.keys.push_back({symbols[i], v.actions[i], [this, i] { act((int)i); }});
            if (!i && (page != Page::setup || m.setup_back)) v.keys.push_back({'b', page == Page::crash ? L"Launcher" : L"Back", [this] { press('b'); }});
        }
        return v;
    }
    // What is on the screen, for the tests (PT5_UI_STATE) and test_state.
    std::wstring describe() {
        static const wchar_t* const names[] = {L"play", L"settings", L"mods", L"saves", L"system", L"setup", L"crash"};
        std::wstring t = std::wstring(L"page=") + names[(int)page];
        if (busy) return t + L"\nbusy=" + busy_title + L"\ntext=" + busy_text + L"\nstep=" + busy_step.step + L"\ndone=" + std::to_wstring((int)(100 * busy_done)) + L"\nstop=" + (can_stop ? L"1" : L"0") + L"\n";
        if (start) return t + L"\nstart=" + start_title + L"\n";
        t += L"\nrow=" + std::to_wstring(row()) + L"\nselected=" + std::to_wstring(m.selected) + L"\nupdate=" + m.update + L"\nnote=" + note + L"\nwaiting=" + (waiting ? L"1" : L"0");
        if (page == Page::play && !asking) return t + L"\nstatus=" + m.versions[m.selected].status + L"\n";
        const auto v = view();
        t += (asking ? L"\nask=" : L"\ntitle=") + v.title + L"\nrows=";
        for (const auto& l : v.lines) t += l.label + (l.value.empty() ? L"" : L" [" + l.value + L"]") + (l.on < 0 ? L"" : l.on ? L" [on]" : L" [off]") + L"|";
        t += v.button + L"\ntext="; for (const wchar_t c : v.text) t += c == L'\n' ? L' ' : c;
        t += L"\nactions="; for (const auto& a : v.actions) t += a + L"|";
        return t + L"\n";
    }
    int preset_row() const { return group < 2 ? 1 : 0; }   // presets set the picture and the detail
    int rows() { const auto v = view(); return (int)v.lines.size() + (v.button.empty() ? 0 : 1); }

    // ---- what the buttons do --------------------------------------------------------------------
    void turn(Page p) { if (page != p) { page = p; info_in = 0; if (p == Page::play) focus[0] = 0; } sure = false; note.clear(); clamp(); }
    void clamp() {
        for (Page p : {Page::mods, Page::saves, Page::system, Page::setup, Page::crash}) {
            const Page old = std::exchange(page, p); const bool a = std::exchange(asking, false);
            focus[(int)p] = std::clamp(focus[(int)p], 0, std::max(0, rows() - 1));
            page = old; asking = a;
        }
    }
    void command(Command cmd) {
        if (cmd.what != Do::settings) { if (waiting) return; waiting = cmd.what != Do::quit; }
        cmd.page = page; ++sent;
        if (send) send(std::move(cmd));
    }
    void act(int n) {
        if (page == Page::settings) { step(1); return; }
        const List* l = list(); if (!l) return;
        const int i = focus[(int)page];
        const int actions = i < (int)l->rows.size() ? (int)l->rows[i].actions.size() : page == Page::setup && !m.setup_button.empty() ? 1 : 0;
        if (n >= actions || waiting) return;
        if (i < (int)l->rows.size()) {
            const auto& name = l->rows[i].actions[n];
            if (name.empty()) return;
            if (name == L"Remove" && !sure) { sure = true; return; }
        }
        sure = false;
        Command cmd; cmd.what = Do::act; cmd.row = i; cmd.action = n; cmd.version = m.selected;
        command(cmd);
    }
    void press_play(int i) {
        focus[0] = i;
        if (start) return;
        if (i == 0) { Command cmd; cmd.what = Do::play; cmd.version = m.selected; command(cmd); }
        else if (i < 3) select(i == 1 ? 1 : 0);
        else {
            s.launcher_skip = !s.launcher_skip; save();
            say(s.launcher_skip ? L"Hold Shift, or Start on a controller, to open this window again" : L"");
        }
    }
    void select(int version) {
        if (version == m.selected || waiting) return;
        m.selected = version; focus[2] = focus[3] = 0; sure = false; clamp();
        Command cmd; cmd.what = Do::version; cmd.version = version; command(cmd);
    }
    void save() { Command cmd; cmd.what = Do::settings; cmd.settings = s; ++sent; if (send) send(cmd); say(L"Saved"); }
    void choose(int n) {
        const int i = focus[1] - preset_row();
        if (i < 0) { const int k = (int)presets().size(); presets()[(n % k + k) % k].set(s, m.recommended, m.monitor_lines); }
        else {
            const auto& each = groups()[group].settings[i]; const int k = (int)each.choices.size();
            each.set(s, each.choices[(n % k + k) % k].first);
        }
        save();
    }
    void step(int d) {
        const auto v = view(); const auto& l = v.lines[focus[1]];
        choose((l.on >= 0 ? l.on : l.at) + d);
    }
    void next_page(int d) {
        const auto v = page == Page::play ? View{} : view();
        if (!v.alone && !asking && !busy) turn((Page)(((int)page + d + 5) % 5));
    }
    void next_group(int d) {
        if (asking || busy) return;
        if (page == Page::settings) { group = (group + d + (int)groups().size()) % (int)groups().size(); focus[1] = preset_row(); info_in = 0; }
        else if (page == Page::mods || page == Page::saves) select(!m.selected);
    }
    void next_picture() {
        if (pictures.size() < 2) return;
        picture_before = picture; picture = (picture + 1) % pictures.size(); picture_in = 0;
    }
    void choose_answer(bool x) {
        if (!asking || qfocus >= (int)q.choices.size()) return;
        Answer a; a.id = x ? q.x : q.choices[qfocus].id; a.x = x; a.row = qfocus;
        asking = false; info_in = 0; ++sent;
        if (answer) answer(a);
    }
    void cancel_answer() {
        if (!asking || !q.cancel) return;
        Answer a; a.id = q.cancel; a.row = -1; asking = false; info_in = 0; ++sent;
        if (answer) answer(a);
    }
    void move(int d) {
        const int n = page == Page::play && !asking ? 4 : rows();
        if (n) { row() = (row() + d + n) % n; sure = false; }
    }
    // The controller's buttons, by their place: a down, b right, x left, y top. The keyboard uses the same.
    void press(char k) {
        if (busy) { if ((k == 'a' || k == 'b') && can_stop) stopping = true; return; }
        if (asking) {
            if (k == 'a') choose_answer(false);
            else if (k == 'b') cancel_answer();
            else if (k == 'x' && q.x) choose_answer(true);
            else if (k == 'u') move(-1);
            else if (k == 'd') move(1);
            else if (k == 'U' || k == 'D') info_scroll += k == 'U' ? -90.f : 90.f;
            return;
        }
        if (start) return;
        switch (k) {
        case 'u': case 'd': move(k == 'u' ? -1 : 1); break;
        case 'U': case 'D': info_scroll += k == 'U' ? -90.f : 90.f; break;
        case 'l': next_page(-1); break;
        case 'r': next_page(1); break;
        case 'L': next_group(-1); break;
        case 'R': next_group(1); break;
        case '<': case '>':
            if (page == Page::settings) step(k == '<' ? -1 : 1);
            else if (page == Page::play) focus[0] = focus[0] ? 0 : m.selected ? 1 : 2;
            break;
        case 'a': if (page == Page::play) press_play(focus[0]); else act(0); break;
        case 'b':
            if (page == Page::crash) { Command cmd; cmd.what = Do::act; cmd.row = (int)m.crash.rows.size() - 1; cmd.version = m.selected; command(cmd); }
            else if (page != Page::play && (page != Page::setup || m.setup_back)) turn(Page::play);
            break;
        case 'x': if (page == Page::play) next_picture(); else if (page != Page::settings) act(1); break;
        case 'y': if (page == Page::play) select(!m.selected); else if (page != Page::settings) act(2); break;
        }
    }
    // The same for a controller, and what it should feel: 0 nothing changed, 1 a step, 2 a choice.
    int press_felt(char k) {
        const auto place = [this] { return std::tuple(page, group, row(), m.selected, picture, sent, sure, stopping); };
        const auto before = place();
        press(k);
        return place() == before ? 0 : strchr("abxy", k) ? 2 : 1;
    }
    void click(float x, float y) {
        for (size_t i = hits.size(); i-- > 0;) if (hits[i].r.has(x, y)) { const auto f = hits[i].f; f(); return; }
    }
    void wheel(float d, float x) {
        if (page == Page::play && !asking) return;
        if (x < width * .42f) info_scroll -= d * 60; else { scroll_free = true; scroll_to -= d * 108; }
    }
    bool scroll_free = false; float scroll_to = 0;   // the wheel moves the list without the chosen row

    // ---- drawing --------------------------------------------------------------------------------
    static float ease(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
    static float mix(float a, float b, float t) { return a + (b - a) * t; }
    const wchar_t* symbol_name(char k) const {
        static const wchar_t* const names[4][8] = {
            {L"playstation_button_color_cross", L"playstation_button_color_circle", L"playstation_button_color_square", L"playstation_button_color_triangle",
             L"playstation_trigger_l1_alternative", L"playstation_trigger_r1_alternative", L"playstation_trigger_l2_alternative", L"playstation_trigger_r2_alternative"},
            {L"xbox_button_color_a", L"xbox_button_color_b", L"xbox_button_color_x", L"xbox_button_color_y", L"xbox_lb", L"xbox_rb", L"xbox_lt", L"xbox_rt"},
            {L"switch_button_b", L"switch_button_a", L"switch_button_y", L"switch_button_x", L"switch_button_l", L"switch_button_r", L"switch_button_zl", L"switch_button_zr"},
            {L"keyboard_enter", L"keyboard_escape", L"keyboard_x", L"keyboard_y", L"keyboard_q", L"keyboard_e", L"keyboard_z", L"keyboard_c"}};
        const char order[] = "abxylrLR";
        return names[std::clamp(s.button_prompts ? s.button_prompts : glyphs, 1, 4) - 1][strchr(order, k) - order];
    }
    void symbol(char k, float cx, float cy, float size, float a = 1) { c.symbol(options.assets + L"\\glyphs\\kenney", symbol_name(k), cx - size / 2, cy - size / 2, size, a); }
    void toggle(const std::wstring& key, float x, float cy, bool on, float k = 1) {
        auto [it, first] = knobs.try_emplace(key, on ? 1.f : 0.f);
        if (!first) go_to(it->second, on ? 1.f : 0.f, .06f);
        const float t = it->second, w = 40 * k, h = 23 * k;
        c.fill({x, cy - h / 2, w, h}, white(.2f * (1 - t)), h / 2);
        c.fill({x, cy - h / 2, w, h}, hex(0x0055ff, t), h / 2);
        c.circle(x + h / 2 + t * 17 * k, cy, 8.5f * k, white(1));
    }
    void pips(float right, float cy, int n, int at, float w, float gap) {
        for (int i = 0; i < n; ++i) c.fill({right - n * w - (n - 1) * gap + i * (w + gap), cy - 1, w, 2}, i == at ? kInk : white(.28f), 1);
    }
    // A picture that covers `to`, lined up with its bottom.
    void cover(const Picture& p, const Rect& to, float a, float zoom) {
        const float iw = (float)p.pixels.w, ih = (float)p.pixels.h, k = std::max(to.w / iw, to.h / ih) * zoom;
        const float w = to.w / k, h = to.h / k;
        const Rect from{(iw - w) / 2, (ih - h) * .72f, w, h};
        c.image(p.bitmap.p, to, a, &from);
    }
    void backdrop(float W, float H) {
        const float t = ease(at_page);
        const auto whole = [&](float v) { return std::floor(v * c.dpi) / c.dpi; };   // no half-covered pixels at its edges
        const Rect r{0, 0, t > 0 ? whole(mix(W, W * .455f, t)) : W, whole(mix(H - 104, std::min(352.f, H * .5f), t))};
        const bool blank = (pictures.empty() && pictures_known) || page == Page::setup;
        c.clip(r);
        if (!blank && pictures.empty()) c.fill(r, kBack);
        else if (blank) {
            c.fill(r, hex(0x0a46cf));
            const float k = r.h * 1.7f / 404;
            c.shape(shared.logo[0].p, W * .04f - 88 * k, -.22f * r.h - 432 * k, k, hex(0x1d60f0));
            c.shape(shared.logo[1].p, W * .04f - 88 * k, -.22f * r.h - 432 * k, k, hex(0x1d60f0));
            c.shape(shared.logo[2].p, W * .04f - 88 * k, -.22f * r.h - 432 * k, k, hex(0x1d60f0));
        } else {
            for (auto& p : pictures) if (!p.bitmap) *p.bitmap.put() = c.bitmap(p.pixels);
            if (picture_in < 1 && picture == picture_before) c.fill(r, kBack);
            go_to(picture_in, 1, .28f);
            const float zoom = 1 + (animate ? .0225f * (1 - (float)std::cos(now * 3.14159 / 26)) : 0);
            if (picture_in < 1 && pictures.size() > 1 && picture != picture_before) cover(pictures[picture_before % pictures.size()], r, 1, zoom);
            cover(pictures[picture % pictures.size()], r, picture_in, zoom);
            go_to(grey, page == Page::crash ? 1.f : 0.f, .12f);
            if (grey > 0) c.fill(r, hex(0x0b0c0e, .55f * grey));
        }
        c.shade({0, 0, W, 150}, 0, hex(0x08090b), {{0, .74f}, {.34f, .55f}, {.68f, .24f}, {1, 0}}, 0, 0, 0, 150, blank ? .35f : 1);
        const std::initializer_list<std::pair<float, float>> rise{{0, 1}, {.14f, .955f}, {.3f, .83f}, {.48f, .6f}, {.67f, .32f}, {.85f, .1f}, {1, 0}};
        const float h = mix(330, 190, t);
        c.shade({0, r.h - h, r.w, h}, 1, kBack, rise, 0, r.h, 0, r.h - h);
        if (t > 0) c.shade(r, 2, kBack, {{0, 1}, {.08f, .95f}, {.14f, .76f}, {.21f, .38f}, {.28f, .12f}, {.34f, 0}}, r.w, 0, 0, 0, t);
        c.unclip();
    }
    void top(float W, bool alone) {
        const float cy = kTop / 2;
        const float k = 58.f / 1048;
        for (int i = 0; i < 3; ++i) c.shape(shared.logo[i].p, 36 - 88 * k, cy - 11.2f - 432 * k, k, i == 0 ? hex(0x0a5bff) : i == 1 ? hex(0xe60014) : kInk);
        if (!alone) {
            static const wchar_t* const names[] = {L"Play", L"Settings", L"Mods", L"Saves", L"System"};
            float x = 128;
            symbol('l', x + 13, cy, 26, .85f); x += 30;
            for (int i = 0; i < 5; ++i) {
                const float w = c.width(names[i], kMedium) + 30; const Rect r{x, 0, w, kTop};
                c.text(names[i], kMedium, x + 15, cy, page == (Page)i || over(r) ? kInk : hex(0xf6f6f4, .7f));
                if (page == (Page)i) { go_to(tab_x, x + 15); go_to(tab_w, w - 30); }
                hit(r, [this, i] { if (!start && !busy && !asking) turn((Page)i); });
                x += w;
            }
            c.fill({tab_x, cy + 15, tab_w, 2}, kInk, 1);
            symbol('r', x + 17, cy, 26, .85f);
        }
        const auto corner = [&](float x, std::function<void()> f) { const Rect r{x, cy - 18, 42, 36}; if (over(r)) c.fill(r, white(.12f), 7); hit(r, std::move(f)); return over(r) ? kInk : hex(0xf6f6f4, .75f); };
        const float cx = W - 52, mx = W - 94;
        Color t = corner(cx, [this] { if (close) close(); });
        c.line(cx + 16.5f, cy - 4.5f, cx + 25.5f, cy + 4.5f, t, 1.2f); c.line(cx + 25.5f, cy - 4.5f, cx + 16.5f, cy + 4.5f, t, 1.2f);
        t = corner(mx, [this] { if (minimise) minimise(); });
        c.line(mx + 16, cy + .5f, mx + 26, cy + .5f, t, 1.2f);
        if (!alone && !m.update.empty()) {
            const float w = c.width(m.update, kSmallMedium) + 28; const Rect r{mx - 6 - w, cy - 18, w, 36};
            if (over(r)) c.fill(r, white(.12f), 7);
            c.text(m.update, kSmallMedium, r.x + 14, cy, kInk);
            hit(r, [this] { Command cmd; cmd.what = Do::update_page; command(cmd); });
        }
    }
    void deck(float W, float H) {
        const float a = 1 - ease(at_page);
        if (a <= 0) return;
        const float old = c.alpha; c.alpha = a;
        const bool live = page == Page::play && !asking && !busy;
        const float down = 16 * (1 - a), base = H - 88 + down;
        // versions
        const float vh = 47.5f, vy = base - vh;
        float x = 36;
        struct Seg { std::wstring name, mods; float w, a, b; int version; } segs[2];
        float total = 10;
        for (int i = 0; i < 2; ++i) {
            const int version = i ? 0 : 1;
            segs[i] = {version ? L"02.11" : L"01.04", m.versions[version].ready ? m.versions[version].mods : L"Not set up", 0, 0, 0, version};
            segs[i].a = c.width(segs[i].name, kVersion); segs[i].b = std::min(c.width(segs[i].mods, kSmall), 230.f);
            segs[i].w = 14 + segs[i].a + 10 + segs[i].b + 18; total += segs[i].w;
        }
        c.fill({x, vy, total, vh}, hex(0x121316, .72f), 11); c.frame({x, vy, total, vh}, white(.1f), 11, 1);
        x += 4;
        for (int i = 0; i < 2; ++i) {
            const Rect r{x, vy + 4, segs[i].w, vh - 8}; const bool on = segs[i].version == m.selected;
            if (on) c.fill(r, white(.14f), 8); else if (over(r)) c.fill(r, white(.06f), 8);
            c.text(segs[i].name, kVersion, x + 14, vy + vh / 2, kInk);
            c.text(segs[i].mods, kSmall, x + 24 + segs[i].a, vy + vh / 2 + .5f, on ? hex(0xd3d5d8) : kDim, segs[i].b + 1);
            if (focus[0] == i + 1) c.frame(r.inset(-2), kInk, 10, 2);
            if (live) hit(r, [this, i] { press_play(i + 1); });
            x += segs[i].w + 2;
        }
        // status and title
        const float sy = vy - 26 - 12;
        const bool slow = start && now - start_at > 10;
        c.ring(44, sy, 6.6f, kSoft, 1.5f);
        if (m.versions[m.selected].ready && !slow) c.shape(shared.mark.p, 36, sy - 8, 1, kSoft, 1.5f);
        c.text(slow ? L"The first start after an update can take a minute while antivirus software checks the new files." : m.versions[m.selected].status, kSay, 61, sy, kSoft, W - 460);
        c.paragraph(L"Gran Turismo 5", kBig, 36 - 3, sy - 12 - 14 - 65, W, kInk);
        // Play
        const Rect g{W - 40 - 304, base - 88, 304, 88};
        const bool ready = m.versions[m.selected].ready;
        go_to(start_bar, start ? 1 - 1 / (1 + start_steps * .3f + std::max(0.f, (float)(now - start_at)) * .1f) : 0.f, .35f);
        if (start) {
            c.fill(g, hex(0x0a2a78), 10);
            c.clip({g.x, g.y, g.w * start_bar, g.h}); c.fill(g, kBlue, 10); c.unclip();
        } else c.fill(g, over(g) ? hex(0x1a66ff) : kBlue, 10);
        c.frame(g, white(.12f), 10, 1);
        const std::wstring title = start ? start_title : ready ? L"Play" : L"Set up";
        c.text(title, kGo, g.x + 24, g.y + 33, white(1), 240);
        c.text(start ? start_detail : ready ? play_note() : L"This version is not set up yet", kSmall, g.x + 24, g.y + 59, white(.86f), start ? 256.f : 220.f);
        if (!start) c.shape(shared.play.p, g.right() - 46, g.y + 33, 1, white(1));
        if (focus[0] == 0) c.frame(g.inset(-6), kInk, 16, 2);
        if (live) hit(g, [this] { press_play(0); });
        if (!pictures.empty()) {
            const Rect cap{g.x, g.y - 10 - 37, g.w, 37};
            c.text(L"Your picture, " + pictures[picture % pictures.size()].date, kSmall, cap.x + 2, cap.y + 18.5f, over(cap) ? kInk : kSoft, 210);
            if (pictures.size() > 1) { pips(cap.right() - 2, cap.y + 18.5f, (int)pictures.size(), (int)picture, 18, 4); if (live) hit(cap, [this] { next_picture(); }); }
        }
        c.alpha = old;
    }
    std::wstring play_note() const {
        std::wstring t = s.resolution == 2160 ? L"4K" : std::to_wstring(s.resolution) + L"p";
        static const wchar_t* const modes[] = {L"", L" Native", L" Quality", L" Balanced", L" Performance", L" Ultra Performance"};
        if (s.dlss_mode == 6) t += L", SMAA"; else if (s.dlss_mode) t += L", " + maker_name() + modes[s.dlss_mode];
        if (s.ray_tracing) t += L", ray tracing";
        return t;
    }
    static float line_height(const Line& l, float note) { return l.note.empty() ? 54.f : std::max(60.f, 22.5f + note + 18); }
    void pages(float W, float H) {
        const float a = ease(at_page);
        if (a <= 0) return;
        if (page == Page::play && !asking && !busy) return;   // fades out empty: the picture grows over it
        const float old = c.alpha; c.alpha = a;
        const float down = 10 * (1 - a), split = W * .42f;
        if (busy) { progress_page(W, H, split, down); c.alpha = old; return; }
        const View v = view();
        const int chosen = row();
        // ---- left: the chosen row explained
        const std::wstring key = std::to_wstring((int)page) + L"|" + std::to_wstring(asking) + L"|" + v.title;
        if (key != info_key) { info_key = key; info_in = 0; info_scroll = 0; }
        go_to(info_in, 1, .07f);
        const float tw = std::min(split - 80, 420.f), th = c.height(v.title, kHead, split - 80), ph = v.text.empty() ? 0 : 12 + c.height(v.text, kText, tw);
        const float choices = v.choices.empty() ? 0 : 16 + 33.f * v.choices.size();
        // the actions wrap into as many lines as they need, from the bottom up
        std::vector<Rect> buttons; float bx = 36, lines = 1;
        for (const auto& t : v.actions) {
            if (t.empty()) { buttons.push_back({}); continue; }
            const float w = c.width(t, kMedium) + 36;
            if (bx > 36 && bx + w > split - 24) { bx = 36; ++lines; }
            buttons.push_back({bx, (lines - 1) * 50, w, 42}); bx += w + 8;
        }
        const float block = v.actions.empty() ? 0 : lines * 50 - 8 + 18, bottom = H - kFoot - 22;
        const float need = 4 + th + ph + choices + block, start_y = std::max(84.f, std::min(std::min(318.f, H * .5f - 34), bottom - need));
        if (start_y < 300 && !pictures.empty()) c.shade({0, start_y - 90, W * .455f, 400}, 3, kBack, {{0, 0}, {.25f, .8f}, {1, 1}}, 0, start_y - 90, 0, start_y + 110, .9f);
        const float room = bottom - block - start_y, extra = std::max(0.f, need - block - room);
        info_scroll = std::clamp(info_scroll, 0.f, extra);
        c.alpha = a * info_in;
        c.clip({0, start_y, split, room});
        float y = start_y + 4 + 5 * (1 - info_in) + down - info_scroll;
        c.paragraph(v.title, kHead, 35, y, split - 80, kInk); y += th;
        if (ph) { c.paragraph(v.text, kText, 36, y + 12, tw, hex(0xb9bcc1)); y += ph; }
        y += choices ? 16 : 0;
        for (size_t i = 0; i < v.choices.size(); ++i, y += 33) {
            const Rect r{24, y, split - 24 - 32, 33}; const bool on = (int)i == v.choice;
            if (over(r)) c.fill(r, white(.07f), 7);
            c.text(v.choices[i], on ? kMedium : kText, 36, y + 16.5f, on || over(r) ? kInk : kDim);
            if (on) c.shape(shared.tick.p, r.right() - 26, y + 10.5f, 1, kInk, 1.8f);
            hit(r, [this, i] { choose((int)i); });
        }
        c.unclip();
        if (extra > 0) {   // more text than fits: say so with a small bar
            const float k = room / (room + extra);
            c.fill({split - 34, start_y + (room - room * k) * info_scroll / extra, 3, room * k}, white(.25f), 1.5f);
        }
        c.alpha = a;
        for (size_t i = 0; i < buttons.size(); ++i) {
            if (!buttons[i].w) continue;
            Rect r = buttons[i]; r.y += bottom - (block - 18) + down;
            c.fill(r, i ? white(over(r) ? .13f : .07f) : over(r) ? white(1) : kInk, 8);
            if (i) c.frame(r, white(.07f), 8, 1);
            c.text(v.actions[i], kMedium, r.x + 18, r.y + 21, i ? kInk : kBack);
            const int n = (int)i; hit(r, [this, n] { act_from_mouse(n); });
        }
        // ---- right: tabs or a heading
        const float lx = split, lw = W - split - 28, hy = kTop + 4 + 28 + down;
        if (!v.tabs.empty()) {
            float x = lx + 6;
            symbol('L', x + 13, hy, 26, .85f); x += 30;
            for (size_t i = 0; i < v.tabs.size(); ++i) {
                const float w = c.width(v.tabs[i], kMedium) + 28; const Rect r{x, hy - 28, w, 56};
                const bool on = (int)i == v.tab;
                c.text(v.tabs[i], kMedium, x + 14, hy, on || over(r) ? kInk : kDim);
                if (on) { go_to(sub_x, x + 14); go_to(sub_w, w - 28); }
                hit(r, [this, i, on] { if (on) return; if (page == Page::settings) { group = (int)i; focus[1] = preset_row(); info_in = 0; } else select(i ? 0 : 1); });
                x += w + 4;
            }
            c.fill({sub_x, hy + 15, sub_w, 2}, kInk, 1);
            symbol('R', x + 13, hy, 26, .85f);
        } else c.text(v.head, kMedium, lx + 20, hy, kInk, lw * .62f);
        c.text(v.end, kSmall, lx + lw - 20, hy, kDim, lw * .4f, Align::right);
        // ---- right: the rows
        const float ly = kTop + 4 + 62 + down, button = v.button.empty() ? 0 : 88 + 24 + 12, room_y = H - kFoot - ly - button;
        std::vector<float> heights; float all = 0;
        for (const auto& l : v.lines) { heights.push_back(line_height(l, l.note.empty() ? 0 : c.height(l.note, kNote, lw - 40 - (l.value.empty() ? 0 : 150) - (l.on >= 0 ? 60 : 0)))); all += heights.back(); }
        all += 12;
        const std::wstring lk = std::to_wstring((int)page) + L"|" + std::to_wstring(group) + L"|" + std::to_wstring(m.selected) + L"|" + (asking ? q.title : L"");
        const bool other = lk != list_key;
        if (other) { list_key = lk; scroll = scroll_to = 0; scroll_free = false; }
        float fy = 0, fh = 0;
        for (int i = 0; i < (int)heights.size(); ++i) { if (i == chosen) fh = heights[i]; if (i < chosen) fy += heights[i]; }
        if (chosen != last_row) { last_row = chosen; scroll_free = false; }
        if (!scroll_free && fh) { if (fy < scroll_to) scroll_to = fy; else if (fy + fh + 8 > scroll_to + room_y) scroll_to = fy + fh + 8 - room_y; }
        scroll_to = std::clamp(scroll_to, 0.f, std::max(0.f, all - room_y));
        if (other) scroll = scroll_to; else go_to(scroll, scroll_to, .06f);
        if (other) { hl_y = fy; hl_h = fh; } else { go_to(hl_y, fy, .05f); go_to(hl_h, fh, .05f); }
        const Rect area{lx, ly, lw, room_y};
        c.clip({lx - 1, ly - 1, lw + 2, room_y + 1});
        if (fh) { const Rect r{lx, ly + hl_y - scroll, lw, hl_h}; c.fill(r, white(.1f), 9); c.frame(r, white(.9f), 9, 1.5f); }
        y = ly - scroll;
        for (int i = 0; i < (int)v.lines.size(); y += heights[i], ++i) {
            const Line& l = v.lines[i]; const Rect r{lx, y, lw, heights[i]};
            if (r.bottom() < ly || r.y > ly + room_y) continue;
            const bool f = i == chosen; const float cy = y + r.h / 2;
            if (i && !f && i != chosen + 1) c.fill({lx + 20, y, lw - 40, 1}, white(.08f));
            float right = lx + lw - 20;
            const bool settings = page == Page::settings && !asking;
            if (l.on >= 0) { const float sx = right - 40 - (settings ? 20 : 0); toggle(lk + l.label, sx, cy, l.on == 1); right = sx - 14; }
            else if (l.steps) {
                const float vr = right - 20;   // the arrows stand outside the value
                const float w = c.width(l.value, kText);
                c.text(l.value, kText, vr, f ? cy - 4 : cy, f ? kInk : hex(0xd9dadd), 4000, Align::right);
                if (f) {
                    pips(vr, cy + 12.5f, l.steps, l.at, 11, 3);
                    const float aw = std::max(w, l.steps * 14.f);
                    const Rect la{vr - aw - 34, cy - 17, 26, 34}, ra{vr + 4, cy - 17, 26, 34};
                    for (const Rect& b : {la, ra}) if (over(b)) c.fill(b, white(.14f), 6);
                    const float ax = la.x + 13, bx2 = ra.x + 13;
                    c.line(ax + 2.5f, cy - 5, ax - 2.5f, cy, kInk, 1.8f); c.line(ax - 2.5f, cy, ax + 2.5f, cy + 5, kInk, 1.8f);
                    c.line(bx2 - 2.5f, cy - 5, bx2 + 2.5f, cy, kInk, 1.8f); c.line(bx2 + 2.5f, cy, bx2 - 2.5f, cy + 5, kInk, 1.8f);
                }
                right = vr - w - 44;
            } else if (!l.value.empty()) right -= c.text(l.value, kText, right, cy, f ? kInk : kDim, lw * .56f, Align::right) + 16;
            const float mw = right - lx - 20;
            if (l.note.empty()) c.text(l.label, kMedium, lx + 20, cy, kInk, mw);
            else {
                const float nh = c.height(l.note, kNote, mw), t = cy - (22.5f + nh) / 2;
                c.text(l.label, kMedium, lx + 20, t + 11.25f, kInk, mw);
                c.paragraph(l.note, kNote, lx + 20, t + 22.5f, mw, kDim);
            }
            Rect hr = r; if (hr.y < area.y) { hr.h -= area.y - hr.y; hr.y = area.y; } hr.h = std::min(hr.h, area.bottom() - hr.y);
            hit(hr, [this, i, l] { click_row(i, l); });
            if (f && l.steps) {
                const float w = std::max(c.width(l.value, kText), l.steps * 14.f), vr = lx + lw - 40;
                hit({vr - w - 34, cy - 17, 26, 34}, [this] { step(-1); });
                hit({vr + 4, cy - 17, 26, 34}, [this] { step(1); });
            }
        }
        c.unclip();
        if (all - 12 > room_y) {
            const float k = room_y / all;
            c.fill({lx + lw + 9, ly + (room_y - room_y * k) * (scroll / std::max(1.f, all - room_y)), 3, room_y * k}, white(.2f), 1.5f);
        }
        if (!v.button.empty()) {
            const Rect g{lx, H - kFoot - 24 - 88 + down, lw, 88}; const int n = (int)v.lines.size();
            c.fill(g, over(g) ? hex(0x1a66ff) : kBlue, 10); c.frame(g, white(.12f), 10, 1);
            c.text(v.button, kGo, g.x + 24, g.y + 33, white(1)); c.text(v.button_note, kSmall, g.x + 24, g.y + 59, white(.86f), g.w - 48);
            if (chosen == n) c.frame(g.inset(-5), kInk, 15, 2);
            hit(g, [this, n] { focus[(int)page] = n; act(0); });
        }
        c.alpha = old;
    }
    int last_row = -1;
    void act_from_mouse(int n) { if (asking) choose_answer(n == 1); else if (page == Page::settings) step(1); else act(n); }
    void click_row(int i, const Line& l) {
        const bool was = row() == i;
        row() = i; sure = false;
        if (asking) choose_answer(false);
        else if (page == Page::crash) act(0);
        else if (l.on >= 0 && (page == Page::mods ? mouse_x > 0 && mouse_x > hits_switch_x() : was)) { if (page == Page::settings) step(1); else act(0); }
    }
    float hits_switch_x() const { return width - 28 - 80; }
    float width = 1280, height = 760;
    void progress_page(float W, float H, float split, float down) {
        const float tw = std::min(split - 80, 420.f), th = c.height(busy_title, kHead, split - 80);
        float y = std::min(std::min(318.f, H * .5f - 34), H - kFoot - 40 - th - 12 - c.height(busy_text, kText, tw)) + 4 + down;
        c.paragraph(busy_title, kHead, 35, y, split - 80, kInk);
        c.paragraph(stopping ? L"Stopping. Your files stay as they are." : busy_text, kText, 36, y + th + 12, tw, hex(0xb9bcc1));
        const float lx = split + 20, lw = W - split - 28 - 40, cy = kTop + 4 + 28 + down;
        const bool known = busy_done >= 0;
        c.text(!busy_step.step.empty() ? busy_step.step : known ? L"Working" : L"Please wait", kMedium, lx, cy, kInk);
        if (known) c.text(std::to_wstring((int)(100 * std::clamp(busy_done, 0., 1.) + .5)) + L" %", kMedium, lx + lw, cy, kInk, 400, Align::right);
        const Rect bar{lx, cy + 36, lw, 6};
        c.fill(bar, white(.12f), 3);
        if (!busy_step.left.empty()) c.text(busy_step.left, kSmall, lx, cy + 62, kDim, lw);
        if (known) {
            go_to(busy_bar, (float)std::clamp(busy_done, 0., 1.), .2f); c.fill({bar.x, bar.y, std::max(6.f, bar.w * busy_bar), bar.h}, kBlue, 3);
            if (busy_step.moving && animate) {   // this part's end is not known: a light runs over the bar
                const float t = (float)std::fmod(now / 1.8, 1.), w = lw * .16f;
                c.clip(bar); c.fill({bar.x - w + (lw + w) * ease(t), bar.y, w, bar.h}, white(.22f), 3); c.unclip(); moving = true;
            }
        }
        else {
            const float t = animate ? (float)std::fmod(now / 1.6, 1.) : .5f, w = lw * .28f, x = bar.x - w + (lw + w) * ease(t);
            c.clip(bar); c.fill({x, bar.y, w, bar.h}, kBlue, 3); c.unclip(); moving = moving || animate;
        }
    }
    void foot(float W, float H) {
        const float cy = H - kFoot / 2;
        c.fill({36, H - kFoot, W - 72, 1}, white(.08f));
        std::vector<Key> keys;
        if (busy) { if (can_stop && !stopping) keys = {{'b', L"Stop", [this] { stopping = true; }}}; }
        else if (page == Page::play && !asking) {
            static const wchar_t* const names[] = {L"Play", L"Choose", L"Choose", L"Switch"};
            if (!start) {
                keys = {{'a', focus[0] ? names[focus[0]] : m.versions[m.selected].ready ? L"Play" : L"Set up", [this] { press('a'); }}, {'y', L"Version", [this] { press('y'); }}};
                if (pictures.size() > 1) keys.push_back({'x', L"Next picture", [this] { press('x'); }});
            }
        } else keys = view().keys;
        float x = 26;
        for (const auto& k : keys) {
            const float w = c.width(k.label, kSmall) + 48; const Rect r{x, cy - 18, w, 36};
            if (over(r)) c.fill(r, white(.07f), 7);
            symbol(k.symbol, x + 21, cy, 28);
            c.text(k.label, kSmall, x + 38, cy, over(r) ? kInk : kSoft);
            hit(r, k.f); x += w + 4;
        }
        float right = W - 40;
        if (page == Page::play && !asking && !busy) {
            const std::wstring t = L"Skip this window next time"; const float w = c.width(t, kSmall); const Rect r{right - w - 34 - 24, cy - 18, w + 34 + 28, 36};
            if (over(r)) c.fill(r, white(.07f), 7);
            c.text(t, kSmall, r.x + 10, cy, over(r) ? kInk : kSoft);
            toggle(L"skip", r.x + 10 + w + 12, cy, s.launcher_skip, .86f);
            if (focus[0] == 3) c.frame(r, kInk, 8, 2);
            if (!start) hit(r, [this] { press_play(3); });
            right = r.x - 12;
        }
        if (now < note_until && !note.empty()) { c.text(note, kSmall, right, cy, kDim, std::max(0.f, right - x - 12), Align::right); moving = moving || note_until - now < .1; }
    }
    // Draws the whole window; W and H in units. True: something still moves, so draw again.
    bool draw(float W, float H, double time) {
        dt = (float)std::clamp(time - now, 0., .1); now = time; width = W; height = H;
        moving = false; hits.clear();
        const bool list_shown = page != Page::play || asking || busy;
        go_to(at_page, list_shown ? 1.f : 0.f, .1f);
        c.alpha = 1;
        c.rt->Clear(D2D1::ColorF(kBack.r, kBack.g, kBack.b));
        backdrop(W, H);
        const bool alone = asking || busy || page == Page::setup || page == Page::crash;
        top(W, alone);
        deck(W, H);
        pages(W, H);
        foot(W, H);
        fresh = false;
        return moving;
    }
    double wake_at() const { return start && now - start_at < 10 ? start_at + 10 : note.empty() ? 0 : note_until; }
};
}
