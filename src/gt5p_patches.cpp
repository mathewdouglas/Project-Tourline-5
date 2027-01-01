/* Runtime-guarded game patches (RPCS3 patch.yml equivalents).
 *
 * Each instruction patch is compiled into the lifted PPU code behind a global
 * `int g_gt5_patch_*` guard (default 0 = vanilla, zero overhead when off).
 * Boot-time and live data/BSS writes (such as Looser Chase Camera's spring
 * damper and max angle floats) live here so players can toggle them via
 * gt5p_settings.toml, the F1 menu, or GT5_PATCH_* environment variables.
 */
#include "gt5p_patches.h"
#include "gt5p_settings.h"
#include "ppu_context.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>

#ifndef GT5P_CHASE_CAM_BSS
#define GT5P_CHASE_CAM_BSS 0u
#endif
#ifndef GT5P_CHASE_CAM_V211
#define GT5P_CHASE_CAM_V211 0
#endif
#ifndef GT5P_MOTION_BLUR_FN
#define GT5P_MOTION_BLUR_FN 0u
#endif
#ifndef GT5P_DEFOCUS_FN
#define GT5P_DEFOCUS_FN 0u
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_patch_fn_entry;
extern const gt5p_patch_fn_entry function_table[];
extern const uint64_t function_table_count;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
extern volatile LONG g_gt5p_game_speed;
void rsx_d3d12_scene_step(double ms);

int g_gt5_patch_looser_chase_camera = 0;
int g_gt5_patch_disable_dithering = 0;
int g_gt5_patch_enable_bloom_and_lens_flares_in_all_cameras = 0;
int g_gt5_patch_chase_camera_car5_fov_and_pitch = 0;
int g_gt5_patch_analogue_dials_in_all_cameras = 0;
int g_gt5_patch_digital_dials_in_all_cameras = 0;
int g_gt5_patch_use_2x_msaa_in_720p_mode = 0;
int g_gt5_patch_unlock_fps = 0;
int g_gt5_patch_accurate_throttle_linearity = 0;
int g_gt5_patch_unlock_event_rules = 0; /* 0 off, 1 driving assists, 2 assists and tyres */
}

static void write_be_f32(uint32_t ea, float val)
{
    if (!vm_base || !ea) return;
    uint32_t u = 0;
    memcpy(&u, &val, 4);
    u = ((u & 0x000000FFu) << 24) | ((u & 0x0000FF00u) << 8) |
        ((u & 0x00FF0000u) >> 8)  | ((u & 0xFF000000u) >> 24);
    memcpy(vm_base + ea, &u, 4);
}

static int env_flag(const char* name, int def)
{
    const char* e = getenv(name);
    if (!e || !e[0]) return def;
    return (e[0] != '0') ? 1 : 0;
}

extern "C" bool gt5p_patches_has_chase_cam(void)
{
    return GT5P_CHASE_CAM_BSS != 0u;
}

extern "C" bool gt5p_patches_has_unlock_fps(void)
{
    return GT5P_CHASE_CAM_BSS != 0u;
}

static int s_unlock_fps_wanted = 0; /* 0 = off, 1 = races only (default), 2 = force all screens */
static int s_unlock_fps_in_race = 0;
extern "C" volatile long g_rsx_in_race;   /* rsx_d3d12_backend.c */

static void unlock_fps_refresh(void)
{
    if (!gt5p_patches_has_unlock_fps() || s_unlock_fps_wanted <= 0) {
        g_gt5_patch_unlock_fps = 0;
        return;
    }
    g_gt5_patch_unlock_fps = (s_unlock_fps_wanted >= 2 || s_unlock_fps_in_race) ? 1 : 0;
}

extern "C" void gt5p_patches_apply_unlock_fps(bool enabled)
{
    if (!gt5p_patches_has_unlock_fps()) {
        s_unlock_fps_wanted = 0;
        g_gt5_patch_unlock_fps = 0;
        return;
    }
    const char* e = getenv("GT5_PATCH_UNLOCK_FPS");
    const int force_all = (enabled && e && e[0] == '2') ? 2 : 1;
    s_unlock_fps_wanted = enabled ? force_all : 0;
    unlock_fps_refresh();
}

