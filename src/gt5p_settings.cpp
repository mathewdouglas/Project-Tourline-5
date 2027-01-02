/* Player settings: gt5p_settings.toml. See gt5p_settings.h. */
#include "gt5p_settings.h"
#include "gt5p_keymap.h"
#include "gt5p_hud_text.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <cctype>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#endif

/* toml++ reports parse errors through its result type instead of throwing,
 * so a broken file can never take the game down with it. */
#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace fs = std::filesystem;

namespace {

constexpr const char* kFileName = "gt5p_settings.toml";

Gt5pSettings g_settings;
Gt5pSettings g_file;     /* as the file has them: what the settings page saves */
std::string  g_path;     /* UTF-8 */
bool         g_enabled = false;

/* The variables a setting maps to; those set before the file is applied
 * override it, and the settings page says so. */
const char* const kEnvNames[] = {
    "RSX_SHADER_COMPILER",
    "GT5P_RESOLUTION", "RSX_MSAA", "RSX_AA", "RSX_FG", "RSX_PRESENT_SYNC", "RSX_VRR", "RSX_SHADER_CACHE", "GT5P_SHADER_INDICATOR", "GT5P_PRELOAD_INDICATOR", "GT5P_FPS_INDICATOR", "GT5P_DISC_SHADERS",
    "PAD_MODERN_CONTROLS", "PAD_TRIGGER_DEADZONE", "PAD_TRIGGER_CURVE", "PAD_ADAPTIVE_TRIGGERS", "PAD_ADAPTIVE_STRENGTH", "PAD_DS_HAPTICS", "PAD_MENU_HAPTICS", "PAD_DS_LIGHTS", "PAD_TRIGGER_RUMBLE", "PAD_SDL_RUMBLE",
    "PAD_RS_DPAD", "GT5P_FREE_LOOK", "GT5P_SPEED_PAD", "GT5P_SPEED_KEY", "GT5P_PIT_GO_PAD", "GT5P_HUD",
    "PAD_NO_SDL", "PAD_NO_KEYBOARD", "GT5P_MOUSE_POINTER", "PS3_VERBOSE",
    "GT5P_VBLANK_HZ", "SPURS_LANE_PIN", "SPURS_JL_SPU3", "GT5P_FLIP_INTERVAL", "GT5P_LOW_END", "GT5P_AUTO_DETAIL", "RSX_SHADER_ASYNC", "RSX_SHADER_WARMUP", "RSX_SHADER_WARMUP_STARTUP", "RSX_PSO_ASYNC", "RSX_RACE_PREWARM", "PAD_SKIP_MOVIE", "RSX_SHADER_INTERP",
    "AUDIO_OUTPUT_CHANNELS", "PS3_USER_NAME", "PS3_SYSTEM_LANG", "GT5P_MOTION_BLUR", "GT5P_DEPTH_OF_FIELD",
    "GT5_PATCH_LOOSER_CHASE_CAMERA", "GT5_CHASE_CAM_DAMPER", "GT5_CHASE_CAM_MAX_ANGLE", "GT5_PATCH_UNLOCK_FPS", "GT5_PATCH_UNLOCK_EVENT_RULES",
    "GT5P_COCKPIT_FOV_MODE", "GT5P_COCKPIT_FOV_DEG", "GT5P_COCKPIT_FOV_ADD",
    "GT5P_SEAT_HEIGHT", "GT5P_SEAT_FORWARD", "GT5P_SEAT_SIDE", "GT5P_SEAT_TILT",
    "GT5P_WHEEL_FRONT", "GT5P_WHEEL_REAR", "GT5P_WHEEL_CARS",
    "GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS", "GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS", "GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH",
    "RSX_HDR", "RSX_HDR_PAPER_WHITE", "RSX_HDR_PEAK",
    "PS3_WHEEL", "PS3_WHEEL_RANGE", "PS3_WHEEL_FFB", "PS3_WHEEL_FFB_INVERT", "PS3_WHEEL_FFB_SPRING",
    "PS3_WHEEL_FFB_MIN", "PS3_WHEEL_FFB_MUTE",
    "PS3_WHEEL_STEER", "PS3_WHEEL_PEDALS", "PS3_WHEEL_BUTTONS", "PS3_WHEEL_AUX",
    "GT5P_CAR_DETAIL", "GT5P_TRACK_DETAIL", "GT5P_SIMPLEST_MODELS",
    "GT5P_CAR_SHADOWS", "GT5P_CAR_REFLECTIONS", "GT5P_SHADOW_DIST", "GT5P_SHADOW_CASCADES",
    /* Remaining settings env vars (GT5P_SETTINGS_ENV_COMPLETE=0 ignores these). */
    "GT5P_AI_DRIVER_KEY", "GT5P_AI_DRIVER_PAD", "GT5P_RT_KEY", "GT5P_RT_PAD", "GT5P_RA_KEY", "GT5P_RA_PAD",
    "GT5P_PICTURE_KEY", "GT5P_PICTURE_PAD", "GT5P_CAR_SHADOW_SIMPLE", "GT5P_CROWD",
    "GT5P_GLYPHS", "GT5P_LIGHT_SHADOWS", "GT5P_MIRROR", "GT5P_REFLECT_FACES",
    "GT5P_ULTRAWIDE", "GT5P_WINDOW_FX", "GT5_PATCH_ACCURATE_THROTTLE_LINEARITY",
    "PAD_KEYMAP", "RSX_ANISO", "RSX_FG_BACKEND", "RSX_HIGH_PRECISION",
    "RSX_REFLECTION_SCALE", "RSX_RT", "RSX_RT_QUALITY", "RSX_RT_OWN_LIGHT", "RSX_SHADER_INTERP_VP",
    "RSX_SHADOW_SCALE", "RSX_SMOKE_SCALE", "GT5P_SPRAY_DISTANCE", "RSX_UPSCALER", "RSX_VRAM_BUDGET",
    "RSX_WINDOW_MODE", "SPURS_LANE_PRUNE", "GT5P_MENU_STYLE",
    "GT5P_VR", "GT5P_VR_SCALE", "GT5P_VR_MENU_QUAD", "GT5P_VR_MIRROR",
    "GT5P_VR_LOCK_HORIZON", "GT5P_VR_WORLD_SCALE", "GT5P_VR_COCKPIT_DRIVER", "GT5P_VR_SHARPEN",
    "GT5P_VR_RECENTER_KEY", "GT5P_VR_RECENTER_PAD",
};
constexpr size_t kLegacyEnvNameCount = sizeof kEnvNames / sizeof kEnvNames[0] - 40;
bool g_env_set[sizeof kEnvNames / sizeof kEnvNames[0]];

/* fs::path <-> UTF-8 std::string, the same in C++17 and C++20 (where
 * u8string() returns std::u8string). */
std::string to_utf8(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path from_utf8(const std::string& s)
{
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(s.begin(), s.end()));
#else
    return fs::u8path(s);
#endif
}

void warn(const std::string& msg)
{
    fprintf(stderr, "[settings] %s\n", msg.c_str());
}

fs::path exe_dir()
{
    std::error_code ec;
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, buf, MAX_PATH);
    if (!n || n >= MAX_PATH) return fs::current_path(ec);
    return fs::path(buf).parent_path();
#else
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::current_path(ec) : p.parent_path();
#endif
}

/* Only when unset: anything already in the environment wins over the file. */
void set_default_env(const char* name, const char* value)
{
    if (getenv(name)) return;
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 0);
#endif
}

/* GT5P_SETTINGS names the file outright. Otherwise the first existing file in
 * the exe's folder and up to five folders above it, then the working directory.
 * With none, a new file goes in the first of those folders that holds the game
 * (input/EMAIN.ELF), else beside the exe. `exists` says which case it was. */
fs::path find_settings_file(bool& exists)
{
    std::error_code ec;
    if (const char* forced = getenv("GT5P_SETTINGS"); forced && *forced) {
        exists = fs::exists(forced, ec);
        return fs::path(forced);
    }

    const fs::path start = exe_dir();
    fs::path game_root;
    fs::path dir = start;
    for (int up = 0; up <= 5 && !dir.empty(); up++) {
        if (fs::exists(dir / kFileName, ec)) { exists = true; return dir / kFileName; }
        if (game_root.empty() && fs::exists(dir / "input" / "EMAIN.ELF", ec)) game_root = dir;
        fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    const fs::path cwd = fs::current_path(ec);
    if (!ec && fs::exists(cwd / kFileName, ec)) { exists = true; return cwd / kFileName; }
    if (game_root.empty() && !ec && fs::exists(cwd / "input" / "EMAIN.ELF", ec)) game_root = cwd;

    exists = false;
    return (game_root.empty() ? start : game_root) / kFileName;
}

/* ---- reading values: wrong type or out of range keeps the default ---- */

void read_resolution(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    if (auto s = v.value<std::string>()) {
        if (*s == "720p" || *s == "720")   { out = 720;  return; }
        if (*s == "1080p" || *s == "1080") { out = 1080; return; }
        if (*s == "1440p" || *s == "1440") { out = 1440; return; }
        if (*s == "2160p" || *s == "2160" || *s == "4k" || *s == "4K") { out = 2160; return; }
    } else if (auto n = v.value<int64_t>()) {
        if (*n == 720 || *n == 1080 || *n == 1440 || *n == 2160) { out = (int)*n; return; }
    }
    warn("video.resolution must be \"720p\", \"1080p\", \"1440p\" or \"2160p\"; keeping " +
         std::to_string(out) + "p");
}

void read_msaa(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    if (auto n = v.value<int64_t>()) {
        if (*n == 0 || *n == 1) { out = 1;       return; }
        if (*n == 2 || *n == 4 || *n == 8) { out = (int)*n; return; }
    }
    warn("video.msaa must be 1 (off), 2, 4 or 8; keeping " + std::to_string(out));
}

void read_vblank(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    double hz = 0;
    if (auto d = v.value<double>()) hz = *d;
    if (hz > 59.0 && hz < 61.0)  { out = 5994; return; }
    if (hz > 62.0 && hz < 63.0)  { out = 6250; return; }
    warn("performance.vblank_hz must be 59.94 or 62.5; keeping " + std::to_string(out / 100.0));
}

void read_frame_cap(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    if (auto n = v.value<int64_t>()) {
        if (*n == 60 || *n == 30) { out = (int)*n; return; }
    }
    warn("performance.frame_cap must be 60 or 30; keeping " + std::to_string(out));
}

void read_audio_output(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    if (auto s = v.value<std::string>()) {
        if (*s == "stereo") { out = 2; return; }
        if (*s == "5.1")    { out = 6; return; }
        if (*s == "7.1")    { out = 8; return; }
        if (*s == "auto")   { out = 0; return; }
    }
    warn("audio.output must be \"stereo\", \"5.1\", \"7.1\" or \"auto\"; keeping the default");
}

void read_lane_cores(toml::node_view<const toml::node> v, int& out)
{
    if (!v) return;
    if (auto s = v.value<std::string>()) {
        if (*s == "off")    { out = 0; return; }
        if (*s == "hint")   { out = 1; return; }
        if (*s == "strict") { out = 2; return; }
    }
    warn("performance.lane_pinning must be \"off\", \"hint\" or \"strict\"; keeping the default");
}

void read_int_range(toml::node_view<const toml::node> v, const char* key, int lo, int hi, int& out)
{
    if (!v) return;
    const auto n = v.value_exact<int64_t>();
    if (n && *n >= lo && *n <= hi) { out = (int)*n; return; }
    warn(std::string(key) + " must be an integer from " + std::to_string(lo) + " to " + std::to_string(hi)
         + "; keeping " + std::to_string(out));
}

void read_bool(toml::node_view<const toml::node> v, const char* key, bool& out)
{
    if (!v) return;
    if (auto b = v.value_exact<bool>()) { out = *b; return; }
    warn(std::string(key) + " must be true or false; keeping " + (out ? "true" : "false"));
}

void read_tristate(toml::node_view<const toml::node> v, const char* key, int& out)
{
    if (!v) return;
    if (auto b = v.value_exact<bool>()) { out = *b ? 1 : 0; return; }
    if (auto s = v.value<std::string>(); s && *s == "auto") { out = -1; return; }
    warn(std::string(key) + " must be \"auto\", true or false; keeping the default");
}

/* A name the game can show: 1-16 printable characters, none that need quoting. */
bool gt5p_player_name_ok(const std::string& v)
{
    if (v.empty() || v.size() > 16) return false;
    for (unsigned char c : v)
        if (!(isalnum(c) || c == ' ' || c == '.' || c == '-' || c == '_' || c == '\'')) return false;
    return v.front() != ' ' && v.back() != ' ';
}

/* Keys this version knows, so a misspelt one is reported instead of ignored. */
bool known_key(std::string_view section, std::string_view key)
{
    static const struct { const char* section; const char* key; } kKnown[] = {
        {"video", "resolution"},     {"video", "msaa"},           {"video", "dlss"}, {"video", "upscaler"}, {"video", "frame_gen"}, {"video", "frame_gen_type"}, {"video", "frame_gen_over"}, {"video", "ray_tracing"}, {"video", "rt_quality"}, {"video", "rt_light"}, {"video", "aspect"},
        {"video", "window"}, {"video", "shader_compiler"},
        {"video", "vsync"}, {"video", "vrr"}, {"video", "vram_budget"}, {"video", "hdr"}, {"video", "hdr_paper_white"}, {"video", "hdr_peak"}, {"video", "shader_cache"},
        {"video", "shader_indicator"}, {"video", "preload_indicator"}, {"video", "fps_indicator"}, {"video", "shader_precompile"}, {"video", "shader_warmup"}, {"video", "shader_warmup_before_start"}, {"video", "disc_shaders"}, {"video", "pipeline_async"}, {"video", "race_preload"}, {"video", "shader_interp"},
        {"input", "sdl_controllers"}, {"input", "keyboard"}, {"input", "button_prompts"}, {"input", "mouse_pointer"},
        {"input", "modern_controls"},
        {"input", "trigger_deadzone"},
        {"input", "trigger_curve"},
        {"input", "adaptive_triggers"}, {"input", "adaptive_trigger_strength"},
        {"input", "dualsense_haptics"}, {"input", "menu_haptics"}, {"input", "dualsense_lights"},
        {"input", "trigger_rumble"},
        {"input", "sdl_rumble"},
        {"input", "right_stick_dpad"}, {"input", "free_look"},
        {"input", "speed_hotkey_pad"},
        {"input", "speed_hotkey_key"},
        {"input", "ai_driver_key"},
        {"input", "ai_driver_pad"}, {"input", "ray_tracing_key"}, {"input", "ray_tracing_pad"},
        {"input", "picture_key"}, {"input", "picture_pad"}, {"input", "pit_go_pad"},
        {"input", "ra_menu_key"}, {"input", "ra_menu_pad"},
        {"input", "vr_recenter_key"}, {"input", "vr_recenter_pad"},
        {"vr", "enabled"}, {"vr", "scale"}, {"vr", "menus"}, {"vr", "mirror"},
        {"vr", "horizon_lock"}, {"vr", "world_scale"}, {"vr", "cockpit_driver"}, {"vr", "sharpen"},
        {"wheel", "enabled"}, {"wheel", "rotation"}, {"wheel", "ffb_strength"}, {"wheel", "ffb_invert"},
        {"wheel", "ffb_springs"}, {"wheel", "ffb_min_force"}, {"wheel", "ffb_pause"},
        {"wheel", "preset"}, {"wheel", "steer"}, {"wheel", "pedals"}, {"wheel", "buttons"}, {"wheel", "aux_devices"},
        {"game", "skip_movie"},       {"game", "smooth_colour"},    {"game", "anisotropy"},
        {"game", "looser_chase_camera"}, {"game", "chase_cam_damper"}, {"game", "chase_cam_max_angle"},
        {"game", "cockpit_fov_mode"}, {"game", "cockpit_fov_deg"}, {"game", "cockpit_fov_add"},
        {"game", "race_display_own"}, {"game", "race_display"},
        {"game", "seat_height"}, {"game", "seat_forward"}, {"game", "seat_side"}, {"game", "seat_tilt"},
        {"game", "wheel_front"}, {"game", "wheel_rear"}, {"game", "wheel_every_car"},
        {"game", "bloom_all_views"}, {"game", "analogue_dials"}, {"game", "digital_dials"}, {"game", "chase_cam_car5"},
        {"game", "unlock_fps"}, {"game", "throttle_linearity"}, {"game", "unlock_event_rules"},
        {"game", "player_name"}, {"game", "language"}, {"game", "motion_blur"}, {"game", "depth_of_field"},
        {"audio", "output"},
        {"performance", "vblank_hz"}, {"performance", "lane_pinning"},
        {"performance", "fifth_spu_lane"},
        {"performance", "frame_cap"}, {"performance", "low_end"},
        {"detail", "car_detail"}, {"detail", "track_detail"}, {"detail", "simplest_models"},
        {"detail", "car_shadows"}, {"detail", "car_reflections"},
        {"detail", "shadow_dist"}, {"detail", "shadow_cascades"},
        {"detail", "car_shadow_simple"}, {"detail", "light_shadows"}, {"detail", "reflect_faces"},
        {"detail", "reflection_scale"}, {"detail", "shadow_scale"}, {"detail", "smoke_scale"}, {"detail", "spray_distance"},
        {"detail", "crowd"}, {"detail", "window_fx"}, {"detail", "mirror"}, {"detail", "auto"},
        {"performance", "lane_cores"},   /* the old key (off by default then): read no more */
        {"debug", "verbose_log"},
        {"debug", "export_enabled"},
        {"menu", "style"},
        {"launcher", "skip"},
    };
    for (const auto& k : kKnown)
        if (section == k.section && key == k.key) return true;
    if (section == "keyboard")
        for (int i = 0; i < GT5P_KEY_BUTTONS; i++)
            if (key == gt5p_key_button(i).key) return true;
    return false;
}

void report_unknown_keys(const toml::table& tbl)
{
    for (const auto& [section, node] : tbl) {
        const toml::table* sub = node.as_table();
        if (!sub) {
            warn("unknown setting \"" + std::string(section.str()) + "\" (outside any [section])");
            continue;
        }
        for (const auto& [key, value] : *sub) {
            (void)value;
            if (!known_key(section.str(), key.str()))
                warn("unknown setting " + std::string(section.str()) + "." +
                     std::string(key.str()) + " -- ignored");
        }
    }
}

/* Button prompt styles by name, as GT5P_GLYPHS takes them (index = code). */
const char* const kPromptNames[] = { "auto", "playstation", "xbox", "nintendo", "keyboard" };
int prompt_code(const char* v)
{
    for (int i = 0; i < 5; i++) if (_stricmp(v, kPromptNames[i]) == 0) return i;
    return -1;
}

void read_prompts(toml::node_view<const toml::node> n, int& out)
{
    if (!n) return;
    if (auto v = n.value<std::string>()) {
        const int c = prompt_code(v->c_str());
        if (c >= 0) { out = c; return; }
    }
    warn("input.button_prompts must be \"auto\", \"playstation\", \"xbox\", \"nintendo\" or \"keyboard\"; keeping the default");
}

/* DLSS / DLAA modes: index matches Gt5pSettings::dlss_mode and Pt5UpscaleMode. */
const char* const kRsDpadNames[] = { "off", "in_race", "always" };

int rs_dpad_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !strcmp(v, "0")) return 0;
    if (!_stricmp(v, "in_race") || !_stricmp(v, "race") || !strcmp(v, "1")) return 1;
    if (!_stricmp(v, "always") || !strcmp(v, "2")) return 2;
    return -1;
}

