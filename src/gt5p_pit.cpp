/* Pit stops: go before the tank is full (GT5P_PIT_GO).
 *
 * The player chooses tires and litres when the car stops, and then had to wait until everything was in. Now a button
 * (GT5P_PIT_GO_PAD, Triangle) ends the refuelling: the car goes with what is in by then. Changing tires and drivers still
 * takes as long as it does.
 *
 * What the game does (read from the code): each car has a state, 5 while the crew works on it, and each step the race looks
 * whether the work is done.
 *  - 01.04 works out how long everything takes when the work starts (two litres a second, eight seconds for tires, the longer
 *    of the two), waits for that time and puts it all in at once at the end. Going early means: the order says the litres
 *    that would be in by now, and the time is up.
 *  - 02.11 pumps a little each step and counts down the litres still to come. Going early means: none are still to come.
 * Both wait for the crew's animation too, however little there is to do: 10.7 s (measured in 01.04), so keeping the tires
 * saved no time. When neither tires nor drivers are changed, a press ends that wait as well: the question whether the crew of
 * the player's box is done is answered with yes (gt5p_pit_crew). With tires or another driver the animation plays to its end.
 * Both are written where the race looks next, on the thread that looks, before it does. Only a car whose stop was ordered by
 * the race's menu is touched: the opponents' stops are ordered elsewhere. Online races are left alone, their cars belong to
 * the other players' games too.
 *
 * "pit_stop" in config/targets.json: the order from the menu (r3 race, r4 car, r5 order), the race's look at the cars in the
 * pits (r3 race), then fields: bytes per car, its remote mark, end of the work, its copy's address, litres to come (0: all at
 * the end), the race's clock, its box. The crew's question (r3 race, r4 box) is hooked in "ppu_native_hooks".
 *
 * GT5P_PIT_GO=0: as the game does. 2: also a line for every stop.
 * GT5P_PIT_TEST=<s>: that many seconds into a race the player's car is told to pit, as B-Spec's "Pit in" tells its driver.
 * Only the game's AI listens (GT5P_AI_DRIVER=2). A race without pit stops gets them (its
 * rules are asked before the crew is loaded). A test. */
#ifdef GT5P_PIT_AT
#include "ppu_context.h"
#include <algorithm>
#include <atomic>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_vm_check.h"

extern "C" uint8_t* vm_base;
extern "C" int gt5p_player_car(void);

namespace {
constexpr uint32_t kAt[9] = { GT5P_PIT_AT };
constexpr uint32_t kStride = kAt[2], kRemote = kAt[3], kEnd = kAt[4], kCopy = kAt[5], kLeft = kAt[6], kClock = kAt[7], kBox = kAt[8];
constexpr uint32_t kCars = 0x234, kOrders = 0x93C, kState = 8, kOrderBytes = 28;   /* the race's two lists; the same in both */
constexpr uint32_t kWorks = 5;
constexpr uint64_t kLitre = 500, kTires = 8000;      /* 01.04: ms for a litre, for tires */
constexpr uint64_t kCrew = 10700;                    /* about how long the crew's animation is */

std::atomic<uint32_t> s_race{0};
std::atomic<int> s_car{-1};
std::atomic<uint32_t> s_gain{0};                     /* ms a press would save now, 0 when there is nothing to end */
std::atomic<bool> s_go{false};
uint64_t s_start, s_total;                           /* the race's thread only */
int s_box = -1;                                      /* this box's crew counts as done; the same thread */

int mode() {
    static const int m = [] { const char* e = getenv("GT5P_PIT_GO"); return e && *e ? atoi(e) : 1; }();
    return m;
}
bool there(uint32_t a, uint32_t n) { return gt5p_vm::readable(vm_base, a, n); }
uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
void wr32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
uint64_t rd64(uint32_t a) { uint64_t v; memcpy(&v, vm_base + a, 8); return _byteswap_uint64(v); }
void wr64(uint32_t a, uint64_t v) { v = _byteswap_uint64(v); memcpy(vm_base + a, &v, 8); }
float rdf(uint32_t a) { const uint32_t v = rd32(a); float f; memcpy(&f, &v, 4); return f; }

/* The race's one-message letter box for a driver: what (5: pit in; 0: empty), which car. */
constexpr uint32_t kMessage = 0x970, kPitIn = 5;
int test_at() {
    static const int at = [] { const char* e = getenv("GT5P_PIT_TEST"); return e ? atoi(e) : 0; }();
    return at;
}
void test_pit_in(uint32_t race) {
    const int at = test_at();
    static uint32_t told;
    static uint64_t from, before;
    static bool runs;
    if (at <= 0 || !there(race, kOrders + 0x40)) return;
    const uint32_t clock = rd32(race + 0x1C);
    if (!there(clock, 0x20)) return;
    const uint64_t now = rd64(clock + kClock);
    if (now >> 48) return;                                              /* the countdown: below zero */
    if (now < before || !runs) { from = now; told = 0; runs = true; }    /* a new race */
    before = now;
    const int car = gt5p_player_car();
    if (told || car < 0 || now - from < (uint64_t)at * 1000 || rd32(race + kMessage)) return;
    wr32(race + kMessage + 4, (uint32_t)car);
    wr32(race + kMessage, kPitIn);
    told = 1;
    fprintf(stderr, "[pit] test: car %d is told to pit, %.1f s into the race\n", car, (now - from) / 1000.0);
}

/* GT5P_PIT_GO=2: each change of the car's state and of the crew's part of it. */
void trace(int car, uint64_t now, uint32_t v, uint32_t order) {
    static uint64_t last;
    const uint32_t state = rd32(v + kState), part = rd32(order + 4) >> 9 & 0x3F;
    const uint64_t is = (uint64_t)state << 48 | (uint64_t)part << 40 | (kLeft ? 0 : (uint64_t)(rd32(v + 0x46C) & 0xFFFF) << 16 | vm_base[v + 0x470] << 8 | (rd32(v + 0x444) != 0));
    if (is == last) return;
    last = is;
    fprintf(stderr, "[pit] car %d at %.2f s: state %u, part %u, %012llX\n", car, now / 1000.0, state, part, (unsigned long long)(is & 0xFFFFFFFFFFull));
}

void done() { s_gain.store(0); s_go.store(false); s_start = 0; s_box = -1; }
}

