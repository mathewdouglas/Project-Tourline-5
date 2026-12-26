/* AI driver: the game's own racing AI drives the player's car.
 *
 * GT5 keeps up to four drivers per car (endurance races swap them in the pits)
 * and a "current" one, and builds each driver through a table of factories
 * indexed by the entry's driver type: 0 a person, 1 the racing AI the
 * opponents use, 2 and 3 simpler ones. Everything downstream asks the car's
 * current driver whether it is a person or an AI on every step.
 *
 * When the player's own driver is built (its pad is set; an opponent's or a
 * remote player's is not), the hook builds an AI driver for the same car
 * through the game's own creation function, into the next seat. Both then
 * belong to the race and are freed with it. Switching drivers is the seat
 * byte the game's own driver change writes, written on the game's thread from
 * the per-step "who drives this car" query.
 *
 * GT5P_AI_DRIVER: unset or 1 = available, off until switched on (F7);
 * 2 = the AI drives from the start (tests); 0 = nothing is hooked.
 * GT5P_AI_DRIVER_FLIP=<s>: switch every s seconds (a test).
 * Per-target addresses: ai_driver_fns in config/targets.json. */
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "gt5p_vm_check.h"
#include <atomic>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GT5P_AI_DRIVER_ADDRS   /* person factory, AI factory, creation function, "who drives" query, pad field of a person */
#define GT5P_AI_DRIVER_ADDRS 0, 0, 0, 0, 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_ai_fn_entry;
extern const gt5p_ai_fn_entry function_table[];
extern const uint64_t function_table_count;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
void gt5p_car_data_poll(uint32_t human_driver);   /* gt5p_cardata.cpp */
}

namespace {
typedef void (*Fn)(ppu_context*);
const uint32_t kAddr[] = { GT5P_AI_DRIVER_ADDRS };
Fn s_person, s_ai, s_create, s_kind;

std::atomic<int> s_want{0};             /* 1: the AI drives */
std::atomic<uint32_t> s_table{0};       /* the race's driver table, once both drivers exist */
std::atomic<int> s_car{-1};
std::atomic<uint32_t> s_ai_obj{0};
std::atomic<uint32_t> s_person_obj{0};
thread_local int s_making = 0;
int s_flip_ms = 0;

uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }

Fn find(uint32_t a)
{
    if (!a) return nullptr;
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == a) return function_table[i].func;
    return nullptr;
}

enum { kRaceTable = 0xA74, kSeat = 0x204, kAiSeat = 1, kDrvDisabled = 0x08, kDrvFlags = 0x09, kDrvHold = 0x0C };

int safe_start_on()
{
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("GT5P_AI_DRIVER_SAFE_START");
        on = !(e && e[0] == '0');
    }
    return on;
}

/* Copy CarDriverBase state bytes (+0x09..+0x0C: per-driver race/hold flags) between
 * the human and AI driver objects so transitions fired by GT5 on the active seat
 * (e.g. starting-line hold cleared at GO, pit, finish, restart) never leave the
 * inactive seat stuck in a stale state. */
void sync_driver_state(uint32_t dst, uint32_t src)
{
    if (!dst || !src || !gt5p_vm::readable(vm_base, src + kDrvFlags, 4) ||
        !gt5p_vm::readable(vm_base, dst + kDrvFlags, 4)) return;
    if (memcmp(vm_base + dst + kDrvFlags, vm_base + src + kDrvFlags, 4) != 0)
        memcpy(vm_base + dst + kDrvFlags, vm_base + src + kDrvFlags, 4);
}

/* r3 race, r4 the entry's driver parameter, r5 car, r6 seat; returns the driver. Called from
 * the creation function, whose own arguments are still in r22 to r24. */
void person_hook(ppu_context* c)
{
    if (s_making) { s_ai(c); return; }
    const uint64_t race = c->gpr[3], param = c->gpr[4], car = c->gpr[5], seat = c->gpr[6];
    s_person(c);
    const uint32_t me = (uint32_t)c->gpr[3];
    if (!me || (int32_t)seat != 0 || (uint32_t)car > 31u || !rd32(me + kAddr[4])) return;
    /* Clear any prior race's driver pointers before early-out checks so a
     * subsequent driver-change race (seat 1 occupied) or failed AI creation never
     * matches a reused guest heap address in kind_hook. */
    if (safe_start_on()) {
        s_table.store(0); s_ai_obj.store(0); s_person_obj.store(0); s_car.store(-1);
    }
    const uint32_t table = rd32((uint32_t)race + kRaceTable);
    if (!table || rd32(table + 4 + ((uint32_t)car * 4 + kAiSeat) * 4)) return;   /* the seat is taken: a real driver change race */
    ppu_context* n = (ppu_context*)_aligned_malloc(sizeof *n, 16);
    if (!n) return;
    memcpy(n, c, sizeof *n);
    n->gpr[1] = c->gpr[1] - 0x200;
    n->gpr[3] = race; n->gpr[4] = car; n->gpr[5] = c->gpr[24]; n->gpr[6] = param;
    n->gpr[7] = kAiSeat; n->gpr[8] = c->gpr[23]; n->gpr[9] = (uint64_t)-1;
    s_making = 1;
    s_create(n);
    s_making = 0;
    _aligned_free(n);
    const uint32_t ai = rd32(table + 4 + ((uint32_t)car * 4 + kAiSeat) * 4);
    fprintf(stderr, "[ai-driver] car %d: person %08X, AI %08X, table %08X\n", (int)car, me, ai, table);
    if (!ai) return;
    s_ai_obj.store(ai); s_person_obj.store(me); s_car.store((int)car); s_table.store(table);
}