extern "C" void gt5p_patches_set_in_race(int in_race)
{
    const int r = in_race ? 1 : 0;
    if (r == s_unlock_fps_in_race) return;
    s_unlock_fps_in_race = r;
    g_rsx_in_race = r;
    unlock_fps_refresh();
}

extern "C" int gt5p_patches_in_race(void) { return s_unlock_fps_in_race; }

static uint32_t read_be_u32(uint32_t ea)
{
    if (!vm_base || ea < 0x10000u || ea > 0xFFFFFFFBu) return 0u;
    uint32_t u = 0;
    memcpy(&u, vm_base + ea, 4);
    return ((u & 0x000000FFu) << 24) | ((u & 0x0000FF00u) << 8) |
           ((u & 0x00FF0000u) >> 8)  | ((u & 0xFF000000u) >> 24);
}

static int unlock_fps_root_interval(void)
{
#if GT5P_CHASE_CAM_V211
    const uint32_t root_ptr_ea = 0x01807AB4u;
#else
    const uint32_t root_ptr_ea = 0x019B950Cu;
#endif
    const uint32_t root = read_be_u32(root_ptr_ea);
    if (root < 0x10000u || root > 0xF0000000u) return 1;
    const int iv = (int)read_be_u32(root + 0x1Cu);
    return (iv >= 1 && iv <= 4) ? iv : 1;
}

/* Screen refreshes the game itself gives each frame here: 1 in a race, 2 on its
 * 30 fps screens, such as the page before a race with the track behind it. */
extern "C" int gt5p_game_frame_interval(void) { return unlock_fps_root_interval(); }

/* How many of its 60 Hz steps the game goes on by in this picture, in ms: its physics runs at 60 Hz, and a picture
 * places the cars between two steps by the time since the last one (01.04 func_00C14590, the object at +0xA8 of
 * the race; +0x94 there is the part of a step since the picture before). 0: not known. */
static double unlock_fps_picture_ms(const ppu_context* ctx)
{
#if GT5P_CHASE_CAM_V211
    const uint32_t race = (uint32_t)ctx->gpr[29];
#else
    const uint32_t race = (uint32_t)ctx->gpr[31];
#endif
    const uint32_t bits = read_be_u32(race + 0xA8u + 0x94u);
    float steps; memcpy(&steps, &bits, 4);
    return steps > 0.01f && steps < 6.0f ? steps * (1000.0 / 59.94) : 0.0;
}

/* Unlock FPS real-time 3D scene dt hook (01.04 func_00185E20 @ 0x00185E44,
 * 02.11 func_001855A0 @ 0x001855CC): replaces hardcoded 1/59.94 s in fpr[1]
 * right before `fmr f31, f1` with actual elapsed wall-clock seconds divided by
 * [root + 0x1C] (scaled by F2 game speed). Meant to keep in-race sky, clouds, track
 * ambient animations, and cameras at exact 1.0x speed at any unlocked FPS.
 * GT5P_UNLOCK_OWN_DT (1; 0 = that): the game multiplies this number by the part of a 60 Hz step that passed
 * (unlock_fps_picture_ms), so its own 1/59.94 is right at any frame rate, and ours took the frame rate off twice:
 * at 70 FPS the scenery ran at 0.87 of its speed. */