/* The menu's order for a car. Always lets the game's function run. */
extern "C" int gt5p_pit_order(void* c) {
    ppu_context* const ctx = (ppu_context*)c;
    if (!mode()) return 0;
    const int car = (int)(int32_t)ctx->gpr[4];
    done();
    if (!(uint32_t)ctx->gpr[5] || car < 0 || car > 31) return 0;
    s_race.store((uint32_t)ctx->gpr[3]);
    s_car.store(car);
    if (mode() == 2) {
        const uint8_t* o = vm_base + (uint32_t)ctx->gpr[5];
        fprintf(stderr, "[pit] car %d: tires %d and %d, %d litres ordered\n", car, (int8_t)o[1], (int8_t)o[2], o[5]);
    }
    return 0;
}

/* Whether a race has pit stops, and how fast its fuel goes (r3: its rules). Always lets the game's function run. */
extern "C" int gt5p_pit_rules(void* c) {
    constexpr uint32_t kPits = 0x4E, kFuel = 0x54, kTire = 0x55;      /* pit stops, how fast fuel and tires go; the same in both versions */
    if (test_at() <= 0) return 0;
    const uint32_t at = (uint32_t)((ppu_context*)c)->gpr[3], rules = there(at, 4) ? rd32(at) : 0;
    if (!rules || !there(rules, 0x60)) return 0;
    uint8_t* const r = vm_base + rules;
    if (r[kPits] && (int8_t)r[kFuel] > 0 && (int8_t)r[kTire] > 0) return 0;
    fprintf(stderr, "[pit] test: rules at %08X had pit stops %d, fuel %d, tires %d\n", rules, r[kPits], (int8_t)r[kFuel], (int8_t)r[kTire]);
    r[kPits] = 1;
    if ((int8_t)r[kFuel] <= 0) r[kFuel] = 127;
    if ((int8_t)r[kTire] <= 0) r[kTire] = 1;
    return 0;
}

