#pragma once
/* Cockpit view field of view (src/gt5p_cockpit_fov.cpp; ported from gt5-recomp, MIT). */

/* Absolute: vertical degrees, top to bottom. Relative: degrees added to the game's.
 * In both, 0 = the game's own. */
#define GT5P_COCKPIT_FOV_MIN 30
#define GT5P_COCKPIT_FOV_MAX 100
#define GT5P_COCKPIT_FOV_ADD_MIN (-30)
#define GT5P_COCKPIT_FOV_ADD_MAX 60

void gt5p_cockpit_fov_install();
/* Whether this executable's in-car camera was found and verified. */
bool gt5p_cockpit_fov_available();
/* All live. The mode picks which of the two values is used. */
void gt5p_cockpit_fov_set_relative(bool relative);
void gt5p_cockpit_fov_set_deg(int degrees);
void gt5p_cockpit_fov_set_add(int degrees);
