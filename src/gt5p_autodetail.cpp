/* Automatic detail: hold the frame rate by giving up the least visible detail.
 *
 * Looks at the game's own frames (not generated ones) in half-second windows
 * while a race is loaded. Behind the display's beat for a second: one step
 * down kSteps, two when far behind. On the beat for a while: one step back up;
 * if that step fails within a few seconds it is taken down again and the next
 * try waits twice as long, so the picture settles instead of swinging.
 * The CPUs' load says it earlier: frames were only missed with more than 87% of them
 * in use, and the load rose one to three seconds before the first one. So from there
 * on it steps down while the frame rate still holds (GT5P_AUTO_DETAIL_EARLY=0: only
 * after a miss), as many steps as the load asks for.
 * When the graphics card is what the race waits for and an upscaler is on, the scene is
 * drawn one upscaler mode smaller instead, down to Performance, and the player's own
 * mode comes back when there is clear room (GT5P_AUTO_DETAIL_SCALE=0: not).
 * If even the lowest step does not raise the frame rate, all are undone:
 * something else is the limit, and simpler cars would be for nothing.
 *
 * The steps are caps over the player's own settings (gt5p_lod_set_caps,
 * gt5p_reflect_cap_faces): whatever the player has set lower stays. Nothing
 * here changes a setting, the cars in the race or anything the simulation
 * reads. The idea of such a ladder, and of try-and-wait for the way back, is
 * from gt5-recomp's gt5_governor.cpp (MIT, third_party_notices/).
 *
 *   GT5P_AUTO_DETAIL=0|1        off / on
 *   GT5P_AUTO_DETAIL_MAX=N      deepest step (default: all)
 *   GT5P_AUTO_DETAIL_HOLD=N     hold step N, for measuring one step
 *   GT5P_AUTO_DETAIL_START=N    every session's first race starts at step N (0 = as
 *                               in the first version). Default: where the last race
 *                               was after 20 s, kept in gt5p_autodetail.txt beside
 *                               the settings; without that, a guess by CPU count
 *   GT5P_AUTO_DETAIL_TARGET=N   frames a second to hold (default: the display
 *                               beat, 59.94, or half of it with the 30 cap)
 *   GT5P_AUTO_DETAIL_LADDER=1   the steps, and the tries back up, as before 0.8.11
 *   GT5P_AUTO_DETAIL_SCALE=0    never draws smaller than the upscaler mode chosen; 3: another mode
 *                               every 4 s, for tests
 *   GT5P_AUTO_DETAIL_EARLY=0    no step down before a frame is missed
 *   GT5P_AUTO_DETAIL_LOG=1      each half second: step, frame rate, how busy the CPUs are
 *   GT5P_AUTO_DETAIL_MONITOR=0  hold 59.94 on a slower monitor too. Default: with
 *                               vsync a 50 Hz monitor's 50 is all there is to hold
 */
#include "gt5p_autodetail.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <windows.h>
#include <intrin.h>

#include "gt5p_lod.h"
#include "gt5p_reflect.h"

extern "C" int gt5p_flip_interval(void);      /* gt5p_present.cpp */
extern "C" int gt5p_patches_in_race(void);    /* gt5p_patches.cpp */
extern "C" int gt5p_game_frame_interval(void);
extern "C" double rsx_d3d12_monitor_cap(void);  /* rsx_d3d12_backend.c */
extern "C" int rsx_d3d12_scale_drops(void);     /* d3d12/upscale.inc */
extern "C" double rsx_d3d12_scale_pixels(int drop);
extern "C" void rsx_d3d12_set_scale_drop(int drop);
extern "C" volatile double g_rsx_gpu_ms_last;
extern "C" int gt5p_timing_asked(void);        /* gt5p_guest_timing.cpp */

#ifdef GT5P_AUTODETAIL_TEST
extern double g_test_now, g_test_busy;  /* scripts/test/auto_detail.py */
#endif

