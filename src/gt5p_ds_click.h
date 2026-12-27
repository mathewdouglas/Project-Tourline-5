// One click on a DualSense over Bluetooth, for the launcher's window and the F1 page.
// The two actuators play a few milliseconds of sound, as PS5 games do in their menus. Ordinary vibration cannot do it:
// measured with the controller's own motion sensor, it starts 40 to 60 ms after the press, swells instead of knocking,
// and the controller loses every second short pulse. This is felt after 17 to 35 ms, every time.
//
// The report (0x32, 142 bytes, 32 stereo samples of signed bytes at 3000 Hz) is the one pad_haptics.c in the runtime uses:
// its layout was described by SAxense (egormanga), the builder follows gt5-recomp's (MIT, Copyright (c) 2026
// MormonFTP-hub, third_party_notices/). Here the controller is told to keep only 16 of its buffer's units, two reports:
// it waits for that many before it plays, and with fewer it drops some. So a click is one report, and a silent one starts it.
// PAD_MENU_CLICK=0: the vibration pulses as before, on every controller.
#pragma once
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" void pad_set_menu_click(int (*play)(const char* path, int kind, int level), int quick);   /* cellPad.c */

namespace pt5 {
inline bool menu_click_on() { static const bool on = [] { const char* e = getenv("PAD_MENU_CLICK"); return !e || strcmp(e, "0"); }(); return on; }

// samples: 32. kind: 1 a step, 2 a choice (lower and longer). level: 1 light to 3 strong.
inline void ds_click_wave(int kind, int level, int8_t* samples) {
    static const float power[2][3] = {{.5f, .75f, 1.f}, {.7f, .85f, 1.f}};
    const float hz = kind == 2 ? 115.f : 160.f, cycles = kind == 2 ? 1.15f : 1.5f, n = 3000.f / hz * cycles;
    for (int i = 0; i < 32; ++i)
        samples[i] = i < n ? (int8_t)std::lrintf(127.f * power[kind - 1][level - 1] * std::sin(6.2831853f * hz * i / 3000.f) * std::sqrt(1.f - i / n)) : 0;
}
inline void ds_click_report(uint8_t count, const int8_t* samples, uint8_t* buf /* 142 */) {
    memset(buf, 0, 142);
    buf[0] = 0x32; buf[2] = 0x91; buf[3] = 7; buf[4] = 0xFE;
    memset(buf + 5, 16, 5);                                   // how much to keep before playing
    buf[10] = count; buf[11] = 0x92; buf[12] = 64;
    if (samples) for (int i = 0; i < 32; ++i) buf[13 + 2 * i] = buf[14 + 2 * i] = (uint8_t)samples[i];
    uint32_t crc = ~0u;
    const auto add = [&](uint8_t b) { crc ^= b; for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u))); };
    add(0xA2);                                                // the Bluetooth HID header, part of the sum
    for (int i = 0; i < 138; ++i) add(buf[i]);
    crc = ~crc; memcpy(buf + 138, &crc, 4);
}
inline bool ds_on_bluetooth(const char* path) {               // the Bluetooth HID service's GUID is in such a path
    std::string s = path ? path : "";
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s.find("{00001124-0000-1000-8000-00805f9b34fb}") != std::string::npos;
}
// Windows takes a report only at the length of the device's longest one.
inline DWORD ds_report_length(HANDLE h) {
    struct Caps { USHORT usage, page, in, out, feature, rest[27]; } c{};
    HMODULE m = LoadLibraryExW(L"hid.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); if (!m) return 0;
    const auto get = (BOOLEAN(WINAPI*)(HANDLE, void**))(void*)GetProcAddress(m, "HidD_GetPreparsedData");
    const auto drop = (BOOLEAN(WINAPI*)(void*))(void*)GetProcAddress(m, "HidD_FreePreparsedData");
    const auto caps = (LONG(WINAPI*)(void*, Caps*))(void*)GetProcAddress(m, "HidP_GetCaps");
    void* p = nullptr; DWORD n = 0;
    if (get && drop && caps && get(h, &p)) { if (caps(p, &c) == 0x00110000L) n = c.out; drop(p); }
    FreeLibrary(m); return n;
}
// One thread at a time. False: not a DualSense's Bluetooth path, or it took nothing; the caller vibrates instead.
// Only for a controller that already uses its larger reports: this would switch them on.
inline bool ds_click(const char* path, int kind, int level) {
    if (!menu_click_on() || kind < 1 || kind > 2 || level < 1 || level > 3 || !ds_on_bluetooth(path)) return false;
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    static uint8_t count; static std::string known; static DWORD length;
    if (known != path) { known = path; length = ds_report_length(h); }
    int8_t wave[32]; ds_click_wave(kind, level, wave);
    bool ok = length >= 142 && length <= 1024;
    for (int i = 0; ok && i < 2; ++i) {
        uint8_t buf[1024]{}; ds_click_report(count++, i ? nullptr : wave, buf);
        OVERLAPPED o{}; DWORD wrote = 0; o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ok = WriteFile(h, buf, length, nullptr, &o) || GetLastError() == ERROR_IO_PENDING;
        if (ok) {
            if (WaitForSingleObject(o.hEvent, 60) != WAIT_OBJECT_0) CancelIo(h);   // a controller going out of reach
            ok = GetOverlappedResult(h, &o, &wrote, TRUE) != 0;
        }
        if (o.hEvent) CloseHandle(o.hEvent);
    }
    CloseHandle(h);
    return ok;
}
// The game: its ticks (pad_menu_tick) go through this. Once is enough.
inline void menu_click_install() {
    static const bool once = [] { pad_set_menu_click([](const char* path, int kind, int level) { return ds_click(path, kind, level) ? 1 : 0; }, menu_click_on()); return true; }();
    (void)once;
}
}
