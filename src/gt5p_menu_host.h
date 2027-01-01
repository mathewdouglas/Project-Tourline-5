/* The F1 page's Modern style on this port's settings. Part of gt5p_settings_ui.cpp (included inside its namespace):
 * the rows of items() at the places of gt5p_menu_map.h, and input and pictures for gt5p_menu_modern.h.
 * Everything that changes a setting goes through the same functions as in the Original style. */

enum { kActKeys = -20, kActWheel, kActGarage, kActQuit, kActMods, kActSetup211 };

struct ModernPlace { int page, group, id; const gt5p_menu::Place* at; };   /* id: an item, or kAct* */
struct ModernMap {
    std::vector<std::wstring> pages;
    std::vector<std::vector<std::wstring>> groups;
    std::vector<ModernPlace> all;
};

const ModernMap& modern_map()
{
    static ModernMap m;
    if (!m.all.empty()) return m;
    const auto spot = [](std::vector<std::wstring>& v, const wchar_t* t) {
        for (size_t i = 0; i < v.size(); i++) if (v[i] == t) return (int)i;
        v.push_back(t);
        return (int)v.size() - 1;
    };
    static const struct { const wchar_t* name; int id; } acts[] = {
        { L"!keys", kActKeys }, { L"!wheel", kActWheel }, { L"!garage", kActGarage },
        { L"!quit", kActQuit }, { L"!mods", kActMods }, { L"!setup211", kActSetup211 } };
    for (const gt5p_menu::Place& p : gt5p_menu::kPlaces) {
        ModernPlace e = { spot(m.pages, p.page), 0, 0, &p };
        m.groups.resize(m.pages.size());
        e.group = spot(m.groups[e.page], p.group);
        if (!p.section) {
            for (const auto& a : acts) if (!wcscmp(a.name, p.label)) { e.id = a.id; m.all.push_back(e); }
            continue;
        }
        int nth = p.nth;
        for (int i = 0; i < (int)items().size(); i++) {
            const Item& it = items()[i];
            if (wcscmp(it.section, p.section) || (p.label && (wcscmp(it.label, p.label) || nth-- != 0))) continue;
            e.id = i;
            m.all.push_back(e);
        }
    }
    return m;
}

bool modern_shown(int id)
{
    return id >= 0 ? item_shown(id) : id == kActMods ? mods_available() : id == kActSetup211 ? setup211_offered() : true;
}

/* The groups of a page that have something in them. */
std::vector<int> modern_groups(int page)
{
    std::vector<int> v;
    for (const ModernPlace& p : modern_map().all)
        if (p.page == page && (v.empty() || v.back() != p.group) && modern_shown(p.id)) v.push_back(p.group);
    return v;
}

std::vector<const ModernPlace*> modern_places(int page, int group)
{
    std::vector<const ModernPlace*> v;
    const std::vector<int> g = modern_groups(page);
    if (group < 0 || group >= (int)g.size()) return v;
    for (const ModernPlace& p : modern_map().all)
        if (p.page == page && p.group == g[group] && modern_shown(p.id)) v.push_back(&p);
    return v;
}

void swap_text(std::wstring& s, const wchar_t* from, const wchar_t* to)
{
    const size_t i = s.find(from);
    if (i != std::wstring::npos) s.replace(i, wcslen(from), to);
}

/* An item's choices in Modern's words. */
std::vector<std::wstring> modern_choices(const Item& it, const gt5p_menu::Place& p, int now, int usual)
{
    std::vector<std::wstring> v;
    if (p.choices) {
        std::wstring one;
        for (const wchar_t* c = p.choices; ; c++) {
            if (*c && *c != L'|') { one += *c; continue; }
            v.push_back(one); one.clear();
            if (!*c) break;
        }
        if (v.size() == it.choices.size()) return v;
        v.clear();
    }
    const int n = (int)it.choices.size(), some[] = { 0, now, usual, n - 1 };
    for (int i = 0; i < (many_choices(it) ? 4 : n); i++) {       /* of hundreds only what the page shows: it asks every picture */
        std::wstring s = it.choices[many_choices(it) ? some[i] : i].label;
        swap_text(s, L" (Default)", L"");
        if (s == L"Auto") s = L"Automatic";
        else if (s == L"The game's" || s == L"Game default") s = L"As the game";
        if (s.find(L" at 16:9)") != std::wstring::npos) { swap_text(s, L" (", L", "); swap_text(s, L" at 16:9)", L" wide"); }
        v.push_back(s);
    }
    return v;
}