namespace {

struct Step {
    const char* what;
    int  work;                /* percent of the full detail's CPU work (crowded Monza, 2026-12-30) */
    int  car, track;          /* percent */
    int  shadow_dist;         /* percent */
    int  cascades;            /* -1 = the game's */
    int  lights;              /* -1 = the game's */
    int  faces;               /* reflection cube faces a frame */
    bool simple_shadow, crowd, window_fx, reflections, mirror, car_shadows;
};

/* Least visible for its gain first; every step keeps what the one above gave up. The cars'
 * models come before everything else: at a third of their distance they save three times
 * what all shadows, reflections, crowd and scenery steps do together, and can hardly be seen.
 * Next is the mirror: 6%, where shadow layers, lamps, window effects and distance give 0 to 2 each. */
const Step kSteps[] = {
    {"your own detail",                     100, 100, 100, 100, -1, -1, 6, false, true,  true,  true,  true,  true},
    {"far cars simpler",                     94,  50, 100, 100, -1, -1, 6, false, true,  true,  true,  true,  true},
    {"far cars simpler still",               88,  40, 100, 100, -1,  2, 3, false, true,  true,  true,  true,  true},
    {"cars simpler from the middle distance", 83, 33, 100, 100, -1,  2, 3, false, true,  true,  true,  true,  true},
    {"cars simpler, shadows shorter",        77,  25,  60,  75, -1,  1, 2, true,  true,  false, true,  true,  true},
    {"no mirror in the bumper view",         70,  25,  60,  75, -1,  1, 2, true,  true,  false, true,  false, true},
    {"no crowd, no cars in reflections",     66,  20,  40,  50,  2,  0, 1, true,  false, false, false, false, true},
    {"the lowest: no car shadows",           56,  15,  25,  30,  1,  0, 1, true,  false, false, false, false, false},
};
constexpr int kN = (int)(sizeof kSteps / sizeof kSteps[0]);
/* GT5P_AUTO_DETAIL_LADDER=1: up to 0.8.10. */
const Step kStepsOld[] = {
    {"your own detail",                     100, 100, 100, 100, -1, -1, 6, false, true,  true,  true,  true,  true},
    {"simple cars in shadows, far cars simpler", 96, 70, 100, 100, -1, 2, 3, true, true, true,  true,  true,  true},
    {"far cars and shadows shorter",         92,  50,  80,  75, -1,  1, 2, true,  true,  true,  true,  true,  true},
    {"two shadow layers, scenery simpler",   82,  40,  60,  60,  2,  1, 2, true,  true,  false, true,  true,  true},
    {"no crowd, reflections once in six",    78,  35,  50,  50,  2,  1, 1, true,  false, false, true,  true,  true},
    {"no cars in reflections",               74,  30,  40,  50,  2,  0, 1, true,  false, false, false, true,  true},
    {"no mirror in the bumper view",         68,  25,  35,  50,  2,  0, 1, true,  false, false, false, false, true},
    {"the lowest: no car shadows",           56,  15,  25,  30,  1,  0, 1, true,  false, false, false, false, false},
};
static_assert(sizeof kStepsOld == sizeof kSteps);

constexpr double kWindow    = 0.5;    /* seconds */
constexpr double kBehind    = 0.975;  /* share of the beat, over a second and in its newer half */
constexpr double kFar       = 0.92;   /* two steps at once: the cap hides how far behind a frame is */
constexpr double kSteady    = 0.985;  /* over kSteadyFor windows */
constexpr int    kSteadyFor = 8;
constexpr double kSettle    = 1.0;    /* after a step down, before the next look */
constexpr double kUpWait    = 12.0;   /* first try back; doubles with each failure */
constexpr double kUpWaitMax = 240.0;
constexpr double kFailIn    = 6.0;    /* a step down this soon after one up: that try failed */
constexpr double kStall     = 90.0;   /* no steps down for this long after a run that did not help */
constexpr double kGain      = 0.03;   /* what all the steps must have won, in share of the beat */
constexpr double kLearnAt   = 20.0;   /* the step this long into a race is where the next one starts */
constexpr double kFull      = 0.87;   /* share of the CPUs in use, over a second, from where frames get lost (2, 3 and 4 cores, 2026-12-30) */
constexpr double kAim       = 0.84;   /* a run of steps down goes on until the load should be here */
constexpr double kRoom      = 0.80;   /* a try back up needs it to stay below this */
constexpr int    kMostSteps = 3;      /* at once; a race's first second is slow for other reasons too */
constexpr double kJudge     = 4.0;    /* at the lowest step this long before saying it did not help */

std::atomic<bool> s_on{false};
std::atomic<int>  s_step{0};
const Step* s_steps = kSteps;
bool   s_log = false, s_early = true, s_scale = true, s_scale_test = false;
int    s_max = kN - 1, s_hold = -1, s_applied = 0;
bool   s_remember = true;
int    s_saved = -1;         /* what the file says */
std::string s_file;
double s_target = 0.0;
bool   s_monitor = true;
bool   s_vr_unlock = false;

#ifdef GT5P_AUTODETAIL_TEST
double now_s() { return ::g_test_now; }
#else
double now_s()
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}
#endif

