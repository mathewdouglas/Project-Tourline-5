/* Player settings, read from gt5p_settings.toml at start-up.
 *
 * The file lives beside the game: the first gt5p_settings.toml found in the
 * exe's folder or the folders above it (where input\EMAIN.ELF is), else the
 * working directory. If there is none, one is written with the defaults and
 * a comment on every key, so there is always a file to edit.
 *
 * Most settings are switches the runtime already reads from the environment
 * (RSX_MSAA, PAD_NO_SDL, ...). Loading sets those variables, but only when
 * they are not set already: a variable set by hand or by a script still wins
 * over the file. The rest are read through gt5p_settings().
 *
 *   GT5P_SETTINGS=<path>  read this file instead (written if missing)
 *   GT5P_NO_SETTINGS=1    ignore the file; built-in defaults, nothing applied.
 *                         For measurement runs that must not depend on it.
 */
#pragma once

#include <string>

struct Gt5pSettings {
    /* [video] */
    int resolution = 720;       /* 720, 1080, 1440 or 2160 (above 1080 the game is told 1080p) */
    int msaa       = 4;         /* samples for targets the game antialiases: 1 (off), 2, 4, 8 */
    int dlss_mode  = 0;         /* 0 off, 1 dlaa, 2 quality, 3 balanced, 4 performance, 5 ultra, 6 smaa (RSX_AA) */
    int upscaler   = 0;         /* 0 automatic (DLSS on NVIDIA RTX, XeSS on an Intel Arc card, else FSR), 1 NVIDIA DLSS, 2 AMD FSR 3.1, 3 Intel XeSS (RSX_UPSCALER) */
    int frame_gen  = 0;         /* 0 off, 1 2x, 2 3x, 3 4x (RSX_FG) */
    bool frame_gen_over = false; /* also above the monitor's rate (RSX_FG_OVER) */
    int frame_gen_maker = 0;    /* 0 automatic, 1 NVIDIA DLSS, 2 AMD FSR 3.1 (RSX_FG_BACKEND) */
    int ray_tracing = 0;        /* 0 off, 1 ao, 2 full (screen-space), 3 rt_shadows, 4 rt_standard, 5 rt_full (DXR) (RSX_RT) */
    int rt_quality  = 0;        /* 0 performance (0.5x), 1 balanced (0.75x), 2 ultra (1.0x) (RSX_RT_QUALITY) */
    bool ultrawide = false;     /* 21:9 picture (GT5P_ULTRAWIDE, docs/plan-ultrawide.md) */
    bool borderless = false;    /* a borderless window over the monitor (RSX_WINDOW_MODE) */
    bool vsync        = true;   /* wait for the monitor's vblank when presenting */
    bool vrr          = false;  /* allow tearing, for a variable refresh monitor (RSX_VRR) */
    bool hdr = false;           /* HDR10 output on a monitor in HDR mode (RSX_HDR) */
    int hdr_paper_white = 200;  /* nits of the game's white: HUD, menus, a white wall (RSX_HDR_PAPER_WHITE) */
    int hdr_peak = 0;           /* nits of the brightest highlights; 0 = what the monitor reports (RSX_HDR_PEAK) */
    bool vr = false;            /* OpenXR VR mode on 02.11 (GT5P_VR, docs/plan-vr.md) */
    int vr_scale = 100;         /* OpenXR per-eye resolution scale, 60..130% (GT5P_VR_SCALE) */
    int vr_menu_mode = 1;       /* 0 stereo 3D, 1 floating cinema quad in menus, 2 floating in 2D only (GT5P_VR_MENU_QUAD) */
    int vr_mirror = 0;          /* desktop mirror: 0 left eye, 1 right eye, 2 top and bottom, 3 off (GT5P_VR_MIRROR) */
    int vr_horizon_lock = 0;    /* cockpit horizon lock comfort, 0..100% (GT5P_VR_LOCK_HORIZON) */
    int vr_world_scale = 100;   /* cockpit world scale, 70..130% (GT5P_VR_WORLD_SCALE) */
    int vr_cockpit_driver = 0;  /* cockpit driver body in VR: 0 as the game, 1 hide driver, 2 hide helmet (GT5P_VR_COCKPIT_DRIVER) */
    int vr_sharpen = 0;         /* contrast-adaptive VR sharpening, 0..100% (GT5P_VR_SHARPEN) */
    bool vram_budget  = false;  /* trim textures when over the DXGI video memory budget (RSX_VRAM_BUDGET) */
    bool shader_cache = true;   /* keep compiled shaders in shadercache/ between runs */
    bool shader_dxc = true;     /* guest SM 6.0 (default since 0.1.0); "fxc" selects SM 5.0 */
    bool shader_indicator = true;   /* "Compiling shaders" over the game while a draw waits on a shader */
    bool preload_indicator = false; /* the quieter "Loading shaders" badge for background preload work */
    int  fps_indicator = 0;         /* 0 off, 1 fps only, 2 fps + stats (GT5P_FPS_INDICATOR) */
    bool shader_warmup = true;      /* prepare recorded pipelines during startup in the background */
    bool shader_warmup_startup = false; /* ...or before the game starts, on all cores (Phase 44) */
    int  disc_shaders = 1;          /* build the disc's shaders before start: 0 off, 1 when needed, 2 at the next start (GT5P_DISC_SHADERS) */
    bool pipeline_async = true;    /* build driver pipelines on one background worker */
    bool race_preload = true;      /* prepare learned race pipelines during loading */
    bool shader_interp = true;     /* interpreter shaders draw while a shader compiles (RSX_SHADER_INTERP) */
    bool shader_precompile = true;  /* compile new shaders on background threads, all at once */