/* Before the race looks at the cars in the pits. Always lets the game's function run. */
extern "C" int gt5p_pit_step(void* c) {
    ppu_context* const ctx = (ppu_context*)c;
    test_pit_in((uint32_t)ctx->gpr[3]);
    const int car = s_car.load(std::memory_order_relaxed);
    if (car < 0 || !mode() || (uint32_t)ctx->gpr[3] != s_race.load(std::memory_order_relaxed)) return 0;
    const uint32_t race = (uint32_t)ctx->gpr[3];
    if (!there(race, kOrders + 4)) return 0;
    const uint32_t v = rd32(race + kCars) + (uint32_t)car * kStride, order = rd32(race + kOrders) + (uint32_t)car * kOrderBytes;
    const uint32_t clock = rd32(race + 0x1C);
    if (!there(v, kStride) || !there(order, kOrderBytes) || !there(clock, 0x20)) return 0;
    if (mode() == 2) trace(car, rd64(clock + kClock), v, order);
    if (rd32(v + kState) != kWorks || rd32(v + kRemote)) { if (s_start) done(); return 0; }
    const uint64_t now = rd64(clock + kClock);
    if (!s_start) {
        s_start = now ? now : 1;
        s_total = rd64(v + kEnd) - now;
        s_go.store(false);
        if (mode() == 2) fprintf(stderr, "[pit] car %d: the work starts, %llu ms, %.1f litres to come\n", car, (unsigned long long)s_total, kLeft ? rdf(v + kLeft) : (float)vm_base[order + 8 + 5]);
    }
    if (s_box >= 0) return 0;
    const uint64_t since = now - s_start;
    uint8_t* const o = vm_base + order + 8;
    const bool fuel_only = o[1] == 0xFF && o[2] == 0xFF && !(rd32(order + 4) & 0x007F0000);    /* neither tires nor another driver */
    const uint32_t crew = fuel_only && since < kCrew ? (uint32_t)(kCrew - since) : 0;
    const bool go = s_go.exchange(false);
    if (go && fuel_only) {
        s_box = (int8_t)vm_base[v + kBox];
        fprintf(stderr, "[pit] car %d does not wait for the crew of box %d\n", car, s_box);
    }
    if (kLeft) {
        const float left = rdf(v + kLeft);
        s_gain.store((std::max)(crew, left > 1.f && left < 1000.f ? (uint32_t)(left * kLitre) : 0u));
        if (go && left > 0.f) {
            wr32(v + kLeft, 0);
            fprintf(stderr, "[pit] car %d goes, %.1f litres not taken\n", car, left);
        }
        if (go) s_gain.store(0);
        return 0;
    }
    const uint64_t end = rd64(v + kEnd), planned = ((uint64_t)o[0xE] << 8 | o[0xF]) * 100;
    if (end <= now || s_total > 600000 || s_total + 500 < planned) { s_gain.store(go ? 0 : crew); return 0; }
    /* The first look is a picture after the work began, so what is left is a little less than planned. */
    const uint64_t other = (s_total > planned + 100 ? s_total - planned : 0) + (o[1] != 0xFF || o[2] != 0xFF ? kTires : 0);   /* another driver, tires */
    const uint64_t leave = since > other ? now : s_start + other;
    s_gain.store(go && fuel_only ? 0 : (std::max)(crew, o[5] && end > leave ? (uint32_t)(end - leave) : 0u));
    if (go && o[5] && end > leave) {
        const uint64_t in = (leave - s_start) / kLitre;
        const int was = o[5];
        if (in < o[5]) o[5] = (uint8_t)in;
        wr64(v + kEnd, leave);
        const uint32_t copy = rd32(v + kCopy);
        if (copy && there(copy, 0x10)) wr64(copy + 8, leave);
        fprintf(stderr, "[pit] car %d goes with %d of %d litres, %llu ms sooner\n", car, o[5], was, (unsigned long long)(end - leave));
        s_gain.store(0);
    }
    return 0;
}

/* Whether the crew of a box is done (r3 race, r4 box). 1: answered here. */
extern "C" int gt5p_pit_crew(void* c) {
    ppu_context* const ctx = (ppu_context*)c;
    if (s_box < 0 || (int32_t)ctx->gpr[4] != s_box || (uint32_t)ctx->gpr[3] != s_race.load(std::memory_order_relaxed)) return 0;
    ctx->gpr[3] = 1;
    return 1;
}

/* For the page's thread: the ms a press would save (0: nothing to end), and the press. */
extern "C" unsigned gt5p_pit_gain(void) { return s_gain.load(std::memory_order_relaxed); }
extern "C" void gt5p_pit_go(void) { if (s_gain.load()) s_go.store(true); }
#else
extern "C" int gt5p_pit_order(void*) { return 0; }
extern "C" int gt5p_pit_rules(void*) { return 0; }
extern "C" int gt5p_pit_step(void*) { return 0; }
extern "C" int gt5p_pit_crew(void*) { return 0; }
extern "C" unsigned gt5p_pit_gain(void) { return 0; }
extern "C" void gt5p_pit_go(void) {}
#endif
