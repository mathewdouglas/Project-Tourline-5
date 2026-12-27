/* The F1 page's Modern style without the game (menu_modern.py builds and runs this): the real page code, on stand-ins
 * for the renderer, the controllers and the wheel. */
#include "../../src/gt5p_settings_ui.cpp"
#include "../../src/gt5p_menu_sign.h"
#include <chrono>

extern "C" {
int stub_fn() { return 0; }
int g_ticks, g_tick; void pad_menu_tick(int kind) { g_ticks++; g_tick = kind; }
int stub_one() { return 1; }
volatile int g_pad_input_blocked; volatile uint32_t g_pad_menu_buttons; volatile unsigned g_pad_chords[16]; volatile uint32_t g_pad_inject_buttons;
void (*g_pad_screen_hook)(const char*); int (*rsx_d3d12_on_escape)(void); uint8_t* vm_base; volatile LONG g_gt5p_game_speed;
int g_w = 1280, g_h = 720, g_sent; bool g_shown; std::vector<uint32_t> g_px; RsxOverlayStage g_stage; bool g_moved; unsigned long long g_count;
void rsx_d3d12_backbuffer_size(int* w, int* h) { *w = g_w; *h = g_h; }
int rsx_d3d12_overlay_available(void) { return 1; }
void rsx_d3d12_overlay_set(const void* p, int w, int h, int, int) { g_shown = p != nullptr; g_sent++; if (p) g_px.assign((const uint32_t*)p, (const uint32_t*)p + (size_t)w * h); }
void rsx_d3d12_overlay_stage(const RsxOverlayStage* s, int) { g_moved = s != nullptr; g_stage = s ? *s : RsxOverlayStage{}; }
unsigned long long rsx_d3d12_backend_present_count(void) { return g_count; }
int wheel_host_pose(float o[4]) { o[0] = -.4f; o[1] = .7f; o[2] = .2f; o[3] = 0; return 1; }
int wheel_host_raw(WheelRawUi* o) { memset(o, 0, sizeof *o); o->connected = 1; strcpy(o->name, "G29 Driving Force Racing Wheel"); return 1; }
int rsx_d3d12_rt_status(char* b, size_t n) { snprintf(b, n, "off"); return 1; }
}
int gt5p_glyphs_effective() { return 1; }

static int bad;
#define CHECK(x, ...) do { if (!(x)) { bad++; printf("FAIL %s: ", #x); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ui::Pixels g_back;
/* The page over a picture, moved and darkened about as the renderer does it. */
static void save(const std::wstring& file)
{
    std::vector<uint32_t> out((size_t)g_w * g_h, 0xFF202326u);
    for (int y = 0; y < g_h; y++) for (int x = 0; x < g_w; x++) {
        float b[3] = { 38, 35, 32 };
        if (g_back.w) {
            const double k = std::max((double)g_w / g_back.w, (double)g_h / g_back.h);
            const int sx = (int)((x + g_stage.left * g_h) / k), sy = (int)((y + g_stage.up * g_h) / k);
            for (int c = 0; c < 3; c++) b[c] = sx < (int)g_back.w && sy < (int)g_back.h ? g_back.bgra[((size_t)sy * g_back.w + sx) * 4 + c] : 12.f;
        }
        const float u = (float)(g_w - x) / g_h * 720, v = (float)y / g_h;
        float d = g_stage.side * .9f * std::clamp((830 - u) / 220, 0.f, 1.f);
        d = std::max(d, g_stage.low * .85f * std::clamp((v - .36f) / .3f, 0.f, 1.f)); d = std::max(d, g_stage.ask * .9f * std::clamp((v - .3f) / .5f, 0.f, 1.f));
        d = std::max(d, g_stage.side * .8f * std::clamp((.14f - v) / .1f, 0.f, 1.f)); d = 1 - (1 - d) * (1 - g_stage.all);
        const uint32_t p = g_px[(size_t)y * g_w + x]; const float a = 1 - (p >> 24) / 255.f;
        uint32_t o = 0xFF000000u;
        for (int c = 0; c < 3; c++) o |= (uint32_t)std::min(255.f, (b[c] * (1 - d) + 12 * d) * a + ((p >> (8 * c)) & 255)) << (8 * c);
        out[(size_t)y * g_w + x] = o;
    }
    ui::Ref<IWICImagingFactory> f; ui::Ref<IWICStream> s; ui::Ref<IWICBitmapEncoder> e; ui::Ref<IWICBitmapFrameEncode> fr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()));
    f->CreateStream(s.put()); s->InitializeFromFilename(file.c_str(), GENERIC_WRITE);
    f->CreateEncoder(GUID_ContainerFormatPng, nullptr, e.put()); e->Initialize(s.p, WICBitmapEncoderNoCache); e->CreateNewFrame(fr.put(), nullptr); fr->Initialize(nullptr);
    fr->SetSize(g_w, g_h); WICPixelFormatGUID q = GUID_WICPixelFormat24bppBGR; fr->SetPixelFormat(&q);
    std::vector<BYTE> rgb; rgb.reserve(out.size() * 3); for (uint32_t o : out) { rgb.push_back((BYTE)o); rgb.push_back((BYTE)(o >> 8)); rgb.push_back((BYTE)(o >> 16)); }
    fr->WritePixels(g_h, g_w * 3, (UINT)rgb.size(), rgb.data()); fr->Commit(); e->Commit();
}
/* Until nothing moves. */
static void settle() { for (int i = 0; i < 400 && s_modern_open; i++) { modern_tick(); if (!s_modern->menu.dirty && !s_modern->menu.moving) return; Sleep(1); } }
static int find(const wchar_t* section, const wchar_t* label) { for (int i = 0; i < (int)items().size(); i++) if (!wcscmp(items()[i].section, section) && !wcscmp(items()[i].label, label)) return i; return -1; }