/* What the player reads after a change: only what the page does not show anyway. */
std::wstring modern_note(std::wstring s)
{
    for (const wchar_t* w : { L"Saved and applied.", L"Saved.", L"Applied.", L"Takes effect after a restart.", L"No change.", L"Not changed." })
        swap_text(s, w, L"");
    const size_t over = s.find(L" is set in the environment and wins over this.");
    if (over != std::wstring::npos) {
        const size_t from = s.rfind(L"  ", over);
        s.erase(from == std::wstring::npos ? 0 : from, over + 46 - (from == std::wstring::npos ? 0 : from));
    }
    while (!s.empty() && s.back() == L' ') s.pop_back();
    while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    return s;
}

bool modern_is(const Item& it, const wchar_t* path)   /* "SECTION/Label" */
{
    const size_t n = wcslen(it.section);
    return !wcsncmp(path, it.section, n) && path[n] == L'/' && !wcscmp(path + n + 1, it.label);
}

gt5p_menu::Row modern_row(const ModernPlace& e)
{
    using gt5p_menu::Kind;
    gt5p_menu::Row r;
    const gt5p_menu::Place& p = *e.at;
    if (p.name) r.name = p.name;
    if (p.sub) r.sub = p.sub;
    if (p.help) r.help = p.help;
    r.load = p.load;
    const std::wstring group = p.group;
    if (e.id < 0) {
        r.kind = Kind::action;
        r.verb = e.id == kActGarage ? L"Repair" : e.id == kActQuit ? L"Quit" : e.id == kActMods || e.id == kActSetup211 ? L"Open" : L"Set them back";
        if (e.id == kActWheel) r.value = L"wheel";
        return r;
    }
    const Item& it = items()[e.id];
    if (!launcher_item(it) && gt5p_settings_overridden(it.env)) r.locked = widen(it.env);
    r.restart = !it.apply;
    r.changed = !it.apply && r.locked.empty() && it.get(s_edit) != it.get(s_boot);
    if (it.key >= 0) {
        static const struct { const wchar_t* name; char k; } buttons[] = {
            { L"Cross", 'a' }, { L"Circle", 'b' }, { L"Square", 'x' }, { L"Triangle", 'y' }, { L"L1", 'l' }, { L"R1", 'r' }, { L"L2", 'L' }, { L"R2", 'R' } };
        r.kind = Kind::key; r.cell = true; r.verb = L"Change"; r.name = it.label;
        for (const auto& b : buttons) if (r.name == b.name) r.symbol = b.k;
        r.help = L"Choose Change, then press the new key. A key that another button had moves to this one.";
        const char* k = gt5p_key_name(it.get(s_edit));
        r.waiting = s_capture == e.id; r.unset = !k || !it.get(s_edit);
        r.value = k ? widen(k) : L"None";
        return r;
    }
    if (it.wmap >= 0) {
        r.kind = Kind::wheel; r.cell = true; r.verb = L"Change"; r.name = it.label;
        for (const auto& [from, to] : { std::pair<const wchar_t*, const wchar_t*>{ L" (R1)", L"" }, { L" (L1)", L"" }, { L"Steer axis", L"Steering" },
                                        { L"D-Pad Up", L"D-pad up" }, { L"D-Pad Down", L"D-pad down" }, { L"D-Pad Left", L"D-pad left" }, { L"D-Pad Right", L"D-pad right" }, { L"Shift Up", L"Shift up" }, { L"Shift Down", L"Shift down" } })
            swap_text(r.name, from, to);
        r.help = it.wmap == 0 ? L"Choose Change, then turn the wheel." : it.wmap <= 3 ? L"Choose Change, then push the pedal. Other direction turns it round if it works backwards."
                              : L"Choose Change, then press the button on your wheel.";
        r.value = wheel_slot_display(s_edit, it.wmap);
        r.unset = r.value == L"None" || !wcsncmp(r.value.c_str(), L"Auto", 4);
        if (!wcsncmp(r.value.c_str(), L"Auto", 4)) r.value = L"Automatic";
        else if (it.wmap <= 3 && !r.unset) { swap_text(r.value, L" (inv)", L", turned"); r.value = L"Axis " + r.value; }
        swap_text(r.value, L"Btn", L"Button");
        r.waiting = s_wcap == e.id;
        if (r.waiting) r.value = it.wmap == 0 ? L"Turn the wheel" : it.wmap <= 3 ? L"Push the pedal" : L"Press the button";
        r.load = it.wmap >= 1 && it.wmap <= 3 ? 'p' : 0;
        return r;
    }
    if (it.text) {
        r.kind = Kind::text; r.verb = L"Change"; r.waiting = s_text == e.id;
        r.value = r.waiting ? widen(s_text_buf) + L"_" : s_edit.player_name.empty() ? std::wstring(L"User") : widen(s_edit.player_name);
        return r;
    }
    static const UiSettings def;
    const int n = (int)it.choices.size();
    r.at = choice_index(it);
    for (int i = 0; i < n; i++) if (it.choices[i].value == it.get(def)) r.def = i;
    const std::wstring now = n ? it.choices[r.at].label : L"", other = n == 2 ? it.choices[!r.at].label : L"";
    if ((now == L"On" && other == L"Off") || (now == L"Off" && other == L"On") || (now == L"Yes" && other == L"No") || (now == L"No" && other == L"Yes")) {
        r.kind = Kind::onoff; r.on = now == L"On" || now == L"Yes"; r.verb = r.on ? L"Turn off" : L"Turn on";
        if (group == L"Wheel") r.value = L"wheel";
    } else {
        r.verb = L"Next choice"; r.choices = modern_choices(it, p, r.at, r.def);
        if (many_choices(it)) r.many = n;
        static const wchar_t* const scales[] = { L"Trigger dead zone", L"Wheel rotation", L"Minimum force", L"Chase cam damper", L"Chase cam max angle", L"Shadow distance", L"Paper white" };
        r.slider = n > 7 && wcscmp(it.section, L"HOTKEYS") && wcscmp(it.section, L"GAME");
        for (const wchar_t* s : scales) r.slider |= !wcscmp(it.label, s);
    }
    const std::wstring page = p.page;
    r.see = (page == L"Picture" || page == L"Detail" || page == L"Driving") && group != L"Shaders" && group != L"Chase view";   /* the chase camera only swings while the car moves: nothing to see in a halted picture */
    if (p.needs)
        for (const Item& on : items())
            if (modern_is(on, p.needs) && !wcscmp(on.choices[choice_index(on)].label, L"Off")) {
                for (const ModernPlace& q : modern_map().all) if (q.id >= 0 && &items()[q.id] == &on) r.needs = q.at->name;
            }
    char now_text[256];
    if (env_is(it, "RSX_RT") && rsx_d3d12_rt_status(now_text, sizeof now_text)) r.state = L"Now: " + widen(now_text);
    if (env_is(it, "PAD_MODERN_CONTROLS") && gt5p_modern_controls_state() < 0)
        r.state = gt5p_modern_controls_state() == -2 ? L"Not in this version of the game" : L"Waits until the game has loaded your controller settings";
    return r;
}

