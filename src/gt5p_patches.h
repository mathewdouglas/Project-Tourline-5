#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Runtime-guarded PPU instruction patch switches (default 0 = vanilla).
 * Referenced directly by lifted PPU chunks when built with --insn-patches. */
extern int g_gt5_patch_looser_chase_camera;
extern int g_gt5_patch_disable_dithering;
extern int g_gt5_patch_enable_bloom_and_lens_flares_in_all_cameras;
extern int g_gt5_patch_chase_camera_car5_fov_and_pitch;
extern int g_gt5_patch_analogue_dials_in_all_cameras;
extern int g_gt5_patch_digital_dials_in_all_cameras;      /* wins over the one above */
extern int g_gt5_patch_use_2x_msaa_in_720p_mode;
extern int g_gt5_patch_unlock_fps;
extern int g_gt5_patch_accurate_throttle_linearity;
extern int g_gt5_patch_unlock_event_rules;

/* Call once after ELF load in main(). Reads settings + GT5_PATCH_* env vars
 * and writes any enabled boot-time data/BSS patches into guest memory. */
void gt5p_patches_apply_boot(void);

/* Live toggle and tuning for Looser Chase Camera (F1 > GAME or boot).
 * Writes the target's chase-camera BSS float vectors immediately; disabling
 * restores the vanilla values (damper 300, max angle 30). */
void gt5p_patches_apply_chase_cam(bool enabled, int damper, int max_angle);

/* True when the compiled target has a measured chase-camera BSS address. */
bool gt5p_patches_has_chase_cam(void);

/* Live toggle for Unlock FPS (issue #53, 01.04 & 02.11). Active during races
 * so menus keep native 30/60 Hz animation pacing without flicker. */
void gt5p_patches_apply_unlock_fps(bool enabled);
void gt5p_patches_set_in_race(int in_race);
bool gt5p_patches_has_unlock_fps(void);

/* Live toggle for Accurate Throttle Linearity (RPCS3 patch, 01.04 & 02.11). */
void gt5p_patches_apply_throttle_linearity(bool enabled);
bool gt5p_patches_has_throttle_linearity(void);

/* Live level for Unlock Event Rules (issue #104): 0 off, 1 driving assists,
 * 2 assists and tyres. Applies to events the game reads afterwards. */
void gt5p_patches_apply_event_rules(int level);
bool gt5p_patches_has_event_rules(void);

/* Live toggles for replay motion blur (SceneMotionBlurRenderer) and depth of
 * field (DefocusEffectRenderer) (issue #118, 01.04 & 02.11). Installed via
 * ppu_register_function() after ppu_recomp_register(). */
void gt5p_patches_install_postfx(void);
void gt5p_patches_set_motion_blur(bool enabled);
void gt5p_patches_set_depth_of_field(bool enabled);
bool gt5p_patches_has_postfx(void);

#ifdef __cplusplus
}
#endif
