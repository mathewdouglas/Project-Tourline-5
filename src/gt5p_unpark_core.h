/* Rules for gt5p_unpark.cpp, without Windows: scripts/test/unpark.py runs them on made-up numbers.
 * The idea, the two signs and the limits come from gt5-recomp's gt5_squeeze.cpp (MIT, MormonFTP-hub;
 * third_party_notices/gt5-recomp-LICENSE.txt). */
#ifndef GT5P_UNPARK_CORE_H
#define GT5P_UNPARK_CORE_H

#include <stdint.h>

struct UnparkCpu { int id, core, cls; double busy; bool parked; };   /* cls: higher is faster; busy in % */
struct UnparkSecond {
    double fps, beat;       /* frames of the last second, and what the screen asks for */
    double game, top;       /* % of a CPU: all threads that may run on these CPUs, and the busiest one */
};

/* Slow, a few CPUs full of the game's threads, a third or more of the others idle. */
static inline bool unpark_squeezed(const UnparkCpu* c, int n, const UnparkSecond& s)
{
    if (n < 4 || s.fps < 1.0 || s.fps >= 0.85 * s.beat) return false;
    int idle = 0, full = 0;
    for (int i = 0; i < n; i++) { idle += c[i].busy < 10.0; full += c[i].busy > 85.0; }
    if (full < 2 || idle * 3 < n || idle + full < n - 2) return false;
    return s.game >= 85.0 * full && s.game <= 110.0 * full + 15.0 && s.top < 75.0;
}
/* Slow, Windows says a third or more of the CPUs sleep, and there is work for more than half of the rest. */
static inline bool unpark_asleep(const UnparkCpu* c, int n, const UnparkSecond& s)
{
    int parked = 0;
    for (int i = 0; i < n; i++) parked += c[i].parked && c[i].busy < 10.0;
    if (n < 4 || s.fps < 1.0 || s.fps >= 0.85 * s.beat || parked < 2 || parked * 3 < n || s.top >= 90.0) return false;
    return s.game >= 120.0 && s.game >= 55.0 * (n - parked);
}

struct UnparkState {
    int seen, on, left, times, look, rest, failed;
    double before;          /* fps when it began */
};
enum { UNPARK_NOTHING, UNPARK_TIE, UNPARK_FREE, UNPARK_HELPED, UNPARK_GAVE_UP };
/* Once a second. Two bad seconds in a row: tie. Three seconds later the frame rate must be 8% higher, or
 * it was something else: free again, a minute's rest, and after the third time never again. If it helped:
 * for 30 s, the next time 5 minutes, then for good. */
static inline int unpark_step(UnparkState* s, bool bad, double fps)
{
    if (s->on) {
        if (s->look && --s->look == 0) {
            if (fps < s->before * 1.08) { s->on = 0; s->seen = 0; s->rest = 60; s->failed++; return UNPARK_GAVE_UP; }
            s->times++;
            return UNPARK_HELPED;
        }
        if (!s->look && s->left > 0 && --s->left == 0) { s->on = 0; s->seen = 0; return UNPARK_FREE; }
        return UNPARK_NOTHING;
    }
    if (s->rest > 0) { s->rest--; return UNPARK_NOTHING; }
    if (s->failed >= 3 || !bad) { s->seen = 0; return UNPARK_NOTHING; }
    if (++s->seen < 2) return UNPARK_NOTHING;
    s->on = 1; s->seen = 0; s->look = 3; s->before = fps;
    s->left = s->times == 0 ? 30 : s->times == 1 ? 300 : -1;
    return UNPARK_TIE;
}

/* CPUs for the k-th busiest lane: idle cores of the fastest kind first, one lane each, then slower ones.
 * A core counts only when all of its CPUs in the list are idle. 0: none left. */
static inline uint64_t unpark_place(const UnparkCpu* c, int n, int k)
{
    int fastest = 0;
    for (int i = 0; i < n; i++) if (c[i].cls > fastest) fastest = c[i].cls;
    for (int cls = fastest; cls >= 0; cls--)
        for (int i = 0; i < n; i++) {
            if (c[i].cls != cls) continue;
            uint64_t m = 0; bool first = true, idle = true;
            for (int j = 0; j < n; j++) {
                if (c[j].core != c[i].core) continue;
                if (j < i) first = false;
                if (c[j].busy >= 10.0) idle = false;
                m |= 1ull << c[j].id;
            }
            if (first && idle && k-- == 0) return m;
        }
    return 0;
}
#endif
