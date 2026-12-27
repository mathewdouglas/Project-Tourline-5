// The controllers the launcher's window listens to: XInput and SDL2.dll, both loaded only when present.
// They are let go of again before the game starts.
#pragma once
#include <windows.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "../../src/gt5p_ds_click.h"

namespace ui {
// Bits of a controller's state, by the button's place.
enum : unsigned { kPadA = 1, kPadB = 2, kPadX = 4, kPadY = 8, kPadL1 = 16, kPadR1 = 32, kPadL2 = 64, kPadR2 = 128, kPadStart = 256,
                  kPadUp = 512, kPadDown = 1024, kPadLeft = 2048, kPadRight = 4096, kPadTextUp = 8192, kPadTextDown = 16384 };

class Pads {
public:
    struct XState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
    using XGet = DWORD(WINAPI*)(DWORD, XState*); using XSet = DWORD(WINAPI*)(DWORD, WORD*);
private:
    HMODULE xinput = nullptr, sdl = nullptr;
    XGet xget = nullptr; XSet xset = nullptr;   // xset: low motor, high motor
    int (*init)(unsigned) = nullptr; void (*quit)() = nullptr; int (*hint)(const char*, const char*) = nullptr;
    void (*update)() = nullptr; int (*count)() = nullptr; int (*is_pad)(int) = nullptr; void* (*open_pad)(int) = nullptr;
    void (*close_pad)(void*) = nullptr; int (*attached)(void*) = nullptr; int (*type)(void*) = nullptr;
    unsigned char (*button)(void*, int) = nullptr; short (*axis)(void*, int) = nullptr;
    int (*rumble)(void*, unsigned short, unsigned short, unsigned) = nullptr;   // may be missing
    const char* (*path)(void*) = nullptr;                                         // too
    bool larger_reports = false;
    std::vector<void*> pads;
    int joysticks = -1;
    ULONGLONG x_next[4]{};
    unsigned x_down[4]{}; std::vector<unsigned> down;     // what each controller held at the last look
    int last_x = -1; void* last_pad = nullptr;            // the controller that pressed last, by one of the two
    int pulse_x = -1; double pulse_end = 0;
    static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void still() { if (pulse_x >= 0) { WORD off[2]{}; xset(pulse_x, off); pulse_x = -1; } }

