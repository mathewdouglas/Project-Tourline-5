#pragma once
/* OpenXR VR integration for Gran Turismo 5 (opt-in: GT5P_VR=1).
 *
 * Hooks PDIScene::CameraParallaxAdapter (slots 2 & 3) to inject OpenXR
 * asymmetric per-eye projection, 6DoF head tracking, and cockpit horizon lock
 * into GT5's native dual-eye stereo render loop.
 * See docs/plan-vr.md. */

bool gt5p_vr_enabled();
void gt5p_vr_configure_env();
void gt5p_vr_install();
void gt5p_vr_tick();
void gt5p_vr_recenter();

/* Live tuning controls (safe to call from the F1 settings page). */
void gt5p_vr_set_menu_mode(int mode);     /* 0=stereo, 1=floating in menus, 2=floating in 2D only */
void gt5p_vr_set_mirror_mode(int mode);   /* 0=left, 1=right, 2=both, 3=off */
void gt5p_vr_set_horizon_lock(int pct);   /* 0..100 percent */
void gt5p_vr_set_world_scale(int pct);    /* 70..130 percent */
void gt5p_vr_set_cockpit_driver(int mode); /* 0=as the game, 1=hide driver, 2=hide helmet */
void gt5p_vr_set_sharpen(int pct);        /* 0..100 percent contrast-adaptive sharpening */

/* Optional cockpit frustum-cull head yaw alignment (GT5P_VR_CULL_HEAD=1).
 * Shared with gt5p_free_look.cpp's GTCamera::CameraOnboard::update hook. */
bool  gt5p_vr_cull_head_enabled();
float gt5p_vr_cull_yaw();
void  gt5p_vr_note_cull_yaw(float yaw);

/* Deterministic in-race 2D HUD pass bracketing (called by mRenderContextPS3::render
 * hook in gt5p_mouse.cpp; GT5P_VR_HUD_HOOK=0 disables). */
int   gt5p_vr_hud_begin();
void  gt5p_vr_hud_end();

/* Exact stereo outer-loop pose latch (called once per eye pass from
 * gt5p_camera_picture at 0x00186634 [v211] / 0x00186BC8 [v104];
 * GT5P_VR_LOOP_LATCH=0 restores legacy eye-mask heuristic). */
void  gt5p_vr_on_camera_picture(int eye_index);
