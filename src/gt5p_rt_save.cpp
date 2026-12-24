/* With ray tracing the game still draws what the rays replace: all six faces of the car reflection cube and
 * every car's full model in the sun's shadow map, each with its own scene walk, SPU jobs and draws. While the
 * renderer says that a race's frames are traced (g_rsx_rt_takes, rsx_rt_dxr.h):
 *   - reflections traced: two cube faces a frame. GT5's cube is then left on glass and wheels only.
 *   - sun traced: the cars' simplest models in the shadow map. It is then seen in the rear mirror, and under
 *     the traced shadows.
 * Both end with the first few frames that are not traced, and outside races.
 *
 * GT5P_RT_SAVE=1 (default)  as above;  0: the game draws all of it, as before
 *             =3            on and off every 5 seconds, to compare in one run; logs the pictures a second and
 *                           the process's CPU time a picture of each stretch, without its first second
 * GT5P_RT_SAVE_FACES=<1..6> faces a frame (2)
 */
#include <cstdio>
#include <cstdlib>

#include "gt5p_lod.h"
#include "gt5p_reflect.h"

#ifdef GT5P_RT_SAVE_TEST
extern double g_test_now;                   /* scripts/test/rt_save.py */
static double now_s(void) { return g_test_now; }
static double cpu_s(void) { return 0; }
#else
#include <chrono>
#include <windows.h>
static double now_s(void)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static double cpu_s(void)
{
    FILETIME a, b, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return 0;
    auto t = [](const FILETIME& f) { return (double)(((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime) * 1e-7; };
    return t(k) + t(u);
}
#endif

extern "C" volatile long g_rsx_rt_takes;            /* rsx_rt_dxr.h */
extern "C" int gt5p_patches_in_race(void);          /* gt5p_patches.cpp */

namespace {
constexpr int kStart = 60;      /* traced this many times in a row before anything is left out */
constexpr int kLost  = 8;       /* pictures without a traced frame (a pause, a lost pass): all back */
int s_mode = -1, s_faces = 2;
long s_last;
int s_quiet, s_streak[2];
int s_now;

/* =3: what each stretch gave */
double s_t0, s_c0;
int    s_pics;
void compare_tick(void)
{
    if (s_now < 0) return;
    const double t = now_s();
    if (s_t0 > t) return;                                   /* the first second after a change */
    if (!s_pics++) { s_t0 = t; s_c0 = cpu_s(); }
}
void compare_end(void)
{
    const double t = now_s(), n = s_pics - 1;
    if (n > 30 && t - s_t0 > 2.0)
        fprintf(stderr, "[rt-save] was %d: %.2f fps, %.2f ms CPU a picture (%.0f pictures)\n",
                s_now, n / (t - s_t0), (cpu_s() - s_c0) * 1000.0 / n, n);
    s_pics = 0;
    s_t0 = t + 1.0;
}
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
    if (s_mode == 3 && ((long long)(now_s() / 5.0) & 1)) want = 0;
    if (s_mode == 3) compare_tick();
    if (want == s_now) return;
    if (s_mode == 3) compare_end();
    static int said;
    if (s_mode == 3 || said < 12) {
        said++;
        fprintf(stderr, "[rt-save] %.2f s: %s car models in the game's shadow map, %d reflection faces a frame\n",
                now_s(), want & 1 ? "simple" : "full", want & 2 ? s_faces : 6);
    }
    if ((want ^ s_now) & 1) gt5p_lod_rt_shadow((want & 1) != 0);
    if ((want ^ s_now) & 2) gt5p_reflect_rt_faces(want & 2 ? s_faces : 6);
    s_now = want;
}
