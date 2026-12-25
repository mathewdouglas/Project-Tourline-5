#pragma once

/* Live PPU-side LOD and shadow/pass detail control for GT5 (01.04 and 02.11).
 *
 * All addresses are discovered from the loaded guest ELF via RTTI + PPC code
 * patterns (zero hardcoded per-build addresses). When every setting is at its
 * default (100% detail, shadows/reflections on, auto cascades) and probe mode
 * is off, no guest function descriptors are rewritten.
 *
 * Env vars (read at startup; also live-updated from the F1 menu):
 *   GT5P_CAR_DETAIL       10..400 (default 100, percent of car LOD distance)
 *   GT5P_TRACK_DETAIL     10..400 (default 100, percent of track LOD distance)
 *   GT5P_SIMPLEST_MODELS  0/1     (default 0, GT5 forceRoughestLOD switch)
 *   GT5P_CAR_SHADOWS      0/1     (default 1, draw cars in shadow pass)
 *   GT5P_CAR_REFLECTIONS  0/1     (default 1, draw cars in reflection pass)
 *   GT5P_SHADOW_DIST      10..100 (default 100, percent of sun shadow far dist)
 *   GT5P_SHADOW_CASCADES  -1..4   (default -1 = Auto; 0..4 caps splitCount)
 *   GT5P_CAR_SHADOW_SIMPLE 0/1    (default 0, simplest car models in the sun shadow only)
 *   GT5P_LIGHT_SHADOWS    -1..64  (default -1 = Auto; caps the extra lights that cast shadows)
 *   GT5P_CROWD            0/1     (default 1, draw the spectators)
 *   GT5P_WINDOW_FX        0/1     (default 1, rain and dirt particles on the cockpit glass)
 *   GT5P_MIRROR           0/1     (default 1, the rear-view mirror of the bumper view)
 *   GT5P_MIRROR_DETAIL    10..100 (default 40, percent of the LOD distances of cars and track
 *                                  in the mirror's own pass; 100 = as the game does. "40,3" follows GT5P_AB)
 *   GT5P_REFLECT_DETAIL   10..100 (default 100, the same for the faces of the car reflection cube; 40 gave no gain)
 *   GT5P_LOD_PROBE        0/1     (default 0, diagnostic logging every 600 calls)
 *
 * Two layers: the player's settings (gt5p_lod_apply) and automatic detail's
 * caps (gt5p_lod_set_caps, src/gt5p_autodetail.cpp). The game draws the lower
 * detail of the two, so a cap never raises what the player has lowered.
 */

struct Gt5pLodConfig {
    int  car_detail      = 100;  /* 10..400% */
    int  track_detail    = 100;  /* 10..400% */
    bool simplest_models = false;
    bool car_shadows     = true;
    bool car_reflections = true;
    int  shadow_dist     = 100;  /* 10..100% */
    int  shadow_cascades = -1;   /* -1 = Auto, 0..4 */
    bool car_shadow_simple = false; /* the cars' simplest models in the shadow pass */
    int  light_shadows   = -1;   /* -1 = Auto, else at most this many */
    bool crowd           = true;
    bool window_fx       = true;
    bool mirror          = true;
};

/* Discover LOD/environment targets in the loaded guest ELF and apply env/initial
 * config. Call once after load_elf_into_vm() and ppu_recomp_register(). */
void gt5p_lod_init(void);

/* Live-update LOD settings (safe to call from the F1 settings UI thread mid-race). */
void gt5p_lod_apply(const Gt5pLodConfig& cfg);

/* Automatic detail's caps, over the player's settings. Defaults = no caps. */
void gt5p_lod_set_caps(const Gt5pLodConfig& caps);

/* The cars' simplest models in the sun shadow while rays draw it (src/gt5p_rt_save.cpp). */
void gt5p_lod_rt_shadow(bool simple);

/* Read back the player's settings, without the caps. */
Gt5pLodConfig gt5p_lod_current(void);

/* Car render calls so far (counted only while a car setting or cap is active). */
unsigned gt5p_lod_car_draws(void);