const struct { const char* name; int bit; } kPadBtnMap[] = {
    { "off", 0 }, { "none", 0 },
    { "select", 1 << 0 }, { "l3", 1 << 1 }, { "r3", 1 << 2 }, { "start", 1 << 3 },
    { "up", 1 << 4 }, { "right", 1 << 5 }, { "down", 1 << 6 }, { "left", 1 << 7 },
    { "l2", 1 << 8 }, { "r2", 1 << 9 }, { "l1", 1 << 10 }, { "r1", 1 << 11 },
    { "triangle", 1 << 12 }, { "circle", 1 << 13 }, { "cross", 1 << 14 }, { "square", 1 << 15 },
};

int pad_btn_code(const char* v)
{
    if (!v || !*v) return -1;
    /* One button, or two together: "l3+r3". */
    const std::string t = v;
    const size_t plus = t.find('+');
    if (plus != std::string::npos) {
        const int a = pad_btn_code(t.substr(0, plus).c_str()), b = pad_btn_code(t.substr(plus + 1).c_str());
        return a > 0 && b > 0 && a != b && !(a & (a - 1)) && !(b & (b - 1)) ? a | b : -1;
    }
    const size_t from = t.find_first_not_of(' '), to = t.find_last_not_of(' ');
    if (from == std::string::npos) return -1;
    const std::string w = t.substr(from, to - from + 1);
    for (const auto& e : kPadBtnMap) if (!_stricmp(w.c_str(), e.name)) return e.bit;
    return -1;
}

std::string pad_btn_name(int mask)
{
    std::string out;
    for (const auto& e : kPadBtnMap)
        if (e.bit && (mask & e.bit)) out += (out.empty() ? "" : "+") + std::string(e.name);
    return out.empty() ? "off" : out;
}

int speed_key_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !_stricmp(v, "none") || !strcmp(v, "0")) return 0;
    if ((v[0] == 'F' || v[0] == 'f') && v[1] >= '1' && v[1] <= '9') {
        char* end = nullptr;
        long n = strtol(v + 1, &end, 10);
        if (end && !*end && n >= 1 && n <= 12) return 0x6F + (int)n;  /* VK_F1..VK_F12 */
    }
    return gt5p_key_from_name(v);
}

std::string speed_key_name(int vk)
{
    if (vk <= 0) return "Off";
    if (vk >= 0x70 && vk <= 0x7B) return "F" + std::to_string(vk - 0x6F);
    const char* n = gt5p_key_name(vk);
    return n ? std::string(n) : "F2";
}

const char* const kDlssNames[] = { "off", "dlaa", "quality", "balanced", "performance", "ultra", "smaa" };
const char* const kDlssEnv[]   = { "off", "dlaa", "dlss_q",  "dlss_b",   "dlss_p",      "dlss_u", "smaa" };
int dlss_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !strcmp(v, "0")) return 0;
    if (!_stricmp(v, "dlaa") || !strcmp(v, "1")) return 1;
    if (!_stricmp(v, "quality") || !_stricmp(v, "dlss_q")) return 2;
    if (!_stricmp(v, "balanced") || !_stricmp(v, "dlss_b")) return 3;
    if (!_stricmp(v, "performance") || !_stricmp(v, "perf") || !_stricmp(v, "dlss_p")) return 4;
    if (!_stricmp(v, "ultra") || !_stricmp(v, "ultra_perf") || !_stricmp(v, "dlss_u")) return 5;
    if (!_stricmp(v, "smaa")) return 6;
    return -1;
}

const char* const kFgNames[] = { "off", "2x", "3x", "4x" };
int fg_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !strcmp(v, "0")) return 0;
    if (!_stricmp(v, "2x") || !strcmp(v, "1") || !strcmp(v, "2")) return 1;
    if (!_stricmp(v, "3x") || !strcmp(v, "3")) return 2;
    if (!_stricmp(v, "4x") || !strcmp(v, "4")) return 3;
    return -1;
}

const char* const kDiscNames[] = { "off", "when_needed", "next_start" };
int disc_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !strcmp(v, "0") || !_stricmp(v, "false")) return 0;
    if (!_stricmp(v, "when_needed") || !strcmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "first_start")) return 1;
    if (!_stricmp(v, "next_start") || !strcmp(v, "2") || !_stricmp(v, "always")) return 2;
    return -1;
}
const char* const kFpsIndNames[] = { "off", "fps", "full" };
int fps_ind_code(const char* v)
{
    if (!v || !*v) return -1;
    if (!_stricmp(v, "off") || !strcmp(v, "0") || !_stricmp(v, "false")) return 0;
    if (!_stricmp(v, "fps") || !strcmp(v, "1") || !_stricmp(v, "simple")) return 1;
    if (!_stricmp(v, "full") || !_stricmp(v, "stats") || !_stricmp(v, "all") || !strcmp(v, "2")) return 2;
    return -1;
}