    /* [input] */
    bool sdl_controllers = true;    /* PlayStation / Switch / generic pads via SDL2.dll */
    bool keyboard        = true;    /* keyboard as pad 1 when no controller is connected */
    bool modern_controls = false;  /* last requested mapping, not a boot override */
    int trigger_deadzone = 0;       /* 0..20 percent; rescale the remaining travel */
    int trigger_curve = 0;          /* 0 linear, 1 gentle, 2 quick */
    int adaptive_triggers = 0; /* DualSense: 0 off, 1 fixed, 2 responsive */
    int adaptive_trigger_strength = 3; /* DualSense strength: 1 low, 2 medium, 3 strong (PAD_ADAPTIVE_STRENGTH) */
    int dualsense_haptics = 0;      /* DualSense: 0 off, 1 light, 2 medium, 3 strong (PAD_DS_HAPTICS) */
    int menu_haptics = 1;           /* a pulse at each step in the F1 page: 0 off, 1 light, 2 medium, 3 strong (PAD_MENU_HAPTICS) */
    bool dualsense_lights = false;  /* DualSense lights as a rev counter in races (PAD_DS_LIGHTS) */
    bool trigger_rumble = false;    /* supported Xbox triggers: existing game motor signals */
    int sdl_rumble = 0;             /* body motors through SDL2: 0 off, 1 the game's level, 2 from the car */
    int free_look = 0;              /* look around with the right stick: 0 off, 1 all around, 2 left and right (GT5P_FREE_LOOK) */
    int right_stick_dpad = 0;       /* 0 off, 1 in_race (RA), 2 always (PAD_RS_DPAD, #90) */
    int speed_hotkey_pad = 0;       /* controller buttons (CELL_PAD_CTRL_*, one or two together) for speed toggle, 0 off (#90) */
    int picture_key = 0x7B;         /* keyboard VK that saves the picture as a PNG (default VK_F12; 0 off, GT5P_PICTURE_KEY) */
    int picture_pad = 0;            /* controller buttons for the same, 0 off (GT5P_PICTURE_PAD) */
    int vr_recenter_key = 0x75;     /* keyboard VK that recenters the seated VR view (default VK_F6; 0 off, GT5P_VR_RECENTER_KEY) */
    int vr_recenter_pad = 0;        /* controller buttons for the same, 0 off (GT5P_VR_RECENTER_PAD) */
    int pit_go_pad = 1 << 12;       /* controller buttons that end a pit stop's refuelling, 0 off (GT5P_PIT_GO_PAD) */
    int ai_driver_pad = 0;          /* controller buttons for the same, 0 off (GT5P_AI_DRIVER_PAD) */
    int rt_light = 0;               /* with ray tracing on the track: 0 the game's painted shade and the rays', 1 only the rays' (RSX_RT_OWN_LIGHT) */
    int ray_tracing_key = 0x73;     /* keyboard VK that turns ray tracing off and on (default VK_F4; 0 off, GT5P_RT_KEY) */
    int ray_tracing_pad = 0;        /* controller buttons for the same, 0 off (GT5P_RT_PAD) */
    int ra_menu_key = 0;            /* keyboard VK that opens and closes the game's adjustments menu in a race, 0 off (GT5P_RA_KEY) */
    int ra_menu_pad = 0;            /* controller buttons for the same, 0 off (GT5P_RA_PAD) */
    int ai_driver_key = 0x76;       /* keyboard VK that hands the car to the game's AI and back (default VK_F7; 0 off) */
    int speed_hotkey_key = 0x71;    /* keyboard VK for speed toggle (default VK_F2 = 0x71; 0 off, #90) */
    int button_prompts   = 0;       /* 0 auto, 1 PlayStation, 2 Xbox, 3 Nintendo, 4 keyboard (gt5p_glyphs.h) */
    bool mouse_pointer   = true;    /* the PC mouse moves the menus' arrow and clicks (gt5p_mouse.cpp, GT5P_MOUSE_POINTER) */