/* ---- the page itself ---- */

struct Modern {
    gt5p_menu::Menu menu;
    gt5p_menu::Sheet sheet;
    gt5p_menu::View view = gt5p_menu::View::closed;   /* what the renderer was last told */
    float dark = 0;
    std::wstring place;
    float axes[4] = {};
    unsigned long long frames = 0;
    double fps_at = 0;
    bool mouse_was = false, right_was = false;
};
Modern* s_modern;               /* made when first needed; stays */
bool s_modern_open;             /* this page or question is drawn in the Modern style */
bool s_style_changed;           /* the row "Menu style" was changed */

double modern_seconds()
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}

int modern_id(int row)
{
    const auto v = modern_places(s_modern->menu.page, s_modern->menu.group_now());
    return row >= 0 && row < (int)v.size() ? v[row]->id : INT_MIN;
}

void modern_act(int id)
{
    if (id == INT_MIN) return;
    s_status.clear();
    s_modern->menu.note.clear();
    if (id == kActKeys) reset_keys();
    else if (id == kActWheel) reset_wheel_map();
    else if (id == kActGarage) run_repair_garage();
    else if (id == kActMods) change(kRowMods, 1);
    else if (id == kActSetup211) change(kRowSetup211, 1);
    else if (id == kActQuit) s_modern->menu.ask(quit_question());
    else if (items()[id].key >= 0) begin_capture(id);
    else if (items()[id].wmap >= 0) begin_wheel_capture(id);
    else if (items()[id].text) { if (s_text == id) text_key(VK_RETURN); else begin_text(id); }
    else change(id, 1);
}

