#pragma once
/* OpenXR VR integration for Gran Turismo 5 (opt-in: GT5P_VR=1).
 *
 * Hooks PDIScene::CameraParallaxAdapter (slots 2 & 3) to inject OpenXR
 * asymmetric per-eye projection and 6DoF head tracking into GT5's native
 * dual-eye stereo render loop (CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING).
 * See docs/plan-vr.md. */

bool gt5p_vr_enabled();
void gt5p_vr_configure_env();
void gt5p_vr_install();
void gt5p_vr_tick();
void gt5p_vr_recenter();