    /* [keyboard]: the key (Windows virtual-key code, 0 none) for each button,
     * in gt5p_keymap.h's order: Cross Circle Square Triangle L1 R1 L2 R2 L3
     * R3 Start Select Up Down Left Right. */
    int keys[16] = { 'Z', 'X', 'A', 'S', 'Q', 'W', '1', '2', 0, 0,
                     0x0D /* Enter */, 0x09 /* Tab */, 0x26, 0x28, 0x25, 0x27 /* arrows */ };

    /* [wheel]: a steering wheel shown to the game as a Logitech G27
     * (ps3recomp libs/hardware/wheel_*.c, docs/wheels.md). */
    bool wheel = true;          /* look for a wheel (PS3_WHEEL=off: never) */
    int wheel_range = 900;      /* degrees the PC wheel turns, lock to lock (PS3_WHEEL_RANGE) */
    int ffb_strength = 80;      /* force feedback strength, 0..100 % (PS3_WHEEL_FFB) */
    bool ffb_invert = false;    /* the game's steering force the other way (PS3_WHEEL_FFB_INVERT) */
    int ffb_springs = 100;      /* spring, damper and friction effects, 0..200 % (PS3_WHEEL_FFB_SPRING) */
    int ffb_min_force = 0;      /* minimum steering force, 0..50 % (PS3_WHEEL_FFB_MIN) */
    bool ffb_pause = true;      /* no forces while F1 is open or the game is in the background (PS3_WHEEL_FFB_MUTE) */
    std::string wheel_preset = "auto"; /* auto, g29, g920, g27, thrustmaster, custom */
    std::string wheel_steer;           /* "" (auto=X) or axis name X..S1 (PS3_WHEEL_STEER) */
    std::string wheel_pedals;          /* "" (auto) or "throttle=Y,brake=RZ,clutch=Z" (PS3_WHEEL_PEDALS) */
    std::string wheel_buttons;         /* "" (auto) or "cross=1,circle=3,..." (PS3_WHEEL_BUTTONS) */
    std::string wheel_aux;             /* "" or "name;name" of extra button devices (PS3_WHEEL_AUX) */