extern "C" void gt5p_patch_unlock_fps_scene_dt(ppu_context* ctx)
{
    static thread_local LONGLONG s_last = 0;
    static double inv_freq = 0.0;
    if (inv_freq == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        inv_freq = f.QuadPart > 0 ? (1.0 / (double)f.QuadPart) : (1.0 / 10000000.0);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const LONGLONG prev = s_last;
    s_last = now.QuadPart;
    const int iv = unlock_fps_root_interval();
    double dt = 1.0 / 59.94;
    if (prev != 0 && now.QuadPart > prev) {
        const double raw = (double)(now.QuadPart - prev) * inv_freq;
        if (raw > 0.0 && raw < 0.25) {
            const double ms = unlock_fps_picture_ms(ctx);
            rsx_d3d12_scene_step(ms > 0.0 ? ms : raw * 1000.0);   /* the picture is shown when this much has passed */
            dt = raw / (double)iv;
            static int log = -1; static int n; static double wall, own, ours;
            if (log < 0) log = env_flag("GT5P_UNLOCK_DT_LOG", 0);
            if (log) {
                wall += raw; own += ms / 1000.0; ours += dt * ms * 0.05994;
                if (++n == 600) { fprintf(stderr, "[unlock-dt] %.2f s: the game's own steps %.2f s, with our dt %.2f s\n", wall, own, ours);
                                  n = 0; wall = own = ours = 0.0; }
            }
        }
    }
    const LONG spd = g_gt5p_game_speed;
    if (spd > 1 && spd <= 3) dt *= (double)spd;
    if (dt < 0.00005) dt = 0.00005;
    if (dt > 0.05) dt = 0.05;
    static int own_dt = -1;
    if (own_dt < 0) own_dt = env_flag("GT5P_UNLOCK_OWN_DT", 1);
    if (own_dt) return;
    ctx->fpr[1] = (double)(float)dt;
}

extern "C" bool gt5p_patches_has_throttle_linearity(void)
{
    return GT5P_CHASE_CAM_BSS != 0u;
}

extern "C" void gt5p_patches_apply_throttle_linearity(bool enabled)
{
    if (!gt5p_patches_has_throttle_linearity()) {
        g_gt5_patch_accurate_throttle_linearity = 0;
        return;
    }
    g_gt5_patch_accurate_throttle_linearity = enabled ? 1 : 0;
}

/* RPCS3 "Accurate Throttle Linearity" (Pappapatu, 01.04 0x00551510 / 02.11 0x0048D0DC):
 * Inverts GT5's piecewise-linear throttle LUT for action ID 4 (r30 == 4) so
 * throttle response is 1:1 with input without altering brake, steering, or
 * wheel-pedal inputs. Runs immediately before `extsw r7, r3`. */
extern "C" void gt5p_patch_throttle_linearity_hook(ppu_context* ctx)
{
    if ((uint32_t)ctx->gpr[30] != 4u)
        return;
    uint32_t v = (uint32_t)ctx->gpr[3];
    if (v < 0x2000u)
        v = v * 3u;
    else
        v = (v - 0x2000u) / 3u + 0x6000u;
    ctx->gpr[3] = (uint64_t)v;
}

/* Digital dials in every view (#145). The race display reads a byte of the view, 0 for the round dials and 1 for the digital
 * ones, in two places (01.04 func_0004DC1C, 02.11 the function of the same patch as the round ones); each of these runs right
 * after one of them, before the byte is used. */
extern "C" void gt5p_patch_digital_dials_9(ppu_context* ctx) { ctx->gpr[9] = 1; }
extern "C" void gt5p_patch_digital_dials_29(ppu_context* ctx) { ctx->gpr[29] = 1; }

/* Unlock Event Rules (issue #104). Runs at the common exit of the game's
 * event Constraint reader (01.04 func_000F1820 at 0x000F2C94, `this` in r27;
 * 02.11 func_000F2568 at 0x000F3FAC, `this` in r26). Each XML field is a
 * big-endian s32 where -1 means "the player's choice" and anything else is
 * forced by the event (the NASCAR events force ASM on, TCS and the driving
 * line off). Level 1 frees the driving assists; level 2 also frees the tyre
 * limits/requirements. Suggestions, simulation and qualification are kept.
 * Takes effect for events the game reads after it is switched on. */
#if GT5P_CHASE_CAM_V211
#define GT5P_EVENT_RULES_THIS_GPR 26
#else
#define GT5P_EVENT_RULES_THIS_GPR 27
#endif
extern "C" void gt5p_patch_event_rules_hook(ppu_context* ctx)
{
    const int level = g_gt5_patch_unlock_event_rules;
    const uint32_t c = (uint32_t)ctx->gpr[GT5P_EVENT_RULES_THIS_GPR];
    if (level <= 0 || !vm_base || !c) return;
    /* transmission, driving_line, asm, tcs, abs, active_steering */
    static const uint32_t assists[] = { 0x00, 0x04, 0x08, 0x0C, 0x14, 0x34 };
    /* limit_tire_f, need_tire_f, limit_tire_r, need_tire_r */
    static const uint32_t tyres[] = { 0x18, 0x1C, 0x24, 0x28 };
    static const char* const assist_names[] = { "transmission", "driving_line", "asm", "tcs", "abs", "active_steering" };
    static const char* const tyre_names[] = { "limit_tire_f", "need_tire_f", "limit_tire_r", "need_tire_r" };
    static volatile long logged = 0;
    char line[256];
    int n = 0;
    auto free_field = [&](uint32_t off, const char* name) {
        uint32_t be;
        memcpy(&be, vm_base + c + off, 4);
        const int32_t v = (int32_t)(((be & 0xFFu) << 24) | ((be & 0xFF00u) << 8) | ((be >> 8) & 0xFF00u) | (be >> 24));
        if (v == -1) return;
        if (n < (int)sizeof line - 40) n += snprintf(line + n, sizeof line - n, " %s %d", name, (int)v);
        const uint32_t free_be = 0xFFFFFFFFu;
        memcpy(vm_base + c + off, &free_be, 4);
    };
    for (int i = 0; i < 6; i++) free_field(assists[i], assist_names[i]);
    if (level >= 2)
        for (int i = 0; i < 4; i++) free_field(tyres[i], tyre_names[i]);
    /* One line per event that had forced values, first 32 only. */
    if (n && logged < 32) { logged++; fprintf(stderr, "[event-rules] freed:%s\n", line); }
}

/* The same fields reach the game's scripts through Constraint's accessors
 * (02.11 func_000C5914..func_000C6484, one per field, registered by
 * func_000F2200): each reads the field before `extsw r4,r4` and stores a
 * value with `stw r3,off(r28)`. These hooks run before those instructions,
 * so the scripts both see and store "player's choice" (-1) for the freed
 * fields whatever path filled the struct. One function per class of field. */
static void event_rules_log(const char* what, uint64_t v)
{
    static volatile long logged = 0;
    if ((int32_t)v != -1 && logged < 32) {
        logged++;
        fprintf(stderr, "[event-rules] %s %d -> -1\n", what, (int)(int32_t)v);
    }
}
extern "C" void gt5p_patch_event_rules_get_assist(ppu_context* ctx)
{
    if (g_gt5_patch_unlock_event_rules < 1) return;
    event_rules_log("get assist", ctx->gpr[4]);
    ctx->gpr[4] = 0xFFFFFFFFull;
}
extern "C" void gt5p_patch_event_rules_set_assist(ppu_context* ctx)
{
    if (g_gt5_patch_unlock_event_rules < 1) return;
    event_rules_log("set assist", ctx->gpr[3]);
    ctx->gpr[3] = 0xFFFFFFFFFFFFFFFFull;
}
extern "C" void gt5p_patch_event_rules_get_tyre(ppu_context* ctx)
{
    if (g_gt5_patch_unlock_event_rules < 2) return;
    event_rules_log("get tyre", ctx->gpr[4]);
    ctx->gpr[4] = 0xFFFFFFFFull;
}
extern "C" void gt5p_patch_event_rules_set_tyre(ppu_context* ctx)
{
    if (g_gt5_patch_unlock_event_rules < 2) return;
    event_rules_log("set tyre", ctx->gpr[3]);
    ctx->gpr[3] = 0xFFFFFFFFFFFFFFFFull;
}

extern "C" bool gt5p_patches_has_event_rules(void)
{
    return GT5P_CHASE_CAM_BSS != 0u;
}

extern "C" void gt5p_patches_apply_event_rules(int level)
{
    if (!gt5p_patches_has_event_rules()) level = 0;
    g_gt5_patch_unlock_event_rules = level < 0 ? 0 : level > 2 ? 2 : level;
}

extern "C" void gt5p_patches_apply_chase_cam(bool enabled, int damper, int max_angle)
{
    if (!GT5P_CHASE_CAM_BSS || !vm_base) {
        g_gt5_patch_looser_chase_camera = 0;
        return;
    }
    if (damper < 0) damper = 0;
    if (damper > 300) damper = 300;
    if (max_angle < 0) max_angle = 0;
    if (max_angle > 100) max_angle = 100;

    g_gt5_patch_looser_chase_camera = enabled ? 1 : 0;
    const uint32_t base = (uint32_t)GT5P_CHASE_CAM_BSS;
    const float f_damper = enabled ? (float)damper : 300.0f;
    const float f_angle  = enabled ? (float)max_angle : 30.0f;

#if GT5P_CHASE_CAM_V211
    /* 02.11 BSS layout at 0x017FDF40:
     *   +0x00: (30.0, damper, 200.0, 0.0)
     *   +0x10: (10.0, max_angle, 20.0, 0.0) */
    write_be_f32(base + 0x00u, 30.0f);
    write_be_f32(base + 0x04u, f_damper);
    write_be_f32(base + 0x08u, 200.0f);
    write_be_f32(base + 0x0Cu, 0.0f);
    write_be_f32(base + 0x10u, 10.0f);
    write_be_f32(base + 0x14u, f_angle);
    write_be_f32(base + 0x18u, 20.0f);
    write_be_f32(base + 0x1Cu, 0.0f);
#else
    /* 01.04 BSS layout at 0x019AFE70:
     *   +0x00: (20.0, damper, 0.0, 0.0)
     *   +0x10: (10.0, max_angle, 0.0, 0.0) */
    write_be_f32(base + 0x00u, 20.0f);
    write_be_f32(base + 0x04u, f_damper);
    write_be_f32(base + 0x08u, 0.0f);
    write_be_f32(base + 0x0Cu, 0.0f);
    write_be_f32(base + 0x10u, 10.0f);
    write_be_f32(base + 0x14u, f_angle);
    write_be_f32(base + 0x18u, 0.0f);
    write_be_f32(base + 0x1Cu, 0.0f);
#endif
}

extern "C" void gt5p_patches_apply_boot(void)
{
    const Gt5pSettings& s = gt5p_settings();
    if (GT5P_CHASE_CAM_BSS) {
        const bool on = env_flag("GT5_PATCH_LOOSER_CHASE_CAMERA", s.looser_chase_camera ? 1 : 0) != 0;
        if (on) {
            gt5p_patches_apply_chase_cam(true, s.chase_cam_damper, s.chase_cam_max_angle);
            printf("[GT5P] patch: Looser Chase Camera enabled (damper=%d, max_angle=%d, bss=0x%08X)\n",
                   s.chase_cam_damper, s.chase_cam_max_angle, (unsigned)GT5P_CHASE_CAM_BSS);
        }
    }

    if (gt5p_patches_has_unlock_fps()) {
        const bool on = env_flag("GT5_PATCH_UNLOCK_FPS", s.unlock_fps ? 1 : 0) != 0;
        if (on) {
            gt5p_patches_apply_unlock_fps(true);
            printf("[GT5P] patch: Unlock FPS enabled\n");
        }
    }

    if (gt5p_patches_has_throttle_linearity()) {
        const bool on = env_flag("GT5_PATCH_ACCURATE_THROTTLE_LINEARITY", s.throttle_linearity ? 1 : 0) != 0;
        if (on) {
            gt5p_patches_apply_throttle_linearity(true);
            printf("[GT5P] patch: Accurate Throttle Linearity enabled\n");
        }
    }

    if (gt5p_patches_has_event_rules()) {
        const char* e = getenv("GT5_PATCH_UNLOCK_EVENT_RULES");
        const int level = (e && e[0]) ? atoi(e) : s.unlock_event_rules;
        if (level > 0) {
            gt5p_patches_apply_event_rules(level);
            printf("[GT5P] patch: Unlock Event Rules enabled (%s)\n",
                   g_gt5_patch_unlock_event_rules >= 2 ? "assists and tyres" : "assists");
        }
    }

    struct EnvPatch { int* guard; const char* env; const char* title; };
    const EnvPatch extra[] = {
        { &g_gt5_patch_disable_dithering, "GT5_PATCH_DISABLE_DITHERING", "Disable Dithering" },
        { &g_gt5_patch_enable_bloom_and_lens_flares_in_all_cameras, "GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS", "Enable Bloom and Lens Flares in All Cameras" },
        { &g_gt5_patch_chase_camera_car5_fov_and_pitch, "GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH", "Chase Camera - CAR5 FOV and Pitch" },
        { &g_gt5_patch_analogue_dials_in_all_cameras, "GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS", "Analogue Dials in All Cameras" },
        { &g_gt5_patch_digital_dials_in_all_cameras, "GT5_PATCH_DIGITAL_DIALS_IN_ALL_CAMERAS", "Digital Dials in All Cameras" },
        { &g_gt5_patch_use_2x_msaa_in_720p_mode, "GT5_PATCH_USE_2X_MSAA_IN_720P_MODE", "Use 2x MSAA in 720p Mode" },
    };
    for (const auto& p : extra) {
        if (env_flag(p.env, 0)) {
            *p.guard = 1;
            printf("[GT5P] patch: %s enabled (%s=1)\n", p.title, p.env);
        }
    }
}

/* ---- Live post-process effect toggles (issue #118) ----
 * Hooks PDIScene::SceneMotionBlurRenderer::fn0 and
 * PDIScene::DefocusEffectRenderer::fn0 via ppu_register_function() (both
 * return void and have clean early-outs when disabled). */
static std::atomic<bool> s_motion_blur_on{true};
static std::atomic<bool> s_depth_of_field_on{true};
static void (*s_orig_motion_blur)(ppu_context*) = nullptr;
static void (*s_orig_defocus)(ppu_context*) = nullptr;

static void (*find_patch_ppu_fn(uint64_t addr))(ppu_context*)
{
    if (!addr) return nullptr;
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == addr) return function_table[i].func;
    return nullptr;
}