static void places()
{
    std::vector<int> n(items().size());
    for (const ModernPlace& p : modern_map().all) if (p.id >= 0) n[p.id]++;
    for (size_t i = 0; i < n.size(); i++) CHECK(n[i] == 1, "%ls/%ls has %d places in gt5p_menu_map.h", items()[i].section, items()[i].label, n[i]);
    int acts = 0;
    for (const gt5p_menu::Place& p : gt5p_menu::kPlaces) {
        int used = 0;
        for (const ModernPlace& q : modern_map().all) if (q.at == &p) {
            used++;
            if (q.id < 0) { acts++; continue; }
            if (p.choices) { int c = 1; for (const wchar_t* s = p.choices; *s; s++) c += *s == L'|'; CHECK(c == (int)items()[q.id].choices.size(), "%ls/%ls: %d words for %d choices", p.section, p.label, c, (int)items()[q.id].choices.size()); }
        }
        CHECK(used, "%ls/%ls in gt5p_menu_map.h is no setting", p.section ? p.section : L"action", p.label ? p.label : L"(all)");
        if (p.needs) { int f = 0; for (const Item& it : items()) f += modern_is(it, p.needs); CHECK(f == 1, "needs %ls", p.needs); }
    }
    CHECK(acts == 6, "%d actions", acts);
    printf("%d settings, %d places, %d actions\n", (int)items().size(), (int)modern_map().all.size(), acts);
}

