// The controllers the launcher's window listens to: XInput and SDL2.dll, both loaded only when present.
// They are let go of again before the game starts.
#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace ui {
// Bits of a controller's state, by the button's place.
enum : unsigned { kPadA = 1, kPadB = 2, kPadX = 4, kPadY = 8, kPadL1 = 16, kPadR1 = 32, kPadL2 = 64, kPadR2 = 128, kPadStart = 256,
                  kPadUp = 512, kPadDown = 1024, kPadLeft = 2048, kPadRight = 4096, kPadTextUp = 8192, kPadTextDown = 16384 };

class Pads {
    struct XState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
    using XGet = DWORD(WINAPI*)(DWORD, XState*);
    HMODULE xinput = nullptr, sdl = nullptr;
    XGet xget = nullptr;
    int (*init)(unsigned) = nullptr; void (*quit)() = nullptr; int (*hint)(const char*, const char*) = nullptr;
    void (*update)() = nullptr; int (*count)() = nullptr; int (*is_pad)(int) = nullptr; void* (*open_pad)(int) = nullptr;
    void (*close_pad)(void*) = nullptr; int (*attached)(void*) = nullptr; int (*type)(void*) = nullptr;
    unsigned char (*button)(void*, int) = nullptr; short (*axis)(void*, int) = nullptr;
    std::vector<void*> pads;
    int joysticks = -1;
    ULONGLONG x_next[4]{};

    static unsigned sticks(int lx, int ly, int ry) {   // up is positive
        unsigned s = 0;
        if (ly > 16000) s |= kPadUp; if (ly < -16000) s |= kPadDown; if (lx < -20000) s |= kPadLeft; if (lx > 20000) s |= kPadRight;
        if (ry > 14000) s |= kPadTextUp; if (ry < -14000) s |= kPadTextDown;
        return s;
    }
public:
    int glyphs = 0;                      // 1 PlayStation, 2 Xbox, 3 Nintendo: the controller last read with a button down, else any
    void open(const std::wstring& sdl_dll) {
        for (const wchar_t* name : {L"xinput1_4.dll", L"xinput9_1_0.dll"})
            if (!xinput) xinput = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (xinput) xget = reinterpret_cast<XGet>(GetProcAddress(xinput, "XInputGetState"));
        if (sdl_dll.empty() || !(sdl = LoadLibraryExW(sdl_dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH))) return;
        const auto get = [&](auto& f, const char* name) { f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(GetProcAddress(sdl, name)); return f != nullptr; };
        const bool all = get(init, "SDL_Init") && get(quit, "SDL_Quit") && get(hint, "SDL_SetHint") && get(update, "SDL_GameControllerUpdate") &&
            get(count, "SDL_NumJoysticks") && get(is_pad, "SDL_IsGameController") && get(open_pad, "SDL_GameControllerOpen") &&
            get(close_pad, "SDL_GameControllerClose") && get(attached, "SDL_GameControllerGetAttached") && get(type, "SDL_GameControllerGetType") &&
            get(button, "SDL_GameControllerGetButton") && get(axis, "SDL_GameControllerGetAxis");
        if (all) {
            hint("SDL_GAMECONTROLLER_USE_BUTTON_LABELS", "0"); hint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
            hint("SDL_JOYSTICK_THREAD", "1"); hint("SDL_NO_SIGNAL_HANDLERS", "1");
        }
        if (!all || init(0x2000) < 0) { FreeLibrary(sdl); sdl = nullptr; }
    }
    void close() {
        if (sdl) { for (void* p : pads) close_pad(p); pads.clear(); quit(); FreeLibrary(sdl); sdl = nullptr; }
        if (xinput) { FreeLibrary(xinput); xinput = nullptr; xget = nullptr; }
    }
    unsigned read() {
        unsigned all = 0; int any = 0, used = 0;
        for (DWORD i = 0; xget && i < 4; ++i) {
            if (GetTickCount64() < x_next[i]) continue;
            XState s{};
            if (xget(i, &s)) { x_next[i] = GetTickCount64() + 2000; continue; }   // asking for an empty place is slow
            unsigned b = sticks(s.lx, s.ly, s.ry);
            static const std::pair<WORD, unsigned> map[] = {{0x1000, kPadA}, {0x2000, kPadB}, {0x4000, kPadX}, {0x8000, kPadY}, {0x100, kPadL1}, {0x200, kPadR1},
                {0x10, kPadStart}, {1, kPadUp}, {2, kPadDown}, {4, kPadLeft}, {8, kPadRight}};
            for (const auto& [x, p] : map) if (s.buttons & x) b |= p;
            if (s.lt > 90) b |= kPadL2; if (s.rt > 90) b |= kPadR2;
            all |= b; any = 2; if (b) used = 2;
        }
        if (sdl) {
            update();
            if (const int n = count(); n != joysticks) {
                for (void* p : pads) close_pad(p); pads.clear(); joysticks = n;
                for (int i = 0; i < n; ++i) if (is_pad(i)) if (void* p = open_pad(i)) pads.push_back(p);
            }
            for (void* p : pads) {
                if (!attached(p)) { joysticks = -1; continue; }
                const auto stick = [&](int a) { return (int)axis(p, a); };
                unsigned b = sticks(stick(0), -stick(1), -stick(3));
                static const std::pair<int, unsigned> map[] = {{0, kPadA}, {1, kPadB}, {2, kPadX}, {3, kPadY}, {6, kPadStart}, {9, kPadL1}, {10, kPadR1},
                    {11, kPadUp}, {12, kPadDown}, {13, kPadLeft}, {14, kPadRight}};
                for (const auto& [s, k] : map) if (button(p, s)) b |= k;
                if (stick(4) > 12000) b |= kPadL2; if (stick(5) > 12000) b |= kPadR2;
                const int t = type(p), g = t == 3 || t == 4 || t == 7 ? 1 : t == 5 || (t >= 11 && t <= 13) ? 3 : 2;
                all |= b; any = g; if (b) used = g;
            }
        }
        if (used) glyphs = used; else if (!any) glyphs = 0; else if (!glyphs) glyphs = any;
        return all;
    }
};

// Reads the controllers on a thread of its own and hands on what is pressed, with repeats for the directions.
class PadThread {
    std::thread thread; std::atomic<bool> stop{false};
public:
    // key(k, glyphs): a pressed button. seen(glyphs): the kind of controller connected, 0 none.
    void start(std::wstring sdl, std::function<bool()> in_front, std::function<void(char, int)> key, std::function<void(int)> seen) {
        stop = false;
        thread = std::thread([this, sdl = std::move(sdl), in_front = std::move(in_front), key = std::move(key), seen = std::move(seen)] {
            Pads pads; pads.open(sdl);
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
            }
            pads.close();
        });
    }
    void end() { stop = true; if (thread.joinable()) thread.join(); }
    ~PadThread() { end(); }
};
}
