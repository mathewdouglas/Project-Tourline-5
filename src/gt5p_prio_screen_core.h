/* Priority screen (diagnostic, default off): the decision core, free of Windows and of the runtime so
 * that scripts/test/prio_screen.py can test it. See src/gt5p_prio_screen.cpp. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct PsOpts {
    char     name[64];      /* guest thread name, exact */
    int      active_mode;   /* 1: "normal" in active clips; 0: "noop", the mapping in every clip */
    int      phase;         /* 0: clips 0, 2, 4... active; 1: clips 1, 3, 5... */
    uint32_t clock_ea;      /* big-endian u32 replay clock word, guest milliseconds */
    char     arm[48];       /* milestone that must be seen before the clock is read at all */
    uint32_t start, len, count;   /* clips: [start + k*len, start + (k+1)*len), k < count */
    uint32_t onset_max;     /* the first reading after arming must be at most this */
};

/* GT5P_PRIO_SCREEN=<name>:<normal|noop>:<0|1>, GT5P_PRIO_SCREEN_CLOCK=<hex EA> (required),
 * GT5P_PRIO_SCREEN_ARM=<milestone> (default RaceStart), GT5P_PRIO_SCREEN_CLIPS=<start>,<len>,<count>
 * (default 2000,3000,10). Returns 0 when unset (off), 1 when valid, -1 when invalid (err says why). */
static inline int ps_parse(const char* spec, const char* clock, const char* arm, const char* clips,
                           PsOpts* o, char* err, size_t errn)
{
    memset(o, 0, sizeof *o);
    if (!spec || !*spec) return 0;
    char buf[160];
    if (strlen(spec) >= sizeof buf) { snprintf(err, errn, "spec too long"); return -1; }
    strcpy(buf, spec);
    char* c1 = strchr(buf, ':'); char* c2 = c1 ? strchr(c1 + 1, ':') : NULL;
    if (!c1 || !c2 || strchr(c2 + 1, ':')) { snprintf(err, errn, "want <name>:<normal|noop>:<0|1>"); return -1; }
    *c1 = 0; *c2 = 0;
    if (!buf[0] || strlen(buf) >= sizeof o->name) { snprintf(err, errn, "bad thread name"); return -1; }
    strcpy(o->name, buf);
    if (!strcmp(c1 + 1, "normal")) o->active_mode = 1;
    else if (!strcmp(c1 + 1, "noop")) o->active_mode = 0;
    else { snprintf(err, errn, "mode must be normal or noop"); return -1; }
    if (!strcmp(c2 + 1, "0")) o->phase = 0;
    else if (!strcmp(c2 + 1, "1")) o->phase = 1;
    else { snprintf(err, errn, "phase must be 0 or 1"); return -1; }
    if (!clock || !*clock) { snprintf(err, errn, "GT5P_PRIO_SCREEN_CLOCK is required"); return -1; }
    char* end = NULL; unsigned long long ea = strtoull(clock, &end, 16);
    if (!end || *end || !ea || ea > 0xFFFFFFFCull || (ea & 3)) { snprintf(err, errn, "bad clock address"); return -1; }
    o->clock_ea = (uint32_t)ea;
    const char* a = (arm && *arm) ? arm : "RaceStart";
    if (strlen(a) >= sizeof o->arm) { snprintf(err, errn, "bad arm milestone"); return -1; }
    strcpy(o->arm, a);
    o->start = 2000; o->len = 3000; o->count = 10; o->onset_max = 2000;
    if (clips && *clips) {
        unsigned s, l, n; char tail;
        if (sscanf(clips, "%u,%u,%u%c", &s, &l, &n, &tail) != 3 || !l || !n || n > 1000 ||
            (unsigned long long)s + (unsigned long long)l * n > 900000ull) {
            snprintf(err, errn, "clips must be <start>,<len>,<count> within 900 s"); return -1;
        }
        o->start = s; o->len = l; o->count = n;
    }
    return 1;
}

enum { PS_WAIT_ONSET = 0, PS_RUN = 1, PS_DONE = 2, PS_ABORT = 3 };
enum { PS_NONE = 0, PS_SWITCH = 1, PS_END = 2, PS_FAIL = 3 };

struct PsState { int stage; int64_t last; int clip; int active; };

static inline void ps_init(PsState* s) { s->stage = PS_WAIT_ONSET; s->last = -1; s->clip = -2; s->active = 0; }

/* Clip index of a clock value: -1 before the first clip, count after the last. */
static inline int ps_clip(const PsOpts* o, int64_t clock)
{
    if (clock < (int64_t)o->start) return -1;
    int64_t k = (clock - o->start) / o->len;
    return k >= (int64_t)o->count ? (int)o->count : (int)k;
}

static inline int ps_active(const PsOpts* o, int clip)
{
    return o->active_mode && clip >= 0 && clip < (int)o->count && ((clip + o->phase) % 2 == 0);
}

/* Feed one clock reading taken after the arm milestone. PS_SWITCH: s->clip/s->active changed (apply and
 * log); PS_END: past the last clip (restore the mapping, stop); PS_FAIL: why says it (restore, stop). */
static inline int ps_step(const PsOpts* o, PsState* s, int64_t clock, char* why, size_t whyn)
{
    if (s->stage == PS_DONE || s->stage == PS_ABORT) return PS_NONE;
    if (clock < 0 || clock > 900000) { s->stage = PS_ABORT; snprintf(why, whyn, "clock unreadable or out of range (%lld)", (long long)clock); return PS_FAIL; }
    if (s->stage == PS_WAIT_ONSET) {
        if (clock > (int64_t)o->onset_max) { s->stage = PS_ABORT; snprintf(why, whyn, "onset missed: first reading %lld ms", (long long)clock); return PS_FAIL; }
        s->stage = PS_RUN;
    } else if (clock < s->last) {
        s->stage = PS_ABORT; snprintf(why, whyn, "clock went back %lld -> %lld", (long long)s->last, (long long)clock); return PS_FAIL;
    }
    s->last = clock;
    int k = ps_clip(o, clock);
    if (k == s->clip) return PS_NONE;
    s->clip = k;
    if (k >= (int)o->count) { s->active = 0; s->stage = PS_DONE; return PS_END; }
    s->active = ps_active(o, k);
    return k < 0 ? PS_NONE : PS_SWITCH;
}
