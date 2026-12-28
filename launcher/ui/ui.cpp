// The launcher's window: Windows, input and threads. What it shows is in app.h.
// The launcher itself is built for the Windows 7 headers; this file asks for newer calls at run time.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include "app.h"
#include "pads.h"
#pragma comment(lib, "d2d1")
#pragma comment(lib, "dwrite")
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "dxgi")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "advapi32")

namespace ui {
namespace {
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The newest of the player's own pictures (F12 saves them), with the day they were taken.
struct Found { std::filesystem::path file; std::wstring order; int day = 0, month = 0; };
std::vector<Found> newest_pictures(const std::wstring& folder, size_t most) {
    std::vector<Found> all; std::error_code e;
    if (folder.empty()) return all;
    for (std::filesystem::directory_iterator i(folder, std::filesystem::directory_options::skip_permission_denied, e), end; !e && i != end; i.increment(e)) {
        auto ext = i->path().extension().wstring(); for (auto& c : ext) c = (wchar_t)towlower(c);
        if (ext != L".png" || !i->is_regular_file(e)) continue;
        const auto name = i->path().stem().wstring();
        Found f; f.file = i->path(); int y = 0, h = 0, m = 0, s = 0;
        if (swscanf_s(name.c_str(), L"GT5 %d-%d-%d %d-%d-%d", &y, &f.month, &f.day, &h, &m, &s) < 3 || f.month < 1 || f.month > 12) continue;   // ours only
        f.order = name.substr(4); all.push_back(std::move(f));
    }
    std::sort(all.begin(), all.end(), [](const Found& a, const Found& b) { return a.order > b.order; });
    if (all.size() > most) all.resize(most);
    return all;
}
std::wstring day_text(const Found& f) {
    static const wchar_t* const months[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};
    return std::to_wstring(f.day) + L" " + months[f.month - 1];
}

constexpr UINT kRun = WM_APP + 1, kPad = WM_APP + 2, kSeen = WM_APP + 3, kPicture = WM_APP + 4;
struct Loaded { Picture picture; bool last; };

// How strong a controller ticks: the setting, or PAD_MENU_HAPTICS (0 off) as in the game.
int tick_level(const Gt5pSettings& s) {
    const char* all = getenv("PAD_CONTROLS_POLISH"); const char* e = getenv("PAD_MENU_HAPTICS");
    if (all && !strcmp(all, "0")) return 0;
    return e && *e >= '0' && *e <= '3' && !e[1] ? *e - '0' : std::clamp(s.menu_haptics, 0, 3);
}

struct Ui {
    std::unique_ptr<App> app;
    HWND hwnd = nullptr;
    std::thread thread;
    PadThread pads;
    std::thread loader; std::atomic<bool> stop_loading{false};
    Ref<ID2D1HwndRenderTarget> target;
    bool d2d_sw = false;
    int d2d_fail_streak = 0;
    float scale = 1, dpi = 1;
    bool dirty = true, front = false, tracking = false, sizing = false;
    std::atomic<bool> controller{false}, closing{false};
    float grab_x = -1, grab_y = -1;
    std::mutex lock; HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr), answered = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::deque<Command> commands;
    Answer answer;

    void push(Command c) { std::lock_guard g(lock); commands.push_back(std::move(c)); SetEvent(ready); }
    // Runs f on the window's thread, between two pictures.
    void run(std::function<void()> f) { if (hwnd) SendMessageW(hwnd, kRun, 0, reinterpret_cast<LPARAM>(&f)); }