void parse_into(const toml::table& tbl, Gt5pSettings& s)
{
    report_unknown_keys(tbl);
    if (auto n = tbl["video"]["shader_compiler"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "dxc" || *v == "fxc")) s.shader_dxc = *v == "dxc";
        else warn("video.shader_compiler must be \"dxc\" or \"fxc\"; keeping the default");
    }
    read_resolution(tbl["video"]["resolution"], s.resolution);
    read_msaa(tbl["video"]["msaa"], s.msaa);
    if (auto n = tbl["video"]["dlss"]) {
        const auto v = n.value<std::string>();
        const int c = v ? dlss_code(v->c_str()) : -1;
        if (c >= 0) s.dlss_mode = c;
        else warn("video.dlss must be \"off\", \"dlaa\", \"quality\", \"balanced\", \"performance\", \"ultra\" or \"smaa\"; keeping the default");
    }
    if (auto n = tbl["video"]["upscaler"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "auto" || *v == "dlss" || *v == "fsr" || *v == "xess"))
            s.upscaler = *v == "xess" ? 3 : *v == "fsr" ? 2 : *v == "dlss" ? 1 : 0;
        else warn("video.upscaler must be \"auto\", \"dlss\", \"fsr\" or \"xess\"; keeping the default");
    }
    if (auto n = tbl["video"]["frame_gen"]) {
        const auto v = n.value<std::string>();
        const int c = v ? fg_code(v->c_str()) : -1;
        if (c >= 0) s.frame_gen = c;
        else warn("video.frame_gen must be \"off\", \"2x\", \"3x\" or \"4x\"; keeping the default");
    }
    if (auto n = tbl["video"]["frame_gen_type"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "auto" || *v == "dlss" || *v == "fsr")) s.frame_gen_maker = *v == "fsr" ? 2 : *v == "dlss" ? 1 : 0;
        else warn("video.frame_gen_type must be \"auto\", \"dlss\" or \"fsr\"; keeping the default");
    }
    if (auto n = tbl["video"]["ray_tracing"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "off" || *v == "ao" || *v == "full" ||
                  *v == "rt_shadows" || *v == "shadows" ||
                  *v == "rt_standard" || *v == "standard" ||
                  *v == "rt_full" || *v == "dxr")) {
            if (*v == "rt_full" || *v == "dxr") s.ray_tracing = 5;
            else if (*v == "rt_standard" || *v == "standard") s.ray_tracing = 4;
            else if (*v == "rt_shadows" || *v == "shadows") s.ray_tracing = 3;
            else if (*v == "full") s.ray_tracing = 2;
            else if (*v == "ao") s.ray_tracing = 1;
            else s.ray_tracing = 0;
        } else warn("video.ray_tracing must be \"off\", \"ao\", \"full\", \"rt_shadows\", \"rt_standard\" or \"rt_full\"; keeping the default");
    }
    if (auto n = tbl["video"]["rt_quality"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "performance" || *v == "balanced" || *v == "ultra"))
            s.rt_quality = *v == "ultra" ? 2 : *v == "balanced" ? 1 : 0;
        else warn("video.rt_quality must be \"performance\", \"balanced\" or \"ultra\"; keeping the default");
    }
    if (auto n = tbl["video"]["rt_light"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "game" || *v == "traced")) s.rt_light = *v == "traced";
        else warn("video.rt_light must be \"game\" or \"traced\"; keeping the default");
    }
    if (auto n = tbl["video"]["aspect"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "16:9" || *v == "21:9")) s.ultrawide = *v == "21:9";
        else warn("video.aspect must be \"16:9\" or \"21:9\"; keeping the default");
    }
    if (auto n = tbl["video"]["window"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "windowed" || *v == "borderless")) s.borderless = *v == "borderless";
        else warn("video.window must be \"windowed\" or \"borderless\"; keeping the default");
    }
    read_bool(tbl["video"]["vsync"], "video.vsync", s.vsync);
    read_bool(tbl["video"]["vrr"], "video.vrr", s.vrr);
    read_bool(tbl["video"]["frame_gen_over"], "video.frame_gen_over", s.frame_gen_over);
    read_bool(tbl["video"]["vram_budget"], "video.vram_budget", s.vram_budget);
    read_bool(tbl["video"]["hdr"], "video.hdr", s.hdr);
    read_int_range(tbl["video"]["hdr_paper_white"], "video.hdr_paper_white", 80, 500, s.hdr_paper_white);
    read_int_range(tbl["video"]["hdr_peak"], "video.hdr_peak", 0, 10000, s.hdr_peak);
    if (s.hdr_peak && s.hdr_peak < 250) s.hdr_peak = 250;   /* 0 = the monitor's */
    read_bool(tbl["vr"]["enabled"], "vr.enabled", s.vr);
    read_int_range(tbl["vr"]["scale"], "vr.scale", 50, 150, s.vr_scale);
    if (auto n = tbl["vr"]["menus"]) {
        if (auto v = n.value<std::string>()) {
            if (*v == "stereo") s.vr_menu_mode = 0;
            else if (*v == "floating") s.vr_menu_mode = 1;
            else if (*v == "floating_2d") s.vr_menu_mode = 2;
            else warn("vr.menus must be \"floating\", \"floating_2d\" or \"stereo\"; keeping the default");
        } else if (auto v = n.value_exact<int64_t>()) {
            if (*v >= 0 && *v <= 2) s.vr_menu_mode = (int)*v;
        }
    }
    if (auto n = tbl["vr"]["mirror"]) {
        if (auto v = n.value<std::string>()) {
            if (*v == "left") s.vr_mirror = 0;
            else if (*v == "right") s.vr_mirror = 1;
            else if (*v == "both") s.vr_mirror = 2;
            else if (*v == "off") s.vr_mirror = 3;
            else warn("vr.mirror must be \"left\", \"right\", \"both\" or \"off\"; keeping the default");
        } else if (auto v = n.value_exact<int64_t>()) {
            if (*v >= 0 && *v <= 3) s.vr_mirror = (int)*v;
        }
    }
    read_int_range(tbl["vr"]["horizon_lock"], "vr.horizon_lock", 0, 100, s.vr_horizon_lock);
    read_int_range(tbl["vr"]["world_scale"], "vr.world_scale", 70, 130, s.vr_world_scale);
    if (auto n = tbl["vr"]["cockpit_driver"]) {
        if (auto v = n.value<std::string>()) {
            if (*v == "game") s.vr_cockpit_driver = 0;
            else if (*v == "hide_driver") s.vr_cockpit_driver = 1;
            else if (*v == "hide_helmet") s.vr_cockpit_driver = 2;
            else warn("vr.cockpit_driver must be \"game\", \"hide_driver\" or \"hide_helmet\"; keeping the default");
        } else if (auto v = n.value_exact<int64_t>()) {
            if (*v >= 0 && *v <= 2) s.vr_cockpit_driver = (int)*v;
        }
    }
    read_int_range(tbl["vr"]["sharpen"], "vr.sharpen", 0, 100, s.vr_sharpen);
    read_bool(tbl["video"]["shader_cache"], "video.shader_cache", s.shader_cache);
    read_bool(tbl["video"]["shader_indicator"], "video.shader_indicator", s.shader_indicator);
    read_bool(tbl["video"]["preload_indicator"], "video.preload_indicator", s.preload_indicator);
    if (auto n = tbl["video"]["fps_indicator"]) {
        if (auto v = n.value<std::string>()) {
            const int c = fps_ind_code(v->c_str());
            if (c >= 0) s.fps_indicator = c;
            else warn("video.fps_indicator must be \"off\", \"fps\" or \"full\"; keeping the default");
        } else if (auto v = n.value_exact<int64_t>()) {
            if (*v >= 0 && *v <= 2) s.fps_indicator = (int)*v;
            else warn("video.fps_indicator must be 0..2; keeping the default");
        } else {
            warn("video.fps_indicator must be \"off\", \"fps\" or \"full\"; keeping the default");
        }
    }
    read_bool(tbl["video"]["shader_warmup"], "video.shader_warmup", s.shader_warmup);
    read_bool(tbl["video"]["shader_warmup_before_start"], "video.shader_warmup_before_start", s.shader_warmup_startup);
    if (auto n = tbl["video"]["disc_shaders"]) {
        const int c = n.value<std::string>() ? disc_code(n.value<std::string>()->c_str())
                    : n.value<bool>() ? (*n.value<bool>() ? 1 : 0) : -1;
        if (c >= 0) s.disc_shaders = c;
        else warn("video.disc_shaders must be \"off\", \"when_needed\" or \"next_start\"; keeping the default");
    }
    read_bool(tbl["video"]["pipeline_async"], "video.pipeline_async", s.pipeline_async);
    read_bool(tbl["video"]["race_preload"], "video.race_preload", s.race_preload);
    read_bool(tbl["video"]["shader_interp"], "video.shader_interp", s.shader_interp);
    read_bool(tbl["video"]["shader_precompile"], "video.shader_precompile", s.shader_precompile);
    read_bool(tbl["input"]["sdl_controllers"], "input.sdl_controllers", s.sdl_controllers);
    read_bool(tbl["input"]["keyboard"], "input.keyboard", s.keyboard);
    read_bool(tbl["input"]["mouse_pointer"], "input.mouse_pointer", s.mouse_pointer);
    read_bool(tbl["input"]["modern_controls"], "input.modern_controls", s.modern_controls);
    if (auto n = tbl["input"]["trigger_deadzone"]) {
        auto v = n.value_exact<int64_t>();
        if (v && *v >= 0 && *v <= 20) s.trigger_deadzone = (int)*v;
        else warn("input.trigger_deadzone must be an integer from 0 to 20; keeping the default");
    }
    if (auto n = tbl["input"]["trigger_curve"]) {
        auto v = n.value_exact<int64_t>();
        if (v && *v >= 0 && *v <= 2) s.trigger_curve = (int)*v;
        else warn("input.trigger_curve must be an integer from 0 to 2; keeping the default");
    }
    if (auto n = tbl["input"]["adaptive_triggers"]) {
        if (auto b = n.value_exact<bool>()) s.adaptive_triggers = *b ? 1 : 0;
        else if (n.value<std::string>() == "responsive") s.adaptive_triggers = 2;
        else warn("input.adaptive_triggers must be false, true or \"responsive\"");
    }
    if (auto n = tbl["input"]["adaptive_trigger_strength"]) {
        if (auto v = n.value<std::string>()) {
            if (*v == "low") s.adaptive_trigger_strength = 1;
            else if (*v == "medium") s.adaptive_trigger_strength = 2;
            else if (*v == "strong") s.adaptive_trigger_strength = 3;
            else warn("input.adaptive_trigger_strength must be \"low\", \"medium\" or \"strong\"");
        } else if (auto iv = n.value_exact<int64_t>(); iv && *iv >= 1 && *iv <= 3) {
            s.adaptive_trigger_strength = (int)*iv;
        } else {
            warn("input.adaptive_trigger_strength must be \"low\", \"medium\" or \"strong\"");
        }
    }
    if (auto n = tbl["input"]["dualsense_haptics"]) {
        const std::string v = n.value<std::string>().value_or("");
        if (v == "off") s.dualsense_haptics = 0;
        else if (v == "light") s.dualsense_haptics = 1;
        else if (v == "medium") s.dualsense_haptics = 2;
        else if (v == "strong") s.dualsense_haptics = 3;
        else warn("input.dualsense_haptics must be \"off\", \"light\", \"medium\" or \"strong\"");
    }
    if (auto n = tbl["input"]["menu_haptics"]) {
        const std::string v = n.value<std::string>().value_or("");
        if (v == "off") s.menu_haptics = 0;
        else if (v == "light") s.menu_haptics = 1;
        else if (v == "medium") s.menu_haptics = 2;
        else if (v == "strong") s.menu_haptics = 3;
        else warn("input.menu_haptics must be \"off\", \"light\", \"medium\" or \"strong\"");
    }
    read_bool(tbl["input"]["dualsense_lights"], "input.dualsense_lights", s.dualsense_lights);
    read_bool(tbl["input"]["trigger_rumble"], "input.trigger_rumble", s.trigger_rumble);
    if (auto n = tbl["input"]["sdl_rumble"]) {
        if (auto b = n.value_exact<bool>()) s.sdl_rumble = *b ? 1 : 0;
        else if (n.value<std::string>() == "car") s.sdl_rumble = 2;
        else warn("input.sdl_rumble must be false, true or \"car\"");
    }
    read_int_range(tbl["input"]["free_look"], "input.free_look", 0, 2, s.free_look);
    if (auto n = tbl["input"]["right_stick_dpad"]) {
        if (auto v = n.value<std::string>()) {
            int c = rs_dpad_code(v->c_str());
            if (c >= 0) s.right_stick_dpad = c;
            else warn("input.right_stick_dpad must be \"off\", \"in_race\" or \"always\"; keeping the default");
        } else if (auto v = n.value_exact<int64_t>()) {
            if (*v >= 0 && *v <= 2) s.right_stick_dpad = (int)*v;
            else warn("input.right_stick_dpad must be 0..2; keeping the default");
        }
    }
    if (auto n = tbl["input"]["speed_hotkey_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.speed_hotkey_pad = c;
        else warn("input.speed_hotkey_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["speed_hotkey_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.speed_hotkey_key = vk;
        else warn("input.speed_hotkey_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["ai_driver_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.ai_driver_key = vk;
        else warn("input.ai_driver_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["ai_driver_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.ai_driver_pad = c;
        else warn("input.ai_driver_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["pit_go_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.pit_go_pad = c;
        else warn("input.pit_go_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["ra_menu_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.ra_menu_key = vk;
        else warn("input.ra_menu_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["ra_menu_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.ra_menu_pad = c;
        else warn("input.ra_menu_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["ray_tracing_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.ray_tracing_key = vk;
        else warn("input.ray_tracing_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["ray_tracing_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.ray_tracing_pad = c;
        else warn("input.ray_tracing_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["picture_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.picture_key = vk;
        else warn("input.picture_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["picture_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.picture_pad = c;
        else warn("input.picture_pad: unknown controller button; keeping the default");
    }
    if (auto n = tbl["input"]["vr_recenter_key"]) {
        auto v = n.value<std::string>();
        int vk = v ? speed_key_code(v->c_str()) : -1;
        if (vk >= 0) s.vr_recenter_key = vk;
        else warn("input.vr_recenter_key: unknown key; keeping the default");
    }
    if (auto n = tbl["input"]["vr_recenter_pad"]) {
        auto v = n.value<std::string>();
        int c = v ? pad_btn_code(v->c_str()) : -1;
        if (c >= 0) s.vr_recenter_pad = c;
        else warn("input.vr_recenter_pad: unknown controller button; keeping the default");
    }
    read_prompts(tbl["input"]["button_prompts"], s.button_prompts);
    for (int i = 0; i < GT5P_KEY_BUTTONS; i++) {
        const char* k = gt5p_key_button(i).key;
        auto n = tbl["keyboard"][k];
        if (!n) continue;
        const auto v = n.value<std::string>();
        const int vk = v ? gt5p_key_from_name(v->c_str()) : -1;
        if (vk >= 0) s.keys[i] = vk;
        else warn(std::string("keyboard.") + k + ": not a key this port can bind; keeping the default");
    }
    read_bool(tbl["game"]["skip_movie"], "game.skip_movie", s.skip_movie);
    read_bool(tbl["game"]["smooth_colour"], "game.smooth_colour", s.smooth_colour);
    if (auto n = tbl["game"]["anisotropy"]) {
        const auto v = n.value<int64_t>();
        if (v && (*v == 1 || *v == 4 || *v == 8 || *v == 16)) s.anisotropy = (int)*v;
        else warn("game.anisotropy must be 1, 4, 8 or 16; keeping the default");
    }
    read_bool(tbl["game"]["looser_chase_camera"], "game.looser_chase_camera", s.looser_chase_camera);
    read_int_range(tbl["game"]["chase_cam_damper"], "game.chase_cam_damper", 0, 300, s.chase_cam_damper);
    read_int_range(tbl["game"]["chase_cam_max_angle"], "game.chase_cam_max_angle", 0, 100, s.chase_cam_max_angle);
    read_int_range(tbl["game"]["cockpit_fov_deg"], "game.cockpit_fov_deg", 0, 100, s.cockpit_fov_deg);
    if (s.cockpit_fov_deg && s.cockpit_fov_deg < 30) s.cockpit_fov_deg = 30;   /* 0 = the game's */
    read_int_range(tbl["game"]["cockpit_fov_add"], "game.cockpit_fov_add", -30, 60, s.cockpit_fov_add);
    if (auto n = tbl["game"]["cockpit_fov_mode"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "absolute" || *v == "relative")) s.cockpit_fov_relative = *v == "relative";
        else warn("game.cockpit_fov_mode must be \"absolute\" or \"relative\"; keeping the default");
    }
    if (auto v = tbl["game"]["race_display_own"].value<bool>()) s.race_display_own = *v;
    if (auto v = tbl["game"]["race_display"].value<std::string>()) { GT5PHud h; h.read(v->c_str()); s.race_display = h.text(); }
    read_int_range(tbl["game"]["seat_height"], "game.seat_height", -15, 25, s.seat_height);
    read_int_range(tbl["game"]["seat_forward"], "game.seat_forward", -25, 25, s.seat_forward);
    read_int_range(tbl["game"]["seat_side"], "game.seat_side", -20, 20, s.seat_side);
    read_int_range(tbl["game"]["seat_tilt"], "game.seat_tilt", -15, 15, s.seat_tilt);
    read_int_range(tbl["game"]["wheel_front"], "game.wheel_front", -60, 120, s.wheel_front);
    read_int_range(tbl["game"]["wheel_rear"], "game.wheel_rear", -60, 120, s.wheel_rear);
    read_bool(tbl["game"]["wheel_every_car"], "game.wheel_every_car", s.wheel_every_car);
    read_bool(tbl["game"]["bloom_all_views"], "game.bloom_all_views", s.bloom_all_views);
    read_bool(tbl["game"]["analogue_dials"], "game.analogue_dials", s.analogue_dials);
    read_bool(tbl["game"]["digital_dials"], "game.digital_dials", s.digital_dials);
    read_bool(tbl["game"]["chase_cam_car5"], "game.chase_cam_car5", s.chase_cam_car5);
    read_bool(tbl["game"]["unlock_fps"], "game.unlock_fps", s.unlock_fps);
    read_bool(tbl["game"]["throttle_linearity"], "game.throttle_linearity", s.throttle_linearity);
    if (auto n = tbl["game"]["unlock_event_rules"]) {
        const auto v = n.value<std::string>();
        if (v && (*v == "off" || *v == "assists" || *v == "all")) s.unlock_event_rules = *v == "all" ? 2 : *v == "assists" ? 1 : 0;
        else warn("game.unlock_event_rules must be \"off\", \"assists\" or \"all\"; keeping \"off\"");
    }
    if (auto n = tbl["game"]["player_name"]) {
        const auto v = n.value<std::string>();
        if (v && (v->empty() || gt5p_player_name_ok(*v))) s.player_name = *v;   /* empty, as the default file has it: "User" */
        else warn("game.player_name must be 1 to 16 letters, digits, spaces or . - _ ' characters; keeping \"User\"");
    }
    if (auto n = tbl["game"]["language"]) {
        if (auto v = n.value<std::string>()) {
            if (*v == "english" || *v == "en") s.language = 1;
            else if (*v == "japanese" || *v == "ja" || *v == "jp") s.language = 0;
            else if (*v == "french" || *v == "fr") s.language = 2;
            else if (*v == "spanish" || *v == "es") s.language = 3;
            else if (*v == "portuguese" || *v == "pt") s.language = 7;
            else if (*v == "portuguese_br" || *v == "pt-br" || *v == "pt_br" || *v == "br") s.language = 17;
            else warn("game.language must be \"english\", \"japanese\", \"french\", \"spanish\", \"portuguese\" or \"portuguese_br\"; keeping \"english\"");
        } else if (auto iv = n.value_exact<int64_t>(); iv && *iv >= 0 && *iv <= 19) {
            s.language = (int)*iv;
        } else {
            warn("game.language must be a language name or integer 0..19; keeping \"english\"");
        }
    }
    read_bool(tbl["game"]["motion_blur"], "game.motion_blur", s.motion_blur);
    read_bool(tbl["game"]["depth_of_field"], "game.depth_of_field", s.depth_of_field);
    read_bool(tbl["wheel"]["enabled"], "wheel.enabled", s.wheel);
    read_int_range(tbl["wheel"]["rotation"], "wheel.rotation", 90, 3600, s.wheel_range);
    read_int_range(tbl["wheel"]["ffb_strength"], "wheel.ffb_strength", 0, 100, s.ffb_strength);
    read_bool(tbl["wheel"]["ffb_invert"], "wheel.ffb_invert", s.ffb_invert);
    read_int_range(tbl["wheel"]["ffb_springs"], "wheel.ffb_springs", 0, 200, s.ffb_springs);
    read_int_range(tbl["wheel"]["ffb_min_force"], "wheel.ffb_min_force", 0, 50, s.ffb_min_force);
    read_bool(tbl["wheel"]["ffb_pause"], "wheel.ffb_pause", s.ffb_pause);
    if (auto n = tbl["wheel"]["preset"]) {
        if (auto v = n.value<std::string>()) s.wheel_preset = *v;
    }
    if (auto n = tbl["wheel"]["steer"]) {
        if (auto v = n.value<std::string>()) s.wheel_steer = *v;
    }
    if (auto n = tbl["wheel"]["pedals"]) {
        if (auto v = n.value<std::string>()) s.wheel_pedals = *v;
    }
    if (auto n = tbl["wheel"]["buttons"]) {
        if (auto v = n.value<std::string>()) s.wheel_buttons = *v;
    }
    if (auto n = tbl["wheel"]["aux_devices"]) {
        if (auto v = n.value<std::string>()) s.wheel_aux = *v;
    }
    read_audio_output(tbl["audio"]["output"], s.audio_channels);
    read_vblank(tbl["performance"]["vblank_hz"], s.vblank_hz100);
    read_lane_cores(tbl["performance"]["lane_pinning"], s.lane_cores);
    read_bool(tbl["performance"]["fifth_spu_lane"], "performance.fifth_spu_lane", s.fifth_spu_lane);
    read_frame_cap(tbl["performance"]["frame_cap"], s.frame_cap);
    read_bool(tbl["performance"]["low_end"], "performance.low_end", s.low_end);
    read_int_range(tbl["detail"]["car_detail"], "detail.car_detail", 10, 400, s.car_detail);
    read_int_range(tbl["detail"]["track_detail"], "detail.track_detail", 10, 400, s.track_detail);
    read_bool(tbl["detail"]["simplest_models"], "detail.simplest_models", s.simplest_models);
    read_bool(tbl["detail"]["car_shadows"], "detail.car_shadows", s.car_shadows);
    read_bool(tbl["detail"]["car_reflections"], "detail.car_reflections", s.car_reflections);
    read_int_range(tbl["detail"]["shadow_dist"], "detail.shadow_dist", 10, 100, s.shadow_dist);
    read_int_range(tbl["detail"]["shadow_cascades"], "detail.shadow_cascades", -1, 4, s.shadow_cascades);
    read_bool(tbl["detail"]["car_shadow_simple"], "detail.car_shadow_simple", s.car_shadow_simple);
    read_int_range(tbl["detail"]["light_shadows"], "detail.light_shadows", -1, 8, s.light_shadows);
    read_int_range(tbl["detail"]["reflect_faces"], "detail.reflect_faces", 1, 6, s.reflect_faces);
    read_int_range(tbl["detail"]["reflection_scale"], "detail.reflection_scale", 0, 4, s.reflection_scale);
    if (s.reflection_scale == 3) s.reflection_scale = 2;
    read_int_range(tbl["detail"]["shadow_scale"], "detail.shadow_scale", 0, 4, s.shadow_scale);
    if (s.shadow_scale == 3) s.shadow_scale = 2;
    read_int_range(tbl["detail"]["smoke_scale"], "detail.smoke_scale", 0, 4, s.smoke_scale);
    read_int_range(tbl["detail"]["spray_distance"], "detail.spray_distance", 100, 400, s.spray_distance);
    read_bool(tbl["detail"]["crowd"], "detail.crowd", s.crowd);
    read_bool(tbl["detail"]["window_fx"], "detail.window_fx", s.window_fx);
    read_bool(tbl["detail"]["mirror"], "detail.mirror", s.mirror);
    read_bool(tbl["detail"]["auto"], "detail.auto", s.auto_detail);
    read_tristate(tbl["debug"]["verbose_log"], "debug.verbose_log", s.verbose_log);
    read_bool(tbl["debug"]["export_enabled"], "debug.export_enabled", s.debug_export);
    if (auto n = tbl["menu"]["style"]; n) {
        const auto v = n.value<std::string>();
        if (v && (*v == "modern" || *v == "original")) s.menu_style = *v == "modern";
        else warn("menu.style must be \"modern\" or \"original\"; keeping the default");
    }
    read_bool(tbl["launcher"]["skip"], "launcher.skip", s.launcher_skip);
}

/* Hand the settings the runtime reads from the environment over to it. */
void apply_env(const Gt5pSettings& s)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%d", s.msaa);
    set_default_env("RSX_MSAA", buf);
    if (s.dlss_mode > 0 && s.dlss_mode < 7) set_default_env("RSX_AA", kDlssEnv[s.dlss_mode]);
    if (s.upscaler == 1) set_default_env("RSX_UPSCALER", "dlss");
    else if (s.upscaler == 2) set_default_env("RSX_UPSCALER", "fsr");
    else if (s.upscaler == 3) set_default_env("RSX_UPSCALER", "xess");
    if (s.frame_gen > 0 && s.frame_gen < 4) set_default_env("RSX_FG", kFgNames[s.frame_gen]);
    if (s.frame_gen_maker) set_default_env("RSX_FG_BACKEND", s.frame_gen_maker == 2 ? "fsr" : "dlss");
    if (s.ray_tracing == 1) set_default_env("RSX_RT", "1");
    else if (s.ray_tracing == 2) set_default_env("RSX_RT", "2");
    else if (s.ray_tracing == 3) set_default_env("RSX_RT", "3");
    else if (s.ray_tracing == 4) set_default_env("RSX_RT", "4");
    else if (s.ray_tracing >= 5) set_default_env("RSX_RT", "5");
    if (s.rt_quality == 1) set_default_env("RSX_RT_QUALITY", "1");
    else if (s.rt_quality >= 2) set_default_env("RSX_RT_QUALITY", "2");
    if (s.rt_light) set_default_env("RSX_RT_OWN_LIGHT", "1");
    if (s.ultrawide) set_default_env("GT5P_ULTRAWIDE", "1");
    if (s.borderless) set_default_env("RSX_WINDOW_MODE", "borderless");
    set_default_env("RSX_PRESENT_SYNC", s.vsync ? "1" : "0");
    if (s.vrr) set_default_env("RSX_VRR", "1");
    if (s.frame_gen_over) set_default_env("RSX_FG_OVER", "1");
    if (s.vram_budget) set_default_env("RSX_VRAM_BUDGET", "1");
    if (s.hdr) set_default_env("RSX_HDR", "1");
    { char n[16]; snprintf(n, sizeof n, "%d", s.hdr_paper_white); set_default_env("RSX_HDR_PAPER_WHITE", n); }
    if (s.hdr_peak) { char n[16]; snprintf(n, sizeof n, "%d", s.hdr_peak); set_default_env("RSX_HDR_PEAK", n); }
    if (s.vr) set_default_env("GT5P_VR", "1");
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_scale); set_default_env("GT5P_VR_SCALE", n); }
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_menu_mode); set_default_env("GT5P_VR_MENU_QUAD", n); }
    { static const char* const kMir[] = {"left", "right", "both", "off"};
      set_default_env("GT5P_VR_MIRROR", kMir[s.vr_mirror >= 0 && s.vr_mirror <= 3 ? s.vr_mirror : 0]); }
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_horizon_lock); set_default_env("GT5P_VR_LOCK_HORIZON", n); }
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_world_scale); set_default_env("GT5P_VR_WORLD_SCALE", n); }
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_cockpit_driver); set_default_env("GT5P_VR_COCKPIT_DRIVER", n); }
    { char n[16]; snprintf(n, sizeof n, "%d", s.vr_sharpen); set_default_env("GT5P_VR_SHARPEN", n); }
    /* "0" turns the cache off; when on, leave RSX_SHADER_CACHE unset so the
     * backend keeps its own default folder. */
    set_default_env("RSX_SHADER_COMPILER", s.shader_dxc ? "dxc" : "fxc");
    if (!s.shader_cache) set_default_env("RSX_SHADER_CACHE", "0");
    if (!s.shader_indicator) set_default_env("GT5P_SHADER_INDICATOR", "0");
    if (s.preload_indicator) set_default_env("GT5P_PRELOAD_INDICATOR", "1");
    if (s.fps_indicator > 0 && s.fps_indicator < 3) set_default_env("GT5P_FPS_INDICATOR", kFpsIndNames[s.fps_indicator]);
    set_default_env("RSX_SHADER_WARMUP", s.shader_warmup ? "1" : "0");
    set_default_env("RSX_SHADER_WARMUP_STARTUP", s.shader_warmup_startup ? "1" : "0");
    set_default_env("GT5P_DISC_SHADERS", s.disc_shaders == 0 ? "0" : s.disc_shaders == 2 ? "2" : "1");
    set_default_env("RSX_SHADER_ASYNC", s.shader_precompile ? "1" : "0");
    set_default_env("RSX_PSO_ASYNC", s.pipeline_async ? "1" : "0");
    set_default_env("RSX_RACE_PREWARM", s.race_preload ? "1" : "0");
    /* The vertex interpreter follows the fragment one unless set on its own. */
    set_default_env("RSX_SHADER_INTERP", s.shader_interp ? "1" : "0");
    set_default_env("RSX_SHADER_INTERP_VP", s.shader_interp ? "1" : "0");
    /* The pad switches test for presence, so only the "off" case sets one. */
    if (!s.sdl_controllers) set_default_env("PAD_NO_SDL", "1");
    if (!s.keyboard)        set_default_env("PAD_NO_KEYBOARD", "1");
    set_default_env("GT5P_MOUSE_POINTER", s.mouse_pointer ? "1" : "0");
    snprintf(buf, sizeof buf, "%d", (int)s.trigger_deadzone); set_default_env("PAD_TRIGGER_DEADZONE", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.trigger_curve); set_default_env("PAD_TRIGGER_CURVE", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.adaptive_triggers); set_default_env("PAD_ADAPTIVE_TRIGGERS", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.adaptive_trigger_strength); set_default_env("PAD_ADAPTIVE_STRENGTH", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.dualsense_haptics); set_default_env("PAD_DS_HAPTICS", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.menu_haptics); set_default_env("PAD_MENU_HAPTICS", buf);
    set_default_env("PAD_DS_LIGHTS", s.dualsense_lights ? "1" : "0");
    snprintf(buf, sizeof buf, "%d", (int)s.trigger_rumble); set_default_env("PAD_TRIGGER_RUMBLE", buf);
    snprintf(buf, sizeof buf, "%d", (int)s.sdl_rumble); set_default_env("PAD_SDL_RUMBLE", buf);
    set_default_env("PAD_RS_DPAD", kRsDpadNames[s.right_stick_dpad >= 0 && s.right_stick_dpad < 3 ? s.right_stick_dpad : 0]);
    set_default_env("GT5P_SPEED_PAD", pad_btn_name(s.speed_hotkey_pad).c_str());
    set_default_env("GT5P_SPEED_KEY", speed_key_name(s.speed_hotkey_key).c_str());
    set_default_env("GT5P_AI_DRIVER_KEY", speed_key_name(s.ai_driver_key).c_str());
    set_default_env("GT5P_PIT_GO_PAD", pad_btn_name(s.pit_go_pad).c_str());
    if (s.race_display_own && !s.race_display.empty()) set_default_env("GT5P_HUD", s.race_display.c_str());
    set_default_env("GT5P_AI_DRIVER_PAD", pad_btn_name(s.ai_driver_pad).c_str());
    set_default_env("GT5P_RA_KEY", speed_key_name(s.ra_menu_key).c_str());
    set_default_env("GT5P_RA_PAD", pad_btn_name(s.ra_menu_pad).c_str());
    set_default_env("GT5P_RT_KEY", speed_key_name(s.ray_tracing_key).c_str());
    set_default_env("GT5P_RT_PAD", pad_btn_name(s.ray_tracing_pad).c_str());
    set_default_env("GT5P_PICTURE_KEY", speed_key_name(s.picture_key).c_str());
    set_default_env("GT5P_PICTURE_PAD", pad_btn_name(s.picture_pad).c_str());
    set_default_env("GT5P_VR_RECENTER_KEY", speed_key_name(s.vr_recenter_key).c_str());
    set_default_env("GT5P_VR_RECENTER_PAD", pad_btn_name(s.vr_recenter_pad).c_str());
    set_default_env("PAD_KEYMAP", gt5p_keymap_format(s.keys).c_str());
    set_default_env("GT5P_GLYPHS", kPromptNames[s.button_prompts >= 0 && s.button_prompts < 5 ? s.button_prompts : 0]);
    /* The steering wheel (ps3recomp libs/hardware/wheel_host_win.c). */
    set_default_env("PS3_WHEEL", s.wheel ? "auto" : "off");
    snprintf(buf, sizeof buf, "%d", s.wheel_range); set_default_env("PS3_WHEEL_RANGE", buf);
    snprintf(buf, sizeof buf, "%d", s.ffb_strength); set_default_env("PS3_WHEEL_FFB", buf);
    set_default_env("PS3_WHEEL_FFB_INVERT", s.ffb_invert ? "1" : "0");
    snprintf(buf, sizeof buf, "%d", s.ffb_springs); set_default_env("PS3_WHEEL_FFB_SPRING", buf);
    snprintf(buf, sizeof buf, "%d", s.ffb_min_force); set_default_env("PS3_WHEEL_FFB_MIN", buf);
    set_default_env("PS3_WHEEL_FFB_MUTE", s.ffb_pause ? "1" : "0");
    if (!s.wheel_steer.empty()) set_default_env("PS3_WHEEL_STEER", s.wheel_steer.c_str());
    if (!s.wheel_pedals.empty()) set_default_env("PS3_WHEEL_PEDALS", s.wheel_pedals.c_str());
    if (!s.wheel_buttons.empty()) set_default_env("PS3_WHEEL_BUTTONS", s.wheel_buttons.c_str());
    if (!s.wheel_aux.empty()) set_default_env("PS3_WHEEL_AUX", s.wheel_aux.c_str());
    /* The screen whose first read starts the presses (cellPad.c). */
    /* GT5P_MOVIE_SCREEN: the target's opening-movie screen (src/main.cpp,
     * config/targets.json movie_screen); Prologue's script name otherwise. */
    if (s.skip_movie) {
        const char* m = getenv("GT5P_MOVIE_SCREEN");
        set_default_env("PAD_SKIP_MOVIE", m && *m ? m : "MovieRoot");
    }
    if (!s.smooth_colour)   set_default_env("RSX_HIGH_PRECISION", "0");
    snprintf(buf, sizeof buf, "%d", s.anisotropy);
    set_default_env("RSX_ANISO", buf);
    if (s.looser_chase_camera) set_default_env("GT5_PATCH_LOOSER_CHASE_CAMERA", "1");
    snprintf(buf, sizeof buf, "%d", s.chase_cam_damper);
    set_default_env("GT5_CHASE_CAM_DAMPER", buf);
    snprintf(buf, sizeof buf, "%d", s.chase_cam_max_angle);
    set_default_env("GT5_CHASE_CAM_MAX_ANGLE", buf);
    if (s.free_look) set_default_env("GT5P_FREE_LOOK", s.free_look == 2 ? "2" : "1");
    if (s.cockpit_fov_deg) {
        snprintf(buf, sizeof buf, "%d", s.cockpit_fov_deg);
        set_default_env("GT5P_COCKPIT_FOV_DEG", buf);
    }
    if (s.cockpit_fov_add) {
        snprintf(buf, sizeof buf, "%d", s.cockpit_fov_add);
        set_default_env("GT5P_COCKPIT_FOV_ADD", buf);
    }
    if (s.cockpit_fov_relative) set_default_env("GT5P_COCKPIT_FOV_MODE", "relative");
    if (s.seat_height) { snprintf(buf, sizeof buf, "%d", s.seat_height); set_default_env("GT5P_SEAT_HEIGHT", buf); }
    if (s.seat_forward) { snprintf(buf, sizeof buf, "%d", s.seat_forward); set_default_env("GT5P_SEAT_FORWARD", buf); }
    if (s.seat_side) { snprintf(buf, sizeof buf, "%d", s.seat_side); set_default_env("GT5P_SEAT_SIDE", buf); }
    if (s.seat_tilt) { snprintf(buf, sizeof buf, "%d", s.seat_tilt); set_default_env("GT5P_SEAT_TILT", buf); }
    if (s.wheel_front) { snprintf(buf, sizeof buf, "%d", s.wheel_front); set_default_env("GT5P_WHEEL_FRONT", buf); }
    if (s.wheel_rear) { snprintf(buf, sizeof buf, "%d", s.wheel_rear); set_default_env("GT5P_WHEEL_REAR", buf); }
    if (s.wheel_every_car) set_default_env("GT5P_WHEEL_CARS", "1");
    if (s.bloom_all_views) set_default_env("GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS", "1");
    if (s.analogue_dials) set_default_env("GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS", "1");
    if (s.digital_dials) set_default_env("GT5_PATCH_DIGITAL_DIALS_IN_ALL_CAMERAS", "1");
    if (s.chase_cam_car5) set_default_env("GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH", "1");
    if (s.unlock_fps) set_default_env("GT5_PATCH_UNLOCK_FPS", "1");
    if (s.throttle_linearity) set_default_env("GT5_PATCH_ACCURATE_THROTTLE_LINEARITY", "1");
    if (s.unlock_event_rules) set_default_env("GT5_PATCH_UNLOCK_EVENT_RULES", s.unlock_event_rules >= 2 ? "2" : "1");
    if (!s.player_name.empty()) set_default_env("PS3_USER_NAME", s.player_name.c_str());
    if (s.language != 1) { snprintf(buf, sizeof buf, "%d", s.language); set_default_env("PS3_SYSTEM_LANG", buf); }
    if (!s.motion_blur) set_default_env("GT5P_MOTION_BLUR", "0");
    if (!s.depth_of_field) set_default_env("GT5P_DEPTH_OF_FIELD", "0");
    if (s.verbose_log >= 0) set_default_env("PS3_VERBOSE", s.verbose_log ? "1" : "0");
    set_default_env("AUDIO_OUTPUT_CHANNELS", s.audio_channels == 6 ? "6" : s.audio_channels == 8 ? "8" : s.audio_channels == 0 ? "auto" : "2");
    set_default_env("GT5P_VBLANK_HZ", s.vblank_hz100 == 6250 ? "62.5" : "59.94");
    set_default_env("SPURS_LANE_PIN", s.lane_cores == 2 ? "2" : s.lane_cores == 1 ? "1" : "0");
    /* SPU 3 only gets jobs if its lane is sent every time. */
    if (s.fifth_spu_lane) { set_default_env("SPURS_JL_SPU3", "1"); set_default_env("SPURS_LANE_PRUNE", "0"); }
    if (s.frame_cap == 30) set_default_env("GT5P_FLIP_INTERVAL", "2");
    if (s.low_end) set_default_env("GT5P_LOW_END", "1");   /* src/main.cpp sets its knobs */
    if (s.car_detail != 100) { snprintf(buf, sizeof buf, "%d", s.car_detail); set_default_env("GT5P_CAR_DETAIL", buf); }
    if (s.track_detail != 100) { snprintf(buf, sizeof buf, "%d", s.track_detail); set_default_env("GT5P_TRACK_DETAIL", buf); }
    if (s.simplest_models) set_default_env("GT5P_SIMPLEST_MODELS", "1");
    if (!s.car_shadows) set_default_env("GT5P_CAR_SHADOWS", "0");
    if (!s.car_reflections) set_default_env("GT5P_CAR_REFLECTIONS", "0");
    if (s.shadow_dist != 100) { snprintf(buf, sizeof buf, "%d", s.shadow_dist); set_default_env("GT5P_SHADOW_DIST", buf); }
    if (s.shadow_cascades >= 0) { snprintf(buf, sizeof buf, "%d", s.shadow_cascades); set_default_env("GT5P_SHADOW_CASCADES", buf); }
    if (s.car_shadow_simple) set_default_env("GT5P_CAR_SHADOW_SIMPLE", "1");
    if (s.light_shadows >= 0) { snprintf(buf, sizeof buf, "%d", s.light_shadows); set_default_env("GT5P_LIGHT_SHADOWS", buf); }
    if (s.reflect_faces != 6) { snprintf(buf, sizeof buf, "%d", s.reflect_faces); set_default_env("GT5P_REFLECT_FACES", buf); }
    if (s.reflection_scale) { snprintf(buf, sizeof buf, "%d", s.reflection_scale); set_default_env("RSX_REFLECTION_SCALE", buf); }
    if (s.shadow_scale) { snprintf(buf, sizeof buf, "%d", s.shadow_scale); set_default_env("RSX_SHADOW_SCALE", buf); }
    if (s.smoke_scale) { snprintf(buf, sizeof buf, "%d", s.smoke_scale); set_default_env("RSX_SMOKE_SCALE", buf); }
    if (s.spray_distance != 100) { snprintf(buf, sizeof buf, "%d", s.spray_distance); set_default_env("GT5P_SPRAY_DISTANCE", buf); }
    if (!s.crowd) set_default_env("GT5P_CROWD", "0");
    if (!s.window_fx) set_default_env("GT5P_WINDOW_FX", "0");
    if (!s.mirror) set_default_env("GT5P_MIRROR", "0");
    if (s.auto_detail) set_default_env("GT5P_AUTO_DETAIL", "1");   /* src/gt5p_autodetail.cpp */
}

