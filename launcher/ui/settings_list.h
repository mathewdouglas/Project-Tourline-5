// The settings the launcher shows before a start, and its presets. Everything else, and what is set best
// while looking at the picture, stays in F1. The values are Gt5pSettings, the file F1 and RecompLauncher use.
#pragma once
#include <string>
#include <utility>
#include <vector>
#include "../../src/gt5p_detail_preset.h"
#include "../../src/gt5p_settings.h"

namespace ui {
struct Setting {
    const wchar_t* label;
    std::vector<std::pair<int, const wchar_t*>> choices;   // value, name
    const wchar_t* help;
    int (*get)(const Gt5pSettings&);
    void (*set)(Gt5pSettings&, int);
    bool on_off = false;
};
struct Group { const wchar_t* name; std::vector<Setting> settings; };

#define PT5_INT(field) [](const Gt5pSettings& s) { return (int)s.field; }, [](Gt5pSettings& s, int v) { s.field = v; }
#define PT5_BOOL(field) [](const Gt5pSettings& s) { return s.field ? 1 : 0; }, [](Gt5pSettings& s, int v) { s.field = v != 0; }

inline const std::vector<Group>& groups() {
    static const std::vector<std::pair<int, const wchar_t*>> kSwitch{{0, L"Off"}, {1, L"On"}};
    static const std::vector<Group> all{
        {L"Picture", {
            {L"Resolution", {{720, L"1280 x 720"}, {1080, L"1920 x 1080"}, {1440, L"2560 x 1440"}, {2160, L"3840 x 2160"}},
             L"The size the game draws at, and the size of its window. The view stays the same, only sharper.", PT5_INT(resolution)},
            {L"Aspect ratio", {{0, L"16:9"}, {1, L"21:9 ultrawide"}},
             L"Ultrawide shows more of the track to both sides. Menus stay in the middle at 16:9.", PT5_BOOL(ultrawide)},
            {L"Window", {{0, L"Windowed"}, {1, L"Borderless fullscreen"}},
             L"Borderless covers the whole monitor and still lets you switch to other windows.", PT5_BOOL(borderless)},
            {L"Upscaler", {{0, L"Automatic"}, {1, L"NVIDIA DLSS"}, {2, L"AMD FSR 3.1"}, {3, L"Intel XeSS"}},
             L"Automatic picks the one that suits your graphics card.", PT5_INT(upscaler)},
            {L"Upscaling", {{0, L"Off"}, {1, L"Native"}, {2, L"Quality"}, {3, L"Balanced"}, {4, L"Performance"}, {5, L"Ultra Performance"}, {6, L"SMAA"}},
             L"Draws the 3D picture smaller and scales it up. The race display stays at full size. Native keeps the full size and only "
             L"smooths edges, and SMAA does that on any graphics card.", PT5_INT(dlss_mode)},
            {L"Frame Generation", {{0, L"Off"}, {1, L"2x"}, {2, L"3x"}, {3, L"4x"}},
             L"Adds made-up frames between the real ones for smoother motion. On a monitor below 120 Hz, 2x works while the game is too slow to fill it. Adds a little input delay.", PT5_INT(frame_gen)},
            {L"Ray tracing", {{0, L"Off"}, {1, L"Contact shading"}, {2, L"Shading and reflections"}, {3, L"Shadows"}, {4, L"Standard"}, {5, L"Full"}},
             L"Experimental. The first two run on any graphics card. Standard traces sun shadows and car reflections, and Full adds bounced "
             L"light and night lights; they need an RTX or RX 6000 card or newer.", PT5_INT(ray_tracing)},
            {L"Ray tracing quality", {{0, L"Performance"}, {1, L"Balanced"}, {2, L"Ultra"}},
             L"How finely shadows and reflections are traced.", PT5_INT(rt_quality)},
            {L"Ray tracing light", {{0, L"Game and rays"}, {1, L"Rays only"}},
             L"Rays only leaves out the shade the game painted on its tracks and cars: every shadow and the light of the sky are then traced.", PT5_INT(rt_light)},
            {L"HDR", kSwitch, L"The sun, lamps and reflections on paint shine brighter than white. Turn HDR on in Windows first.", PT5_BOOL(hdr), true},
            {L"VR mode (OpenXR)", kSwitch, L"Play in stereoscopic 6DoF VR with your OpenXR headset (02.11 first). Turn off for normal desktop play.", PT5_BOOL(vr), true},
            {L"Vsync", kSwitch, L"Shows each picture in step with the monitor, so it never tears.", PT5_BOOL(vsync), true},
            {L"Variable refresh", kSwitch, L"For a G-SYNC or FreeSync monitor: shows each picture as soon as it is ready. Takes the place of Vsync.", PT5_BOOL(vrr), true}}},
        {L"Detail", {
            {L"Automatic detail", kSwitch, L"When a race cannot hold its frame rate, far cars, shadows and the crowd are simplified step by step, "
             L"and come back when there is room.", PT5_BOOL(auto_detail), true},
            {L"Detail", {{0, L"As the game"}, {1, L"Balanced"}, {2, L"Light"}, {3, L"Handheld"}},
             L"How early cars and scenery change to simpler models. Handheld is for a Steam Deck, ROG Ally or a four-core PC.",
             gt5p_detail_preset_of, gt5p_detail_preset_set},
            {L"Car reflections", {{0, L"Automatic"}, {1, L"As the game"}, {2, L"2x"}, {4, L"4x"}},
             L"How sharp the surroundings look in the paint.", PT5_INT(reflection_scale)},
            {L"Shadows", {{0, L"Automatic"}, {1, L"As the game"}, {2, L"2x"}, {4, L"4x"}},
             L"How sharp the edges of shadows are.", PT5_INT(shadow_scale)},
            {L"Smoke and dust", {{0, L"Automatic"}, {1, L"As the game"}, {2, L"Up to 2x"}, {4, L"Full"}},
             L"How finely tyre smoke, dust and spray are drawn.", PT5_INT(smoke_scale)},
            {L"Texture filtering", {{1, L"Trilinear"}, {4, L"4x"}, {8, L"8x"}, {16, L"16x"}},
             L"Keeps the road, kerbs and boards sharp into the distance.", PT5_INT(anisotropy)},
            {L"Unlock frame rate", kSwitch, L"For 02.11. Races run as fast as the PC allows, and menus stay at 60.", PT5_BOOL(unlock_fps), true},
            {L"Low-end PC", kSwitch, L"Leaves out what this port adds to the picture. Turning it on also sets 1280 x 720 without antialiasing.",
             [](const Gt5pSettings& s) { return s.low_end ? 1 : 0; },
             [](Gt5pSettings& s, int v) { if (v && !s.low_end) gt5p_settings_low_end(s); s.low_end = v != 0; }, true}}},
        {L"Controls", {
            {L"Button symbols", {{0, L"Automatic"}, {1, L"PlayStation"}, {2, L"Xbox"}, {3, L"Nintendo"}, {4, L"Keyboard"}},
             L"The buttons shown in the game and here. Automatic follows the controller you are using.", PT5_INT(button_prompts)},
            {L"DualSense triggers", {{0, L"Off"}, {1, L"Fixed"}, {2, L"Responsive"}},
             L"Responsive follows the car: the brake firms up and pulses with ABS, the throttle flutters with wheelspin.", PT5_INT(adaptive_triggers)},
            {L"DualSense haptics", {{0, L"Off"}, {1, L"Light"}, {2, L"Medium"}, {3, L"Strong"}},
             L"Feel each wheel: kerbs and bumps on their own side, tyres as they lose grip, gear changes.", PT5_INT(dualsense_haptics)},
            {L"DualSense lights", {{0, L"Normal"}, {1, L"Rev counter"}},
             L"The light bar goes from green to red with the engine and blinks when it is time to shift.", PT5_BOOL(dualsense_lights)},
            {L"Menu vibration", {{0, L"Off"}, {1, L"Light"}, {2, L"Medium"}, {3, L"Strong"}},
             L"The controller ticks at each step, here and in the F1 page. A PlayStation controller over Bluetooth needs one of the "
             L"DualSense settings above as well.", PT5_INT(menu_haptics)},
            {L"Look around", {{0, L"Off"}, {1, L"All around"}, {2, L"Left and right only"}},
             L"The right stick turns the view while you drive.", PT5_INT(free_look)},
            {L"Steering wheel", kSwitch, L"Looks for a steering wheel. Its buttons and force feedback are set up in the game, under F1.", PT5_BOOL(wheel), true},
            {L"Mouse in menus", kSwitch, L"The mouse moves the arrow in the game's menus and clicks.", PT5_BOOL(mouse_pointer), true}}},
        {L"Sound and game", {
            {L"Speakers", {{2, L"Stereo"}, {6, L"5.1 surround"}, {8, L"7.1 surround"}, {0, L"Automatic"}},
             L"Automatic follows the speakers set up in Windows.", PT5_INT(audio_channels)},
            {L"Language", {{1, L"English"}, {0, L"Japanese"}, {2, L"French"}, {3, L"Spanish"}, {7, L"Portuguese"}, {17, L"Portuguese (Brazil)"}},
             L"The language of the game.", PT5_INT(language)},
            {L"Skip opening movie", kSwitch, L"Goes straight to the title screen.", PT5_BOOL(skip_movie), true},
            {L"Frame rate display", {{0, L"Off"}, {1, L"Frame rate"}, {2, L"Frame rate and details"}},
             L"A small panel in the top left corner of the game.", PT5_INT(fps_indicator)},
            {L"Skip this window", kSwitch, L"Starts the game right away. Hold Shift, or Start on a controller, while it starts to come back here.",
             PT5_BOOL(launcher_skip), true}}}};
    return all;
}
#undef PT5_INT
#undef PT5_BOOL

// Presets touch these values only; whatever else the player set stays.
struct Preset { const wchar_t* name; const wchar_t* text; void (*set)(Gt5pSettings& s, const Gt5pSettings& recommended, int monitor); };
inline void preset_values(Gt5pSettings& s, int resolution, int mode, int rt, bool automatic, int detail) {
    s.resolution = resolution; s.upscaler = 0; s.dlss_mode = mode; s.ray_tracing = rt; s.auto_detail = automatic; s.low_end = false;
    gt5p_detail_preset_set(s, detail);
}
inline const std::vector<Preset>& presets() {
    static const std::vector<Preset> all{
        {L"Recommended for this PC", L"", [](Gt5pSettings& s, const Gt5pSettings& r, int) {
            preset_values(s, r.resolution, r.dlss_mode, r.ray_tracing, r.auto_detail, 0); if (r.low_end) gt5p_settings_low_end(s); }},
        {L"Handheld", L"For a Steam Deck, ROG Ally or a four-core PC. Lowers detail when a race gets heavy.",
         [](Gt5pSettings& s, const Gt5pSettings&, int) { preset_values(s, 720, 2, 0, true, 3); }},
        {L"Sharpest picture", L"Draws at the full size of the monitor. Needs more from the graphics card.",
         [](Gt5pSettings& s, const Gt5pSettings&, int monitor) { preset_values(s, monitor, 1, 0, false, 0); }},
        {L"4K", L"Draws smaller and scales up to 3840 x 2160.",
         [](Gt5pSettings& s, const Gt5pSettings&, int) { preset_values(s, 2160, 3, 0, false, 0); }},
        {L"Ray tracing", L"Sun shadows and car reflections are traced. Experimental, and needs an RTX or RX 6000 card or newer.",
         [](Gt5pSettings& s, const Gt5pSettings& r, int) { preset_values(s, r.resolution, 2, 4, false, 0); }}};
    return all;
}
inline bool same_preset(const Gt5pSettings& a, const Gt5pSettings& b) {
    return a.resolution == b.resolution && a.upscaler == b.upscaler && a.dlss_mode == b.dlss_mode && a.ray_tracing == b.ray_tracing &&
           a.auto_detail == b.auto_detail && a.low_end == b.low_end && gt5p_detail_preset_of(a) == gt5p_detail_preset_of(b);
}
inline int preset_of(const Gt5pSettings& s, const Gt5pSettings& recommended, int monitor) {
    for (size_t i = 0; i < presets().size(); ++i) { auto t = s; presets()[i].set(t, recommended, monitor); if (same_preset(s, t)) return (int)i; }
    return -1;
}
}