int wmain(int argc, wchar_t** argv)
{
    const std::wstring out = argc > 1 ? argv[1] : L"", assets = argc > 2 ? argv[2] : L"assets", back = argc > 3 ? argv[3] : L"";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!back.empty()) CHECK(ui::load_image(back, 0, 0, g_back), "no picture");
    places();
    s_boot = s_edit = gt5p_settings_file();
    CHECK(s_edit.menu_style == 1, "Modern is not the default");
    set_open(true);
    CHECK(modern_active(), "not Modern");
    if (!modern_active()) return 1;
    auto& m = s_modern->menu;
    m.assets = assets;
    CHECK(g_moved && g_gt5p_menu_shown, "the picture stays");
    settle();

    /* every group, at every size; the words fit */
    m.animate = false;
    const int sizes[][2] = { {1280, 720}, {1920, 1080}, {3440, 1440}, {3840, 2160} };
    for (int z = 0; z < 4; z++) {
        g_w = sizes[z][0]; g_h = sizes[z][1];
        double sum = 0, most = 0; int count = 0;
        for (int p = 0; p < (int)m.host.pages.size(); p++) for (int g = 0; g < (int)m.host.groups(p).size(); g++) {
            m.place(p, g, 0);
            const auto R = m.rows();
            for (int i = 0; i < (int)R.size(); i++) {
                m.place(p, g, i);
                if (z == 0 || i == 0) settle();
                if (z == 0) {
                    const auto& r = R[i];
                    float v = r.value.empty() ? 0 : m.c.width(r.value, gt5p_menu::Menu::kKey) + 20;
                    if (r.kind == gt5p_menu::Kind::onoff) v = 40; else for (const auto& c : r.choices) v = std::max(v, m.c.width(c, gt5p_menu::Menu::kVal) + 74);
                    const float w = m.c.width(r.name, gt5p_menu::Menu::kRow) + (r.symbol ? 34 : 0) + (r.sub.empty() ? 0 : m.c.width(r.sub, gt5p_menu::Menu::kSmallest) + 9), room = r.cell ? 294.f : 638.f;
                    CHECK(r.kind == gt5p_menu::Kind::action || w + v + 12 <= room, "%ls: %.0f + %.0f of %.0f", r.name.c_str(), w, v, room);
                    CHECK(m.info_end <= 720 - 52, "%ls: its text ends at %.0f", r.name.c_str(), m.info_end);
                    CHECK(!r.help.empty(), "%ls: no help", r.name.c_str());
                }
                if (i == 0) {
                    const auto t0 = std::chrono::steady_clock::now(); m.dirty = true; modern_tick();
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); sum += ms; most = std::max(most, ms); count++;
                }
            }
            if (!out.empty() && z == 1) { m.place(p, g, 0); settle(); save(out + L"\\" + std::to_wstring(p) + std::to_wstring(g) + L" " + m.host.pages[p] + L" - " + m.host.groups(p)[g] + L".png"); }
        }
        printf("%dx%d: %.1f ms a picture, %.1f at most (%d)\n", g_w, g_h, sum / count, most, count);
    }

    /* values */
    g_w = 1920; g_h = 1080;
    const int res = find(L"VIDEO", L"Resolution"), aspect = find(L"VIDEO", L"Aspect ratio"), dead = find(L"CONTROLLERS", L"Trigger dead zone");
    modern_goto(res); int v = choice_index(items()[res]);
    modern_key(VK_RIGHT); CHECK(choice_index(items()[res]) == (v + 1) % 4, "right"); modern_key(VK_LEFT); CHECK(choice_index(items()[res]) == v, "left");
    modern_goto(aspect); modern_key(VK_RETURN); CHECK(s_edit.ultrawide && m.host.pending() == 1, "needs a restart");
    settle(); if (!out.empty()) save(out + L"\\x restart.png");
    modern_key(VK_RETURN); CHECK(!m.host.pending(), "back again");
    modern_key('X'); CHECK(m.view == gt5p_menu::View::peek && g_moved && !g_gt5p_menu_shown, "peek"); settle(); if (!out.empty()) save(out + L"\\x see.png");
    modern_key('X'); CHECK(m.view == gt5p_menu::View::menu, "peek back");
    /* the mouse on a slider */
    modern_goto(dead); settle();
    const auto R = m.rows(); const int row = m.at();
    gt5p_menu::Rect track; for (const auto& h : m.hits) if (h.r.h == 34 && h.r.x < 40 && h.r.w > 300) track = h.r;
    CHECK(R[row].slider && track.w > 0, "no slider");
    m.mouse(track.right() - 12, track.y + 17); m.click(); CHECK(choice_index(items()[dead]) == (int)R[row].choices.size() - 1, "slider end"); m.mouse(track.x + 5, track.y + 17); CHECK(choice_index(items()[dead]) == 0, "slider start"); m.release();
    /* keys, the wheel, the name */
    modern_goto(find(L"KEYBOARD", L"Cross")); modern_key(VK_RETURN); CHECK(s_capture >= 0, "key"); settle(); if (!out.empty()) save(out + L"\\x key.png");
    capture_key('K'); redraw(); settle(); CHECK(s_edit.keys[items()[find(L"KEYBOARD", L"Cross")].key] == 'K', "key kept");
    modern_goto(kActKeys); modern_key(VK_RETURN); CHECK(s_edit.keys[items()[find(L"KEYBOARD", L"Cross")].key] != 'K', "keys back");
    modern_goto(find(L"WHEEL MAP", L"Clutch")); modern_key(VK_DELETE); settle(); if (!out.empty()) save(out + L"\\x wheel.png"); modern_goto(kActWheel); modern_key(VK_RETURN);
    modern_goto(find(L"GAME", L"Player name")); modern_key(VK_RETURN); CHECK(s_text >= 0, "typing"); s_text_buf = "Racer"; redraw(); settle(); if (!out.empty()) save(out + L"\\x name.png"); text_key(VK_RETURN); CHECK(s_edit.player_name == "Racer" && s_text < 0, "name");
    m.animate = true;
    /* the other style and back: the same row */
    modern_goto(find(L"SYSTEM", L"Menu style")); modern_key(VK_RETURN); CHECK(!s_edit.menu_style && s_style_changed, "style"); modern_switch();
    CHECK(!modern_active() && s_open && g_shown && !g_moved && rows()[s_sel] == find(L"SYSTEM", L"Menu style"), "Original");
    set_value(rows()[s_sel], 1); modern_switch(); CHECK(modern_active() && modern_id(m.at()) == find(L"SYSTEM", L"Menu style"), "Modern again");
    /* a controller's press is felt when it changed something: 1 a step, 2 a choice */
    { const auto felt = [&](uint32_t act) { g_tick = 0; const MenuPlace was = menu_place(); if (modern_active()) modern_pad(act); else { if (act & kDown) move_sel(1); if (act & kRight) activate(1); if (act & kR1) switch_section(1); if (act & kCross) press(); if (act & kCircle) ::back(); } menu_felt(was, act); return g_tick; };
      modern_goto(res); CHECK(felt(kDown) == 1, "a row"); CHECK(felt(kUp) == 1, "back up"); CHECK(felt(kRight) == 1, "a value"); CHECK(felt(kLeft) == 1, "back"); CHECK(felt(kR1) == 1 && felt(kL1) == 1, "a page"); CHECK(felt(1u << 9) == 1 && felt(1u << 8) == 1, "a group");
      CHECK(felt(kCross) == 2, "a choice"); felt(kLeft); CHECK(felt(1u << 15) == 2 && felt(1u << 15) == 2, "see the picture"); modern_goto(find(L"SYSTEM", L"Menu style")); CHECK(felt(1u << 15) == 0, "a button that does nothing here"); CHECK(felt(0) == 0, "nothing pressed"); modern_goto(res);
      set_value(find(L"SYSTEM", L"Menu style"), 0); modern_switch(); CHECK(!modern_active() && felt(kDown) == 1 && felt(kCross) == 2 && s_drop && felt(kDown) == 1 && felt(kCircle) == 2 && !s_drop && felt(kR1) == 1, "in Original too, with its list of choices"); set_value(find(L"SYSTEM", L"Menu style"), 1); modern_switch(); CHECK(modern_active(), "Modern"); }
    /* the question */
    settle(); modern_goto(kActQuit); modern_key(VK_RETURN); CHECK(m.view == gt5p_menu::View::ask && m.qsel == 0, "asks"); settle(); if (!out.empty()) save(out + L"\\x quit.png");
    modern_key(VK_RETURN); CHECK(m.view == gt5p_menu::View::menu && s_open, "keeps playing");
    std::wstring long_text = L"Found 9 glitched car(s) in your garage save:\n  - 5 can be repaired without losing the car (missing 2.00+ fields)\n  - 4 have blank car data and will be removed\n\nAffected cars:\n  #1 a\n  #2 b\n  #3 c\n  #4 d\n  ... and 5 more\n\nThe backup save (BCUS98114-BKUP) also has 3 glitched car(s) and will be repaired too.\n\nA backup copy of your save will be created first.\nThe game will restart immediately after repairing so it loads the fixed save cleanly.\n\nProceed?";
    int yes = 0; ask_player(L"Repair garage", long_text, L"Repair and restart", L"Cancel", 0, [&] { yes++; }); settle(); if (!out.empty()) save(out + L"\\x garage.png");
    modern_key(VK_RIGHT); modern_key(VK_RETURN); CHECK(yes == 1 && m.view == gt5p_menu::View::menu, "yes");
    ask_player(L"Repair garage", L"Read me", L"", L"Close", 0, [&] { yes++; }); modern_key(VK_RIGHT); CHECK(m.qsel == 0, "one button"); modern_key(VK_ESCAPE); CHECK(yes == 2, "read");
    /* closing */
    modern_key(VK_ESCAPE); CHECK(!s_open && !g_moved, "closes"); for (int i = 0; i < 300 && s_modern_open; i++) { modern_tick(); Sleep(2); }
    CHECK(!s_modern_open && !g_shown && !g_gt5p_menu_shown, "gone");
    set_quit(true); CHECK(modern_active() && s_quit, "Escape asks"); modern_key(VK_ESCAPE); CHECK(!s_quit, "Escape answers"); for (int i = 0; i < 300 && s_modern_open; i++) { modern_tick(); Sleep(2); }
    CHECK(!g_shown, "gone after the question");
    /* a message */
    { std::vector<uint32_t> px; int w = 0, h = 0; CHECK(gt5p_menu_sign(L"Picture saved", true, 1080, 1, px, w, h) && w > 150 && h == 66, "message %dx%d", w, h);
      if (!out.empty() && w) { g_w = w; g_h = h; g_px = px; g_stage = {}; save(out + L"\\x message.png"); } }
    /* "Preparing shaders": painted once, then only what changed */
    { std::vector<uint32_t> px, all; int from = -1;
      PrepPage p; p.text = L"The shaders of every car and track are built from your disc, once. After that they no longer make the game stutter."; p.step = L"Step 2 of 2: building the shaders";
      p.count = L"12,345 of 35,650"; p.left = L"About 7 minutes left"; p.key = L"Play now"; p.foot = L"The rest is built at the next start."; p.done = .41; p.assets = m.assets;
      const auto shoot = [&](const wchar_t* name) { if (!out.empty()) { g_h = (int)(px.size() / g_w); g_px = px; g_stage = {}; save(out + name); } };
      const int sizes[][2] = {{1920, 1080}, {3440, 1440}, {1024, 768}, {1280, 1024}, {640, 360}};
      const wchar_t* const names[] = {L"\\p 1080.png", L"\\p 21x9.png", L"\\p 4x3.png", L"\\p 5x4.png", L"\\p small.png"};
      for (int i = 0; i < 5; ++i) { g_w = sizes[i][0]; p.done = .41; CHECK(gt5p_menu_prep(p, sizes[i][0], sizes[i][1], px, from) == 1 && !from && px.size() == (size_t)sizes[i][0] * sizes[i][1], "prep %d", i);
        CHECK(gt5p_menu_prep(p, sizes[i][0], sizes[i][1], px, from) == 0, "prep %d again", i);
        p.done = .63; LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        CHECK(gt5p_menu_prep(p, sizes[i][0], sizes[i][1], px, from) == 1 && from > sizes[i][1] / 3, "prep %d a step", i); QueryPerformanceCounter(&b);
        printf("prep %dx%d: a step %.1f ms\n", sizes[i][0], sizes[i][1], 1000. * (b.QuadPart - a.QuadPart) / f.QuadPart); shoot(names[i]);
        all = px; gt5p_menu_prep_end(); std::vector<uint32_t> fresh; gt5p_menu_prep(p, sizes[i][0], sizes[i][1], fresh, from); CHECK(fresh == all, "prep %d: a step leaves something behind", i); }
      /* a controller's own button instead of Enter, changed while the page is up */
      const wchar_t* const pads[] = {L"\\p PlayStation.png", L"\\p Xbox.png", L"\\p Nintendo.png"}; g_w = 1920; p.glyphs = 4; gt5p_menu_prep(p, 1920, 1080, px, from);
      for (int g = 1; g <= 3; ++g) { all = px; p.glyphs = g; CHECK(gt5p_menu_prep(p, 1920, 1080, px, from) == 1 && from > 360 && px != all, "prep button %d", g); shoot(pads[g - 1]); }
      gt5p_menu_prep_end(); }
    printf(bad ? "%d failed\n" : "menu_modern: ok\n", bad);
    return bad != 0;
}