/* All below: the presenting thread only. */
struct State {
    double win_t0 = 0, last = 0;
    int    frames = 0;
    double share[kSteadyFor] = {};
    int    n = 0;
    double last_change = 0, up_at = 0, up_wait = kUpWait, stall_until = 0;
    int    run_from = -1;       /* the step before the current run of steps down */
    double run_share = 0;
    int    learned = 0;         /* where the next race starts */
    int    start = 0;           /* this race's first step */
    double race = 0;            /* seconds of this race so far, at the game's full rate */
    double busy = 0;            /* share of the CPUs' time this process used in the last window; 0 = unknown */
    double busy2 = 0;           /* and the one before */
    double gpu_sum = 0;         /* the graphics card's ms a picture: this window's sum so far, */
    double gpu = 0, gpu2 = 0;   /* and as a share of a picture's time in the last two */
    int    drop = 0, drop_learned = 0;
    double drop_at = 0, drop_up_at = 0, drop_wait = 12.0;
} st;

/* The share of the CPUs this process may use that it did use since the last call. */
#ifdef GT5P_AUTODETAIL_TEST
double busy_share() { return ::g_test_busy; }
#else
double busy_share()
{
    static unsigned long long cyc0 = 0, tsc0 = 0;
    static int cpus = 0;
    if (!cpus) {
        DWORD_PTR mine = 0, all = 0;
        if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &all)) for (; mine; mine &= mine - 1) cpus++;
        if (!cpus) cpus = 1;
    }
    ULONG64 cyc = 0;
    if (!QueryProcessCycleTime(GetCurrentProcess(), &cyc)) return 0;
    const unsigned long long tsc = __rdtsc();
    const double r = tsc0 && tsc > tsc0 ? (double)(cyc - cyc0) / ((double)(tsc - tsc0) * cpus) : 0;
    cyc0 = cyc; tsc0 = tsc;
    return r;
}
#endif

/* Does the step give up anything the player's own settings have not given up already? With the
 * Handheld preset the first steps are empty, and each would cost a second of a slow race. */
bool lowers(int step)
{
    const Step& s = s_steps[step];
    if (!step) return false;
    if (s_steps == kStepsOld) return true;
    const Gt5pLodConfig p = gt5p_lod_current();
    auto cap = [](int mine, int theirs) { return mine >= 0 && (theirs < 0 || mine < theirs); };
    return (s.car < 100 && s.car < p.car_detail && !p.simplest_models) || (s.track < 100 && s.track < p.track_detail && !p.simplest_models) ||
           s.shadow_dist < p.shadow_dist || cap(s.cascades, p.shadow_cascades) || cap(s.lights, p.light_shadows) ||
           (!s.crowd && p.crowd) || (!s.reflections && p.car_reflections) || (!s.mirror && p.mirror) || (!s.car_shadows && p.car_shadows);
}
int down_from(int step, int by)
{
    step += by;
    while (step < s_max && !lowers(step)) step++;
    return step > s_max ? s_max : step;
}
int up_from(int step) { return step > 1 && lowers(step - 1) ? step - 1 : 0; }

/* Would the CPUs still keep up one step higher? Work grows by the steps' known ratio. */
bool room_above()
{
    if (s_steps == kStepsOld || st.busy <= 0 || !s_applied) return true;
    return (st.busy > st.busy2 ? st.busy : st.busy2) * s_steps[s_applied - 1].work / s_steps[s_applied].work <= kRoom;
}
/* The step that should bring `load` (of the CPUs, for the full frame rate) down to kAim. */
int enough(double load)
{
    int n = down_from(s_applied, 1);
    while (n < s_max && n < s_applied + kMostSteps && load * s_steps[n].work / s_steps[s_applied].work > kAim) n = down_from(n, 1);
    return n;
}

/* A PC that has not raced yet starts where PCs of its size ended up (crowded Monza,
 * 2026-12-24): the steps down in the first seconds are the slowest part of a race. */
int first_guess()
{
    DWORD_PTR mine = 0, all = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) || !mine) return 0;
    int n = 0;
    for (; mine; mine &= mine - 1) n++;
    const DWORD total = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if ((int)total > n && all == mine) n = (int)total;
    return n <= 4 ? 5 : n <= 8 ? 3 : 0;
}

