/* Cockpit view field of view (F1 > COCKPIT > Cockpit field of view).
 *
 * GT5P_COCKPIT_FOV_MODE  absolute (default) or relative
 * GT5P_COCKPIT_FOV_DEG   absolute: vertical degrees top to bottom, 30..100; 0 = the game's
 * GT5P_COCKPIT_FOV_ADD   relative: degrees added to the game's own, -30..60; 0 = the game's
 * GT5P_COCKPIT_FOV_HOOK  0 = never register or patch anything (kill switch)
 *
 * Ported from gt5-recomp (MormonFTP-hub/gt5-recomp, MIT, GT5/src/gt5_cockpit.cpp at
 * e6b0c0e: PS3_COCKPIT_FOV); see third_party_notices/gt5-recomp-LICENSE.txt. Only the
 * field-of-view part is taken: no seat, head or look-into-turns changes. Relative is
 * gt5-recomp's own (degrees added to the game's value, which keeps the game's
 * differences between cars); absolute is the vertical field of view itself, the
 * number FOV calculators give, the same for every car.
 *
 * The mechanism (as gt5-recomp found it on the European executables, and as read
 * statically here on the US 01.04 and 02.11 ones):
 *  - GTCamera::CameraOnboard owns a race car's camera states (one per mount, 0x330
 *    bytes each). Its in-car field of view, degrees top to bottom, sits at +0x368.
 *  - A small CameraOnboard function hands that value to a state whose mount kind
 *    is 1 (in-car): `if (r5 == 1) state->fovy(+0x70) = this->incar_fovy(+0x368)`.
 *    The bumper, roof and chase mounts are other kinds and never read +0x368.
 *  - GTCamera::InCarCamera is the last link of the cockpit view's camera chain; its
 *    constructor stores the owning CameraOnboard at +0x08, and its apply() (vtable
 *    slot 5) runs every tick while the cockpit view is in use.
 * Here InCarCamera::apply's function descriptor is wrapped: the game's apply() runs,
 * then the owner's +0x368 is set to the chosen value (absolute) or to the game's value
 * plus the extra degrees, clamped to 10..140 (relative). Only the cockpit view runs that
 * apply(), and only the in-car mount reads +0x368, so no other view changes. The game
 * picks between a few in-car values itself (gt5-recomp saw 52.4, 42 and 35 on Europe
 * builds); an absolute value replaces all of them. When the active mode's value is 0
 * the game's own value is written back once.
 *
 * Addresses are measured per executable (config/targets.json cockpit_*), never
 * carried across. Every one is checked against guest memory before anything is
 * patched: the vtable's type name, slot 5 -> the descriptor -> the apply() code,
 * the in-car field-of-view code's five instructions, and a lifted apply(). Any
 * mismatch logs once and leaves the game untouched.
 *
 * Unset or 0 (the active mode's value): the descriptor is not touched and the game runs exactly as before
 * (the wrapper is only registered under the descriptor's own address, which nothing
 * calls). The first non-zero value points the descriptor at itself, one aligned
 * guest word, so the vtable call lands in the wrapper; it stays there afterwards and
 * only runs the game's apply() when the value is 0 again.
 */
#include "gt5p_cockpit_fov.h"
#include "ppu_context.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef GT5P_COCKPIT_VTABLE
#define GT5P_COCKPIT_VTABLE 0
#define GT5P_COCKPIT_APPLY_OPD 0
#define GT5P_COCKPIT_APPLY 0
#define GT5P_COCKPIT_FOVY_CODE 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_cockpit_entry;
extern const gt5p_cockpit_entry function_table[];
extern const uint64_t function_table_count;
extern uint8_t* vm_base;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
}