    static unsigned sticks(int lx, int ly, int ry) {   // up is positive
        unsigned s = 0;
        if (ly > 16000) s |= kPadUp; if (ly < -16000) s |= kPadDown; if (lx < -20000) s |= kPadLeft; if (lx > 20000) s |= kPadRight;
        if (ry > 14000) s |= kPadTextUp; if (ry < -14000) s |= kPadTextDown;
        return s;
    }
public:
    int glyphs = 0;                      // 1 PlayStation, 2 Xbox, 3 Nintendo: the controller last read with a button down, else any
    // enhanced: a feature that needs a PlayStation controller's larger Bluetooth reports is on; the game asks for them as well.
    // They stay on until the controller is switched off, so the ticks alone never ask.
    void open(const std::wstring& sdl_dll, bool enhanced = false) {
        for (const wchar_t* name : {L"xinput1_4.dll", L"xinput9_1_0.dll"})
            if (!xinput) xinput = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (xinput) xget = reinterpret_cast<XGet>(GetProcAddress(xinput, "XInputGetState")), xset = reinterpret_cast<XSet>(GetProcAddress(xinput, "XInputSetState"));
#ifdef PT5_UI_TEST
        if (test_xget) xget = test_xget, xset = test_xset;
#endif
        if (sdl_dll.empty() || !(sdl = LoadLibraryExW(sdl_dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH))) return;
        const auto get = [&](auto& f, const char* name) { f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(GetProcAddress(sdl, name)); return f != nullptr; };
        const bool all = get(init, "SDL_Init") && get(quit, "SDL_Quit") && get(hint, "SDL_SetHint") && get(update, "SDL_GameControllerUpdate") &&
            get(count, "SDL_NumJoysticks") && get(is_pad, "SDL_IsGameController") && get(open_pad, "SDL_GameControllerOpen") &&
            get(close_pad, "SDL_GameControllerClose") && get(attached, "SDL_GameControllerGetAttached") && get(type, "SDL_GameControllerGetType") &&
            get(button, "SDL_GameControllerGetButton") && get(axis, "SDL_GameControllerGetAxis");
        if (all) {
            hint("SDL_GAMECONTROLLER_USE_BUTTON_LABELS", "0"); hint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
            hint("SDL_JOYSTICK_THREAD", "1"); hint("SDL_NO_SIGNAL_HANDLERS", "1");
            for (const char* h : {"SDL_JOYSTICK_HIDAPI_PS4_RUMBLE", "SDL_JOYSTICK_HIDAPI_PS5_RUMBLE"}) hint(h, enhanced ? "1" : "0");
            get(rumble, "SDL_GameControllerRumble"); get(path, "SDL_GameControllerPath"); larger_reports = enhanced;
        }
        if (!all || init(0x2000) < 0) { FreeLibrary(sdl); sdl = nullptr; }
    }
    void close() {
        still(); last_x = -1; last_pad = nullptr;
        if (sdl) { for (void* p : pads) close_pad(p); pads.clear(); quit(); FreeLibrary(sdl); sdl = nullptr; }
        if (xinput) { FreeLibrary(xinput); xinput = nullptr; xget = nullptr; xset = nullptr; }
    }
    // A short pulse in the controller that pressed last. kind: 1 a step, 2 a choice. level: 1 light to 3 strong.
    // Strengths and times are those of the game's F1 page (pad_tick_levels in the runtime's cellPad.c). A DualSense over
    // Bluetooth plays a click instead; the others get the small, quick motor at once and briefly.
    void tick(int kind, int level) {
        static const WORD power[2][3][2] = {{{0x3000, 0x8000}, {0x5800, 0xC000}, {0x9000, 0xFFFF}}, {{0x6000, 0xA000}, {0x9000, 0xE000}, {0xD000, 0xFFFF}}};
        if (kind < 1 || kind > 2 || level < 1 || level > 3) return;
        static const WORD quick[2][3][2] = {{{0, 0xC000}, {0, 0xFFFF}, {0, 0xFFFF}}, {{0x5000, 0xE000}, {0x8000, 0xFFFF}, {0xC000, 0xFFFF}}};
        static const int quick_ms[2][3] = {{22, 24, 32}, {30, 32, 40}};
        const bool click = pt5::menu_click_on();
        const WORD* p = (click ? quick : power)[kind - 1][level - 1]; const int length = click ? quick_ms[kind - 1][level - 1] : kind == 2 ? 45 : 30;
        if (last_x < 0 && last_pad && larger_reports && path && type(last_pad) == 7 && play_click(path(last_pad), kind, level)) return;
        if (last_x >= 0 && xset) {
            if (pulse_x != last_x) still();
            WORD v[2] = {p[0], p[1]};
            if (!xset(last_x, v)) { pulse_x = last_x; pulse_end = ms() + length; }
        } else if (last_pad && rumble) rumble(last_pad, p[0], p[1], length);   // SDL ends it
    }
    unsigned read() {
        if (pulse_x >= 0 && ms() >= pulse_end) still();
        unsigned all = 0; int any = 0, used = 0;
        for (DWORD i = 0; xget && i < 4; ++i) {
            if (GetTickCount64() < x_next[i]) continue;
            XState s{};
            if (xget(i, &s)) { x_next[i] = GetTickCount64() + 2000; x_down[i] = 0; if (last_x == (int)i) last_x = -1; continue; }   // asking for an empty place is slow
            unsigned b = sticks(s.lx, s.ly, s.ry);
            static const std::pair<WORD, unsigned> map[] = {{0x1000, kPadA}, {0x2000, kPadB}, {0x4000, kPadX}, {0x8000, kPadY}, {0x100, kPadL1}, {0x200, kPadR1},
                {0x10, kPadStart}, {1, kPadUp}, {2, kPadDown}, {4, kPadLeft}, {8, kPadRight}};
            for (const auto& [x, p] : map) if (s.buttons & x) b |= p;
            if (s.lt > 90) b |= kPadL2; if (s.rt > 90) b |= kPadR2;
            if (b & ~x_down[i]) last_x = i, last_pad = nullptr;
            x_down[i] = b;
            all |= b; any = 2; if (b) used = 2;
        }
        if (sdl) {
            update();
            if (const int n = count(); n != joysticks) {
                for (void* p : pads) close_pad(p); pads.clear(); last_pad = nullptr; joysticks = n;
                for (int i = 0; i < n; ++i) if (is_pad(i)) if (void* p = open_pad(i)) pads.push_back(p);
                down.assign(pads.size(), 0);
            }
            for (size_t n = 0; n < pads.size(); ++n) {
                void* const p = pads[n];
                if (!attached(p)) { joysticks = -1; continue; }
                const auto stick = [&](int a) { return (int)axis(p, a); };
                unsigned b = sticks(stick(0), -stick(1), -stick(3));
                static const std::pair<int, unsigned> map[] = {{0, kPadA}, {1, kPadB}, {2, kPadX}, {3, kPadY}, {6, kPadStart}, {9, kPadL1}, {10, kPadR1},
                    {11, kPadUp}, {12, kPadDown}, {13, kPadLeft}, {14, kPadRight}};
                for (const auto& [s, k] : map) if (button(p, s)) b |= k;
                if (stick(4) > 12000) b |= kPadL2; if (stick(5) > 12000) b |= kPadR2;
                const int t = type(p), g = t == 3 || t == 4 || t == 7 ? 1 : t == 5 || (t >= 11 && t <= 13) ? 3 : 2;
                // SDL sees an Xbox controller as well: the pulse goes to it once, through XInput.
                if (b & ~down[n]) { bool both = false; for (unsigned x : x_down) both = both || (x & b); if (!both) last_pad = p, last_x = -1; }
                down[n] = b;
                all |= b; any = g; if (b) used = g;
            }
        }
        if (used) glyphs = used; else if (!any) glyphs = 0; else if (!glyphs) glyphs = any;
        return all;
    }
#ifdef PT5_UI_TEST
    static inline XGet test_xget = nullptr; static inline XSet test_xset = nullptr;
    static inline bool (*play_click)(const char*, int, int) = pt5::ds_click;
#else
    static bool play_click(const char* where, int kind, int level) { return pt5::ds_click(where, kind, level); }
#endif
};

// Reads the controllers on a thread of its own and hands on what is pressed, with repeats for the directions.
class PadThread {
    std::thread thread; std::atomic<bool> stop{false}; std::atomic<int> want{0};
public:
    // Any thread. It is dropped when the window is no longer in front.
    void tick(int kind, int level) { want = level * 4 + kind; }
    // key(k, glyphs): a pressed button. seen(glyphs): the kind of controller connected, 0 none.
    void start(std::wstring sdl, bool enhanced, std::function<bool()> in_front, std::function<void(char, int)> key, std::function<void(int)> seen) {
        stop = false; want = 0;
        thread = std::thread([this, enhanced, sdl = std::move(sdl), in_front = std::move(in_front), key = std::move(key), seen = std::move(seen)] {
            Pads pads; pads.open(sdl, enhanced);
            static const std::pair<unsigned, char> map[] = {{kPadUp, 'u'}, {kPadDown, 'd'}, {kPadLeft, '<'}, {kPadRight, '>'}, {kPadA, 'a'}, {kPadB, 'b'}, {kPadX, 'x'},
                {kPadY, 'y'}, {kPadL1, 'l'}, {kPadR1, 'r'}, {kPadL2, 'L'}, {kPadR2, 'R'}, {kPadTextUp, 'U'}, {kPadTextDown, 'D'}, {kPadStart, 's'}};
            unsigned before = ~0u; ULONGLONG again[15]{}; int kind = -1;   // what is held at the start does not count
            while (!stop) {
                const unsigned now = pads.read(); const ULONGLONG t = GetTickCount64(); const bool front = in_front();
                if (pads.glyphs != kind) seen(kind = pads.glyphs);
                for (int i = 0; i < 15; ++i) {
                    const auto [bit, k] = map[i];
                    if (!(now & bit)) continue;
                    if (!(before & bit)) { again[i] = t + 320; if (front) key(k, pads.glyphs); }
                    else if (strchr("ud<>UD", k) && again[i] && t >= again[i]) { again[i] = t + (k == 'U' || k == 'D' ? 40 : 90); if (front) key(k, pads.glyphs); }
                }
                if (before == ~0u) for (auto& a : again) a = 0;
                before = front ? now : ~0u;                       // held while another window was in front: not ours
                Sleep(front ? 8 : 60);
                if (const int w = want.exchange(0); w && front) pads.tick(w & 3, w >> 2);
            }
            pads.close();
        });
    }
    void end() { stop = true; if (thread.joinable()) thread.join(); }
    ~PadThread() { end(); }
};
}
