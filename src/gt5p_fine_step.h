/* Left and right on a setting with hundreds of values (the places of the race display's parts, in pixels): a press moves it
 * by one, holding the button speeds up, and a held button stops at the usual value, until it is let go, and at both ends.
 * Used by both styles of the F1 page; nothing here touches the game. scripts/test/race_display.py tries it. */
#pragma once

struct Gt5pFineStep {
    static constexpr int kMany = 200;               /* more choices than this are stepped this way */
    static constexpr unsigned kHeldMs = 160;        /* presses closer together are one held button: both pages repeat at about 100 ms */
    int row = -1, dir = 0, run = 0;
    unsigned long long at = 0;
    bool stopped = false;

    /* The choice to go to from `from`, one of `n`; `usual`: the game's own. */
    int go(int the_row, int from, int usual, int n, int d, unsigned long long ms) {
        const bool held = the_row == row && d == dir && ms - at < kHeldMs;
        row = the_row; dir = d; at = ms;
        if (!held) { run = 0; stopped = false; } else run++;
        if (stopped) return from;
        const int by = run < 6 ? 1 : run < 16 ? 5 : run < 30 ? 20 : 40;
        int to = from + d * by;
        if (held && (usual - from) * d > 0 && (to - usual) * d >= 0) { to = usual; stopped = true; }
        return to < 0 ? 0 : to >= n ? n - 1 : to;
    }
};
