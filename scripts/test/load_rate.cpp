/* The loading rate (src/gt5p_load_rate.h) against made-up games. No game needed:
 *   clang-cl /nologo /std:c++20 /EHsc scripts/test/load_rate.cpp /Fe:<tmp>.exe */
#include "../../src/gt5p_load_rate.h"
#include <stdio.h>

static int s_bad;
static void check(bool ok, const char* what, double a, double b)
{
    printf("%s %s (%.2f, %.2f)\n", ok ? "ok  " : "FAIL", what, a, b);
    if (!ok) s_bad++;
}

/* A load of `steps` pictures; the game draws at most limit(step) a second, and
 * never more than one a vblank. Returns the seconds. */
template <class F> static double load(LoadRate& r, int steps, F limit, int* changes = nullptr)
{
    double t = 0, busy = 0; unsigned drawn = 100; int was = r.rate, ch = 0;
    while ((int)drawn - 100 < steps) {
        t += 1.0 / (59.94 * r.rate);
        if (busy <= t) { drawn++; busy = (busy > t - 1.0 / 59.94 ? busy : t) + 1.0 / limit((int)drawn - 100); }
        r.tick(drawn);
        if (r.rate != was) { ch++; was = r.rate; }
        if (t > 600) break;
    }
    if (changes) *changes = ch;
    return t;
}

int main()
{
    LoadRate r; int ch;
    const double at4 = 1440 / (59.94 * 4);
    r.begin(4, 8);
    double t = load(r, 1440, [](int) { return 5000.0; });
    check(r.rate == 8 && t < at4 * 0.6, "a game that keeps up goes to 8", t, at4);
    check(r.pictures * 100 >= r.vblanks * 98, "and uses every vblank", r.pictures, r.vblanks);

    r.begin(4, 4);
    t = load(r, 1440, [](int) { return 5000.0; });
    check(r.rate == 4 && t > at4 * 0.98 && t < at4 * 1.02, "a fixed rate stays", t, at4);

    r.begin(4, 8);
    t = load(r, 1440, [](int) { return 100.0; });
    check(r.rate == 4 && r.most == 4, "100 pictures a second: stays at 4", r.rate, r.most);

    r.begin(4, 8);
    t = load(r, 7200, [](int) { return 270.0; }, &ch);
    check(r.rate <= 6 && ch <= 20, "270 a second: at most 6, few changes", r.rate, ch);
    check(t < 7200 / 240.0 * 1.05, "and no slower than at 4", t, 7200 / 240.0);

    r.begin(4, 8);
    load(r, 3000, [](int s) { return s < 1000 ? 5000.0 : 60.0; });
    check(r.rate == 4 && r.most == 8, "a slow stage brings it back to 4", r.rate, r.most);

    r.begin(4, 8);                                 /* a load that draws nothing */
    for (int i = 0; i < 1000; i++) r.tick(7);
    check(r.rate == 4 && r.pictures == 0, "no pictures: stays at 4", r.rate, r.pictures);

    r.begin(4, 8);                                 /* pictures drawn between two waits are not counted */
    for (int i = 0; i < 40; i++) r.tick(0);
    r.pause();
    for (int i = 0; i < 40; i++) r.tick(1000);
    check(r.rate == 4 && r.pictures == 0, "a pause starts the count again", r.rate, r.pictures);

    printf(s_bad ? "%d FAILED\n" : "PASS\n", s_bad);
    return s_bad != 0;
}
