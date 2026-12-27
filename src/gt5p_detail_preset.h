/* The detail rows set together (F1 > DETAIL > Detail preset, and the launcher).
 * 0 is the defaults of Gt5pSettings: the game's own. */
#pragma once
#include "gt5p_settings.h"

struct Gt5pDetailPreset {
    int car, track, shadow_dist, cascades, lights, faces;
    bool simple_shadow, reflections, shadows, crowd, window_fx;
};
inline constexpr Gt5pDetailPreset kGt5pDetailPresets[] = {
    { 100, 100, 100, -1, -1, 6, false, true,  true,  true,  true },
    {  70, 100, 100, -1,  2, 2, true,  true,  true,  true,  true },
    {  50,  60,  60,  2,  1, 1, true,  true,  true,  true,  false },
    {  35,  35,  50,  2,  1, 1, true,  false, false, false, false },
};
/* The preset these settings are, or -1. */
inline int gt5p_detail_preset_of(const Gt5pSettings& s)
{
    int i = 0;
    for (const Gt5pDetailPreset& p : kGt5pDetailPresets) {
        if (!s.simplest_models && s.car_detail == p.car && s.track_detail == p.track &&
            s.shadow_dist == p.shadow_dist && s.shadow_cascades == p.cascades && s.light_shadows == p.lights &&
            s.reflect_faces == p.faces && s.car_shadow_simple == p.simple_shadow &&
            s.car_reflections == p.reflections && s.car_shadows == p.shadows && s.crowd == p.crowd &&
            s.window_fx == p.window_fx) return i;
        i++;
    }
    return -1;
}
inline void gt5p_detail_preset_set(Gt5pSettings& s, int v)
{
    const Gt5pDetailPreset& p = kGt5pDetailPresets[v < 0 ? 0 : v];   /* past Custom comes Game again */
    s.simplest_models = false;
    s.car_detail = p.car; s.track_detail = p.track; s.shadow_dist = p.shadow_dist;
    s.shadow_cascades = p.cascades; s.light_shadows = p.lights; s.reflect_faces = p.faces;
    s.car_shadow_simple = p.simple_shadow; s.car_reflections = p.reflections; s.car_shadows = p.shadows;
    s.crowd = p.crowd; s.window_fx = p.window_fx;
}