namespace {

constexpr uint32_t kImageLo = 0x00010000u;
constexpr uint32_t kImageHi = 0x02000000u;
constexpr uint32_t kInCarOwner = 0x08;      /* InCarCamera: its CameraOnboard */
constexpr uint32_t kOwnerInCarFovy = 0x368; /* CameraOnboard: in-car field of view, degrees */
constexpr char kTypeName[] = "N8GTCamera11InCarCameraE";
/* cmpwi cr7,r5,1; bnelr cr7; lfs f0,0x368(r3); stfs f0,0x70(r4); blr */
constexpr uint32_t kInCarFovyCode[5] = {0x2F850001u, 0x4C9E0020u, 0xC0030368u, 0xD0040070u, 0x4E800020u};

void (*s_apply)(ppu_context*);
bool s_found;                     /* every check passed and the wrapper is registered */
bool s_wrapped;                   /* the descriptor points at itself */
/* The F1 page writes these on another thread. */
std::atomic<bool> s_relative{false};
std::atomic<int> s_deg{0};        /* absolute: vertical degrees, 0 = the game's */
std::atomic<int> s_add{0};        /* relative: degrees added, 0 = the game's */

uint32_t rd32(uint32_t ea)
{
    uint32_t v;
    memcpy(&v, vm_base + ea, 4);
    return __builtin_bswap32(v);
}
void wr32(uint32_t ea, uint32_t v)
{
    v = __builtin_bswap32(v);
    memcpy(vm_base + ea, &v, 4);
}
float rdf(uint32_t ea) { const uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }
void wrf(uint32_t ea, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(ea, u); }
bool in_image(uint32_t ea, uint32_t n = 4) { return ea >= kImageLo && ea <= kImageHi - n; }
/* CameraOnboard objects live on the guest heap, not in the image. */
bool in_guest(uint32_t ea) { return ea >= kImageLo && ea < 0xF0000000u - 0x400u && (ea & 3) == 0; }

/* 0 stays 0 (the game's); anything else is held to the setting's range. */
int clamp_abs(int v)
{
    if (v <= 0) return 0;
    return v < GT5P_COCKPIT_FOV_MIN ? GT5P_COCKPIT_FOV_MIN : v > GT5P_COCKPIT_FOV_MAX ? GT5P_COCKPIT_FOV_MAX : v;
}
int clamp_rel(int v)
{
    return v < GT5P_COCKPIT_FOV_ADD_MIN ? GT5P_COCKPIT_FOV_ADD_MIN : v > GT5P_COCKPIT_FOV_ADD_MAX ? GT5P_COCKPIT_FOV_ADD_MAX : v;
}
bool env_relative(const char* e) { return e && (e[0] == 'r' || e[0] == 'R'); }

void incar_apply(ppu_context* ctx)
{
    const uint32_t self = (uint32_t)ctx->gpr[3];   /* the InCarCamera */
    s_apply(ctx);
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
    const uint32_t owner = in_guest(self) ? rd32(self + kInCarOwner) : 0;
    if (!in_guest(owner)) return;
    /* The owner keeps the value between ticks, so what is there is the game's own
     * number unless it is the one written here last time. */
    static uint32_t last_owner;
    static float last_written, game_fov;
    static int logged;
    const bool relative = s_relative.load(std::memory_order_relaxed);
    const int value = relative ? s_add.load(std::memory_order_relaxed) : s_deg.load(std::memory_order_relaxed);
    if (value == 0) {
        if (owner == last_owner && last_written != 0.0f && rdf(owner + kOwnerInCarFovy) == last_written)
            wrf(owner + kOwnerInCarFovy, game_fov);   /* switched off while driving: once */
        last_written = 0.0f;
        last_owner = 0;
        return;
    }
    const float now = rdf(owner + kOwnerInCarFovy);
    if (owner != last_owner || now != last_written) {
        game_fov = now;
        last_owner = owner;
    }
    if (relative && !(game_fov > 1.0f && game_fov < 179.0f)) return;   /* not a field of view */
    const float want = relative ? fminf(fmaxf(game_fov + (float)value, 10.0f), 140.0f) : (float)value;
    if (logged < 8 && want != last_written) {
        logged++;
        fprintf(stderr, "[cockpit-fov] the game's cockpit field of view %.1f degrees, now %.1f\n", game_fov, want);
    }
    last_written = want;
    wrf(owner + kOwnerInCarFovy, last_written);
}

/* Every pinned address agrees with what is in guest memory. */
const char* verify()
{
    const uint32_t vt = GT5P_COCKPIT_VTABLE, opd = GT5P_COCKPIT_APPLY_OPD;
    const uint32_t code = GT5P_COCKPIT_APPLY, fovy = GT5P_COCKPIT_FOVY_CODE;
    if (!vt || !opd || !code || !fovy) return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt, 8 + 6 * 4) || !in_image(opd, 8) || !in_image(code) || !in_image(fovy, 20))
        return "an address is outside the executable";
    /* vtable: {0, type information, virtual functions...}; type information:
     * {its own vtable, name, ...}. */
    if (rd32(vt) != 0) return "vtable header";
    const uint32_t ti = rd32(vt + 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kTypeName) || memcmp(vm_base + name, kTypeName, sizeof kTypeName) != 0)
        return "vtable is not GTCamera::InCarCamera's";
    if (rd32(vt + 8 + 5 * 4) != opd) return "apply() slot";
    if (rd32(opd) != code) return "apply() descriptor";
    for (int i = 0; i < 5; i++)
        if (rd32(fovy + 4 * i) != kInCarFovyCode[i]) return "in-car field-of-view code";
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == code) s_apply = function_table[i].func;
    if (!s_apply) return "apply() is not in the lifted code";
    return nullptr;
}

