/* GT5's own real-time adjustments (RA: TCS, torque split, ASM, ABS, brake balance) and the right stick.
 *
 * The game has five controls for them: show the menu, choose - and +, change - and +. None is on a button of its
 * default controls; a player can give them buttons under Options > Controller. Here they can also come from the port:
 *
 *   GT5P_RA_PAD, GT5P_RA_KEY   buttons or a key that open and close the menu (F1 > HOTKEYS), off by default
 *   PAD_RS_DPAD                the right stick works the open menu: up and down choose, left and right change, again
 *                              and again while it is held. With GT5P_FREE_LOOK on as well the stick moves the view
 *                              until the menu opens, and again once it has closed
 *   GT5P_RA=0                  nothing of this: the right stick is the D-Pad for a whole race, and then not the view
 *
 * GTInput::RaceInput is one player's controls in a race. Its reading of them (vtable slot 3, once a tick) leaves a
 * word of buttons in a block it points to (+0x284): bits 4 and 5 choose - and +, 6 shows the menu, 7 and 8 change +
 * and -. Shortly after, the menu's own code takes what is new in that word. The menu's state is in the same block:
 * a byte at +0x18C says whether it is open. It closes itself after 600 ticks without a press. +0x1AC is the
 * controller's port. All as read in both executables; the layout is the same.
 *
 * The reading's function descriptor is pointed at itself, so the vtable call lands in the wrapper registered under
 * that address (as gt5p_free_look.cpp). Addresses: race_input_* in config/targets.json, checked first. */
#include "ppu_context.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <windows.h>

#ifndef GT5P_RACE_INPUT_VTABLE
#define GT5P_RACE_INPUT_VTABLE 0
#define GT5P_RACE_INPUT_READ_OPD 0
#define GT5P_RACE_INPUT_READ 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_ra_entry;
extern const gt5p_ra_entry function_table[];
extern const uint64_t function_table_count;
extern uint8_t* vm_base;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void cellPad_set_ra(int open);     /* cellPad.c: the menu's state, told once a tick */
int  cellPad_ra_stick(void);       /* where the right stick points while it works the menu: 0, 1 left 2 right 3 up 4 down */
}

namespace {

constexpr char kTypeName[] = "N7GTInput9RaceInputE";
constexpr int kSlot = 3;
constexpr uint32_t kBlock = 0x284, kButtons = 0x2C, kOpen = 0x18C, kItem = 0x198, kPort = 0x1AC;
enum : uint32_t { kLess = 1u << 4, kMore = 1u << 5, kShow = 1u << 6, kUp = 1u << 7, kDown = 1u << 8 };

/* [ra-repeat] (scripts/test/ra_stick.py) one press when the stick leaves the middle, and more while it stays */
struct Repeat {
    int dir = 0;
    uint64_t next = 0;
    bool step(int now_dir, uint64_t ms)
    {
        if (now_dir != dir) { dir = now_dir; next = ms + 420; return dir != 0; }
        if (!dir || ms < next) return false;
        next = ms + 130;
        return true;
    }
};
/* [/ra-repeat] */

void (*s_read)(ppu_context*);
std::atomic<int> s_show{0};        /* presses of the port's own button still to give to the game */
std::atomic<int> s_open{-1};
std::atomic<unsigned long long> s_told{0};
bool s_found;

uint32_t rd32(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }
void wr32(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + ea, &v, 4); }
bool in_image(uint32_t ea, uint32_t n) { return ea >= 0x10000u && ea <= 0x02000000u - n; }

void read_hook(ppu_context* ctx)
{
    const uint32_t self = (uint32_t)ctx->gpr[3];
    s_read(ctx);
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
    if (self < 0x10000u || self >= 0xF0000000u) return;
    const uint32_t block = rd32(self + kBlock);
    if (block < 0x10000u || block >= 0xF0000000u || (block & 3u)) return;
    if (!rd32(block) || rd32(block + kPort) != 0) return;      /* no controls yet, or the second player's */
    const int open = vm_base[block + kOpen] == 1;
    const ULONGLONG now = GetTickCount64();
    cellPad_set_ra(open);
    s_told.store(now, std::memory_order_relaxed);
    const int was = s_open.exchange(open, std::memory_order_relaxed);
    if (was != open && (was >= 0 || open)) {
        static int said;
        if (said < 40) { said++; fprintf(stderr, "[ra] the menu is %s (item %u)\n", open ? "open" : "closed", rd32(block + kItem)); }
    }
    static Repeat rep;
    uint32_t add = 0;
    if (rep.step(cellPad_ra_stick(), now)) {
        static const uint32_t kBit[5] = {0, kDown, kUp, kLess, kMore};   /* the menu is a list; its values are bars */
        add |= kBit[rep.dir];
    }
    int left = s_show.load(std::memory_order_relaxed);
    if (left > 0 && s_show.compare_exchange_strong(left, left - 1)) add |= kShow;
    if (add) {
        /* The game takes a press only if the bit was not there a tick ago; ours are there for one tick. */
        wr32(block + kButtons, rd32(block + kButtons) | add);
    }
}

const char* verify()
{
    const uint32_t vt = GT5P_RACE_INPUT_VTABLE, opd = GT5P_RACE_INPUT_READ_OPD, code = GT5P_RACE_INPUT_READ;
    if (!vt || !opd || !code) return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt - 8, 8 + (kSlot + 1) * 4) || !in_image(opd, 8)) return "an address is outside the executable";
    const uint32_t ti = rd32(vt - 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kTypeName) || memcmp(vm_base + name, kTypeName, sizeof kTypeName) != 0)
        return "vtable is not GTInput::RaceInput's";
    if (rd32(vt + kSlot * 4) != opd || rd32(opd) != code) return "the reading's slot";
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == code) s_read = function_table[i].func;
    return s_read ? nullptr : "the reading is not in the lifted code";
}

}  // namespace

/* The port's button or key: 1 taken, 0 no race is being driven (or not in this executable). */
int gt5p_ra_show(void)
{
    if (!s_found || GetTickCount64() - s_told.load(std::memory_order_relaxed) > 300) return 0;
    s_show.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

/* 1 when GTInput::RaceInput ticked within the last 500 ms (actively driving a race),
 * 0 when hooked and quiet (menus, grid, replay, or paused), -1 when unavailable. */
extern "C" int gt5p_ra_active(void)
{
    if (!s_found) return -1;
    const ULONGLONG t = s_told.load(std::memory_order_relaxed);
    return t && GetTickCount64() - t < 500 ? 1 : 0;
}

void gt5p_ra_install()
{
    const char* e = getenv("GT5P_RA");
    if (e && e[0] == '0') return;
    if (const char* why = verify()) {
        if (GT5P_RACE_INPUT_VTABLE) fprintf(stderr, "[ra] %s: unavailable\n", why);
        return;
    }
    ppu_register_function(GT5P_RACE_INPUT_READ_OPD, read_hook);
    wr32(GT5P_RACE_INPUT_READ_OPD, GT5P_RACE_INPUT_READ_OPD);
    s_found = true;
}