/* Whether this open can be Modern: the player's choice, the overlay, and Direct2D (missing in some Wine setups). */
bool modern_wanted()
{
    const int style = gt5p_settings_overridden("GT5P_MENU_STYLE") ? gt5p_settings().menu_style : s_edit.menu_style;
    static bool failed = false;
    if (!style || failed || legacy_ui_flag() || !rsx_d3d12_overlay_available()) return false;
    if (s_modern) return true;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Modern* m = new Modern;
    if (!m->menu.shared.make() || !m->sheet.size(m->menu.shared, m->menu.c, 64, 64)) {
        delete m;
        failed = true;
        fprintf(stderr, "[settings-ui] no Direct2D: the page stays in the Original style\n");
        return false;
    }
    auto& h = m->menu.host;
    h.pages = modern_map().pages;
    h.groups = [](int page) {
        std::vector<std::wstring> v;
        for (int g : modern_groups(page)) v.push_back(modern_map().groups[page][g]);
        return v;
    };
    h.rows = [](int page, int group) {
        std::vector<gt5p_menu::Row> v;
        for (const ModernPlace* p : modern_places(page, group)) v.push_back(modern_row(*p));
        return v;
    };
    h.act = [](int row) { modern_act(modern_id(row)); };
    h.choose = [](int row, int choice) {
        const int id = modern_id(row);
        if (id < 0 || choice < 0 || choice >= (int)items()[id].choices.size()) return;
        s_status.clear();
        s_modern->menu.note.clear();
        set_value(id, items()[id].choices[choice].value);
    };
    h.clear = [](int row) { const int id = modern_id(row); if (id >= 0) wheel_clear_slot(id); };
    h.invert = [](int row) { const int id = modern_id(row); if (id >= 0) wheel_invert_pedal_slot(id); };
    h.cancel = [] { s_capture = s_wcap = s_text = -1; s_status.clear(); };
    h.close = [] { set_open(false); };
    h.restart = [] { relaunch(); };
    h.pending = [] {
        int n = 0;
        for (const Item& it : items())
            n += !it.apply && (launcher_item(it) || !gt5p_settings_overridden(it.env)) && it.get(s_edit) != it.get(s_boot);
        return n;
    };
    h.wheel = [](float (&out)[4]) { return wheel_host_pose(out) != 0; };
    h.wheel_name = [] {
        WheelRawUi raw = {};
        const bool on = wheel_host_raw(&raw) && raw.connected;
        if (raw.hint[0]) return widen(raw.hint);
        if (!on) return std::wstring(L"No wheel found. Plug it in and start its own software.");
        return widen(raw.name) + (raw.aux_count > 0 ? L" and " + widen(raw.aux_name) : L"");
    };
    s_modern = m;
    return true;
}

/* The view as the renderer and the FPS counter need to know it. */
void modern_told(bool now = false)
{
    Modern& m = *s_modern;
    const RsxOverlayStage st = m.menu.stage();
    if (m.menu.view == m.view && st.all == m.dark && !now) return;
    m.view = m.menu.view; m.dark = st.all;
    rsx_d3d12_overlay_stage(m.view == gt5p_menu::View::closed ? nullptr : &st, 0);
    g_gt5p_menu_shown = m.view == gt5p_menu::View::menu || m.view == gt5p_menu::View::ask;
}

/* After any input: a question that was answered, a style that was changed. */
void modern_sync()
{
    if (s_quit && s_modern->menu.view != gt5p_menu::View::ask) set_quit(false);
    modern_told();
}

void modern_glyphs(bool pad)
{
    const int style = gt5p_glyphs_effective();
    const int g = pad ? (style == GT5P_GLYPHS_KEYBOARD ? GT5P_GLYPHS_XBOX : style) : (int)GT5P_GLYPHS_KEYBOARD;
    if (g != s_modern->menu.glyphs) { s_modern->menu.glyphs = g; s_modern->menu.dirty = true; }
}