void refresh()
{
    const bool relative = s_relative.load();
    const int value = relative ? s_add.load() : s_deg.load();
    static int was_value = 0;
    static bool was_relative = false;
    if (!s_found) return;
    if (value != 0 && !s_wrapped) {
        /* The descriptor's own address stands in for the function: the vtable call
         * reads it and lands in the wrapper registered under that address. */
        wr32(GT5P_COCKPIT_APPLY_OPD, GT5P_COCKPIT_APPLY_OPD);
        s_wrapped = true;
    }
    if (value != was_value || relative != was_relative) {
        if (!value) printf("[cockpit-fov] cockpit field of view: the game's\n");
        else if (relative) printf("[cockpit-fov] cockpit field of view: the game's %+d degrees\n", value);
        else printf("[cockpit-fov] cockpit field of view %d degrees top to bottom\n", value);
    }
    was_value = value;
    was_relative = relative;
}

}  // namespace

void gt5p_cockpit_fov_install()
{
    const char* kill = getenv("GT5P_COCKPIT_FOV_HOOK");
    if (kill && !strcmp(kill, "0")) return;
    if (const char* why = verify()) {
        if (GT5P_COCKPIT_VTABLE)   /* measured but not matching: say so; unmeasured stays quiet */
            fprintf(stderr, "[cockpit-fov] %s: cockpit field of view unavailable\n", why);
        else {
            const char* d = getenv("GT5P_COCKPIT_FOV_DEG");
            const char* a = getenv("GT5P_COCKPIT_FOV_ADD");
            if ((d && atoi(d)) || (a && atoi(a)))
                fprintf(stderr, "[cockpit-fov] %s: cockpit field of view settings ignored\n", why);
        }
        return;
    }
    ppu_register_function(GT5P_COCKPIT_APPLY_OPD, incar_apply);
    s_found = true;
    const char* d = getenv("GT5P_COCKPIT_FOV_DEG");
    const char* a = getenv("GT5P_COCKPIT_FOV_ADD");
    s_relative = env_relative(getenv("GT5P_COCKPIT_FOV_MODE"));
    s_deg = clamp_abs(d ? atoi(d) : 0);
    s_add = clamp_rel(a ? atoi(a) : 0);
    refresh();
}

bool gt5p_cockpit_fov_available() { return s_found; }

void gt5p_cockpit_fov_set_relative(bool relative) { s_relative = relative; refresh(); }
void gt5p_cockpit_fov_set_deg(int degrees) { s_deg = clamp_abs(degrees); refresh(); }
void gt5p_cockpit_fov_set_add(int degrees) { s_add = clamp_rel(degrees); refresh(); }