    void measure() {
        RECT r; GetClientRect(hwnd, &r);
        const float w = (float)std::max(1L, r.right), h = (float)std::max(1L, r.bottom);
        scale = std::max(.5f, std::min(dpi, std::min(w / 960, h / 620)));
        if (target) target->Resize({(UINT32)w, (UINT32)h});
        app->fresh = true; dirty = true;
    }
    bool make_target() {
        RECT r; GetClientRect(hwnd, &r);
        for (auto& p : app->pictures) p.bitmap.reset();
        app->c.target(nullptr);
        // PT5_UI_D2D_SW=1 forces software Direct2D; =0 disables automatic fallback.
        const char* sw_env = getenv("PT5_UI_D2D_SW");
        const bool force_sw = (sw_env && sw_env[0] == '1' && !sw_env[1]);
        const bool allow_sw = !(sw_env && sw_env[0] == '0' && !sw_env[1]);
        const auto hwnd_props = D2D1::HwndRenderTargetProperties(hwnd, {(UINT32)std::max(1L, r.right), (UINT32)std::max(1L, r.bottom)});
        const auto px = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
        HRESULT hr = E_FAIL;
        if (!force_sw && !d2d_sw)
            hr = app->shared.d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, px, 96, 96), hwnd_props, target.put());
        if (FAILED(hr) && (force_sw || allow_sw)) {
            hr = app->shared.d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, px, 96, 96), hwnd_props, target.put());
            if (SUCCEEDED(hr)) d2d_sw = true;
        }
        if (FAILED(hr)) return false;
        app->c.target(target.p); app->c.dpi = scale;
        return true;
    }
    bool paint() {
        if (!target && !make_target()) return false;
        const auto size = target->GetPixelSize();
        app->c.dpi = scale;
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
        const bool more = app->draw(size.width / scale, size.height / scale, seconds());
        if (target->EndDraw() != S_OK) {
            target.reset();
            if (++d2d_fail_streak >= 3) d2d_sw = true;
            return true;
        }
        d2d_fail_streak = 0;
        return more;
    }
    void point(LPARAM l) { app->mouse_x = GET_X_LPARAM(l) / scale; app->mouse_y = GET_Y_LPARAM(l) / scale; dirty = true; }
    void key(char k, bool from_pad) {
        controller = from_pad; dirty = true;
        if (!from_pad) { app->press(k); return; }
        if (const int kind = app->press_felt(k)) pads.tick(kind, tick_level(app->s));
    }

    // X, Alt+F4 or Windows ending: whatever is asked gets its "cancel", then the launcher's code hears "quit".
    void ask_to_close() {
        if (closing.exchange(true)) return;
        if (app->busy && app->can_stop) app->stopping = true;
        if (app->asking) { if (!app->q.cancel) app->q.cancel = -1; app->cancel_answer(); }
        Command quit; quit.what = Do::quit; push(quit); dirty = true;
    }
    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
        case kRun: (*reinterpret_cast<std::function<void()>*>(l))(); dirty = true; return 0;
        case kPad: if (w) { if (l) app->glyphs = (int)l; key((char)w, true); } return 0;
        case kSeen: if (w) app->glyphs = (int)w; else app->glyphs = 4; dirty = true; return 0;
        case kPicture: {
            std::unique_ptr<Loaded> p(reinterpret_cast<Loaded*>(l));
            if (p->picture.pixels.w) { app->pictures.push_back(std::move(p->picture)); if (app->pictures.size() == 1) app->picture_in = app->animate ? 0.f : 1.f; }
            app->pictures_known = app->pictures_known || p->last || !app->pictures.empty(); dirty = true; return 0;
        }
        case WM_NCCALCSIZE:
            if (!w) break;
            if (IsZoomed(hwnd)) {   // a maximised window reaches over the monitor's edges by the frame
                auto& r = reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0]; MONITORINFO m{sizeof m};
                GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &m); r = m.rcWork;
            }
            return 0;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(hwnd, &p); RECT r; GetClientRect(hwnd, &r);
            if (!IsZoomed(hwnd)) {
                const int b = (int)(6 * dpi); const bool left = p.x < b, right = p.x >= r.right - b, top = p.y < b, bottom = p.y >= r.bottom - b;
                if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT; if (right) return HTRIGHT;
            }
            const float x = p.x / scale, y = p.y / scale;
            if (y < App::kTop) { for (const auto& h : app->hits) if (h.r.has(x, y)) return HTCLIENT; return HTCAPTION; }
            return HTCLIENT;
        }
        case WM_NCMOUSEMOVE: app->mouse_x = app->mouse_y = -1; dirty = true; break;
        case WM_MOUSEMOVE:
            point(l);
            if (!tracking) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd, 0}; tracking = TrackMouseEvent(&t); }
            return 0;
        case WM_MOUSELEAVE: tracking = false; app->mouse_x = app->mouse_y = -1; dirty = true; return 0;
        case WM_LBUTTONDOWN: point(l); grab_x = app->mouse_x; grab_y = app->mouse_y; SetCapture(hwnd); return 0;
        case WM_LBUTTONUP:
            ReleaseCapture(); point(l);
            if (grab_x >= 0 && std::fabs(grab_x - app->mouse_x) < 12 && std::fabs(grab_y - app->mouse_y) < 12) { controller = false; app->click(app->mouse_x, app->mouse_y); }
            grab_x = -1; return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(hwnd, &p);
            app->wheel(GET_WHEEL_DELTA_WPARAM(w) / 120.f, p.x / scale); dirty = true; return 0;
        }
        case WM_KEYDOWN: {
            const bool repeat = l & (1 << 30); char k = 0;
            switch (w) {
            case VK_UP: k = 'u'; break; case VK_DOWN: k = 'd'; break; case VK_LEFT: k = '<'; break; case VK_RIGHT: k = '>'; break;
            case VK_PRIOR: k = 'U'; break; case VK_NEXT: k = 'D'; break;
            case VK_TAB: k = GetKeyState(VK_SHIFT) < 0 ? 'u' : 'd'; break;
            case VK_RETURN: case VK_SPACE: k = 'a'; break; case VK_ESCAPE: k = 'b'; break;
            case 'X': k = 'x'; break; case 'Y': k = 'y'; break; case 'Q': k = 'l'; break; case 'E': k = 'r'; break;
            case 'Z': k = 'L'; break; case 'C': k = 'R'; break;
            case VK_DELETE: if (app->page == Page::mods) k = 'y'; break;
            }
            if (!k || (repeat && !strchr("ud<>UD", k))) return 0;
            app->glyphs = 4; key(k, false); return 0;
        }
        case WM_DROPFILES: {
            const HDROP d = reinterpret_cast<HDROP>(w); wchar_t path[2048];
            if (DragQueryFileW(d, 0, path, 2048) && !app->asking && !app->busy && !app->start && !app->waiting) {
                Command c; c.what = Do::drop; c.page = app->page; c.version = app->m.selected; c.path = path; app->command(c); dirty = true;
            }
            DragFinish(d); return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                bool hand = false; for (const auto& h : app->hits) hand = hand || app->over(h.r);
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW)); return TRUE;
            }
            break;
        case WM_ACTIVATE: front = LOWORD(w) != WA_INACTIVE; dirty = true; return 0;
        case WM_NCACTIVATE: return TRUE;                     // no frame of Windows' to repaint
        case WM_SIZE: if (w != SIZE_MINIMIZED) { measure(); paint(); } return 0;
        case WM_DPICHANGED: {
            dpi = LOWORD(w) / 96.f; const RECT& r = *reinterpret_cast<RECT*>(l);
            SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE); measure(); return 0;
        }
        case WM_GETMINMAXINFO: { auto& m = *reinterpret_cast<MINMAXINFO*>(l); m.ptMinTrackSize = {(LONG)(720 * dpi), (LONG)(465 * dpi)}; return 0; }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: ValidateRect(hwnd, nullptr); dirty = true; return 0;
        case WM_SETTINGCHANGE: motion(); break;
        case WM_CLOSE: ask_to_close(); return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(hwnd, msg, w, l);
    }
    void motion() { BOOL on = TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0); app->animate = on != FALSE; dirty = true; }

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCCREATE) { auto* u = static_cast<Ui*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); u->hwnd = h; SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(u)); }
        auto* u = reinterpret_cast<Ui*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        return u ? u->message(m, w, l) : DefWindowProcW(h, m, w, l);
    }
    bool make_window() {
        // Sharp on every monitor; the launcher's own dialogs stay as they were.
        if (const auto f = reinterpret_cast<HANDLE(WINAPI*)(HANDLE)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"))) f(reinterpret_cast<HANDLE>(-4));
        static const wchar_t* const name = L"PT5Launcher";
        WNDCLASSEXW c{sizeof c}; c.style = CS_HREDRAW | CS_VREDRAW; c.lpfnWndProc = proc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = name;
        c.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hIcon = static_cast<HICON>(LoadImageW(c.hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
        c.hIconSm = static_cast<HICON>(LoadImageW(c.hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
        RegisterClassExW(&c);
        POINT at; GetCursorPos(&at); MONITORINFO m{sizeof m}; const HMONITOR monitor = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY); GetMonitorInfoW(monitor, &m);
        dpi = 1;
        if (const HMODULE sh = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
            if (const auto f = reinterpret_cast<HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*)>(GetProcAddress(sh, "GetDpiForMonitor"))) { UINT x = 96, y = 96; if (SUCCEEDED(f(monitor, 0, &x, &y))) dpi = x / 96.f; }
        const LONG ww = m.rcWork.right - m.rcWork.left, wh = m.rcWork.bottom - m.rcWork.top, w = (LONG)(1280 * dpi), h = (LONG)(760 * dpi);
        const bool full = w > ww * .96 || h > wh * .96;      // a handheld or a small screen: use all of it
        const LONG cw = std::min(w, ww), ch = std::min(h, wh);
        const DWORD style = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
        if (!CreateWindowExW(0, name, L"Project Tourline 5", style, m.rcWork.left + (ww - cw) / 2, m.rcWork.top + (wh - ch) / 2, cw, ch, nullptr, nullptr, c.hInstance, this)) return false;
        const MARGINS edge{0, 0, 1, 0}; DwmExtendFrameIntoClientArea(hwnd, &edge);
        const BOOL dark = TRUE; DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark);
        const int round = 2; DwmSetWindowAttribute(hwnd, 33, &round, sizeof round);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        DragAcceptFiles(hwnd, TRUE);
        motion(); measure(); app->fresh = true;
        if (!make_target()) { DestroyWindow(hwnd); return false; }
        dirty = paint();
        ShowWindow(hwnd, full ? SW_SHOWMAXIMIZED : SW_SHOW);
        // After a crash the game's window was in front, so Windows may refuse this once.
        if (!SetForegroundWindow(hwnd)) { const DWORD other = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId();
            if (AttachThreadInput(me, other, TRUE)) { SetForegroundWindow(hwnd); AttachThreadInput(me, other, FALSE); } }
        front = GetForegroundWindow() == hwnd;
        return true;
    }
    // PT5_UI_STATE=<file>: what the window shows, for scripts/test/launcher_window.py.
    std::wstring state_file, state;
    void write_state() {
        const auto now = app->describe();
        if (now == state) return;
        state = now;
        const int n = WideCharToMultiByte(CP_UTF8, 0, now.c_str(), (int)now.size(), nullptr, 0, nullptr, nullptr);
        std::string text(n, 0); WideCharToMultiByte(CP_UTF8, 0, now.c_str(), (int)now.size(), text.data(), n, nullptr, nullptr);
        const HANDLE f = CreateFileW((state_file + L".new").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        DWORD done; WriteFile(f, text.data(), n, &done, nullptr); CloseHandle(f);
        if (!MoveFileExW((state_file + L".new").c_str(), state_file.c_str(), MOVEFILE_REPLACE_EXISTING)) state.clear();   // being read: again soon
    }
    void loop() {
        MSG m; double drawn = 0;
        wchar_t file[MAX_PATH]; if (const DWORD n = GetEnvironmentVariableW(L"PT5_UI_STATE", file, MAX_PATH); n && n < MAX_PATH) state_file = file;
        for (;;) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) return; TranslateMessage(&m); DispatchMessageW(&m); }
            if (!state_file.empty()) write_state();
            const bool shown = !IsIconic(hwnd);
            const double now = seconds(), wake = app->wake_at();
            const bool drifts = app->start || (front && app->animate && !app->pictures.empty() && app->page != Page::setup);
            if (wake && now >= wake) { dirty = true; if (now >= app->note_until) app->note.clear(); }
            if (shown && (dirty || (drifts && now - drawn > .032))) { dirty = false; if (paint()) dirty = true; drawn = now; if (dirty) continue; }
            const DWORD limit = !shown ? INFINITE : drifts ? 33 : wake ? (DWORD)std::max(1., (wake - now) * 1000) : INFINITE;
            MsgWaitForMultipleObjectsEx(0, nullptr, limit, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
    }
    void load_pictures(std::wstring folder) {
        loader = std::thread([this, folder = std::move(folder)] {
            const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            for (const auto& f : newest_pictures(folder, 4)) {
                if (stop_loading) break;
                auto p = std::make_unique<Loaded>(); p->last = false;
                if (!load_image(f.file.wstring(), 1920, 1080, p->picture.pixels) || p->picture.pixels.w < 640) continue;
                p->picture.date = day_text(f);
                if (PostMessageW(hwnd, kPicture, 0, reinterpret_cast<LPARAM>(p.get()))) p.release();
            }
            auto end = std::make_unique<Loaded>(); end->last = true;
            if (PostMessageW(hwnd, kPicture, 0, reinterpret_cast<LPARAM>(end.get()))) end.release();
            if (SUCCEEDED(co)) CoUninitialize();
        });
    }
};
std::unique_ptr<Ui> g;
int last_glyphs = 4;                                      // the window comes back after a crash: with the same button symbols

// Waits for an event while this thread's own windows and COM go on working.
bool wait_for(HANDLE e, DWORD ms = INFINITE) {
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        const DWORD r = MsgWaitForMultipleObjectsEx(1, &e, ms == INFINITE ? INFINITE : now < end ? (DWORD)(end - now) : 0, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r != WAIT_OBJECT_0 + 1) return r == WAIT_OBJECT_0;
        MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
}
bool make_app(App& a, Page page, const Model& model, const Gt5pSettings& settings, const Options& options) {
    if (!a.shared.make()) return false;
    a.options = options; a.m = model; a.s = settings; a.page = page; a.glyphs = last_glyphs;
    a.now = seconds(); a.clamp();
    return true;
}
}

bool open(Page page, const Model& model, const Gt5pSettings& settings, const Options& options) {
    if (g) { show(page); set(model); return true; }
    g = std::make_unique<Ui>();
    HANDLE made = CreateEventW(nullptr, TRUE, FALSE, nullptr); bool ok = false;
    g->thread = std::thread([&, u = g.get()] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        u->app = std::make_unique<App>();
        App& a = *u->app;
        ok = make_app(a, page, model, settings, options);
        a.send = [u](Command c) { u->push(std::move(c)); };
        a.answer = [u](Answer v) { u->answer = v; SetEvent(u->answered); };
        a.minimise = [u] { ShowWindow(u->hwnd, SW_MINIMIZE); };
        a.close = [u] { u->ask_to_close(); };
        ok = ok && u->make_window();
        const bool go = ok; const std::wstring pictures = options.pictures, sdl = options.sdl;
        SetEvent(made);
        if (go) {
            u->load_pictures(pictures);
            const char* rollback = getenv("PAD_SDL_ENHANCED_REPORTS");
            const bool enhanced = (settings.adaptive_triggers || settings.dualsense_haptics || settings.dualsense_lights || settings.sdl_rumble) && !(rollback && !strcmp(rollback, "0"));
            u->pads.start(sdl, enhanced, [u] { return GetForegroundWindow() == u->hwnd; },
                          [u](char k, int kind) { PostMessageW(u->hwnd, kPad, k, kind); }, [u](int kind) { PostMessageW(u->hwnd, kSeen, kind, 0); });
            u->loop();
            u->pads.end(); u->stop_loading = true; u->loader.join();
        }
        last_glyphs = a.glyphs; u->target.reset(); u->app.reset();
        if (SUCCEEDED(co)) CoUninitialize();
    });
    wait_for(made); CloseHandle(made);
    if (!ok) { g->thread.join(); g.reset(); }
    return ok;
}
void close() {
    if (!g) return;
    g->run([] { DestroyWindow(g->hwnd); });
    wait_for(g->thread.native_handle()); g->thread.join();
    CloseHandle(g->ready); CloseHandle(g->answered); g.reset();
}
bool is_open() { return g != nullptr; }
bool close_wanted() { return g && g->closing; }
void* window() { return g ? g->hwnd : nullptr; }
void show(Page page) { if (g) g->run([&] { App& a = *g->app; const auto note = a.note; a.start = false; a.turn(page); a.note = note; }); }
void set(const Model& model) { if (g) g->run([&] { const int v = model.selected; g->app->m = model; g->app->m.selected = v; g->app->waiting = false; g->app->clamp(); }); }
void say(const std::wstring& text) { if (g) g->run([&] { g->app->now = seconds(); g->app->say(text); }); }
Command wait(unsigned ms) {
    Command quit; quit.what = Do::quit;
    if (!g) return quit;
    for (;;) {
        { std::lock_guard l(g->lock);
          if (g->closing) { g->commands.clear(); return quit; }
          if (!g->commands.empty()) { Command c = std::move(g->commands.front()); g->commands.pop_front(); return c; }
          ResetEvent(g->ready); }
        if (!wait_for(g->ready, ms)) return {};
    }
}
void settings(const Gt5pSettings& s) { if (g) g->run([&] { g->app->s = s; }); }
bool controller_in_use() { return g && g->controller; }
void give_foreground(void* game) {
    if (g) g->run([&] { DWORD pid = 0; GetWindowThreadProcessId((HWND)game, &pid); AllowSetForegroundWindow(pid); SetForegroundWindow((HWND)game); });
}
void starting(const std::wstring& title, const std::wstring& detail) {
    if (!g) return;
    g->run([&] { App& a = *g->app; if (title.empty()) { a.start = false; a.start_steps = 0; return; }
        if (!a.start) { a.turn(Page::play); a.start = true; a.start_steps = 0; a.start_bar = 0; a.start_at = seconds(); }
        if (a.start_title != title || a.start_detail != detail) ++a.start_steps;
        a.start_title = title; a.start_detail = detail; a.waiting = false; });
}
Answer ask(const Question& question) {
    Answer none; none.id = question.cancel; none.row = -1;
    if (!g || question.choices.empty() || (g->closing && question.cancel)) return none;
    ResetEvent(g->answered);
    bool busy = false;                                    // a question in the middle of a task: its progress makes room
    g->run([&] { App& a = *g->app; busy = std::exchange(a.busy, false);
        a.q = question; a.qfocus = std::clamp(question.chosen, 0, (int)question.choices.size() - 1); a.asking = true; a.info_in = 0; a.info_scroll = 0;
        if (IsIconic(g->hwnd)) FlashWindow(g->hwnd, TRUE); });
    wait_for(g->answered);
    if (busy) g->run([] { g->app->busy = true; });
    return g->answer;
}
bool progress(const std::wstring& title, const std::wstring& text, double done, bool can_stop, const Step& step) {
    if (!g) return false;
    bool stop = false;
    g->run([&] { App& a = *g->app; if (!a.busy) { a.stopping = false; a.busy_bar = 0; } a.busy = true;
        if (g->closing && can_stop) a.stopping = true;    // also when the window was closed during a step that cannot stop
        if (a.busy_title != title && step.step.empty()) a.busy_bar = 0;
        a.busy_step = step; a.busy_title = title; a.busy_text = text; a.busy_done = done; a.can_stop = can_stop; stop = a.stopping && can_stop; });
    return stop;
}
void progress_end() { if (g) g->run([] { g->app->busy = g->app->stopping = false; }); }
bool open_held(const std::wstring& sdl) {
    if (GetAsyncKeyState(VK_SHIFT) < 0) return true;
    Pads p; p.open(sdl);
    bool held = false;
    // A pad over Bluetooth needs a moment before it reports its buttons.
    for (const ULONGLONG end = GetTickCount64() + 400; !held && GetTickCount64() < end; Sleep(15)) held = (p.read() & kPadStart) != 0;
    p.close();
    return held;
}