    /* [game] */
    bool skip_movie = false;    /* press through the opening movie (PAD_SKIP_MOVIE) */
    bool smooth_colour = true;  /* 16-bit targets, no dither noise (RSX_HIGH_PRECISION) */
    int anisotropy = 16;        /* 1 (trilinear), 4, 8 or 16: forced anisotropic filtering (RSX_ANISO) */
    bool looser_chase_camera = false; /* RPCS3 Looser Chase Camera patch (GT5_PATCH_LOOSER_CHASE_CAMERA) */
    int chase_cam_damper = 90;        /* chase camera spring damper, 0..300 (vanilla 300) */
    int chase_cam_max_angle = 35;     /* chase camera max rotation angle, 0..100 (vanilla 30) */
    bool cockpit_fov_relative = false; /* cockpit field of view mode: absolute or relative (GT5P_COCKPIT_FOV_MODE) */
    int cockpit_fov_deg = 0;          /* absolute: cockpit view's vertical field of view, 30..100 degrees; 0 = the game's (GT5P_COCKPIT_FOV_DEG) */
    int cockpit_fov_add = 0;          /* relative: degrees added to the game's, -30..60; 0 = the game's (GT5P_COCKPIT_FOV_ADD) */
    bool race_display_own = false;    /* the race display as race_display says (GT5P_HUD) */
    std::string race_display;         /* gt5p_hud_text.h; "" = the game's */
    int seat_height  = 0;             /* driver's seat, centimetres up, -15..25 (GT5P_SEAT_HEIGHT) */
    int seat_forward = 0;             /* centimetres toward the windscreen, -25..25 (GT5P_SEAT_FORWARD) */
    int seat_side    = 0;             /* centimetres to the right, -20..20 (GT5P_SEAT_SIDE) */
    int seat_tilt    = 0;             /* degrees, + looks up, -15..15 (GT5P_SEAT_TILT) */
    int wheel_front  = 0;             /* the front wheels further out, millimetres, -60..120 (GT5P_WHEEL_FRONT) */
    int wheel_rear   = 0;             /* the rear wheels (GT5P_WHEEL_REAR) */
    bool wheel_every_car = false;     /* the other cars too (GT5P_WHEEL_CARS) */
    bool bloom_all_views = false;     /* bloom and lens flares in every view (GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS) */
    bool analogue_dials = false;      /* analogue dials in every view (GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS) */
    bool digital_dials = false;       /* digital dials in every view (GT5_PATCH_DIGITAL_DIALS_IN_ALL_CAMERAS) */
    bool chase_cam_car5 = false;      /* chase view with CAR5's field of view and pitch (GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH) */
    bool unlock_fps = false;          /* RPCS3 Unlock FPS patch (GT5_PATCH_UNLOCK_FPS, 02.11) */
    bool throttle_linearity = false;  /* RPCS3 Accurate Throttle Linearity patch (GT5_PATCH_ACCURATE_THROTTLE_LINEARITY) */
    int unlock_event_rules = 0;       /* event rules the player may change: 0 off, 1 assists, 2 assists and tyres (GT5_PATCH_UNLOCK_EVENT_RULES, #104) */
    std::string player_name;    /* the PS3 user name the game shows; "" = "User" (PS3_USER_NAME) */
    int language = 1;           /* PS3 system language (PS3_SYSTEM_LANG, CELL_SYSUTIL_LANG_*: 1=English, 0=Japanese, 2=French, 3=Spanish, 7=Portuguese, 17=Portuguese BR) */
    bool motion_blur = true;    /* replay motion blur pass (GT5P_MOTION_BLUR=0 disables, #118) */
    bool depth_of_field = true; /* replay/photo defocus pass (GT5P_DEPTH_OF_FIELD=0 disables, #118) */

    /* [audio] */
    int audio_channels = 2;     /* sound output: 2 stereo, 6 (5.1), 8 (7.1), 0 auto (AUDIO_OUTPUT_CHANNELS) */

    /* [performance] */
    int vblank_hz100 = 5994;    /* the vblank clock, in 1/100 Hz: 5994 (console) or 6250 */
    int lane_cores   = 2;       /* SPU render lanes on cores of their own: 0 off, 1 hint, 2 strict */
    bool fifth_spu_lane = false;    /* let the render lists use SPU 3 too (experimental) */
    int frame_cap = 60;         /* 60, or 30: a flip completes on every second vblank (GT5P_FLIP_INTERVAL=2) */
    bool low_end = false;       /* lower the port's own extras for weak PCs (GT5P_LOW_END, src/main.cpp) */

