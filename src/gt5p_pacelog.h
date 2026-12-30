/* The sums behind the [pace] lines (gt5p_pacelog.cpp), without Windows, so
 * that scripts/test/pace_log.py can feed them. */
#pragma once
#include <cstdio>
#include <cstring>

struct gt5p_pace {
    struct Picture {
        double ms = 0, free = 0, own = 0;   /* time; share of all processors idle and used by the game */
        double gpu = 0, wait = 0, mb = 0;   /* graphics card ms; ms waited for a pipeline; MB of textures */
        unsigned built = 0, dry = 0;        /* pipelines the driver made; times a sound buffer ran dry */
        double at = 0;                      /* second of the race */
    };

    void start() { *this = gt5p_pace(); }
    double seconds() const { return sum.ms / 1000.0; }

    /* True for a long picture: over 25 ms, and 1.6 times and 8 ms more than usual. */
    bool add(Picture& x)
    {
        race += x.ms / 1000.0; x.at = race;
        n++;
        sum.ms += x.ms; sum.free += x.free * x.ms; sum.own += x.own * x.ms; sum.gpu += x.gpu; sum.dry += x.dry;
        int b = (int)(x.ms * 4); hist[b < 0 ? 0 : b >= BINS ? BINS - 1 : b]++;
        const bool longer = usual > 0 && x.ms > 25.0 && x.ms > usual * 1.6 && x.ms > usual + 8.0;
        /* what is usual follows slowly and is not moved by the long ones */
        if (usual <= 0) usual = x.ms; else if (!longer) usual += (x.ms - usual) * 0.02; else usual += 0.05;
        if (longer) {
            count++;
            for (int i = 0; i < 3; i++) if (x.ms > worst[i].ms) { for (int j = 2; j > i; j--) worst[j] = worst[j - 1]; worst[i] = x; break; }
        }
        return longer;
    }

    static const char* cause(const Picture& x)
    {
        if (x.wait > x.ms * 0.3) return "waited for a shader";
        if (x.gpu > x.ms * 0.8) return "the graphics card was busy";
        if (x.free < 0.10) return x.own < 0.7 ? "other programs used the processor" : "the processor was full";
        if (x.mb > 32.0) return "many textures at once";
        return "the game itself, or the disk";
    }
    static void describe(const Picture& x, char* t, size_t size)
    {
        snprintf(t, size, "%.0f ms at %.1f s: %s (processor %.0f%%, game %.0f%%, graphics card %.1f ms, shader wait %.0f ms, %u built, textures %.0f MB)",
                 x.ms, x.at, cause(x), 100.0 * (1.0 - x.free), 100.0 * x.own, x.gpu, x.wait, x.built, x.mb);
    }

    /* The line for the time since the last one; false when there is too little to say. */
    bool report(char* t, size_t size)
    {
        const bool ok = n > 60 && sum.ms > 5000.0;
        if (ok) {
            unsigned left = n / 100 ? n / 100 : 1; int b = BINS - 1;
            for (; b > 0; b--) { if (hist[b] >= left) break; left -= hist[b]; }
            int o = snprintf(t, size, "%.0f to %.0f s of the race: %.1f FPS, the slowest hundredth over %.1f ms, %u long, processor %.0f%% (game %.0f%%), graphics card %.1f ms, sound ran dry %u times",
                             race - sum.ms / 1000.0 > 0.5 ? race - sum.ms / 1000.0 : 0.0, race, n * 1000.0 / sum.ms, b / 4.0, count, 100.0 * (1.0 - sum.free / sum.ms), 100.0 * sum.own / sum.ms, sum.gpu / n, sum.dry);
            for (int i = 0; i < 3 && worst[i].ms > 0 && o > 0 && (size_t)o < size; i++) {
                char d[300]; describe(worst[i], d, sizeof d);
                o += snprintf(t + o, size - (size_t)o, "; %s", d);
            }
        }
        const double r = race, u = usual;
        start(); race = r; usual = u;
        return ok;
    }

    enum { BINS = 800 };
    Picture sum, worst[3];
    unsigned hist[BINS] = {}, n = 0, count = 0;
    double usual = 0, race = 0;
};
