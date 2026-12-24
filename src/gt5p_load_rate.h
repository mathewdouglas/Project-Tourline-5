/* How many vblanks a loading screen gets in the time of one (GT5P_FAST_LOAD).
 *
 * A race loads one step a picture, so more vblanks only help while the game
 * draws a picture for each. Starts at `lo`; when 9 of 10 were used, one step
 * faster, up to `hi`; under 7 of 10, one step back, and no further try for the
 * next kHold looks. lo == hi: fixed. Used by the vblank thread only.
 * Test: scripts/test/load_rate.cpp. */
#pragma once

struct LoadRate {
    enum { kLook = 48, kStep = 2, kHold = 8 };    /* a look: 48 vblanks, 0.2 s at 4 for one */
    int lo = 4, hi = 8, rate = 4;
    unsigned vblanks = 0, pictures = 0;           /* of the whole load, for the log */
    int most = 4;

    void begin(int low, int high)
    {
        lo = low; hi = high < low ? low : high; rate = most = lo;
        vblanks = pictures = 0; hold_ = 0; n_ = -1;
    }
    /* The vblanks run at their own rate again: what was counted so far is no measure. */
    void pause() { n_ = -1; }
    /* One hurried vblank; `drawn`: the game's pictures since the start. */
    void tick(unsigned drawn)
    {
        if (n_ < 0) { n_ = 0; from_ = last_ = drawn; return; }
        vblanks++; pictures += drawn - last_; last_ = drawn;
        if (++n_ < kLook) return;
        const unsigned got = drawn - from_;
        n_ = 0; from_ = drawn;
        if (got * 10 >= kLook * 9u) {
            if (hold_ > 0) hold_--;
            else if (rate < hi) { rate = rate + kStep > hi ? hi : rate + kStep; if (rate > most) most = rate; }
        } else if (got * 10 < kLook * 7u) {
            if (rate > lo) { rate = rate - kStep < lo ? lo : rate - kStep; hold_ = kHold; }
        } else if (hold_ > 0) hold_--;
    }

private:
    int n_ = -1, hold_ = 0;
    unsigned from_ = 0, last_ = 0;
};