/* A key of the keyboard. */
bool modern_key(int vk)
{
    static const struct { int vk; char k; } keys[] = {
        { VK_UP, 'u' }, { VK_DOWN, 'd' }, { VK_LEFT, '<' }, { VK_RIGHT, '>' }, { VK_RETURN, 'a' }, { VK_SPACE, 'a' },
        { VK_ESCAPE, 'b' }, { VK_BACK, 'b' }, { 'X', 'x' }, { 'Y', 'y' }, { 'Q', 'l' }, { 'E', 'r' }, { 'Z', 'L' }, { 'C', 'R' },
        { VK_PRIOR, 'U' }, { VK_NEXT, 'D' }, { VK_DELETE, 'X' }, { 'I', 'I' } };
    for (const auto& k : keys)
        if (k.vk == vk) { modern_glyphs(false); s_modern->menu.press(k.k); modern_sync(); return true; }
    return false;
}

/* Every new or repeated press of this moment, while the game window is in front. */
void modern_keys(bool started, bool game_fg)
{
    static const int keys[] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_SPACE, VK_ESCAPE, VK_BACK,
                                'X', 'Y', 'Q', 'E', 'Z', 'C', VK_PRIOR, VK_NEXT, VK_DELETE, 'I' };
    static bool was[256];
    static ULONGLONG repeat_at;
    const ULONGLONG t = GetTickCount64();
    for (int vk : keys) {
        const bool held = (GetAsyncKeyState(vk) & 0x8000) != 0, arrow = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT;
        bool hit = held && !was[vk] && !started;
        if (hit && arrow) repeat_at = t + 380;
        else if (held && was[vk] && arrow && t >= repeat_at) { hit = true; repeat_at = t + 90; }
        was[vk] = held;
        if (hit && game_fg && s_modern_open && (s_open || s_quit)) modern_key(vk);
    }
}

void modern_pad(uint32_t act)
{
    static const struct { uint32_t bit; char k; } pads[] = {
        { kUp, 'u' }, { kDown, 'd' }, { kLeft, '<' }, { kRight, '>' }, { kCross, 'a' }, { kCircle, 'b' }, { 1u << 15, 'x' }, { 1u << 12, 'y' },
        { kL1, 'l' }, { kR1, 'r' }, { 1u << 8, 'L' }, { 1u << 9, 'R' } };
    for (const auto& p : pads)
        if ((act & p.bit) && (s_open || s_quit)) { modern_glyphs(true); s_modern->menu.press(p.k); modern_sync(); }
}

void modern_mouse(bool started, bool game_fg, int wheel)
{
    Modern& m = *s_modern;
    const bool held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, right = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    int x = -1, y = -1;
    const bool in = mouse_units(&x, &y);
    if (in || !m.menu.grab) m.menu.mouse(in ? x + .5f : -1.f, in ? y + .5f : -1.f);
    if (held && !m.mouse_was && in && game_fg && !started) m.menu.click();
    if (!held) m.menu.release();
    if (right && !m.right_was && in && game_fg && !started) m.menu.press('b');
    m.mouse_was = held; m.right_was = right;
    if (wheel) m.menu.wheel(wheel / 120.f);
    modern_sync();
}

/* The row the Original style has chosen, in Modern's pages, and back. */
void modern_goto(int id)
{
    for (int p = 0; p < (int)modern_map().pages.size(); p++)
        for (int g = 0; g < (int)modern_groups(p).size(); g++) {
            const auto v = modern_places(p, g);
            for (int r = 0; r < (int)v.size(); r++) if (v[r]->id == id) { s_modern->menu.place(p, g, r); return; }
        }
}
void original_goto(int id)
{
    if (id < 0) return;
    for (int s = 0; s < (int)sections().size(); s++)
        if (!wcscmp(sections()[s], items()[id].section)) {
            s_section = s;
            const std::vector<int> r = rows();
            for (int i = 0; i < (int)r.size(); i++) if (r[i] == id) s_sel = i;
        }
}

void modern_open(gt5p_menu::View v)
{
    s_modern_open = true;
    modern_glyphs(gt5p_glyphs_effective() != GT5P_GLYPHS_KEYBOARD);
    if (v == gt5p_menu::View::ask) s_modern->menu.ask(quit_question());
    else s_modern->menu.show(v);
    modern_told();
}
void modern_close()
{
    s_modern->menu.show(gt5p_menu::View::closed);
    modern_told();
}

