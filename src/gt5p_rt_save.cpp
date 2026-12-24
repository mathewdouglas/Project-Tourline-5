/* With ray tracing the game still draws what the rays replace: all six faces of the car reflection cube and
 * every car's full model in the sun's shadow map, each with its own scene walk, SPU jobs and draws. While the
 * renderer says that a race's frames are traced (g_rsx_rt_takes, rsx_rt_dxr.h):
 *   - reflections traced: two cube faces a frame. GT5's cube is then left on glass and wheels only.
 *   - sun traced: the cars' simplest models in the shadow map. It is then seen in the rear mirror, and under
 *     the traced shadows.
 * Both end with the first few frames that are not traced, and outside races.
 *
 * GT5P_RT_SAVE=1 (default)  as above;  0: the game draws all of it, as before
 *             =3            follows GT5P_AB (gt5p_ab.cpp), to compare in one race
 * GT5P_RT_SAVE_FACES=<1..6> faces a frame (2)
 */
#include <cstdio>
#include <cstdlib>

#include "gt5p_lod.h"
#include "gt5p_reflect.h"

extern "C" volatile long g_rsx_rt_takes;            /* rsx_rt_dxr.h */
extern "C" volatile int g_ps3_ab;                   /* spu_coherency.c: the state of a GT5P_AB test */
extern "C" int gt5p_patches_in_race(void);          /* gt5p_patches.cpp */

namespace {
constexpr int kStart = 60;      /* traced this many times in a row before anything is left out */
constexpr int kLost  = 8;       /* pictures without a traced frame (a pause, a lost pass): all back */
int s_mode = -1, s_faces = 2;
long s_last;
int s_quiet, s_streak[2];
int s_now;
}

/* Once per picture shown, on the present thread. */
extern "C" void gt5p_rt_save_frame(void)
{
    if (s_mode < 0) {
        const char* e = getenv("GT5P_RT_SAVE");
        s_mode = e && *e ? atoi(e) : 1;
        if (const char* f = getenv("GT5P_RT_SAVE_FACES")) { const int v = atoi(f); s_faces = v < 1 ? 1 : v > 6 ? 6 : v; }
    }
    if (!s_mode) return;
    const long takes = g_rsx_rt_takes;
    if (takes == s_last) { if (s_quiet < kLost) s_quiet++; }
    else {
        s_quiet = 0;
        for (int b = 0; b < 2; b++) s_streak[b] = (takes >> b & 1) ? s_streak[b] + (s_streak[b] < kStart) : 0;
    }
    s_last = takes;
    if (s_quiet >= kLost || !gt5p_patches_in_race()) s_streak[0] = s_streak[1] = 0;
    int want = (s_streak[0] >= kStart ? 1 : 0) | (s_streak[1] >= kStart ? 2 : 0);
    if (s_mode == 3 && !g_ps3_ab) want = 0;
    if (want == s_now) return;
    static int said;
    if (said < 12) {
        said++;
        fprintf(stderr, "[rt-save] %s car models in the game's shadow map, %d reflection faces a frame\n",
                want & 1 ? "simple" : "full", want & 2 ? s_faces : 6);
    }
    if ((want ^ s_now) & 1) gt5p_lod_rt_shadow((want & 1) != 0);
    if ((want ^ s_now) & 2) gt5p_reflect_rt_faces(want & 2 ? s_faces : 6);
    s_now = want;
}
