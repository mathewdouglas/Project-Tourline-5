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
std::atomic<uint64_t> s_asked{0};      /* when the game last asked who drives the car of a player whose driver is there */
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

enum { kRaceTable = 0xA74, kSeat = 0x204, kAiSeat = 1 };

/* What the game tells a driver, whatever its kind, lies in the same bytes of both classes (their common reset function
 * writes them all; the same in 01.04 and 02.11): +0x08 the game drives, +0x09 held, +0x0A locked: no orders taken until the
 * lock is gone, +0x0B, +0x0C the controls count (1 from the start), +0x1C and +0x20 an order with a number.
 * On the starting grid the game holds and locks the car's CURRENT driver, and at the start it lets go of whoever is current then.
 * So who takes over takes these along. Before, the AI switched on in the grid was never held and drove off, and the player's
 * driver stayed locked for the whole race. GT5P_AI_DRIVER_SAFE_START=0: as before. */
void hand_over(uint32_t to, uint32_t from)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_AI_DRIVER_SAFE_START"); on = !(e && e[0] == '0'); }
    if (!on || !to || !from || !gt5p_vm::readable(vm_base, from, 0x24) || !gt5p_vm::readable(vm_base, to, 0x24)) return;
    memcpy(vm_base + to + 0x08, vm_base + from + 0x08, 5);
    vm_base[to + 0x1C] = vm_base[from + 0x1C];
    memcpy(vm_base + to + 0x20, vm_base + from + 0x20, 4);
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
    /* The race before is gone: its driver table may lie where the new one does. A race that brings its own second driver
     * (or a failed creation) must not find the old addresses. */
    s_table.store(0); s_ai_obj.store(0); s_person_obj.store(0); s_car.store(-1);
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
        s_asked.store(GetTickCount64(), std::memory_order_relaxed);
        if (s_flip_ms) {
            s_want.store((int)((GetTickCount64() / (unsigned)s_flip_ms) & 1));
            static uint32_t was[2] = { ~0u, ~0u };       /* the test's log: every change the game makes to the two drivers */
            const uint32_t obj[2] = { s_person_obj.load(), s_ai_obj.load() };
            for (int i = 0; i < 2; i++) {
                const uint8_t* b = vm_base + obj[i];
                const uint32_t v = (uint32_t)b[8] << 24 | (uint32_t)b[9] << 16 | (uint32_t)b[10] << 8 | b[12];
                if (v != was[i]) fprintf(stderr, "[ai-driver] t %llu: %s, seat %d: game drives %u, held %u, locked %u, controls %u\n",
                                         (unsigned long long)GetTickCount64(), i ? "AI" : "player", *seat, b[8], b[9], b[10], b[12]);
                was[i] = v;
            }
        }
        const int want = s_want.load(std::memory_order_relaxed);
        const uint32_t person = s_person_obj.load(std::memory_order_relaxed), ai = s_ai_obj.load(std::memory_order_relaxed);
        if ((*seat == 0 && want) || (*seat == kAiSeat && !want)) {
            hand_over(want ? ai : person, want ? person : ai);
            *seat = want ? kAiSeat : 0;
            const uint8_t* now = vm_base + (want ? ai : person);
            fprintf(stderr, "[ai-driver] car %d: %s (held %u, locked %u, controls %u)\n", (int)c->gpr[4], want ? "the AI drives" : "the player drives",
                    now[0x09], now[0x0A], now[0x0C]);
        }
        if (want) gt5p_car_data_poll(person);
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
/* The player's car, -1 without one. */
extern "C" int gt5p_player_car(void) { return s_car.load(std::memory_order_relaxed); }

/* The numbers of the player's car (the wheels are at +8 in them): 0 without one. person -> its car -> the car's state -> these. */
extern "C" uint32_t gt5p_player_body(void)
{
    const uint32_t person = s_person_obj.load(std::memory_order_relaxed);
    if (!person || !gt5p_vm::readable(vm_base, person, 8)) return 0;
    const uint32_t car = rd32(person + 0x04);
    return (car & 3) || !gt5p_vm::readable(vm_base, car, 0x38) ? 0 : rd32(car + 0x34);
}

/* The player's car is being driven (by the player or for them): 1; by the game itself (before the start, after the finish): 2;
 * nobody drives: 0; not known (GT5P_AI_DRIVER=0, or no addresses): -1.
 * A replay has cars but no driver of a player, so the game never asks for one. */
extern "C" int gt5p_player_drives(void)
{
    if (!s_kind) return -1;
    if (!s_table.load(std::memory_order_relaxed) || GetTickCount64() - s_asked.load(std::memory_order_relaxed) >= 500) return 0;
    const uint32_t d = s_want.load() ? s_ai_obj.load() : s_person_obj.load();
    return d && gt5p_vm::readable(vm_base, d, 0x24) && vm_base[d + 0x08] ? 2 : 1;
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