static void motion_blur_hook(ppu_context* ctx)
{
    if (!s_motion_blur_on.load(std::memory_order_relaxed)) return;
    s_orig_motion_blur(ctx);
}

static void defocus_hook(ppu_context* ctx)
{
    if (!s_depth_of_field_on.load(std::memory_order_relaxed)) return;
    s_orig_defocus(ctx);
}

extern "C" void gt5p_patches_set_motion_blur(bool enabled)
{
    s_motion_blur_on.store(enabled, std::memory_order_relaxed);
}

extern "C" void gt5p_patches_set_depth_of_field(bool enabled)
{
    s_depth_of_field_on.store(enabled, std::memory_order_relaxed);
}

extern "C" bool gt5p_patches_has_postfx(void)
{
    return (GT5P_MOTION_BLUR_FN != 0u) || (GT5P_DEFOCUS_FN != 0u);
}

extern "C" void gt5p_patches_install_postfx(void)
{
    const Gt5pSettings& s = gt5p_settings();
    const bool mb_on = env_flag("GT5P_MOTION_BLUR", s.motion_blur ? 1 : 0) != 0;
    const bool dof_on = env_flag("GT5P_DEPTH_OF_FIELD", s.depth_of_field ? 1 : 0) != 0;
    s_motion_blur_on.store(mb_on, std::memory_order_relaxed);
    s_depth_of_field_on.store(dof_on, std::memory_order_relaxed);

    const uint64_t mb_addr = GT5P_MOTION_BLUR_FN;
    const uint64_t dof_addr = GT5P_DEFOCUS_FN;
    if (mb_addr) {
        s_orig_motion_blur = find_patch_ppu_fn(mb_addr);
        if (s_orig_motion_blur) {
            ppu_register_function(mb_addr, motion_blur_hook);
            if (!mb_on) printf("[GT5P] patch: Replay motion blur disabled (0x%08llX)\n", mb_addr);
        }
    }
    if (dof_addr) {
        s_orig_defocus = find_patch_ppu_fn(dof_addr);
        if (s_orig_defocus) {
            ppu_register_function(dof_addr, defocus_hook);
            if (!dof_on) printf("[GT5P] patch: Depth of field disabled (0x%08llX)\n", dof_addr);
        }
    }
}