/* r3 the session's control source, r4 car. */
void kind_hook(ppu_context* c)
{
    const uint32_t table = s_table.load(std::memory_order_relaxed);
    if (table && (int)c->gpr[4] == s_car.load(std::memory_order_relaxed) && rd32((uint32_t)c->gpr[3] + 0xC) == table) {
        uint8_t* seat = vm_base + table + kSeat + (uint32_t)c->gpr[4];
        if (s_flip_ms) s_want.store((int)((GetTickCount64() / (unsigned)s_flip_ms) & 1));
        const int want = s_want.load(std::memory_order_relaxed);
        const uint32_t person = s_person_obj.load(std::memory_order_relaxed);
        const uint32_t ai = s_ai_obj.load(std::memory_order_relaxed);
        if (!safe_start_on()) {
            if ((*seat == 0 && want) || (*seat == kAiSeat && !want)) {
                *seat = want ? kAiSeat : 0;
                fprintf(stderr, "[ai-driver] car %d: %s\n", (int)c->gpr[4], want ? "the AI drives" : "the player drives");
            }
            if (want) gt5p_car_data_poll(person);
            s_kind(c);
            return;
        }
        if (*seat == 0 && want) {
            /* Do not swap to seat 1 while GT5 holds or auto-drives seat 0
             * (starting-line countdown hold at +0x0C, disabled at +0x08, or
             * rolling-start / pit / finish autopilot reported by s_kind != 0).
             * Leaving s_want=1 armed lets the AI take over cleanly on GO. */
            const bool held = person && gt5p_vm::readable(vm_base, person + kDrvDisabled, 5) &&
                              (vm_base[person + kDrvDisabled] != 0 || vm_base[person + kDrvHold] != 0);
            if (held) {
                s_kind(c);
                return;
            }
            s_kind(c);
            if ((int32_t)c->gpr[3] != 0) return;
            sync_driver_state(ai, person);
            *seat = kAiSeat;
            fprintf(stderr, "[ai-driver] car %d: the AI drives\n", (int)c->gpr[4]);
            gt5p_car_data_poll(person);
            c->gpr[3] = 1;
            return;
        }
        if (*seat == kAiSeat) {
            /* Keep seat 0's driver state in sync with any start/hold/finish
             * transition GT5 wrote to the active AI seat. If GT5 engages a
             * hold (+0x0C != 0, e.g. race restart), hand seat 0 back while
             * keeping s_want armed so the car waits cleanly on the grid. */
            sync_driver_state(person, ai);
            const bool ai_held = ai && gt5p_vm::readable(vm_base, ai + kDrvDisabled, 5) &&
                                 (vm_base[ai + kDrvDisabled] != 0 || vm_base[ai + kDrvHold] != 0);
            if (!want || ai_held) {
                *seat = 0;
                fprintf(stderr, "[ai-driver] car %d: %s\n", (int)c->gpr[4],
                        !want ? "the player drives" : "waiting on the grid (AI armed)");
            } else {
                gt5p_car_data_poll(person);
            }
        }
    }
    s_kind(c);
}
} // namespace

extern "C" int gt5p_ai_driver_available(void) { return s_kind != nullptr; }
/* The race now loaded has an AI driver to switch to. */
extern "C" int gt5p_ai_driver_ready(void)
{
    const uint32_t t = s_table.load(), ai = s_ai_obj.load(); const int car = s_car.load();
    if (!t || !ai || car < 0) return 0;
    const uint32_t slot = t + 4 + ((uint32_t)car * 4 + kAiSeat) * 4;
    return gt5p_vm::readable(vm_base, slot, 4) && rd32(slot) == ai;
}
extern "C" int gt5p_ai_driver_on(void) { return s_want.load(); }
extern "C" void gt5p_ai_driver_set(int on) { if (s_kind) s_want.store(on ? 1 : 0); }

void gt5p_ai_driver_install()
{
    const char* e = getenv("GT5P_AI_DRIVER");
    const int mode = e && e[0] ? atoi(e) : 1;
    if (mode <= 0) return;
    Fn person = find(kAddr[0]), ai = find(kAddr[1]), create = find(kAddr[2]), kind = find(kAddr[3]);
    if (!person || !ai || !create || !kind) return;
    if (const char* f = getenv("GT5P_AI_DRIVER_FLIP")) s_flip_ms = atoi(f) * 1000;
    s_person = person; s_ai = ai; s_create = create;
    s_want.store(mode >= 2);
    ppu_register_function(kAddr[0], person_hook);
    ppu_register_function(kAddr[3], kind_hook);
    s_kind = kind;
    printf("[GT5P] AI driver: %s\n", mode >= 2 ? "drives from the start" : "available");
}