#ifdef PT5_UI_TEST
namespace { std::unique_ptr<App> t; std::deque<Command> t_commands; Answer t_answer; float t_w, t_h; double t_time; }
App& test_app() { return *t; }
void test_begin(Page page, const Model& model, const Gt5pSettings& settings, const Options& options, float width, float height) {
    t.reset(); t = std::make_unique<App>(); t_commands.clear(); t_w = width; t_h = height; t_time = 100;
    make_app(*t, page, model, settings, options);
    t->now = t_time; t->animate = false; t->pictures_known = true;
    t->send = [](Command c) { t_commands.push_back(std::move(c)); };
    t->answer = [](Answer a) { t_answer = a; };
    for (const auto& f : newest_pictures(options.pictures, 4)) { Picture p; if (load_image(f.file.wstring(), 1920, 1080, p.pixels)) { p.date = day_text(f); t->pictures.push_back(std::move(p)); } }
}
void test_press(char k) { t->press(k); }
int test_felt(char k) { return t->press_felt(k); }
int test_tick_level(const Gt5pSettings& s) { return tick_level(s); }
void test_click(float x, float y) { t->mouse_x = x; t->mouse_y = y; t->click(x, y); }
void test_glyphs(int kind) { t->glyphs = kind; }
void test_set(const Model& m) { t->m = m; t->waiting = false; t->clamp(); }
bool test_png(const std::wstring& file, float scale) {
    Ref<IWICImagingFactory> f; Ref<IWICBitmap> b; Ref<ID2D1RenderTarget> rt;
    const UINT w = (UINT)(t_w * scale + .5f), h = (UINT)(t_h * scale + .5f);
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()))) ||
        FAILED(f->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, b.put())) ||
        FAILED(t->shared.d2d->CreateWicBitmapRenderTarget(b.p, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), rt.put()))) return false;
    for (auto& p : t->pictures) p.bitmap.reset();
    t->c.target(rt.p); t->c.dpi = scale;
    HRESULT hr = S_OK;
    for (int i = 0; i < 2; ++i) {   // twice: the second picture has every size of the first
        rt->BeginDraw(); rt->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
        t->draw(t_w, t_h, t_time += .016); hr = rt->EndDraw();
    }
    for (auto& p : t->pictures) p.bitmap.reset();
    t->c.target(nullptr);
    if (FAILED(hr)) return false;
    if (file.empty()) return true;
    Ref<IWICStream> s; Ref<IWICBitmapEncoder> e; Ref<IWICBitmapFrameEncode> frame; WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(f->CreateStream(s.put())) && SUCCEEDED(s->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, e.put())) && SUCCEEDED(e->Initialize(s.p, WICBitmapEncoderNoCache)) &&
           SUCCEEDED(e->CreateNewFrame(frame.put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) &&
           SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WriteSource(b.p, nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(e->Commit());
}
bool test_command(Command& out) { if (t_commands.empty()) return false; out = std::move(t_commands.front()); t_commands.pop_front(); t->waiting = false; return true; }
Answer test_answer() { return std::exchange(t_answer, Answer{}); }
std::wstring test_state() {
    static const wchar_t* const names[] = {L"play", L"settings", L"mods", L"saves", L"system", L"setup", L"crash"};
    return std::wstring(names[(int)t->page]) + L" " + std::to_wstring(t->row()) + (t->page == Page::settings ? L" group " + std::to_wstring(t->group) : L"") + (t->asking ? L" asking" : L"") + (t->busy ? L" busy" : L"");
}
void test_ask(const Question& q) { t->q = q; t->qfocus = q.chosen; t->asking = true; }
void test_progress(const std::wstring& title, const std::wstring& text, double done, bool can_stop, const Step& step) { t->busy = !title.empty(); t->busy_step = step; t->busy_title = title; t->busy_text = text; t->busy_done = done; t->can_stop = can_stop; if (title.empty()) t->stopping = false; }
void test_starting(const std::wstring& title, const std::wstring& detail, int steps) { t->start = !title.empty(); t->start_title = title; t->start_detail = detail; t->start_steps = steps; t->start_at = t_time - 1; }
#endif
}

// What src/gt5p_keymap.cpp tells the game when a key changes. The launcher only reads and writes key names.
extern "C" void pad_keyboard_set_vk(unsigned, int) {}
void gt5p_glyphs_keys_changed() {}