void load_start()
{
    int v = -1;
    if (!s_file.empty())
        if (FILE* f = fopen(s_file.c_str(), "r")) { if (fscanf(f, "step %d", &v) != 1) v = -1; fclose(f); }
    if (v >= 0 && v < kN) st.learned = s_saved = v;
    else st.learned = first_guess();
}

void save_start()
{
    if (!s_remember || s_file.empty() || st.learned == s_saved) return;
    s_saved = st.learned;
    if (FILE* f = fopen(s_file.c_str(), "w")) {
        fprintf(f, "step %d\n# Where automatic detail starts the next race (0 = your own detail). Safe to delete.\n", s_saved);
        fclose(f);
    }
}

void apply(int step, double t, double share)
{
    const Step& s = s_steps[step];
    Gt5pLodConfig c;
    c.car_detail = s.car; c.track_detail = s.track; c.shadow_dist = s.shadow_dist;
    c.shadow_cascades = s.cascades; c.light_shadows = s.lights;
    c.car_shadow_simple = s.simple_shadow; c.crowd = s.crowd; c.window_fx = s.window_fx;
    c.car_reflections = s.reflections; c.car_shadows = s.car_shadows; c.mirror = s.mirror;
    gt5p_lod_set_caps(c);
    gt5p_reflect_cap_faces(s.faces);
    if (step != s_applied)
        fprintf(stderr, "[auto-detail] step %d -> %d: %s (%.0f%% of the frame rate)\n",
                s_applied, step, s.what, share * 100.0);
    s_applied = step;
    s_step.store(step, std::memory_order_relaxed);
    st.last_change = t;
    st.n = 0;
}

void set_drop(int drop, double t, const char* why)
{
    fprintf(stderr, "[auto-detail] scene %d mode%s smaller than chosen (%s; graphics card %.0f%%)\n",
            drop, drop == 1 ? "" : "s", why, 50.0 * (st.gpu + st.gpu2));
    st.drop = drop; st.drop_at = t; st.n = 0;
    rsx_d3d12_set_scale_drop(drop);
}
/* The graphics card's side of it. True when it changed something. */
bool scale_window(double t, double share)
{
    const int most = s_scale ? rsx_d3d12_scale_drops() : 0;
    if (st.drop > most) { set_drop(most, t, "another mode"); return true; }
    if (s_scale_test) {
        if (most && t - st.drop_at >= 4.0) set_drop((st.drop + 1) % (most + 1), t, "test");
        return false;
    }
    if (!most || st.gpu <= 0 || st.gpu2 <= 0 || st.n < 2) return false;
    const double load = 0.5 * (st.gpu + st.gpu2);
    const bool behind = share < kBehind && 0.5 * (st.share[0] + st.share[1]) < kBehind;
    /* Its time includes waiting for the picture's second part, so a miss is only its own when the CPUs are not full. */
    if (st.drop < most && t - st.drop_at >= kSettle &&
        ((behind && load > 0.88 && 0.5 * (st.busy + st.busy2) < kFull) || (s_early && load > 0.96 && st.gpu > 0.94))) {
        if (st.drop_up_at > 0 && t - st.drop_up_at < 10.0) st.drop_wait = st.drop_wait * 2 > kUpWaitMax ? kUpWaitMax : st.drop_wait * 2;
        st.drop_up_at = 0;
        set_drop(st.drop + 1, t, behind ? "frames missed" : "nearly full");
        return true;
    }
    if (!st.drop || st.n < kSteadyFor || t - st.drop_at < st.drop_wait) return false;
    if (load * rsx_d3d12_scale_pixels(st.drop - 1) / rsx_d3d12_scale_pixels(st.drop) > 0.85) return false;
    set_drop(st.drop - 1, t, "room again");
    st.drop_up_at = t;
    return true;
}