/* The hotkeys' variables: also without a settings file (GT5P_NO_SETTINGS, test runs). */
void hotkeys_env(Gt5pSettings& s)
{
    if (const char* e = getenv("GT5P_SPEED_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.speed_hotkey_pad = c; }
    if (const char* e = getenv("GT5P_SPEED_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.speed_hotkey_key = vk; }
    if (const char* e = getenv("GT5P_AI_DRIVER_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.ai_driver_key = vk; }
    if (const char* e = getenv("GT5P_PIT_GO_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.pit_go_pad = c; }
    if (const char* e = getenv("GT5P_HUD")) { GT5PHud h; h.read(e); s.race_display = h.text(); s.race_display_own = !s.race_display.empty(); }
    if (const char* e = getenv("GT5P_AI_DRIVER_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.ai_driver_pad = c; }
    if (const char* e = getenv("GT5P_RA_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.ra_menu_key = vk; }
    if (const char* e = getenv("GT5P_RA_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.ra_menu_pad = c; }
    if (const char* e = getenv("GT5P_RT_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.ray_tracing_key = vk; }
    if (const char* e = getenv("GT5P_RT_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.ray_tracing_pad = c; }
    if (const char* e = getenv("GT5P_PICTURE_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.picture_key = vk; }
    if (const char* e = getenv("GT5P_PICTURE_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.picture_pad = c; }
    if (const char* e = getenv("GT5P_VR_RECENTER_KEY")) { int vk = speed_key_code(e); if (vk >= 0) s.vr_recenter_key = vk; }
    if (const char* e = getenv("GT5P_VR_RECENTER_PAD")) { int c = pad_btn_code(e); if (c >= 0) s.vr_recenter_pad = c; }
}

/* After apply_env: make the struct say what is actually in effect, so code
 * reading gt5p_settings() agrees with the runtime when a variable overrode
 * the file. Values the runtime itself would reject are left as they were. */
void reflect_env(Gt5pSettings& s)
{
    if (const char* e = getenv("RSX_MSAA")) {
        const int n = atoi(e);
        s.msaa = (n == 2 || n == 4 || n == 8) ? n : (n <= 1 ? 1 : 4);   /* as rsx_msaa_samples() */
    }
    if (const char* e = getenv("RSX_AA")) {
        const int c = dlss_code(e);
        if (c >= 0) s.dlss_mode = c;
    } else if (const char* d = getenv("RSX_DLAA"); d && d[0] == '1') {
        s.dlss_mode = 1;
    }
    if (const char* e = getenv("RSX_UPSCALER")) s.upscaler = !_stricmp(e, "xess") ? 3 : !_stricmp(e, "fsr") ? 2 : !_stricmp(e, "dlss") ? 1 : 0;
    if (const char* e = getenv("RSX_FG")) {
        const int c = fg_code(e);
        if (c >= 0) s.frame_gen = c;
    }
    if (const char* e = getenv("RSX_FG_BACKEND")) s.frame_gen_maker = !_stricmp(e, "fsr") ? 2 : !_stricmp(e, "dlss") ? 1 : 0;
    if (const char* e = getenv("RSX_RT")) {
        if (!e[0] || e[0] == '0' || !_stricmp(e, "off")) s.ray_tracing = 0;
        else if (e[0] == '1' || !_stricmp(e, "ao") || !_stricmp(e, "rtao")) s.ray_tracing = 1;
        else if (e[0] == '3' || !_stricmp(e, "rt_shadows") || !_stricmp(e, "shadows")) s.ray_tracing = 3;
        else if (e[0] == '4' || !_stricmp(e, "rt_standard") || !_stricmp(e, "standard")) s.ray_tracing = 4;
        else if (e[0] == '5' || !_stricmp(e, "rt_full") || !_stricmp(e, "dxr")) s.ray_tracing = 5;
        else s.ray_tracing = 2;
    }
    if (const char* e = getenv("RSX_RT_OWN_LIGHT")) s.rt_light = atoi(e) > 0;
    if (const char* e = getenv("RSX_RT_QUALITY")) {
        if (e[0] == '2' || !_stricmp(e, "ultra")) s.rt_quality = 2;
        else if (e[0] == '1' || !_stricmp(e, "balanced")) s.rt_quality = 1;
        else s.rt_quality = 0;
    }
    if (const char* e = getenv("RSX_PRESENT_SYNC")) s.vsync = atoi(e) != 0;   /* as the backend reads it */
    if (const char* e = getenv("RSX_FG_OVER")) s.frame_gen_over = e[0] == '1';
    { const char* e = getenv("RSX_VRR"); s.vrr = e && e[0] == '1' && !e[1]; }   /* only "1", as the backend */
    { const char* e = getenv("RSX_VRAM_BUDGET"); s.vram_budget = e && e[0] == '1'; }
    { const char* e = getenv("RSX_HDR"); s.hdr = e && e[0] && e[0] != '0'; }
    if (const char* e = getenv("RSX_HDR_PAPER_WHITE")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.hdr_paper_white = n < 80 ? 80 : n > 500 ? 500 : (int)n;
    }
    if (const char* e = getenv("RSX_HDR_PEAK")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.hdr_peak = n < 0 ? 0 : n > 10000 ? 10000 : (int)n;
    }
    { const char* e = getenv("GT5P_VR"); s.vr = e && e[0] && e[0] != '0'; }
    if (const char* e = getenv("GT5P_VR_SCALE")) {
        int v = atoi(e); s.vr_scale = v < 50 ? 50 : v > 150 ? 150 : v;
    }
    if (const char* e = getenv("GT5P_VR_MENU_QUAD")) {
        int v = atoi(e); s.vr_menu_mode = v < 0 ? 0 : v > 2 ? 2 : v;
    }
    if (const char* e = getenv("GT5P_VR_MIRROR")) {
        if (!_stricmp(e, "right") || e[0] == '1') s.vr_mirror = 1;
        else if (!_stricmp(e, "both") || e[0] == '2') s.vr_mirror = 2;
        else if (!_stricmp(e, "off") || e[0] == '3') s.vr_mirror = 3;
        else s.vr_mirror = 0;
    }
    if (const char* e = getenv("GT5P_VR_LOCK_HORIZON")) {
        int v = atoi(e); s.vr_horizon_lock = v < 0 ? 0 : v > 100 ? 100 : v;
    }
    if (const char* e = getenv("GT5P_VR_WORLD_SCALE")) {
        float v = (float)atof(e);
        int pct = (v > 5.0f) ? (int)(v + 0.5f) : (int)(v * 100.0f + 0.5f);
        s.vr_world_scale = pct < 70 ? 70 : pct > 130 ? 130 : pct;
    }
    if (const char* e = getenv("GT5P_VR_COCKPIT_DRIVER")) {
        if (!_stricmp(e, "hide_driver") || !_stricmp(e, "driver") || e[0] == '1') s.vr_cockpit_driver = 1;
        else if (!_stricmp(e, "hide_helmet") || !_stricmp(e, "helmet") || e[0] == '2') s.vr_cockpit_driver = 2;
        else s.vr_cockpit_driver = 0;
    }
    if (const char* e = getenv("GT5P_VR_SHARPEN")) {
        int v = atoi(e); s.vr_sharpen = v < 0 ? 0 : v > 100 ? 100 : v;
    }
    { const char* e = getenv("GT5P_ULTRAWIDE"); s.ultrawide = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("RSX_WINDOW_MODE"); s.borderless = e && (e[0] == 'b' || e[0] == 'B'); }
    if (const char* e = getenv("RSX_SHADER_COMPILER")) s.shader_dxc = !strcmp(e, "dxc");
    if (const char* e = getenv("RSX_SHADER_CACHE")) s.shader_cache = !(e[0] == '0' && !e[1]);
    if (const char* e = getenv("GT5P_SHADER_INDICATOR")) s.shader_indicator = e[0] != '0';
    if (const char* e = getenv("GT5P_PRELOAD_INDICATOR")) s.preload_indicator = e[0] == '1';
    if (const char* e = getenv("GT5P_FPS_INDICATOR")) { const int c = fps_ind_code(e); if (c >= 0) s.fps_indicator = c; }
    if (const char* e = getenv("RSX_SHADER_WARMUP")) s.shader_warmup = e[0] == '1';
    if (const char* e = getenv("RSX_SHADER_WARMUP_STARTUP")) s.shader_warmup_startup = e[0] == '1';
    if (const char* e = getenv("GT5P_DISC_SHADERS")) { const int c = disc_code(e); if (c >= 0) s.disc_shaders = c; }
    if (const char* e = getenv("RSX_PSO_ASYNC")) s.pipeline_async = e[0] != '0';
    if (const char* e = getenv("RSX_RACE_PREWARM")) s.race_preload = e[0] != '0';
    if (const char* e = getenv("RSX_SHADER_INTERP")) s.shader_interp = e[0] && e[0] != '0';
    if (const char* e = getenv("RSX_SHADER_ASYNC")) s.shader_precompile = e[0] == '1';
    s.sdl_controllers = getenv("PAD_NO_SDL") == nullptr;
    s.keyboard        = getenv("PAD_NO_KEYBOARD") == nullptr;
    if (const char* e = getenv("GT5P_MOUSE_POINTER")) s.mouse_pointer = e[0] != '0';
    if (const char* e = getenv("GT5P_GLYPHS")) { const int c = prompt_code(e); if (c >= 0) s.button_prompts = c; }
    if (const char* e = getenv("GT5P_MENU_STYLE")) { if (!strcmp(e, "original")) s.menu_style = 0; else if (!strcmp(e, "modern")) s.menu_style = 1; }
    if (const char* e = getenv("PAD_TRIGGER_DEADZONE")) {
        char* end; long n = strtol(e, &end, 10);
        s.trigger_deadzone = *e && !*end && n >= 0 && n <= 20 ? (int)n : 0;
    }
    if (const char* e = getenv("PAD_TRIGGER_CURVE")) {
        char* end; long n = strtol(e, &end, 10);
        s.trigger_curve = *e && !*end && n >= 0 && n <= 2 ? (int)n : 0;
    }
    if (const char* e = getenv("PAD_ADAPTIVE_TRIGGERS")) {
        char* end; long n = strtol(e, &end, 10);
        s.adaptive_triggers = *e && !*end && n >= 0 && n <= 2 ? (int)n : 0;
    }
    if (const char* e = getenv("PAD_ADAPTIVE_STRENGTH")) {
        char* end; long n = strtol(e, &end, 10);
        if (*e && !*end && n >= 1 && n <= 3) s.adaptive_trigger_strength = (int)n;
        else if (!strcmp(e, "low")) s.adaptive_trigger_strength = 1;
        else if (!strcmp(e, "medium")) s.adaptive_trigger_strength = 2;
        else if (!strcmp(e, "strong")) s.adaptive_trigger_strength = 3;
    }
    if (const char* e = getenv("PAD_DS_HAPTICS")) s.dualsense_haptics = *e >= '0' && *e <= '3' && !e[1] ? *e - '0' : 0;
    if (const char* e = getenv("PAD_MENU_HAPTICS")) s.menu_haptics = *e >= '0' && *e <= '3' && !e[1] ? *e - '0' : 1;
    if (const char* e = getenv("PAD_DS_LIGHTS")) s.dualsense_lights = !strcmp(e, "1");
    if (const char* e = getenv("PAD_TRIGGER_RUMBLE")) {
        char* end; long n = strtol(e, &end, 10);
        s.trigger_rumble = *e && !*end && n >= 0 && n <= 1 ? (int)n : 0;
    }
    if (const char* e = getenv("PAD_SDL_RUMBLE")) {
        char* end; long n = strtol(e, &end, 10);
        s.sdl_rumble = *e && !*end && n >= 0 && n <= 2 ? (int)n : 0;
    }
    if (const char* e = getenv("GT5P_FREE_LOOK")) { const int n = atoi(e); s.free_look = n < 0 ? 0 : n > 2 ? 2 : n; }
    if (const char* e = getenv("PAD_RS_DPAD")) { int c = rs_dpad_code(e); if (c >= 0) s.right_stick_dpad = c; }
    hotkeys_env(s);
    if (const char* e = getenv("PAD_KEYMAP")) gt5p_keymap_parse(e, s.keys);
    if (const char* e = getenv("PS3_WHEEL"))
        s.wheel = !(!strcmp(e, "off") || !strcmp(e, "0") || !strcmp(e, "no") || !strcmp(e, "OFF"));
    {   /* the runtime clamps these the same way */
        auto num = [](const char* name, int lo, int hi, int& out) {
            if (const char* e = getenv(name)) {
                char* end; const long n = strtol(e, &end, 10);
                if (*e && !*end) out = n < lo ? lo : n > hi ? hi : (int)n;
            }
        };
        num("PS3_WHEEL_RANGE", 90, 3600, s.wheel_range);
        num("PS3_WHEEL_FFB", 0, 100, s.ffb_strength);
        num("PS3_WHEEL_FFB_SPRING", 0, 200, s.ffb_springs);
        num("PS3_WHEEL_FFB_MIN", 0, 50, s.ffb_min_force);
    }
    if (const char* e = getenv("PS3_WHEEL_FFB_INVERT")) s.ffb_invert = e[0] == '1';
    if (const char* e = getenv("PS3_WHEEL_FFB_MUTE")) s.ffb_pause = e[0] != '0';
    if (const char* e = getenv("PS3_WHEEL_STEER")) s.wheel_steer = e;
    if (const char* e = getenv("PS3_WHEEL_PEDALS")) s.wheel_pedals = e;
    if (const char* e = getenv("PS3_WHEEL_BUTTONS")) s.wheel_buttons = e;
    if (const char* e = getenv("PS3_WHEEL_AUX")) s.wheel_aux = e;
    { const char* e = getenv("PAD_SKIP_MOVIE"); s.skip_movie = e && *e && strcmp(e, "0") != 0; }
    { const char* e = getenv("RSX_HIGH_PRECISION"); s.smooth_colour = !(e && e[0] == '0'); }
    if (const char* e = getenv("PS3_USER_NAME"); e && gt5p_player_name_ok(e)) s.player_name = e;
    if (const char* e = getenv("PS3_SYSTEM_LANG"); e && *e) {
        char* end; const long n = strtol(e, &end, 10);
        if (end != e && !*end && n >= 0 && n <= 19) s.language = (int)n;
        else if (!strcmp(e, "ja") || !strcmp(e, "jp") || !strcmp(e, "japanese")) s.language = 0;
        else if (!strcmp(e, "en") || !strcmp(e, "english")) s.language = 1;
        else if (!strcmp(e, "fr") || !strcmp(e, "french")) s.language = 2;
        else if (!strcmp(e, "es") || !strcmp(e, "spanish")) s.language = 3;
        else if (!strcmp(e, "pt") || !strcmp(e, "portuguese")) s.language = 7;
        else if (!strcmp(e, "pt-br") || !strcmp(e, "pt_br") || !strcmp(e, "br") || !strcmp(e, "portuguese_br")) s.language = 17;
    }
    if (const char* e = getenv("GT5P_MOTION_BLUR")) s.motion_blur = e[0] != '0';
    if (const char* e = getenv("GT5P_DEPTH_OF_FIELD")) s.depth_of_field = e[0] != '0';
    if (const char* e = getenv("RSX_ANISO")) { const int a = atoi(e); s.anisotropy = a >= 16 ? 16 : a >= 8 ? 8 : a >= 4 ? 4 : 1; }
    { const char* e = getenv("GT5_PATCH_LOOSER_CHASE_CAMERA"); s.looser_chase_camera = e && e[0] && e[0] != '0'; }
    if (const char* e = getenv("GT5_CHASE_CAM_DAMPER")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.chase_cam_damper = n < 0 ? 0 : n > 300 ? 300 : (int)n;
    }
    if (const char* e = getenv("GT5_CHASE_CAM_MAX_ANGLE")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.chase_cam_max_angle = n < 0 ? 0 : n > 100 ? 100 : (int)n;
    }
    if (const char* e = getenv("GT5P_COCKPIT_FOV_DEG")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.cockpit_fov_deg = n <= 0 ? 0 : n < 30 ? 30 : n > 100 ? 100 : (int)n;
    }
    if (const char* e = getenv("GT5P_COCKPIT_FOV_ADD")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.cockpit_fov_add = n < -30 ? -30 : n > 60 ? 60 : (int)n;
    }
    if (const char* e = getenv("GT5P_COCKPIT_FOV_MODE")) s.cockpit_fov_relative = e[0] == 'r' || e[0] == 'R';
    if (const char* e = getenv("GT5P_SEAT_HEIGHT")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.seat_height = n < -15 ? -15 : n > 25 ? 25 : (int)n;
    }
    if (const char* e = getenv("GT5P_SEAT_FORWARD")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.seat_forward = n < -25 ? -25 : n > 25 ? 25 : (int)n;
    }
    if (const char* e = getenv("GT5P_SEAT_SIDE")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.seat_side = n < -20 ? -20 : n > 20 ? 20 : (int)n;
    }
    if (const char* e = getenv("GT5P_SEAT_TILT")) {
        char* end; const long n = strtol(e, &end, 10);
        if (*e && !*end) s.seat_tilt = n < -15 ? -15 : n > 15 ? 15 : (int)n;
    }
    for (int rear = 0; rear < 2; rear++)
        if (const char* e = getenv(rear ? "GT5P_WHEEL_REAR" : "GT5P_WHEEL_FRONT")) {
            char* end; const long n = strtol(e, &end, 10);
            if (*e && !*end) (rear ? s.wheel_rear : s.wheel_front) = n < -60 ? -60 : n > 120 ? 120 : (int)n;
        }
    if (const char* e = getenv("GT5P_WHEEL_CARS")) s.wheel_every_car = e[0] && e[0] != '0';
    { const char* e = getenv("GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS"); s.bloom_all_views = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS"); s.analogue_dials = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_DIGITAL_DIALS_IN_ALL_CAMERAS"); s.digital_dials = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH"); s.chase_cam_car5 = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_UNLOCK_FPS"); s.unlock_fps = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_ACCURATE_THROTTLE_LINEARITY"); s.throttle_linearity = e && e[0] && e[0] != '0'; }
    { const char* e = getenv("GT5_PATCH_UNLOCK_EVENT_RULES"); const int n = e ? atoi(e) : 0; s.unlock_event_rules = n < 0 ? 0 : n > 2 ? 2 : n; }
    if (const char* e = getenv("PS3_VERBOSE")) s.verbose_log = (e[0] && e[0] != '0') ? 1 : 0;
    if (const char* e = getenv("AUDIO_OUTPUT_CHANNELS"))
        s.audio_channels = (e[0] == 'a' || e[0] == 'A') ? 0 : atoi(e) == 6 ? 6 : atoi(e) == 8 ? 8 : 2;
    if (const char* e = getenv("GT5P_VBLANK_HZ")) s.vblank_hz100 = atof(e) > 62.0 ? 6250 : 5994;
    if (const char* e = getenv("SPURS_LANE_PIN")) s.lane_cores = atoi(e) >= 2 ? 2 : atoi(e) == 1 ? 1 : 0;
    s.fifth_spu_lane = getenv("SPURS_JL_SPU3") != nullptr;
    if (const char* e = getenv("GT5P_FLIP_INTERVAL")) s.frame_cap = atoi(e) >= 2 ? 30 : 60;
    if (const char* e = getenv("GT5P_LOW_END")) s.low_end = e[0] == '1';
    if (const char* e = getenv("GT5P_CAR_DETAIL")) { int v = atoi(e); s.car_detail = v < 10 ? 10 : v > 400 ? 400 : v; }
    if (const char* e = getenv("GT5P_TRACK_DETAIL")) { int v = atoi(e); s.track_detail = v < 10 ? 10 : v > 400 ? 400 : v; }
    if (const char* e = getenv("GT5P_SIMPLEST_MODELS")) s.simplest_models = e[0] == '1';
    if (const char* e = getenv("GT5P_CAR_SHADOWS")) s.car_shadows = e[0] != '0';
    if (const char* e = getenv("GT5P_CAR_REFLECTIONS")) s.car_reflections = e[0] != '0';
    if (const char* e = getenv("GT5P_SHADOW_DIST")) { int v = atoi(e); s.shadow_dist = v < 10 ? 10 : v > 100 ? 100 : v; }
    if (const char* e = getenv("GT5P_SHADOW_CASCADES")) { int v = atoi(e); s.shadow_cascades = (v >= 0 && v <= 4) ? v : -1; }
    if (const char* e = getenv("GT5P_CAR_SHADOW_SIMPLE")) s.car_shadow_simple = e[0] == '1';
    if (const char* e = getenv("GT5P_LIGHT_SHADOWS")) { int v = atoi(e); s.light_shadows = (v >= 0 && v <= 8) ? v : -1; }
    if (const char* e = getenv("GT5P_REFLECT_FACES")) { int v = atoi(e); s.reflect_faces = v < 1 ? 1 : v > 6 ? 6 : v; }
    if (const char* e = getenv("RSX_REFLECTION_SCALE")) { int v = atoi(e); s.reflection_scale = v == 1 || v == 2 || v == 4 ? v : 0; }
    if (const char* e = getenv("RSX_SHADOW_SCALE")) { int v = atoi(e); s.shadow_scale = v == 1 || v == 2 || v == 4 ? v : 0; }
    if (const char* e = getenv("RSX_SMOKE_SCALE")) { int v = atoi(e); s.smoke_scale = v < 0 || v > 4 ? 0 : v; }
    if (const char* e = getenv("GT5P_SPRAY_DISTANCE")) { int v = atoi(e); s.spray_distance = v < 100 ? 100 : v > 400 ? 400 : v; }
    if (const char* e = getenv("GT5P_CROWD")) s.crowd = e[0] != '0';
    if (const char* e = getenv("GT5P_WINDOW_FX")) s.window_fx = e[0] != '0';
    if (const char* e = getenv("GT5P_MIRROR")) s.mirror = e[0] != '0';
    if (const char* e = getenv("GT5P_AUTO_DETAIL")) s.auto_detail = e[0] == '1';
}

}  // namespace

const Gt5pSettings& gt5p_settings() { return g_settings; }
const std::string& gt5p_settings_path() { return g_path; }
const Gt5pSettings& gt5p_settings_file() { return g_file; }
bool gt5p_settings_enabled() { return g_enabled; }

bool gt5p_settings_overridden(const char* env_name)
{
    if (!env_name || !*env_name) return false;
    static int complete = -1;
    if (complete < 0) {
        const char* e = getenv("GT5P_SETTINGS_ENV_COMPLETE");
        complete = !(e && e[0] == '0');
    }
    const size_t n = complete ? (sizeof kEnvNames / sizeof kEnvNames[0]) : kLegacyEnvNameCount;
    for (size_t i = 0; i < n; i++)
        if (!strcmp(kEnvNames[i], env_name)) return g_env_set[i];
    return false;
}

bool gt5p_settings_store(const Gt5pSettings& s)
{
    if (!g_enabled || g_path.empty()) return false;
    if (!gt5p_settings_save(s, g_path)) return false;
    g_file = s;
    return true;
}

/* The [keyboard] section's key = "name" lines. */
static std::string keyboard_lines(const Gt5pSettings& s)
{
    std::string out;
    for (int i = 0; i < GT5P_KEY_BUTTONS; i++) {
        const char* n = gt5p_key_name(s.keys[i]);
        out += std::string(gt5p_key_button(i).key) + " = \"" + (n ? n : "None") + "\"\n";
    }
    return out;
}

bool gt5p_settings_save(const Gt5pSettings& s, const std::string& path)
{
    std::ofstream f(from_utf8(path), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const char* verbose = s.verbose_log < 0 ? "\"auto\"" : s.verbose_log ? "true" : "false";
    f << "# Gran Turismo 5 Prologue (ps3recomp) settings.\n"
         "# Read when the game starts. Press F1 in the game (or the PS button on a\n"
         "# controller) to change them there; some take effect only after a restart.\n"
         "# A setting also given as an environment variable (shown in brackets)\n"
         "# takes the variable's value instead. Delete this file to get the defaults back.\n"
         "\n"
         "[video]\n"
         "# Display mode the game is told it has, and the window size:\n"
         "# \"720p\" (1280x720), \"1080p\" (1920x1080), \"1440p\" (2560x1440, 3440x1440\n"
         "# at 21:9) or \"2160p\" (4K: 3840x2160, 5120x2160 at 21:9). Rendered natively\n"
         "# at it; the view is the same, only sharper.\n"
         "resolution = \"" << s.resolution << "p\"\n"
         "# Aspect ratio: \"16:9\", or \"21:9\" for an ultrawide window (2560x1080 at\n"
         "# 1080p): a wider view in races and the dealer, menus centred. [GT5P_ULTRAWIDE]\n"
         "aspect = \"" << (s.ultrawide ? "21:9" : "16:9") << "\"\n"
         "# Window: \"windowed\", or \"borderless\" for a borderless window over the\n"
         "# whole monitor (the picture scaled to fit, black bars if its shape differs).\n"
         "# [RSX_WINDOW_MODE]\n"
         "window = \"" << (s.borderless ? "borderless" : "windowed") << "\"\n"
         "# Antialiasing samples for what the game antialiases: 1 (off), 2, 4 or 8.\n"
         "# The console used 2. [RSX_MSAA]\n"
         "msaa = " << s.msaa << "\n"
         "# Native AA (DLAA) or upscaling with the upscaler below (Native AA with FSR):\n"
         "# \"off\", \"dlaa\", \"quality\", \"balanced\", \"performance\" or \"ultra\";\n"
         "# \"smaa\": SMAA 1x on the scene instead of MSAA, no upscaler needed. [RSX_AA]\n"
         "dlss = \"" << kDlssNames[s.dlss_mode >= 0 && s.dlss_mode < 7 ? s.dlss_mode : 0] << "\"\n"
         "# Upscaler: \"auto\" (DLSS on an NVIDIA RTX GPU, XeSS on an Intel Arc card, otherwise FSR),\n"
         "# \"dlss\" (NVIDIA RTX, pt5_upscale_dlss.dll), \"fsr\" (AMD FSR 3.1, any DirectX 12 GPU,\n"
         "# pt5_upscale_fsr.dll) or \"xess\" (Intel XeSS, SM 6.4 / Arc XMX, pt5_upscale_xess.dll).\n"
         "# All three share the same shaders and apply live. [RSX_UPSCALER]\n"
         "upscaler = \"" << (s.upscaler == 3 ? "xess" : s.upscaler == 2 ? "fsr" : s.upscaler == 1 ? "dlss" : "auto") << "\"\n"
         "# Frame Generation: shows made-up frames between the game's own.\n"
         "# 2x fits a display of about 120 Hz at 60 FPS (3x 175, 4x 240); on a slower one it\n"
         "# comes on by itself while the game is too slow to fill it.\n"
         "# \"off\", \"2x\", \"3x\" or \"4x\". [RSX_FG]\n"
         "frame_gen = \"" << kFgNames[s.frame_gen >= 0 && s.frame_gen < 4 ? s.frame_gen : 0] << "\"\n"
         "# Who makes them: \"auto\" (as the upscaler; AMD where NVIDIA's cannot run), \"dlss\" (RTX 40/50,\n"
         "# up to 4x, needs hardware-accelerated GPU scheduling) or \"fsr\" (any DirectX 12 GPU, 2x). [RSX_FG_BACKEND]\n"
         "frame_gen_type = \"" << (s.frame_gen_maker == 2 ? "fsr" : s.frame_gen_maker == 1 ? "dlss" : "auto") << "\"\n"
         "# true: always make them, also when that is more than the monitor can show. The game is\n"
         "# not held back by Vsync then. [RSX_FG_OVER]\n"
         "frame_gen_over = " << (s.frame_gen_over ? "true" : "false") << "\n"
         "# Experimental ray tracing on the 3D scene before the HUD:\n"
         "# \"off\" (default), \"ao\" (screen-space contact AO), \"full\" (screen-space AO + reflections),\n"
         "# \"rt_shadows\" (hardware sun shadows + AO), \"rt_standard\" (+ car reflections)\n"
         "# or \"rt_full\" (+ bounce light, night lights and light beams). [RSX_RT]\n"
         "ray_tracing = \"" << (s.ray_tracing >= 5 ? "rt_full" : s.ray_tracing == 4 ? "rt_standard" : s.ray_tracing == 3 ? "rt_shadows" : s.ray_tracing == 2 ? "full" : s.ray_tracing == 1 ? "ao" : "off") << "\"\n"
         "# Ray tracing trace resolution: \"performance\" (0.5x, default), \"balanced\" (0.75x)\n"
         "# or \"ultra\" (1.0x native). RSX_RT_SCALE overrides if set. [RSX_RT_QUALITY]\n"
         "rt_quality = \"" << (s.rt_quality >= 2 ? "ultra" : s.rt_quality == 1 ? "balanced" : "performance") << "\"\n"
         "# On the track with hardware ray tracing: \"game\" (default) keeps the shade GT5 has painted on the track\n"
         "# and the cars, \"traced\" leaves it out: all shadows and the light of the sky come from the rays. [RSX_RT_OWN_LIGHT]\n"
         "rt_light = \"" << (s.rt_light ? "traced" : "game") << "\"\n"
         "# Synchronize presentation with the monitor's refresh. false requests\n"
         "# unsynchronized presentation; other frame limits still apply. [RSX_PRESENT_SYNC]\n"
         "vsync = " << (s.vsync ? "true" : "false") << "\n"
         "# Let a variable refresh monitor (G-SYNC Compatible, FreeSync) show each frame\n"
         "# when it is ready. Needs that monitor and its driver setting; without one it\n"
         "# can tear. While active it replaces Vsync; generated frames use Vsync. Does not\n"
         "# change the game's speed setting. Restart to apply. [RSX_VRR]\n"
         "vrr = " << (s.vrr ? "true" : "false") << "\n"
         "# HDR output (HDR10): highlights such as the sun, lamps and reflections on paint\n"
         "# are brighter than white. Needs an HDR monitor with HDR on in Windows' display\n"
         "# settings; without one the picture stays as it is. Restart to apply. [RSX_HDR]\n"
         "hdr = " << (s.hdr ? "true" : "false") << "\n"
         "# HDR: brightness of the game's white (menus, HUD, white walls) in nits, 80 to\n"
         "# 500. Applies live from F1 > HDR. [RSX_HDR_PAPER_WHITE]\n"
         "hdr_paper_white = " << s.hdr_paper_white << "\n"
         "# HDR: brightness of the brightest highlights in nits, 250 to 10000. 0 uses what\n"
         "# the monitor tells Windows. Applies live from F1 > HDR. [RSX_HDR_PEAK]\n"
         "hdr_peak = " << s.hdr_peak << "\n"
         "# Keep video memory under the budget Windows gives the game: when it is nearly\n"
         "# full, textures unused for a while are released early. For 8 GB cards that\n"
         "# hitch when memory pages to system RAM. Restart to apply. [RSX_VRAM_BUDGET]\n"
         "vram_budget = " << (s.vram_budget ? "true" : "false") << "\n"
         "# Keep compiled shaders in the shadercache folder so they aren't rebuilt\n"
         "# every run (the first visit to a screen can stutter while they are).\n"
         "# [RSX_SHADER_CACHE, \"0\" = off]\n"
         "# Guest shaders: dxc (SM 6.0) or fxc (SM 5.0). Restart required.\n"
         "shader_compiler = \"" << (s.shader_dxc ? "dxc" : "fxc") << "\"\n"
         "shader_cache = " << (s.shader_cache ? "true" : "false") << "\n"
         "# Show \"Compiling shaders\" over the game while a draw is waiting on a\n"
         "# shader or pipeline. [GT5P_SHADER_INDICATOR]\n"
         "shader_indicator = " << (s.shader_indicator ? "true" : "false") << "\n"
         "# Show a smaller, quieter \"Loading shaders\" over the game while background\n"
         "# preload work (shader_warmup, race_preload) runs. Off by default.\n"
         "# [GT5P_PRELOAD_INDICATOR]\n"
         "preload_indicator = " << (s.preload_indicator ? "true" : "false") << "\n"
         "# GT5-styled FPS & telemetry indicator in the top-left corner:\n"
         "# \"off\", \"fps\" (FPS only), or \"full\" (FPS, frame time, Frame Gen FPS,\n"
         "# and CPU usage in cores and %). Applies live. [GT5P_FPS_INDICATOR]\n"
         "fps_indicator = \"" << kFpsIndNames[s.fps_indicator >= 0 && s.fps_indicator < 3 ? s.fps_indicator : 0] << "\"\n"
         "# Compile shaders the game has not shown before on background threads, all\n"
         "# at once, instead of stopping the picture to build them one by one. A new\n"
         "# screen appears at once and its last details a moment later. Needs the\n"
         "# shader cache. [RSX_SHADER_ASYNC]\n"
         "shader_precompile = " << (s.shader_precompile ? "true" : "false") << "\n"
         "# Prepare learned menu, then race pipelines in the background while the game\n"
         "# starts (on by default). New tracks/cars/effects may still compile later;\n"
         "# the first run learns records. Needs shader cache. [RSX_SHADER_WARMUP]\n"
         "shader_warmup = " << (s.shader_warmup ? "true" : "false") << "\n"
         "# With shader_warmup on: prepare the learned sets before the game starts,\n"
         "# on every CPU core but one, with a \"Preparing shaders\" progress badge,\n"
         "# instead of in the background. Startup waits; races and menus then have\n"
         "# everything learned ready. Off by default. [RSX_SHADER_WARMUP_STARTUP]\n"
         "shader_warmup_before_start = " << (s.shader_warmup_startup ? "true" : "false") << "\n"
         "# Build the shaders of every car and track on your GT5 disc before the game\n"
         "# starts, so first visits do not stutter: \"when_needed\" (default: the first\n"
         "# start of a new version, renderer setup or graphics driver; an unfinished\n"
         "# pass continues), \"next_start\" (once more, then back to when_needed) or\n"
         "# \"off\". Takes several minutes; Enter on the page stops it. [GT5P_DISC_SHADERS]\n"
         "disc_shaders = \"" << kDiscNames[s.disc_shaders >= 0 && s.disc_shaders < 3 ? s.disc_shaders : 1] << "\"\n"
         "# Build unexpected driver pipelines in the background. [RSX_PSO_ASYNC]\n"
         "pipeline_async = " << (s.pipeline_async ? "true" : "false") << "\n"
         "# Prepare learned race pipelines during loading; needs background pipelines\n"
         "# and shader cache. First visits still learn new states. [RSX_RACE_PREWARM]\n"
         "race_preload = " << (s.race_preload ? "true" : "false") << "\n"
         "# While a shader compiles, draw with a general interpreter shader instead of\n"
         "# leaving the draw out or stopping the picture: fewer missing details and\n"
         "# hitches on first visits, at some GPU cost meanwhile. [RSX_SHADER_INTERP]\n"
         "shader_interp = " << (s.shader_interp ? "true" : "false") << "\n"
         "\n"
         "[input]\n"
         "# PlayStation, Switch and other controllers through SDL2.dll beside the exe.\n"
         "# Xbox controllers work either way. [PAD_NO_SDL]\n"
         "sdl_controllers = " << (s.sdl_controllers ? "true" : "false") << "\n"
         "# Keyboard as controller 1 when none is connected. [PAD_NO_KEYBOARD]\n"
         "keyboard = " << (s.keyboard ? "true" : "false") << "\n"
         "# The mouse moves the menus' arrow; left click selects, right click goes\n"
         "# back. A controller or keyboard button hands the arrow back. [GT5P_MOUSE_POINTER]\n"
         "mouse_pointer = " << (s.mouse_pointer ? "true" : "false") << "\n"
         "# Button prompts: \"auto\" follows the controller in use (Xbox, Switch or\n"
         "# keyboard art; a PlayStation pad keeps the game's own), or one of\n"
         "# \"playstation\", \"xbox\", \"nintendo\", \"keyboard\". [GT5P_GLYPHS]\n"
         "button_prompts = \"" << kPromptNames[s.button_prompts >= 0 && s.button_prompts < 5 ? s.button_prompts : 0] << "\"\n"
         "\n"
         "# Last F1 choice only; never overrides your game save at boot.\n"
         "modern_controls = " << (s.modern_controls ? "true" : "false") << "\n"
         "# Modern controls applies live through native assignments; use the game Save.\n"
         "# 0..20 percent; rescale remaining travel. [PAD_TRIGGER_DEADZONE] Restart to apply.\n"
         "trigger_deadzone = " << s.trigger_deadzone << "\n"
         "# 0 linear, 1 gentle, 2 quick. [PAD_TRIGGER_CURVE] Restart to apply.\n"
         "trigger_curve = " << s.trigger_curve << "\n"
         "# DualSense false (off), true (fixed) or \"responsive\" (race pedals). [PAD_ADAPTIVE_TRIGGERS=0/1/2]\n"
         "adaptive_triggers = " << (s.adaptive_triggers == 2 ? "\"responsive\"" : s.adaptive_triggers ? "true" : "false") << "\n"
         "# DualSense trigger strength: \"low\", \"medium\" or \"strong\" (default). [PAD_ADAPTIVE_STRENGTH=1/2/3]\n"
         "adaptive_trigger_strength = \"" << (s.adaptive_trigger_strength <= 1 ? "low" : s.adaptive_trigger_strength == 2 ? "medium" : "strong") << "\"\n"
         "# DualSense haptics made from the car: \"off\", \"light\", \"medium\" or \"strong\". [PAD_DS_HAPTICS=0/1/2/3]\n"
         "dualsense_haptics = \"" << (s.dualsense_haptics <= 0 ? "off" : s.dualsense_haptics == 1 ? "light" : s.dualsense_haptics == 2 ? "medium" : "strong") << "\"\n"
         "# A short pulse in the controller at each step in the F1 page: \"off\", \"light\", \"medium\" or \"strong\". [PAD_MENU_HAPTICS=0/1/2/3]\n"
         "menu_haptics = \"" << (s.menu_haptics <= 0 ? "off" : s.menu_haptics == 1 ? "light" : s.menu_haptics == 2 ? "medium" : "strong") << "\"\n"
         "# DualSense light bar and player lights as a rev counter in races. [PAD_DS_LIGHTS]\n"
         "dualsense_lights = " << (s.dualsense_lights ? "true" : "false") << "\n"
         "# Opt-in feedback; unsupported controllers ignore it. [PAD_TRIGGER_RUMBLE] Restart to apply.\n"
         "trigger_rumble = " << (s.trigger_rumble ? "true" : "false") << "\n"
         "# Body vibration: false (off), true (the game's) or \"car\" (tyres, kerbs, gears and hits). [PAD_SDL_RUMBLE=0/1/2]\n"
         "sdl_rumble = " << (s.sdl_rumble == 2 ? "\"car\"" : s.sdl_rumble ? "true" : "false") << "\n"
         "# Look around with the right stick while driving: 0 off, 1 all around (the game no\n"
         "# longer gets the stick in a race), 2 left and right only. Applies live. [GT5P_FREE_LOOK]\n"
         "free_look = " << s.free_look << "\n"
         "# The right stick works the game's RA menu in races: up and down choose, left and right change. While the\n"
         "# menu is closed it looks around (free_look) or is the D-Pad. \"off\", \"in_race\" or \"always\" (the D-Pad in menus too). [PAD_RS_DPAD]\n"
         "right_stick_dpad = \"" << kRsDpadNames[s.right_stick_dpad >= 0 && s.right_stick_dpad < 3 ? s.right_stick_dpad : 0] << "\"\n"
         "# Controller button that cycles game speed 1x/2x/3x (\"off\", \"l3\", \"select\", ... or two together: \"l3+r3\"). [GT5P_SPEED_PAD]\n"
         "speed_hotkey_pad = \"" << pad_btn_name(s.speed_hotkey_pad) << "\"\n"
         "# Keyboard key that cycles game speed 1x/2x/3x (default \"F2\", or \"Off\"). [GT5P_SPEED_KEY]\n"
         "speed_hotkey_key = \"" << speed_key_name(s.speed_hotkey_key) << "\"\n"
         "# Keyboard key that lets the game's own AI drive your car in a race, and takes it back (default \"F7\", or \"Off\"). [GT5P_AI_DRIVER_KEY]\n"
         "ai_driver_key = \"" << speed_key_name(s.ai_driver_key) << "\"\n"
         "# The same on the controller: a button or two together, as above. [GT5P_AI_DRIVER_PAD]\n"
         "ai_driver_pad = \"" << pad_btn_name(s.ai_driver_pad) << "\"\n"
         "# Controller buttons that end the refuelling in a pit stop, so the car leaves at once (default \"triangle\", or \"off\"). [GT5P_PIT_GO_PAD]\n"
         "pit_go_pad = \"" << pad_btn_name(s.pit_go_pad) << "\"\n"
         "# Key and buttons that open and close the game's RA menu (TCS, torque split, brake balance) in a race. [GT5P_RA_KEY, GT5P_RA_PAD]\n"
         "ra_menu_key = \"" << speed_key_name(s.ra_menu_key) << "\"\n"
         "ra_menu_pad = \"" << pad_btn_name(s.ra_menu_pad) << "\"\n"
         "# Keyboard key and controller buttons that turn ray tracing off and on again. [GT5P_RT_KEY, GT5P_RT_PAD]\n"
         "ray_tracing_key = \"" << speed_key_name(s.ray_tracing_key) << "\"\n"
         "ray_tracing_pad = \"" << pad_btn_name(s.ray_tracing_pad) << "\"\n"
         "# Key and buttons that save the game's picture as a PNG in Pictures\\Tourline 5. [GT5P_PICTURE_KEY, GT5P_PICTURE_PAD]\n"
         "picture_key = \"" << speed_key_name(s.picture_key) << "\"\n"
         "picture_pad = \"" << pad_btn_name(s.picture_pad) << "\"\n"
         "# Key and buttons that recenter the seated VR view. [GT5P_VR_RECENTER_KEY, GT5P_VR_RECENTER_PAD]\n"
         "vr_recenter_key = \"" << speed_key_name(s.vr_recenter_key) << "\"\n"
         "vr_recenter_pad = \"" << pad_btn_name(s.vr_recenter_pad) << "\"\n"
         "\n"
         "[keyboard]\n"
         "# The key for each button when playing with the keyboard (also the F1 page's\n"
         "# Keyboard tab). Letters, digits, Up Down Left Right, Enter, Tab, Space,\n"
         "# Backspace, Shift, Ctrl, Alt, Insert, Delete, Home, End, PageUp, PageDown,\n"
         "# Apostrophe, Comma, Period, Minus, Equals, Semicolon, Slash, Backquote,\n"
         "# LeftBracket, Backslash, RightBracket, or None. [PAD_KEYMAP]\n"
         << keyboard_lines(s) <<
         "\n"
         "[wheel]\n"
         "# A steering wheel (Logitech, Thrustmaster, Fanatec, ...) is shown to the game\n"
         "# as a Logitech G27, with force feedback through DirectInput. Plug it in before\n"
         "# starting. false: don't look for one. Restart to apply. [PS3_WHEEL]\n"
         "enabled = " << (s.wheel ? "true" : "false") << "\n"
         "# Degrees your wheel turns lock to lock, as set in its own software (G HUB:\n"
         "# 900). The game asks for its own rotation per car. Restart to apply. [PS3_WHEEL_RANGE]\n"
         "rotation = " << s.wheel_range << "\n"
         "# Force feedback strength, 0 (off) to 100 percent. Applies live. [PS3_WHEEL_FFB]\n"
         "ffb_strength = " << s.ffb_strength << "\n"
         "# true if the wheel pulls away from the centre instead of towards it. [PS3_WHEEL_FFB_INVERT]\n"
         "ffb_invert = " << (s.ffb_invert ? "true" : "false") << "\n"
         "# The game's centring spring, damping and friction, 0 to 200 percent. [PS3_WHEEL_FFB_SPRING]\n"
         "ffb_springs = " << s.ffb_springs << "\n"
         "# Lift small steering forces to at least this percent, 0 to 50: gear and belt\n"
         "# wheels (G29, G920, T300) hide weak forces in their own friction. [PS3_WHEEL_FFB_MIN]\n"
         "ffb_min_force = " << s.ffb_min_force << "\n"
         "# Stop all forces while F1 is open or the game window is in the background.\n"
         "# Restart to apply. [PS3_WHEEL_FFB_MUTE]\n"
         "ffb_pause = " << (s.ffb_pause ? "true" : "false") << "\n"
         "# Axis and button preset: \"auto\" (detect by model), \"g29\", \"g920\", \"g27\",\n"
         "# \"thrustmaster\", or \"custom\". Set from F1 > WHEEL or F1 > WHEEL MAP.\n"
         "preset = \"" << s.wheel_preset << "\"\n"
         "# Custom steering axis (empty = auto/X; or X, Y, Z, RX, RY, RZ, S0, S1). [PS3_WHEEL_STEER]\n"
         "steer = \"" << s.wheel_steer << "\"\n"
         "# Custom pedal axes (empty = auto; e.g. \"throttle=Y,brake=RZ,clutch=Z\"). [PS3_WHEEL_PEDALS]\n"
         "pedals = \"" << s.wheel_pedals << "\"\n"
         "# Custom wheel buttons (empty = auto; e.g. \"cross=1,circle=3,start=10\"). [PS3_WHEEL_BUTTONS]\n"
         "buttons = \"" << s.wheel_buttons << "\"\n"
         "# Extra button devices by name, e.g. a USB shifter adapter that Windows lists as a\n"
         "# gamepad (\"shifter;adapter\"; empty = only wheels, shifters and button boxes). [PS3_WHEEL_AUX]\n"
         "aux_devices = \"" << s.wheel_aux << "\"\n"
         "\n"
         "[game]\n"
         "# Skip the opening movie (it plays only when the TV content is installed):\n"
         "# Cross is pressed for you once it starts. [PAD_SKIP_MOVIE]\n"
         "skip_movie = " << (s.skip_movie ? "true" : "false") << "\n"
         "# Smooth colour: render at 16 bits per channel and drop the game's dither\n"
         "# noise, so dark areas are clean without banding. [RSX_HIGH_PRECISION]\n"
         "smooth_colour = " << (s.smooth_colour ? "true" : "false") << "\n"
         "# Texture filtering: 1 (trilinear, the game's own), or 4, 8 or 16 for\n"
         "# anisotropic: surfaces at a slant stay sharp into the distance. [RSX_ANISO]\n"
         "anisotropy = " << s.anisotropy << "\n"
         "# Looser chase camera (RPCS3 patch): lets the chase camera sway freely with\n"
         "# steering and drift instead of locking rigidly behind the car. Applies live.\n"
         "# [GT5_PATCH_LOOSER_CHASE_CAMERA]\n"
         "looser_chase_camera = " << (s.looser_chase_camera ? "true" : "false") << "\n"
         "# Looser chase camera spring damper, 0 to 300 (lower = looser, 90 default,\n"
         "# 300 vanilla). Applies live. [GT5_CHASE_CAM_DAMPER]\n"
         "chase_cam_damper = " << s.chase_cam_damper << "\n"
         "# Looser chase camera max rotation angle, 0 to 100 (35 default, 30 vanilla).\n"
         "# Applies live. [GT5_CHASE_CAM_MAX_ANGLE]\n"
         "chase_cam_max_angle = " << s.chase_cam_max_angle << "\n"
         "# Cockpit view field of view (from gt5-recomp; only the cockpit view changes,\n"
         "# applies live). Mode \"absolute\" uses cockpit_fov_deg, \"relative\" uses\n"
         "# cockpit_fov_add. [GT5P_COCKPIT_FOV_MODE]\n"
         "cockpit_fov_mode = \"" << (s.cockpit_fov_relative ? "relative" : "absolute") << "\"\n"
         "# Absolute: vertical degrees (top to bottom), 30 to 100, the same for every\n"
         "# car; 60 vertical is about 91 horizontal at 16:9. 0 is the game's own.\n"
         "# [GT5P_COCKPIT_FOV_DEG]\n"
         "cockpit_fov_deg = " << s.cockpit_fov_deg << "\n"
         "# Relative: degrees added to the game's own, -30 to 60 (negative = narrower),\n"
         "# keeping the game's differences between cars. 0 is the game's own.\n"
         "# [GT5P_COCKPIT_FOV_ADD]\n"
         "cockpit_fov_add = " << s.cockpit_fov_add << "\n"
         "# The race display: false is the game's, true your own. part:x,y,size,show with ; between\n"
         "# the parts: pixels of a 1920x1080 picture away from the usual place, percent, and 0 to\n"
         "# leave the part out. Parts: map map2 (the whole track) dials tires fuel gforce position lap time totals drivers\n"
         "# names. Applies live. [GT5P_HUD]\n"
         "race_display_own = " << (s.race_display_own ? "true" : "false") << "\n"
         "race_display = \"" << s.race_display << "\"\n"
         "# Driver's seat in the cockpit view, for every car: centimetres up (-15 to 25),\n"
         "# toward the windscreen (-25 to 25) and to the right (-20 to 20), and degrees the\n"
         "# view looks up (-15 to 15). 0 is the game's own. Applies live. [GT5P_SEAT_HEIGHT,\n"
         "# GT5P_SEAT_FORWARD, GT5P_SEAT_SIDE, GT5P_SEAT_TILT]\n"
         "seat_height = " << s.seat_height << "\n"
         "seat_forward = " << s.seat_forward << "\n"
         "seat_side = " << s.seat_side << "\n"
         "seat_tilt = " << s.seat_tilt << "\n"
         "# Wheel offset: millimetres the wheels stand further out (negative: in), -60 to 120, 0 is\n"
         "# the game's own. For looks only. Your car, or every car. Applies live. [GT5P_WHEEL_FRONT,\n"
         "# GT5P_WHEEL_REAR, GT5P_WHEEL_CARS]\n"
         "wheel_front = " << s.wheel_front << "\n"
         "wheel_rear = " << s.wheel_rear << "\n"
         "wheel_every_car = " << (s.wheel_every_car ? "true" : "false") << "\n"
         "# Bloom and lens flares in every view (RPCS3 patch). Applies live.\n"
         "# [GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS]\n"
         "bloom_all_views = " << (s.bloom_all_views ? "true" : "false") << "\n"
         "# Analogue dials in every view (RPCS3 patch). Applies live.\n"
         "# [GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS]\n"
         "analogue_dials = " << (s.analogue_dials ? "true" : "false") << "\n"
         "# Digital dials in every view; wins over analogue_dials. Applies live.\n"
         "# [GT5_PATCH_DIGITAL_DIALS_IN_ALL_CAMERAS]\n"
         "digital_dials = " << (s.digital_dials ? "true" : "false") << "\n"
         "# Chase view with CAR5's field of view and pitch (RPCS3 patch). Applies from the\n"
         "# next race. [GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH]\n"
         "chase_cam_car5 = " << (s.chase_cam_car5 ? "true" : "false") << "\n"
         "# Unlock FPS (GT5 01.04 & 02.11): unlocks the render frame rate during races\n"
         "# while keeping the 60 Hz race clock and menu speeds unchanged. Menus stay at\n"
         "# native cadence. Pair with Vsync Off or VRR. Off by default. Applies live. [GT5_PATCH_UNLOCK_FPS]\n"
         "unlock_fps = " << (s.unlock_fps ? "true" : "false") << "\n"
         "# Accurate throttle linearity (RPCS3 patch): corrects controller throttle\n"
         "# linearity to 1:1 with your input without altering brake, steering, or\n"
         "# wheel pedals. Applies live. [GT5_PATCH_ACCURATE_THROTTLE_LINEARITY]\n"
         "throttle_linearity = " << (s.throttle_linearity ? "true" : "false") << "\n"
         "# Unlock event rules: lets you change driving options an event forces (the\n"
         "# NASCAR special events force ASM on). \"assists\" frees ABS, TCS, ASM, active\n"
         "# steering, driving line and transmission; \"all\" also frees tyre limits.\n"
         "# Off by default. Applies to events opened afterwards. [GT5_PATCH_UNLOCK_EVENT_RULES]\n"
         "unlock_event_rules = \"" << (s.unlock_event_rules >= 2 ? "all" : s.unlock_event_rules ? "assists" : "off") << "\"\n"
         "# Your name in the game (profile, race results), up to 16 letters, digits,\n"
         "# spaces or . - _ '. Empty: \"User\". Restart to apply. [PS3_USER_NAME]\n"
         "player_name = \"" << s.player_name << "\"\n"
         "# PS3 system language for GT5 menus and text (US disc supports \"english\",\n"
         "# \"japanese\", \"french\", \"spanish\", \"portuguese\", \"portuguese_br\").\n"
         "# Restart to apply. [PS3_SYSTEM_LANG]\n"
         "language = \"" << (s.language == 0 ? "japanese" : s.language == 2 ? "french" : s.language == 3 ? "spanish"
                             : s.language == 7 ? "portuguese" : s.language == 17 ? "portuguese_br" : "english") << "\"\n"
         "# Replay motion blur (SceneMotionBlurRenderer). Turn off to remove replay\n"
         "# ghosting/smear, especially with DLSS/FSR or Frame Generation. Applies live. [GT5P_MOTION_BLUR]\n"
         "motion_blur = " << (s.motion_blur ? "true" : "false") << "\n"
         "# Depth of field / defocus blur in replays and cameras (DefocusEffectRenderer).\n"
         "# Turn off for a sharper picture without out-of-focus blur. Applies live. [GT5P_DEPTH_OF_FIELD]\n"
         "depth_of_field = " << (s.depth_of_field ? "true" : "false") << "\n"
         "\n"
         "[audio]\n"
         "# Sound output: \"stereo\" (the default), \"5.1\" or \"7.1\" for surround\n"
         "# speakers, or \"auto\" to follow the Windows speaker setup. GT5 mixes 5.1;\n"
         "# 7.1 adds silent side speakers. Restart to apply. [AUDIO_OUTPUT_CHANNELS]\n"
         "output = \"" << (s.audio_channels == 6 ? "5.1" : s.audio_channels == 8 ? "7.1" : s.audio_channels == 0 ? "auto" : "stereo") << "\"\n"
         "\n"
         "[performance]\n"
         "# The game paces its frames to the vblank. 59.94 is the console's rate\n"
         "# (30 fps at most); 62.5 is the port's old clock (31.25 fps at most, but a\n"
         "# frame that only just misses two vblanks drops to 20). [GT5P_VBLANK_HZ]\n"
         "vblank_hz = " << (s.vblank_hz100 == 6250 ? "62.5" : "59.94") << "\n"
         "# Give each SPU render lane a CPU core of its own: \"strict\" (the default)\n"
         "# runs the lanes about 14% faster (Ferrari page 28 fps against 25);\n"
         "# \"hint\" (no gain) or \"off\" leaves them to Windows. [SPURS_LANE_PIN]\n"
         "lane_pinning = \"" << (s.lane_cores == 2 ? "strict" : s.lane_cores == 1 ? "hint" : "off") << "\"\n"
         "# Experimental. Let the render jobs use a fifth SPU lane, as many as the\n"
         "# console has. Freezes the dealer pages: SPU 3's own bookkeeping row is the\n"
         "# render lists' progress row (Phase 64). For testing only. [SPURS_JL_SPU3]\n"
         "fifth_spu_lane = " << (s.fifth_spu_lane ? "true" : "false") << "\n"
         "# Frame rate cap: 60 (the default), or 30 for an even 30 fps on a PC that\n"
         "# cannot hold 60 (each frame is held to every second vblank, as a console\n"
         "# would; races keep real time). Restart to apply. [GT5P_FLIP_INTERVAL]\n"
         "frame_cap = " << s.frame_cap << "\n"
         "# Low-end PC: lower the port's own extras that no other setting covers\n"
         "# (fewer shader helper threads; the console's plain shadow filter).\n"
         "# Restart to apply. [GT5P_LOW_END]\n"
         "low_end = " << (s.low_end ? "true" : "false") << "\n"
         "\n"
         "[detail]\n"
         "# Live LOD and shadow/pass detail (01.04 and 02.11). Applies live in F1.\n"
         "# Car/track detail: 10..400 percent of switching distance (100 = game default).\n"
         "car_detail = " << s.car_detail << "\n"
         "track_detail = " << s.track_detail << "\n"
         "simplest_models = " << (s.simplest_models ? "true" : "false") << "\n"
         "car_shadows = " << (s.car_shadows ? "true" : "false") << "\n"
         "car_reflections = " << (s.car_reflections ? "true" : "false") << "\n"
         "shadow_dist = " << s.shadow_dist << "\n"
         "shadow_cascades = " << s.shadow_cascades << "\n"
         "# Simplest cars in the sun shadow only; extra lights that cast shadows (-1 = the\n"
         "# game's); car reflection faces drawn a frame (6 = the game's); spectators;\n"
         "# rain and dirt particles on the cockpit glass; the bumper view's mirror.\n"
         "car_shadow_simple = " << (s.car_shadow_simple ? "true" : "false") << "\n"
         "light_shadows = " << s.light_shadows << "\n"
         "reflect_faces = " << s.reflect_faces << "\n"
         "# How sharp the cars' reflections are: 0 = automatic (2 on graphics cards with 6 GB or\n"
         "# more, without ray tracing), 1 = the game's size, 2 or 4 times it. [RSX_REFLECTION_SCALE]\n"
         "reflection_scale = " << s.reflection_scale << "\n"
         "# How sharp the game's shadows are: 0 = automatic (2 on graphics cards with 6 GB or\n"
         "# more), 1 = the game's size, 2 or 4 times it. [RSX_SHADOW_SCALE]\n"
         "shadow_scale = " << s.shadow_scale << "\n"
         "# Thick tyre smoke, dust and spray: 0 = automatic (about as sharp as the 3D picture),\n"
         "# 1 = the game's size, 2 to 4 = at most this many times it. [RSX_SMOKE_SCALE]\n"
         "smoke_scale = " << s.smoke_scale << "\n"
         "# How far away cars throw up spray, dust and smoke, percent of the game's own distance,\n"
         "# 100 to 400. [GT5P_SPRAY_DISTANCE]\n"
         "spray_distance = " << s.spray_distance << "\n"
         "crowd = " << (s.crowd ? "true" : "false") << "\n"
         "window_fx = " << (s.window_fx ? "true" : "false") << "\n"
         "mirror = " << (s.mirror ? "true" : "false") << "\n"
         "# Automatic: while a race misses its frame rate, lower the least visible detail\n"
         "# step by step, and give it back when there is room. [GT5P_AUTO_DETAIL]\n"
         "auto = " << (s.auto_detail ? "true" : "false") << "\n"
         "\n"
         "[debug]\n"
         "# Full runtime log: \"auto\" (off for all launch methods), true or false.\n"
         "# On makes the game stutter. Debug export works with it off. [PS3_VERBOSE]\n"
         "verbose_log = " << verbose << "\n"
         "# Keep up to 2 MiB of recent output per stream and enable F3 debug ZIP exports.\n"
         "# Applies immediately in F1. Off by default; GT5P_DEBUG_EXPORT=0 disables it.\n"
         "export_enabled = " << (s.debug_export ? "true" : "false") << "\n"
         "\n"
         "[menu]\n"
         "# The F1 page: \"modern\", or \"original\" as before 0.8.9. [GT5P_MENU_STYLE]\n"
         "style = \"" << (s.menu_style ? "modern" : "original") << "\"\n"
         "\n"
         "[launcher]\n"
         "# true = tourline5.exe starts the game right away. Hold Shift, or Start on a\n"
         "# controller, while it starts to get its window back.\n"
         "skip = " << (s.launcher_skip ? "true" : "false") << "\n"
         "\n"
         "[vr]\n"
         "# OpenXR VR mode (02.11 first). Restart to switch between VR and normal mode. [GT5P_VR]\n"
         "enabled = " << (s.vr ? "true" : "false") << "\n"
         "# Per-eye resolution scale as a percentage of OpenXR's recommendation (50..150). Restart to apply. [GT5P_VR_SCALE]\n"
         "scale = " << s.vr_scale << "\n"
         "# How menus appear in VR: \"floating\" (cinema screen in menus, 3D in races),\n"
         "# \"floating_2d\" (cinema screen for 2D menus only, stereo in 3D dealership/photo), or \"stereo\". [GT5P_VR_MENU_QUAD]\n"
         "menus = \"" << (s.vr_menu_mode == 0 ? "stereo" : s.vr_menu_mode == 2 ? "floating_2d" : "floating") << "\"\n"
         "# Desktop window mirror in VR: \"left\", \"right\", \"both\" or \"off\". [GT5P_VR_MIRROR]\n"
         "mirror = \"" << (s.vr_mirror == 1 ? "right" : s.vr_mirror == 2 ? "both" : s.vr_mirror == 3 ? "off" : "left") << "\"\n"
         "# Cockpit horizon lock comfort in percent (0..100). Levels car roll and damps pitch bumps. [GT5P_VR_LOCK_HORIZON]\n"
         "horizon_lock = " << s.vr_horizon_lock << "\n"
         "# Cockpit world scale in percent (70..130). [GT5P_VR_WORLD_SCALE]\n"
         "world_scale = " << s.vr_world_scale << "\n"
         "# Driver body in cockpit view in VR: \"game\", \"hide_driver\" or \"hide_helmet\". [GT5P_VR_COCKPIT_DRIVER]\n"
         "cockpit_driver = \"" << (s.vr_cockpit_driver == 1 ? "hide_driver" : s.vr_cockpit_driver == 2 ? "hide_helmet" : "game") << "\"\n"
         "# Contrast-adaptive sharpening on HMD eyes in percent (0..100). [GT5P_VR_SHARPEN]\n"
         "sharpen = " << s.vr_sharpen << "\n";
    return (bool)f.flush();
}

/* GT5P_RESOLUTION overrides the file, like the runtime's own variables. */
static void apply_resolution_env(Gt5pSettings& s)
{
    if (const char* r = getenv("GT5P_RESOLUTION"); r && *r) {
        if (!strcmp(r, "1080p") || !strcmp(r, "1080")) s.resolution = 1080;
        else if (!strcmp(r, "720p") || !strcmp(r, "720")) s.resolution = 720;
        else if (!strcmp(r, "1440p") || !strcmp(r, "1440")) s.resolution = 1440;
        else if (!strcmp(r, "2160p") || !strcmp(r, "2160") || !_stricmp(r, "4k")) s.resolution = 2160;
        else warn(std::string("GT5P_RESOLUTION=\"") + r + "\" is not 720p, 1080p, 1440p or 2160p; ignored");
    }
}

void gt5p_settings_low_end(Gt5pSettings& s)
{
    s.low_end = true;
    s.resolution = 720; s.msaa = 1; s.anisotropy = 4;
    s.smooth_colour = false; s.frame_gen = 0;
}

/* True when the GPU the renderer picks (the first high-performance adapter) shares
 * the system memory: a handheld, or a laptop or desktop without a graphics card.
 * The DLLs are loaded here so that the tools that link this file need no D3D. */
bool gt5p_built_in_graphics(std::string& name)
{
    bool uma = false;
#ifdef _WIN32
    HMODULE dxgi = LoadLibraryExA("dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    HMODULE d3d = LoadLibraryExA("d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    auto make = dxgi ? (HRESULT(WINAPI*)(REFIID, void**))GetProcAddress(dxgi, "CreateDXGIFactory1") : nullptr;
    auto dev = d3d ? (PFN_D3D12_CREATE_DEVICE)GetProcAddress(d3d, "D3D12CreateDevice") : nullptr;
    if (!make || !dev) return false;
    auto probe = [&](IDXGIAdapter1* a) -> bool {
        DXGI_ADAPTER_DESC1 d = {};
        ID3D12Device* p = nullptr;
        a->GetDesc1(&d);
        const bool ok = !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                        SUCCEEDED(dev(a, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&p));
        a->Release();
        if (!ok) return false;
        D3D12_FEATURE_DATA_ARCHITECTURE arch = {};
        uma = SUCCEEDED(p->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &arch, sizeof arch)) && arch.UMA;
        p->Release();
        char n[256] = "";
        WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, n, sizeof n, nullptr, nullptr);
        name = n;
        return true;
    };
    IDXGIFactory6* f6 = nullptr;
    if (SUCCEEDED(make(__uuidof(IDXGIFactory6), (void**)&f6)) && f6) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), (void**)&a) == S_OK; i++)
            if (probe(a)) break;
        f6->Release();
    } else {
        IDXGIFactory1* f1 = nullptr;
        if (SUCCEEDED(make(__uuidof(IDXGIFactory1), (void**)&f1)) && f1) {
            IDXGIAdapter1* a = nullptr;
            for (UINT i = 0; f1->EnumAdapters1(i, &a) == S_OK; i++)
                if (probe(a)) break;
            f1->Release();
        }
    }
#else
    (void)name;
#endif
    return uma;
}

/* Once per settings file, while it does not have a performance.low_end line yet (the
 * launcher's first file has none): a PC with built-in graphics gets "Low-end PC". The
 * file is then written whole, so the choice is the player's from there on.
 * GT5P_WEAK_PC=0: never; =1: as if such a PC. */
static bool first_start_profile(Gt5pSettings& s)
{
    const char* e = getenv("GT5P_WEAK_PC");
    if ((e && *e == '0') || getenv("GT5P_LOW_END")) return false;
    std::string gpu;
    const bool weak = (e && *e == '1') || gt5p_built_in_graphics(gpu);
    printf("[settings] first start: graphics \"%s\"%s\n", gpu.c_str(),
           weak ? ", built in: Low-end PC settings (F1 > SYSTEM changes them)" : "");
    if (weak) gt5p_settings_low_end(s);
    return true;
}

/* Read with ifstream rather than with toml::parse_file, which opens a narrow path and
 * so fails on a non-ASCII folder name on Windows. */
static toml::parse_result parse_file(const fs::path& path, const std::string& name)
{
    std::ifstream f(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return toml::parse(text, name);
}

bool gt5p_settings_read(const std::string& path, Gt5pSettings& s, bool* chosen)
{
    s = Gt5pSettings{};
    if (chosen) *chosen = false;
    std::error_code ec;
    if (!fs::is_regular_file(from_utf8(path), ec)) return false;
    const toml::parse_result res = parse_file(from_utf8(path), path);
    if (!res) return false;
    parse_into(res.table(), s);
    if (chosen) *chosen = (bool)res.table()["performance"]["low_end"];
    return true;
}

void gt5p_settings_load()
{
    g_settings = Gt5pSettings{};
    g_file = Gt5pSettings{};
    g_path.clear();
    for (size_t i = 0; i < sizeof kEnvNames / sizeof kEnvNames[0]; i++)
        g_env_set[i] = getenv(kEnvNames[i]) != nullptr;
    if (getenv("GT5P_NO_SETTINGS")) {
        hotkeys_env(g_settings);
        /* Test runs still choose the display mode: no runtime variable can. */
        apply_resolution_env(g_settings);
        printf("[settings] GT5P_NO_SETTINGS: built-in defaults, file ignored (resolution=%dp)\n",
               g_settings.resolution);
        return;
    }
    g_enabled = true;

    bool exists = false;
    const fs::path path = find_settings_file(exists);
    g_path = to_utf8(path);

    if (!exists) {
        first_start_profile(g_settings);
        if (gt5p_settings_save(g_settings, g_path))
            printf("[settings] wrote defaults to %s\n", g_path.c_str());
        else
            warn("could not write " + g_path + "; using defaults");
    } else {
        toml::parse_result res = parse_file(path, g_path);
        if (!res) {
            const auto& err = res.error();
            warn(g_path + ":" + std::to_string(err.source().begin.line) + ": " +
                 std::string(err.description()) + " -- using defaults");
        } else {
            parse_into(res.table(), g_settings);
            if (!res.table()["performance"]["low_end"] && first_start_profile(g_settings))
                gt5p_settings_save(g_settings, g_path);
        }
    }

    g_file = g_settings;

    apply_resolution_env(g_settings);

    apply_env(g_settings);
    reflect_env(g_settings);
    printf("[settings] %s: resolution=%dp msaa=%d vsync=%d shader_cache=%d sdl_controllers=%d keyboard=%d\n",
           g_path.c_str(), g_settings.resolution, g_settings.msaa,
           g_settings.vsync ? 1 : 0, g_settings.shader_cache ? 1 : 0,
           g_settings.sdl_controllers ? 1 : 0, g_settings.keyboard ? 1 : 0);
}

/* The name check for the F1 page (gt5p_settings.h). */
bool gt5p_player_name_valid(const std::string& v) { return gt5p_player_name_ok(v); }