/* "Menu style" was changed with the page open: the other style, the same row. */
void modern_switch()
{
    s_style_changed = false;
    if (!s_open || !s_overlay || modern_wanted() == s_modern_open) return;
    if (s_modern_open) {
        original_goto(modern_id(s_modern->menu.at()));
        modern_close();
        s_modern->menu.fresh = true;
        s_modern_open = false;
        s_modern->menu.menu_in = 0;
        render_overlay();
    } else {
        const std::vector<int> r = rows();
        const int id = s_sel >= 0 && s_sel < (int)r.size() ? r[s_sel] : 0;
        modern_open(gt5p_menu::View::menu);
        modern_goto(id);
    }
}

/* Each turn of the page's thread: what moved, and a new picture when something did. */
void modern_tick()
{
    if (!s_modern || !s_modern_open) return;
    Modern& m = *s_modern;
    const double now = modern_seconds();
    if (now - m.fps_at >= .5) {
        const unsigned long long n = rsx_d3d12_backend_present_count();
        const int fps = m.frames && now - m.fps_at < 2 ? (int)((n - m.frames) / (now - m.fps_at) + .5) : -1;
        const std::wstring t = fps > 0 ? std::to_wstring(fps) : L"";
        if (t != m.menu.fps && m.view == gt5p_menu::View::menu) { m.menu.fps = t; m.menu.dirty = true; }
        m.frames = n; m.fps_at = now;
    }
    if (!s_status.empty()) { m.menu.say(modern_note(s_status)); s_status.clear(); }
    if (m.view == gt5p_menu::View::menu) {
        const auto v = modern_places(m.menu.page, m.menu.group_now());
        const std::wstring group = v.empty() ? L"" : v[0]->at->group;
        if (!wcsncmp(group.c_str(), L"Wheel", 5)) {
            float a[4]; wheel_host_pose(a);
            for (int i = 0; i < 4; i++) if (fabsf(a[i] - m.axes[i]) > .004f) { memcpy(m.axes, a, sizeof a); m.menu.dirty = true; break; }
        }
        const std::wstring place = std::to_wstring(m.menu.page) + L"/" + group;
        if (place != m.place) {
            m.place = place;
            if (ui_dbg()) fprintf(stderr, "[settings-ui] page %ls: %ls\n", modern_map().pages[m.menu.page].c_str(), group.c_str());
        }
    }
    if (m.menu.gone()) {           /* closed and faded away */
        rsx_d3d12_overlay_set(nullptr, 0, 0, 0, 0);
        m.menu.c.target(nullptr);
        m.sheet.rt.reset(); m.sheet.bitmap.reset(); m.sheet.w = 0;
        m.menu.fresh = false;
        s_modern_open = false;
        s_hint_shown = false;
        return;
    }
    if (!m.menu.dirty && !m.menu.moving) return;
    int bw = 0, bh = 0;
    rsx_d3d12_backbuffer_size(&bw, &bh);
    if (bw <= 0 || bh <= 0 || !m.sheet.size(m.menu.shared, m.menu.c, (unsigned)bw, (unsigned)bh)) return;
    const double sy = bh / 720.0, sx = sy * paint_ax();
    s_scale = sy; s_scale_x = sx; s_ox = s_oy = 0;   /* for the mouse */
    m.menu.c.dpi = (float)sy;
    const LONGLONG t0 = ui_dbg() ? (LONGLONG)(now * 1e6) : 0;
    const bool ok = m.sheet.paint((float)sx, (float)sy, [&] { m.menu.draw((float)(bw / sx), 720.f, now); },
                                  [&](const void* px) { rsx_d3d12_overlay_set(px, bw, bh, 0, 0); });
    if (!ok) m.menu.dirty = true;
    if (t0) {
        static double most, sum; static int count;
        const double ms = modern_seconds() * 1e3 - t0 / 1e3;
        sum += ms; if (ms > most) most = ms;
        if (++count == 100) { fprintf(stderr, "[settings-ui] 100 pictures of %dx%d: %.1f ms each, %.1f at most\n", bw, bh, sum / count, most); most = sum = 0; count = 0; }
    }
}