void window(double t, double share)
{
    for (int i = kSteadyFor - 1; i > 0; i--) st.share[i] = st.share[i - 1];
    st.share[0] = share;
    if (st.n < kSteadyFor) st.n++;
    if (scale_window(t, share)) return;
    if (st.n < 2) return;
    const double last2 = 0.5 * (st.share[0] + st.share[1]);

    if (last2 < kBehind && share < kBehind && t >= st.stall_until) {
        if (t - st.last_change < kSettle) return;
        if (st.up_at > 0 && t - st.up_at < kFailIn && s_applied < s_max) {      /* the try back failed */
            st.up_wait = st.up_wait * 2 > kUpWaitMax ? kUpWaitMax : st.up_wait * 2;
            st.up_at = 0;
            st.run_from = -1;
            apply(down_from(s_applied, 1), t, last2);
            return;
        }
        /* Judged at the lowest step only: a few steps can be eaten up by the scene getting
         * heavier at the same time, which in the first races looked like "no help". */
        const bool all = st.run_from > 0 && st.run_from == st.start;     /* a race begun part of the way down */
        if (st.run_from >= 0 && s_applied >= s_max && s_applied - st.run_from >= (all ? 1 : 3) &&
            last2 < st.run_share + kGain) {
            if (t - st.last_change < kJudge) return;
            const int back = all ? 0 : st.run_from;
            fprintf(stderr, "[auto-detail] simpler detail did not help (%.0f%% then, %.0f%% now): given back\n",
                    st.run_share * 100.0, last2 * 100.0);
            st.run_from = -1;
            st.stall_until = t + kStall;
            apply(back, t, last2);
            return;
        }
        if (s_applied >= s_max) return;
        if (st.run_from < 0) { st.run_from = s_applied; st.run_share = last2; }
        const double load = 0.5 * (st.busy + st.busy2) / (last2 > 0.5 ? last2 : 0.5);
        int next = down_from(s_applied, last2 < kFar ? 2 : 1);
        if (s_steps != kStepsOld && load > kFull && enough(load) > next) next = enough(load);
        apply(next, t, last2);
        return;
    }
    /* The frame rate holds, but the CPUs are nearly full: one more car in the picture and it does not. */
    const double load = 0.5 * (st.busy + st.busy2);
    if (s_early && s_steps != kStepsOld && st.busy2 > 0 && load >= kFull && st.busy >= kFull - 0.02 && s_applied < s_max &&
        t >= st.stall_until && t - st.last_change >= kSettle) {
        st.up_at = 0;
        apply(enough(load), t, last2);
        return;
    }
    if (st.n < kSteadyFor || !s_applied) return;
    double sum = 0;
    for (double v : st.share) sum += v;
    if (sum / kSteadyFor < kSteady) return;
    st.run_from = -1;
    if (st.up_at > 0 && t - st.up_at > 30.0) {             /* the last try held */
        st.up_at = 0;
        st.up_wait = st.up_wait * 0.5 < kUpWait ? kUpWait : st.up_wait * 0.5;
    }
    if (t - st.last_change < st.up_wait) return;
    if (!room_above() && t - st.last_change < kUpWaitMax) return;
    apply(up_from(s_applied), t, sum / kSteadyFor);
    st.up_at = t;
}

} // namespace