    /* [detail] (live LOD and shadow/pass toggles, src/gt5p_lod.cpp) */
    int  car_detail      = 100; /* 10..400% car LOD switching distance (GT5P_CAR_DETAIL) */
    int  track_detail    = 100; /* 10..400% track LOD switching distance (GT5P_TRACK_DETAIL) */
    bool simplest_models = false; /* GT5 forceRoughestLOD switch (GT5P_SIMPLEST_MODELS) */
    bool car_shadows     = true;  /* draw cars in shadow pass (GT5P_CAR_SHADOWS) */
    bool car_reflections = true;  /* draw cars in reflection pass (GT5P_CAR_REFLECTIONS) */
    int  shadow_dist     = 100; /* 10..100% sun shadow reach (GT5P_SHADOW_DIST) */
    int  shadow_cascades = -1;  /* -1 auto, 0..4 max cascades (GT5P_SHADOW_CASCADES) */
    bool car_shadow_simple = false; /* simplest cars in the shadow pass (GT5P_CAR_SHADOW_SIMPLE) */
    int  light_shadows   = -1;  /* -1 auto, 0..8 extra lights that cast shadows (GT5P_LIGHT_SHADOWS) */
    int  reflect_faces   = 6;   /* car reflection cube faces drawn a frame, 1..6 (GT5P_REFLECT_FACES) */
    int  reflection_scale = 0;  /* that cube's size: 0 automatic, 1 the game's, 2 or 4 times (RSX_REFLECTION_SCALE) */
    int  shadow_scale    = 0;   /* shadow maps: 0 automatic, 1 the game's size, 2 or 4 times (RSX_SHADOW_SCALE) */
    int  smoke_scale     = 0;   /* thick smoke, dust, spray: 0 automatic, 1 the game's size, 2..4 at most (RSX_SMOKE_SCALE) */
    bool crowd           = true;  /* spectators (GT5P_CROWD) */
    int  spray_distance  = 100; /* how far away cars throw up spray, dust, smoke: 100..400 percent (GT5P_SPRAY_DISTANCE) */
    bool window_fx       = true;  /* rain and dirt particles on the cockpit glass (GT5P_WINDOW_FX) */
    bool mirror          = true;  /* the bumper view's rear-view mirror (GT5P_MIRROR) */
    bool auto_detail     = false; /* lower detail while a race misses its frame rate (GT5P_AUTO_DETAIL) */

    /* [debug] */
    int verbose_log = -1;       /* -1 auto (quiet), 0 off, 1 on */
    bool debug_export = false;  /* opt in to bounded recent logs and F3 reports */

    /* [menu] */
    int menu_style = 1;         /* the F1 page: 1 Modern, 0 Original (GT5P_MENU_STYLE) */

    /* [launcher]: read by tourline5.exe, not by the game */
    bool launcher_skip = false; /* start the game right away instead of opening the launcher's window */
};

/* The settings in effect, environment overrides included. Built-in defaults
 * until gt5p_settings_load(). */
const Gt5pSettings& gt5p_settings();

/* The file loaded or created, or "" when none was used. */
const std::string& gt5p_settings_path();

/* Find, parse and apply the file. Call first thing in main(), before anything
 * reads the environment or starts a thread. Never fails: a missing key keeps
 * its default, and a bad file or value is reported on stderr and skipped. */
void gt5p_settings_load();

/* Write `s` to `path` in the commented layout. Returns false on I/O failure.
 * For a settings screen to persist changes; load uses it for the default file. */
bool gt5p_settings_save(const Gt5pSettings& s, const std::string& path);

/* Read the file at `path` into `s` and nothing else: no environment, no new file (the
 * launcher). False when it is missing or not valid. `chosen` says whether it already
 * went through the first-start choice (it has a performance.low_end line). */
bool gt5p_settings_read(const std::string& path, Gt5pSettings& s, bool* chosen = nullptr);

/* True when the graphics card the renderer picks shares the system memory; its name in `name`. */
bool gt5p_built_in_graphics(std::string& name);

/* What "Low-end PC" sets when it is switched on: 1280 x 720, no MSAA, 4x filtering,
 * no smooth colour, no frame generation. Also done once by gt5p_settings_load on a
 * PC with built-in graphics (GT5P_WEAK_PC). */
void gt5p_settings_low_end(Gt5pSettings& s);

/* For the in-game settings page (F1, gt5p_settings_ui.cpp). */

/* The values as the file has them, before environment overrides: what the
 * page edits and saves. Built-in defaults when there is no file. */
const Gt5pSettings& gt5p_settings_file();

/* True when `env_name` (RSX_MSAA, PAD_NO_SDL, GT5P_RESOLUTION, ...) was
 * already set when the file was loaded, so it overrides the file's value. */
bool gt5p_settings_overridden(const char* env_name);

/* False under GT5P_NO_SETTINGS: there is no file to save to. */
bool gt5p_settings_enabled();

/* A usable game.player_name: 1-16 letters, digits, spaces or . - _ ' (F1 > GAME > Player name). */
bool gt5p_player_name_valid(const std::string& v);

/* Save `s` as the file's values (and remember them as such). */
bool gt5p_settings_store(const Gt5pSettings& s);