extern "C" void gt5p_autodetail_frame(void)
{
    const bool on = s_on.load(std::memory_order_relaxed) || s_hold >= 0;
    if (!on && !s_applied && !st.drop) return;
    const double t = now_s();
    if (!on || !gt5p_patches_in_race()) {
        /* Menus, loading and replays keep the player's own detail. */
        /* The next race starts where this one was after its first seconds, or at its end if that
         * was sooner. A replay at 30 fps may come between. */
        if (st.race > 3.0 && st.race < kLearnAt && s_hold < 0 && s_applied) st.learned = s_applied;
        st.race = 0;
        if (on) save_start();
        st.run_from = -1;
        if (s_applied) apply(0, t, 1.0);
        if (st.drop) { st.drop_learned = st.drop; set_drop(0, t, "no race"); }
        st.win_t0 = 0;
        return;
    }
    if (s_hold >= 0) { if (s_applied != s_hold) apply(s_hold, t, 1.0); return; }
    /* The page before a race shows the track at a fixed 30 fps. Taken for a slow race, it
     * went through several steps, "none helped", and the race itself began without any.
     * The game's own wish counts: the page may run at 60 (GT5P_30FPS_AT_SET). */
    const int asked = gt5p_timing_asked();
    if ((asked ? asked : gt5p_game_frame_interval()) > 1) { st.win_t0 = 0; st.run_from = -1; return; }
    /* A gap (loading, a pause, a debugger) starts over. */
    if (!st.win_t0 || t - st.last > 0.4) { 
        if (!st.win_t0 && st.learned && !s_applied) apply(st.learned > s_max ? s_max : st.learned, t, 1.0);
        if (!st.win_t0 && st.race == 0) st.start = s_applied;
        if (!st.win_t0 && st.drop_learned) { const int d = st.drop_learned; st.drop_learned = 0; set_drop(d, t, "as in the last race"); }
        st.win_t0 = st.last = t; st.frames = 0; st.n = 0;
        busy_share();
        st.busy = st.busy2 = st.gpu = st.gpu2 = st.gpu_sum = 0;
        return;
    }
    if (st.race < kLearnAt && (st.race += t - st.last) >= kLearnAt) st.learned = s_applied;
    st.last = t;
    st.frames++;
    st.gpu_sum += g_rsx_gpu_ms_last;
    const double span = t - st.win_t0;
    if (span < kWindow) return;
    double beat = s_target > 0 ? s_target : 59.94 / gt5p_flip_interval();
    const double cap = s_target > 0 || !s_monitor ? 0.0 : rsx_d3d12_monitor_cap();
    if (s_vr_unlock && cap >= 20.0) beat = cap;
    else if (cap >= 20.0 && cap < 59.0 && cap < beat) beat = cap;   /* Windows calls 59.94 Hz 59 */
    const double share = st.frames / span / beat;
    st.gpu2 = st.gpu;
    st.gpu = st.gpu_sum / st.frames * beat / 1000.0;
    st.gpu_sum = 0;
    st.win_t0 = t;
    st.frames = 0;
    st.busy2 = st.busy;
    st.busy = busy_share();
    if (s_log) fprintf(stderr, "[auto-detail] race %.1f step %d share %.3f busy %.3f gpu %.3f drop %d\n", st.race, s_applied, share, st.busy, st.gpu, st.drop);
    window(t, share > 1.0 ? 1.0 : share);
}

void gt5p_autodetail_enable(bool on) { s_on.store(on, std::memory_order_relaxed); }
bool gt5p_autodetail_on(void) { return s_on.load(std::memory_order_relaxed); }
int  gt5p_autodetail_step(void) { return s_step.load(std::memory_order_relaxed); }

void gt5p_autodetail_init(const char* settings_path)
{
    if (settings_path && *settings_path) {
        s_file = settings_path;
        const size_t cut = s_file.find_last_of("/\\");
        s_file = (cut == std::string::npos ? std::string() : s_file.substr(0, cut + 1)) + "gt5p_autodetail.txt";
    }
    /* GT5P_AUTO_DETAIL_START=<step>: every session starts there; 0 = as before 2026-12-24. */
    if (const char* e = getenv("GT5P_AUTO_DETAIL_START")) {
        const int v = atoi(e);
        s_remember = false;
        st.learned = v < 0 ? 0 : v < kN ? v : kN - 1;
    } else load_start();
    if (const char* e = getenv("GT5P_AUTO_DETAIL_LADDER")) if (e[0] == '1') { s_steps = kStepsOld; s_scale = false; }
    if (const char* e = getenv("GT5P_AUTO_DETAIL_SCALE")) { s_scale = e[0] != '0'; s_scale_test = e[0] == '3'; }
    if (const char* e = getenv("GT5P_AUTO_DETAIL_EARLY")) s_early = e[0] != '0';
    if (const char* e = getenv("GT5P_AUTO_DETAIL_LOG")) s_log = e[0] == '1';
    if (const char* e = getenv("GT5P_AUTO_DETAIL_MAX"))    { const int v = atoi(e); s_max = v < 1 ? 1 : v < kN ? v : kN - 1; }
    if (const char* e = getenv("GT5P_AUTO_DETAIL_HOLD"))   { const int v = atoi(e); s_hold = v < 0 ? -1 : v < kN ? v : kN - 1; }
    if (const char* e = getenv("GT5P_AUTO_DETAIL_TARGET")) s_target = atof(e);
    if (const char* e = getenv("GT5P_AUTO_DETAIL_MONITOR")) s_monitor = e[0] != '0';
    {
        const char* vr = getenv("GT5P_VR");
        const char* uf = getenv("GT5_PATCH_UNLOCK_FPS");
        s_vr_unlock = (vr && vr[0] && vr[0] != '0') && (uf && uf[0] && uf[0] != '0');
    }
    const char* e = getenv("GT5P_AUTO_DETAIL");
    s_on.store(e && e[0] == '1', std::memory_order_relaxed);
}
