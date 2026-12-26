/* Live PPU-side LOD and shadow/pass detail control for GT5 (01.04 & 02.11).
 *
 * Discovers all guest addresses from RTTI + PPC code patterns at startup:
 *  - GTRender::CarGraphics::Impl::CallNormalRender / ...WithWheels /
 *    CallShadowRender / CallReflectRender (vtable slot 0 OPDs)
 *  - PDIGraphics global render-state T (+0x10) and K (+0x14) floats
 *  - CarGraphics global small-car factor (+4)
 *  - GTCourse::EnvironmentParameterInterface secondary vtable slot 2 thunk
 *    (and primary vtable slot) + parameter object's lod / lodEnv / shadowMap
 *    offsets
 *
 *  - GTCourse::CrowdRenderObject's render, GTRender::CarGraphics::Impl::
 *    WindowTextureRender's gate, addLight.enableShadowCount and the render
 *    state's "roughest level" bit (how to find these four, and what each does,
 *    comes from gt5-recomp's gt5_carlod.cpp, MIT: third_party_notices/)
 *
 * When all settings are at their defaults (and GT5P_LOD_PROBE is off), no
 * guest OPDs are patched. Changing any setting live from the F1 menu updates
 * atomic parameters and patches/restores OPDs safely.
 */
#include "gt5p_lod.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "ppu_context.h"

extern "C" {
extern uint8_t* vm_base;
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t   function_table_count;
void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern volatile int g_ps3_ab;                       /* spu_coherency.c: the state of a GT5P_AB test */
}

/* Shared CameraOnboard::update OPD hook in gt5p_free_look.cpp so both
 * features compose cleanly instead of colliding on vtable slot 29. */
bool gt5p_free_look_chain_camera(uint32_t opd, bool (*pre)(uint32_t), void (*post)(uint32_t, bool), uint32_t* orig_code_out);
void gt5p_free_look_need_camera(bool want);

namespace {

/* Guest ELF image bounds (PS3 main executable lives in 0x00010000..0x02000000). */
constexpr uint32_t kImageLo = 0x00010000u;
constexpr uint32_t kImageHi = 0x02000000u;

inline bool in_image(uint32_t ea) {
    return ea >= kImageLo && ea + 4u <= kImageHi;
}

inline uint32_t rd32(uint32_t ea) {
    const uint8_t* p = vm_base + ea;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline void wr32(uint32_t ea, uint32_t v) {
    uint8_t* p = vm_base + ea;
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

inline uint8_t rd8(uint32_t ea) { return vm_base[ea]; }
inline void wr8(uint32_t ea, uint8_t v) { vm_base[ea] = v; }

inline float rdf(uint32_t ea) {
    uint32_t u = rd32(ea);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

inline uint32_t fbits(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

inline int32_t s16(uint32_t w) {
    return (int32_t)(int16_t)(w & 0xFFFFu);
}

inline bool plausible(float f) {
    return std::isfinite(f) && f > 1e-6f && f < 1e7f;
}

void drain_trampolines(ppu_context* ctx) {
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
}

void (*lookup_lifted(uint32_t code))(ppu_context*) {
    uint64_t lo = 0, hi = function_table_count;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        uint32_t a = (uint32_t)function_table[mid].addr;
        if (a == code) return function_table[mid].func;
        if (a < code) lo = mid + 1; else hi = mid;
    }
    return nullptr;
}

/* Scan guest image for a 4-byte aligned big-endian word. */
uint32_t find_word(uint32_t val, uint32_t from) {
    uint32_t ea = (from + 3u) & ~3u;
    if (ea < kImageLo) ea = kImageLo;
    for (; ea + 4u <= kImageHi; ea += 4u) {
        if (rd32(ea) == val) return ea;
    }
    return 0;
}

int count_words(uint32_t val) {
    int n = 0;
    for (uint32_t ea = find_word(val, kImageLo); ea; ea = find_word(val, ea + 4u)) n++;
    return n;
}

uint32_t find_cstr(const char* s) {
    const size_t len = strlen(s) + 1; /* include NUL */
    const uint8_t* base = vm_base + kImageLo;
    const size_t span = kImageHi - kImageLo;
    uint32_t found = 0;
    int hits = 0;
    for (size_t pos = 0; pos + len <= span; ) {
        const void* m = memchr(base + pos, s[0], span - pos - len + 1);
        if (!m) break;
        const size_t off = (const uint8_t*)m - base;
        if (memcmp(base + off, s, len) == 0) {
            found = kImageLo + (uint32_t)off;
            hits++;
        }
        pos = off + 1;
    }
    return hits == 1 ? found : 0;
}

uint32_t find_typeinfo(const char* name) {
    const uint32_t name_ea = find_cstr(name);
    if (!name_ea) return 0;
    uint32_t ti = 0;
    int hits = 0;
    for (uint32_t h = find_word(name_ea, kImageLo); h; h = find_word(name_ea, h + 4u)) {
        if (in_image(h - 4u) && in_image(rd32(h - 4u))) {
            ti = h - 4u;
            hits++;
        }
    }
    return hits == 1 ? ti : 0;
}

int find_vtables(const char* name, uint32_t* out, int max_out) {
    const uint32_t ti = find_typeinfo(name);
    if (!ti) return 0;
    int n = 0;
    for (uint32_t v = find_word(ti, kImageLo); v && n < max_out; v = find_word(ti, v + 4u)) {
        if (rd32(v - 4u) == 0 && in_image(rd32(v + 4u))) {
            out[n++] = v - 4u;
        }
    }
    return n;
}

uint32_t find_group(uint32_t ti, uint32_t off) {
    const uint32_t neg = 0u - off;
    uint32_t found = 0;
    int n = 0;
    for (uint32_t v = find_word(ti, kImageLo); v; v = find_word(ti, v + 4u)) {
        if (rd32(v - 4u) == neg && in_image(rd32(v + 4u))) {
            found = v + 4u;
            n++;
        }
    }
    return n == 1 ? found : 0;
}

int vmi_base_offset(uint32_t ti, uint32_t base_ti) {
    const uint32_t n = rd32(ti + 0xCu);
    if (n == 0 || n > 16) return -1;
    for (uint32_t i = 0; i < n; i++) {
        if (rd32(ti + 0x10u + 8u * i) == base_ti) {
            return (int)(rd32(ti + 0x14u + 8u * i) >> 8);
        }
    }
    return -1;
}

struct Pat { uint32_t val; uint32_t mask; };
constexpr uint32_t kH = 0xFFFF0000u;
constexpr uint32_t kF = 0xFFFFFFFFu;

int find_code(const Pat* pat, int n, uint32_t* out_ea) {
    int hits = 0;
    uint32_t last = 0;
    for (uint32_t ea = kImageLo; ea + 4u * (uint32_t)n <= kImageHi; ea += 4u) {
        if ((rd32(ea) & pat[0].mask) != pat[0].val) continue;
        bool ok = true;
        for (int k = 1; k < n; k++) {
            if ((rd32(ea + 4u * (uint32_t)k) & pat[k].mask) != pat[k].val) { ok = false; break; }
        }
        if (ok) { last = ea; hits++; }
    }
    if (hits == 1 && out_ea) *out_ea = last;
    return hits;
}

uint32_t branch_target(uint32_t ea) {
    const uint32_t w = rd32(ea);
    if ((w >> 26) != 18u || (w & 2u)) return 0;
    int32_t off = (int32_t)(w & 0x03FFFFFCu);
    if (off & 0x02000000) off -= 0x04000000;
    return ea + (uint32_t)off;
}

uint32_t bl_target(uint32_t ea) {
    const uint32_t w = rd32(ea);
    if ((w & 0xFC000003u) != 0x48000001u) return 0;
    return branch_target(ea);
}

uint32_t through_stub(uint32_t t) {
    if (in_image(t) && rd32(t) == 0xF8410028u &&
        (rd32(t + 4u) >> 16) == 0x3C42u && (rd32(t + 8u) >> 16) == 0x3842u) {
        return branch_target(t + 12u);
    }
    return t;
}

bool calls_into(uint32_t code, int n_insns, uint32_t inside) {
    for (int i = 0; i < n_insns; i++) {
        const uint32_t t = bl_target(code + 4u * (uint32_t)i);
        if (!t || t > inside || inside - t >= 0x200u) continue;
        bool blr = false;
        for (uint32_t ea = t; ea < inside && !blr; ea += 4u) blr = (rd32(ea) == 0x4E800020u);
        if (!blr) return true;
    }
    return false;
}

bool reaches(uint32_t code, int depth, uint32_t inside) {
    for (int i = 0; i < 512; i++) {
        const uint32_t ea = code + 4u * (uint32_t)i;
        if (!in_image(ea)) break;
        const uint32_t w = rd32(ea);
        if (w == 0x4E800020u) {
            const uint32_t nx = rd32(ea + 4u);
            if ((nx >> 16) == 0xF821u || nx == 0x7C0802A6u) break;
            continue;
        }
        if ((w >> 26) != 18u) continue;
        const bool link = (w & 1u) != 0;
        const uint32_t raw = branch_target(ea);
        if (!link && raw > code && raw < code + 4u * 512u) continue;
        const uint32_t t = through_stub(raw);
        if (!t || !in_image(t)) continue;
        if (t <= inside && inside - t < 0x200u) {
            bool blr = false;
            for (uint32_t a = t; a < inside && !blr; a += 4u) blr = (rd32(a) == 0x4E800020u);
            if (!blr) return true;
        }
        if (depth > 1 && reaches(t, depth - 1, inside)) return true;
        if (!link) break;
    }
    return false;
}

/* ---- Code patterns ------------------------------------------------------- */
const Pat kTPickToc[] = {{0x81220000u, kH}, {0x38600000u, kF}, {0xC1A90010u, kF}, {0xFF8D0800u, kF}};
const Pat kTPickAbs[] = {{0x3D200000u, kH}, {0x38600000u, kF}, {0xC1A90000u, kH}, {0xFF8D0800u, kF}};
const Pat kKPickToc[] = {{0x81220000u, kH}, {0x54A5103Au, kF}, {0xC1A20000u, kH},
                         {0x7C641B78u, kF}, {0x7CA51670u, kF}, {0xC0090014u, kF}};
const Pat kKPickAbs[] = {{0x3D200000u, kH}, {0x54A5103Au, kF}, {0x7C641B78u, kF},
                         {0x7CA51670u, kF}, {0xC1A90000u, kH}};
const Pat kSmallToc[] = {{0x81220000u, kH}, {0xC1820000u, kH}, {0x38000001u, kF}, {0xC00B0000u, kF},
                         {0xEC210032u, kF}, {0xC1A90004u, kF}, {0xEC210372u, kF}, {0xEC2107F2u, kF},
                         {0xFF816000u, kF}};
const Pat kSmallAbs[] = {{0x3D200000u, kH}, {0x38000001u, kF}, {0xC1AB0000u, kF}, {0xEC210372u, kF},
                         {0xC0090000u, kH}, {0x3D200000u, kH}, {0xEC210032u, kF}, {0xC0090000u, kH},
                         {0xEC2107F2u, kF}, {0xFF810000u, kF}};

constexpr int kCalls = 4;
enum { kCallNormal = 0, kCallWheels = 1, kCallShadow = 2, kCallReflect = 3 };
const char* const kCallNames[kCalls] = {
    "N8GTRender11CarGraphics4Impl16CallNormalRenderE",
    "N8GTRender11CarGraphics4Impl26CallNormalRenderWithWheelsE",
    "N8GTRender11CarGraphics4Impl16CallShadowRenderE",
    "N8GTRender11CarGraphics4Impl17CallReflectRenderE",
};
const char* const kCallShort[kCalls] = {"normal", "wheels", "shadow", "reflect"};

/* Shadow map blocks relative to s_lod inside GTCourse parameter object:
 * shadowMap (-0xCC), shadowMapOnBoard (-0x88), shadowMapInterior (-0x44).
 * Each block has .far at +0x14 and .splitCount at +0x20. */
constexpr uint32_t kShadowRel[3] = {0xCCu, 0x88u, 0x44u};

struct CarSlot {
    uint32_t opd;
    uint32_t orig_code;
    void (*fn)(ppu_context*);
    bool armed;
};

constexpr int kEnvSlotsMax = 4;
struct EnvSlot {
    uint32_t opd;
    uint32_t orig_code;
    uint32_t this_adj;
    bool     thunk_here;
    void (*fn)(ppu_context*);
    bool     armed;
};

CarSlot  s_car[kCalls] = {};
int      s_car_found   = 0;
uint32_t s_t_ea        = 0;
uint32_t s_k_ea        = 0;
uint32_t s_small_ea    = 0;

EnvSlot  s_env[kEnvSlotsMax] = {};
int      s_env_count   = 0;
uint32_t s_push_tail   = 0;
uint32_t s_lod_off     = 0;

/* Extra lights: offset of light.addLight.enableShadowCount in the parameter object. */
uint32_t s_light_sc    = 0;
/* Render state's "roughest level" bit: its byte and mask. */
uint32_t s_rough_ea    = 0;
uint8_t  s_rough_mask  = 0;
/* The race camera's update, and its own "no back mirror" byte. */
CarSlot  s_camera      = {};
uint32_t s_nomirror    = 0;
/* Whole calls: the crowd's render, and the cockpit glass effect. */
CarSlot  s_crowd       = {};
CarSlot  s_window      = {};
uint32_t s_win_gate    = 0;   /* outer gate byte from the Impl; 0 = none in this build */
uint32_t s_win_mgr     = 0;   /* window manager pointer from the Impl; its byte +8 is the gate then */

bool     s_inited      = false;
bool     s_probe       = false;
bool     s_views       = false;   /* GT5P_LOD_PROBE=2: list a few frames view by view */
std::atomic<int> s_views_left{0};

/* Active atomic config (read on PPU render thread, written by UI/init). */
std::atomic<int>  s_car_detail{100};
std::atomic<int>  s_track_detail{100};
std::atomic<int>  s_simplest{0};
std::atomic<int>  s_car_shadows{1};
std::atomic<int>  s_car_reflections{1};
std::atomic<int>  s_shadow_dist{100};
std::atomic<int>  s_shadow_cascades{-1};
std::atomic<int>  s_shadow_simple{0};
std::atomic<int>  s_light_shadows{-1};
std::atomic<int>  s_crowd_on{1};
std::atomic<int>  s_window_on{1};
std::atomic<int>  s_mirror_on{1};
/* The small pictures: the mirror (512 wide against the main picture's 1280) and the car reflection cube
 * (faces of 256). The game picks their models by the main picture's distances. */
struct SmallView {
    std::atomic<int>      detail{40};     /* percent; 100 = as the game does */
    bool                  ab = false;     /* "<n>,3": only in the "on" stretches of GT5P_AB */
    uint32_t              ret[2] = {};    /* return addresses of the calls that draw it */
    std::atomic<unsigned> pushes{0};      /* environment pushes made at its detail */
    bool active() const { return ret[0] && detail.load(std::memory_order_relaxed) != 100; }
};
SmallView s_mirror_view, s_cube_view;   /* the cube's starts at 100: no gain measured at 40 */
std::atomic<unsigned> s_draws{0};

/* The two layers behind the values above. */
std::mutex    s_cfg_lock;
Gt5pLodConfig s_player, s_caps;
bool          s_rt_shadow = false;   /* rays draw the sun's shadows: gt5p_lod_rt_shadow */

/* Last track LOD factor pushed into K, so car_render can cancel it out and
 * apply car_detail independently of track_detail. */
std::atomic<float> s_world_used{1.0f};
std::atomic<float> s_world_k{0.0f};

struct Saved {
    uint32_t ea[16];
    uint32_t old_v[16];
    uint32_t new_v[16];
    uint8_t  sz[16];
    int      n;
};

void save32(Saved& sv, uint32_t ea, uint32_t v) {
    if (sv.n >= 16) return;
    sv.ea[sv.n] = ea; sv.old_v[sv.n] = rd32(ea); sv.new_v[sv.n] = v; sv.sz[sv.n] = 4; sv.n++;
    wr32(ea, v);
}

void save8(Saved& sv, uint32_t ea, uint8_t v) {
    if (sv.n >= 16) return;
    sv.ea[sv.n] = ea; sv.old_v[sv.n] = rd8(ea); sv.new_v[sv.n] = v; sv.sz[sv.n] = 1; sv.n++;
    wr8(ea, v);
}

void restore_saved(const Saved& sv) {
    for (int i = sv.n - 1; i >= 0; i--) {
        if (sv.sz[i] == 4 && rd32(sv.ea[i]) == sv.new_v[i]) wr32(sv.ea[i], sv.old_v[i]);
        else if (sv.sz[i] == 1 && rd8(sv.ea[i]) == (uint8_t)sv.new_v[i]) wr8(sv.ea[i], (uint8_t)sv.old_v[i]);
    }
}

/* GT5P_LOD_PROBE=2: every 6000 pushes the next 160 calls are listed in order,
 * with who called them, to tell the views of a frame apart (the mirror's). */
void view_note(const char* what, uint32_t param, ppu_context* ctx) {
    if (!s_views || s_views_left.load(std::memory_order_relaxed) <= 0) return;
    if (s_views_left.fetch_sub(1, std::memory_order_relaxed) <= 0) return;
    const uint32_t sp = (uint32_t)ctx->gpr[1];
    uint32_t up[4] = {0, 0, 0, 0};
    uint32_t f = sp;
    for (int i = 0; i < 4; i++) {
        if (f < kImageLo || f >= 0xF0000000u || (f & 7u)) break;
        f = rd32(f + 4u);
        if (f < kImageLo || f >= 0xF0000000u || (f & 7u)) break;
        up[i] = rd32(f + 0x14u);
    }
    static const auto t0 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    fprintf(stderr, "[lod-view] %.3f %s param=%08X K=%.4g T=%.4g r3=%08X lr=%08X up=%08X %08X %08X %08X\n",
            ms, what, param, s_k_ea ? rdf(s_k_ea) : 0.0f, s_t_ea ? rdf(s_t_ea) : 0.0f,
            (uint32_t)ctx->gpr[3], (uint32_t)ctx->lr, up[0], up[1], up[2], up[3]);
}

/* The factor for the view being drawn: a small view's inside the call that draws it, else 1.
 * That call is two frames up from the environment's push and three from a car's render. */
float view_factor(const ppu_context* ctx, bool push) {
    if (!s_mirror_view.active() && !s_cube_view.active()) return 1.0f;
    uint32_t f = (uint32_t)ctx->gpr[1];
    for (int i = 0; i < 5; i++) {
        if (f < kImageLo || f >= 0xF0000000u || (f & 7u)) break;
        f = rd32(f + 4u);
        if (f < kImageLo || f >= 0xF0000000u || (f & 7u)) break;
        const uint32_t lr = rd32(f + 0x14u);
        for (SmallView* v : {&s_mirror_view, &s_cube_view}) {
            if (!lr || (lr != v->ret[0] && lr != v->ret[1])) continue;
            if (v->ab && g_ps3_ab != 1) return 1.0f;
            if (push) v->pushes.fetch_add(1, std::memory_order_relaxed);
            return (float)v->detail.load(std::memory_order_relaxed) * 0.01f;
        }
    }
    return 1.0f;
}

void car_render(int idx, ppu_context* ctx) {
    view_note(kCallShort[idx], 0, ctx);
    static std::atomic<uint32_t> s_cnt[kCalls];
    const uint32_t n = s_cnt[idx].fetch_add(1, std::memory_order_relaxed);
    if (s_probe && (n % 600u) == 0u) {
        fprintf(stderr, "[lod-probe] car[%s] #%u | K=%.4g T=%.4g small=%.4g | car=%d%% track=%d%%\n",
                kCallShort[idx], n,
                s_k_ea ? rdf(s_k_ea) : 0.0f,
                s_t_ea ? rdf(s_t_ea) : 0.0f,
                s_small_ea ? rdf(s_small_ea) : 0.0f,
                s_car_detail.load(std::memory_order_relaxed),
                s_track_detail.load(std::memory_order_relaxed));
    }

    if (idx <= kCallWheels) s_draws.fetch_add(1, std::memory_order_relaxed);
    if (idx == kCallShadow  && !s_car_shadows.load(std::memory_order_relaxed))     return;
    if (idx == kCallReflect && !s_car_reflections.load(std::memory_order_relaxed)) return;

    const float view_m = idx != kCallShadow ? view_factor(ctx, false) : 1.0f;
    const float car_m = (float)s_car_detail.load(std::memory_order_relaxed) * 0.01f * view_m;
    float eff_m = car_m;
    /* If the track push scaled K/T for this view, cancel its factor so cars
     * strictly honour car_detail. */
    const float wk = s_world_k.load(std::memory_order_relaxed);
    const float wm = s_world_used.load(std::memory_order_relaxed);
    if (wk > 0.0f && wm != 1.0f && s_k_ea) {
        const float cur_k = rdf(s_k_ea);
        if (std::fabs(cur_k - wk) <= wk * 1e-4f) {
            eff_m = car_m / wm;
        }
    }

    Saved sv{};
    if (std::fabs(eff_m - 1.0f) > 1e-4f) {
        if (s_k_ea) {
            const float k = rdf(s_k_ea);
            if (plausible(k)) save32(sv, s_k_ea, fbits(k * eff_m));
        }
        if (s_t_ea) {
            const float t = rdf(s_t_ea);
            if (plausible(t)) save32(sv, s_t_ea, fbits(t / eff_m));
        }
    }
    if (std::fabs(car_m - 1.0f) > 1e-4f && s_small_ea) {
        const float sf = rdf(s_small_ea);
        if (plausible(sf)) save32(sv, s_small_ea, fbits(sf * car_m));
    }

    /* The simplest models, in this shadow layer only. */
    bool rough_set = false;
    if (idx == kCallShadow && s_rough_ea && s_shadow_simple.load(std::memory_order_relaxed)) {
        const uint8_t b = rd8(s_rough_ea);
        if (!(b & s_rough_mask)) { wr8(s_rough_ea, (uint8_t)(b | s_rough_mask)); rough_set = true; }
    }

    s_car[idx].fn(ctx);
    drain_trampolines(ctx);

    if (rough_set) wr8(s_rough_ea, (uint8_t)(rd8(s_rough_ea) & ~s_rough_mask));
    if (sv.n) restore_saved(sv);
}

void crowd_render(ppu_context* ctx) {
    if (!s_crowd_on.load(std::memory_order_relaxed)) return;
    s_crowd.fn(ctx);
    drain_trampolines(ctx);
}

/* GTCamera::CameraOnboard builds each view's draw flags in its update; its byte
 * noDispBackMirror (a script switch of the game) keeps the mirror out of them,
 * so the frame is planned without the mirror's pass. Set only around the
 * update, and only where the game has it clear. */
bool s_camera_chained = false;

bool camera_mirror_pre(uint32_t cam) {
    const bool set = !s_mirror_on.load(std::memory_order_relaxed) && cam >= kImageLo && cam < 0xF0000000u &&
                     rd8(cam + s_nomirror) == 0;
    if (set) wr8(cam + s_nomirror, 1);
    return set;
}

void camera_mirror_post(uint32_t cam, bool set) {
    if (set && rd8(cam + s_nomirror) == 1) wr8(cam + s_nomirror, 0);
}

void camera_update(ppu_context* ctx) {
    const uint32_t cam = (uint32_t)ctx->gpr[3];
    const bool set = camera_mirror_pre(cam);
    s_camera.fn(ctx);
    drain_trampolines(ctx);
    camera_mirror_post(cam, set);
}

/* The call also binds the glass textures, so it always runs; only the gate of
 * the particle jobs is cleared around it. */
void window_render(ppu_context* ctx) {
    uint32_t ea = 0;
    if (!s_window_on.load(std::memory_order_relaxed)) {
        auto ptr = [](uint32_t a) { return a >= kImageLo && a < 0xF0000000u && !(a & 3u); };
        const uint32_t self = (uint32_t)ctx->gpr[3];
        const uint32_t impl = ptr(self) ? rd32(self + 4u) : 0;
        if (ptr(impl)) {
            if (s_win_gate) ea = impl + s_win_gate;
            else {
                const uint32_t mgr = rd32(impl + s_win_mgr);
                if (ptr(mgr)) ea = mgr + 8u;
            }
        }
    }
    const uint8_t was = ea ? rd8(ea) : 0;
    if (was) wr8(ea, 0);
    s_window.fn(ctx);
    drain_trampolines(ctx);
    if (was && rd8(ea) == 0) wr8(ea, was);
}

template <int I> void car_render_n(ppu_context* ctx) { car_render(I, ctx); }
void (*const kCarWraps[kCalls])(ppu_context*) = {
    car_render_n<0>, car_render_n<1>, car_render_n<2>, car_render_n<3>
};

void env_push(int idx, ppu_context* ctx) {
    const EnvSlot& s = s_env[idx];
    const float track_m = (float)s_track_detail.load(std::memory_order_relaxed) * 0.01f * view_factor(ctx, true);
    const float shad_m  = (float)s_shadow_dist.load(std::memory_order_relaxed) * 0.01f;
    const int   rough   = s_simplest.load(std::memory_order_relaxed);
    const int   casc    = s_shadow_cascades.load(std::memory_order_relaxed);

    const uint32_t whole = (uint32_t)ctx->gpr[3] - s.this_adj;
    uint32_t param = whole + 0x10u;
    if (!(param + s_lod_off + 0x40u < 0xF0000000u &&
          plausible(rdf(param + s_lod_off)) &&
          plausible(rdf(param + s_lod_off + 0x1Cu)))) {
        param = 0;
    }

    static std::atomic<uint32_t> s_ecnt[kEnvSlotsMax];
    const uint32_t en = s_ecnt[idx].fetch_add(1, std::memory_order_relaxed);
    if (s_views && (en % 6000u) == 5999u) s_views_left.store(160, std::memory_order_relaxed);
    view_note("env", param, ctx);
    if (s_probe && (en % 600u) == 0u) {
        if (param) {
            fprintf(stderr, "[lod-probe] env[%d] #%u | param=0x%08X lod=%.4g lodEnv=%.4g rough=%d | shFar=%.4g casc=%d\n",
                    idx, en, param, rdf(param + s_lod_off), rdf(param + s_lod_off + 0x1Cu),
                    (int)rd8(param + s_lod_off + 0x18u),
                    rdf(param + s_lod_off - kShadowRel[0] + 0x14u),
                    (int)rd32(param + s_lod_off - kShadowRel[0] + 0x20u));
        } else {
            fprintf(stderr, "[lod-probe] env[%d] #%u | param=0 (skipped)\n", idx, en);
        }
        fprintf(stderr, "[lod-probe] pushes at the small views' detail: mirror %u, reflection cube %u\n",
                s_mirror_view.pushes.load(std::memory_order_relaxed), s_cube_view.pushes.load(std::memory_order_relaxed));
    }

    Saved sv{};
    if (param) {
        if (std::fabs(track_m - 1.0f) > 1e-4f) {
            save32(sv, param + s_lod_off,         fbits(rdf(param + s_lod_off) / track_m));
            save32(sv, param + s_lod_off + 0x1Cu, fbits(rdf(param + s_lod_off + 0x1Cu) / track_m));
        }
        if (rough) {
            save8(sv, param + s_lod_off + 0x18u,         1);
            save8(sv, param + s_lod_off + 0x1Cu + 0x18u, 1);
        }
        for (int j = 0; j < 3; j++) {
            const uint32_t sh = param + s_lod_off - kShadowRel[j];
            if (casc >= 0) {
                const int32_t cur = (int32_t)rd32(sh + 0x20u);
                if (cur > casc && cur <= 8) save32(sv, sh + 0x20u, (uint32_t)casc);
            }
            if (std::fabs(shad_m - 1.0f) > 1e-4f) {
                const float sf = rdf(sh + 0x14u);
                if (plausible(sf)) save32(sv, sh + 0x14u, fbits(sf * shad_m));
            }
        }
        const int lights = s_light_shadows.load(std::memory_order_relaxed);
        if (lights >= 0 && s_light_sc) {
            const int32_t cur = (int32_t)rd32(param + s_light_sc);
            if (cur > lights && cur <= 64) save32(sv, param + s_light_sc, (uint32_t)lights);
        }
    }

    if (s.thunk_here) {
        ctx->gpr[3] = (uint32_t)((uint32_t)ctx->gpr[3] - s.this_adj);
    }
    s.fn(ctx);
    drain_trampolines(ctx);

    if (sv.n) restore_saved(sv);

    if (s_k_ea) {
        if (param && std::fabs(track_m - 1.0f) > 1e-4f) {
            s_world_used.store(track_m, std::memory_order_relaxed);
            s_world_k.store(rdf(s_k_ea), std::memory_order_relaxed);
        } else {
            s_world_k.store(0.0f, std::memory_order_relaxed);
        }
    }
}

template <int I> void env_push_n(ppu_context* ctx) { env_push(I, ctx); }
void (*const kEnvWraps[kEnvSlotsMax])(ppu_context*) = {
    env_push_n<0>, env_push_n<1>, env_push_n<2>, env_push_n<3>
};

/* The extra lights' push: soon after the lod push's tail, addi r3,rX,<light block>
 * then a bl to code holding lwz r4,0x1B0(r31) (addLight.enableShadowCount). */
void find_light_shadows() {
    for (uint32_t ea = s_push_tail; ea < s_push_tail + 0x400u && !s_light_sc; ea += 4u) {
        const uint32_t w = rd32(ea);
        if ((w >> 26) != 14u || ((w >> 21) & 31u) != 3u || s16(w) < 0x80 || s16(w) >= 0x100) continue;
        for (uint32_t q = 1; q <= 4; q++) {
            const uint32_t t0 = bl_target(ea + 4u * q);
            if (!t0) continue;
            const uint32_t t = through_stub(t0);
            for (uint32_t j = 0; j < 32 && in_image(t); j++)
                if (rd32(t + 4u * j) == 0x809F01B0u) { s_light_sc = (uint32_t)s16(w) + 0x1B0u; break; }
            break;
        }
    }
}

/* The model interpreters' level command: ld r0,0x30(rState); rldicl r9,r0,2,63
 * (levels on); rldicl r0,r0,SH,63 (roughest). Every copy must name one bit. */
void find_roughest_bit() {
    if (!s_k_ea) return;
    int sh = -1;
    for (uint32_t ea = kImageLo; ea + 12u <= kImageHi; ea += 4u) {
        if ((rd32(ea) & 0xFFE0FFFFu) != 0xE8000030u || rd32(ea + 4u) != 0x780917E0u) continue;
        const uint32_t w = rd32(ea + 8u);
        if ((w & 0xFFFF07FFu) != 0x780007E0u) continue;
        const int v = (int)((w >> 11) & 31u);
        if (sh >= 0 && v != sh) return;
        sh = v;
    }
    if (sh < 1) return;
    s_rough_ea   = s_k_ea - 0x14u + 0x30u + (uint32_t)((sh - 1) / 8);
    s_rough_mask = (uint8_t)(0x80u >> ((sh - 1) % 8));
}

/* A class's render (vtable slot 0) whose descriptor only that vtable uses. */
CarSlot find_render(const char* type) {
    uint32_t vts[4] = {};
    if (find_vtables(type, vts, 4) != 1) return {};
    const uint32_t opd = rd32(vts[0] + 8u);
    if (!in_image(opd) || !in_image(rd32(opd)) || count_words(opd) != 1) return {};
    return CarSlot{opd, rd32(opd), lookup_lifted(rd32(opd)), false};
}

void find_skip_calls() {
    CarSlot c = find_render("N8GTCourse17CrowdRenderObjectE");
    if (c.fn) {
        bool li = false, an = false;   /* tests its pass flags first: li r0,0x89; and r0,r3,r0 */
        for (uint32_t k = 0; k < 40; k++) {
            li |= rd32(c.orig_code + 4u * k) == 0x38000089u;
            an |= rd32(c.orig_code + 4u * k) == 0x7C600038u;
        }
        if (li && an) { s_crowd = c; ppu_register_function(c.opd, crowd_render); }
    }
    c = find_render("N8GTRender11CarGraphics4Impl19WindowTextureRenderE");
    if (!c.fn) return;
    uint32_t at = 0, impl = 0;
    for (uint32_t k = 0; k < 24 && !at; k++) {       /* lwz rImpl,4(r3) */
        const uint32_t w = rd32(c.orig_code + 4u * k);
        if ((w >> 26) == 32u && ((w >> 16) & 31u) == 3u && (w & 0xFFFFu) == 4u) { at = k + 1; impl = (w >> 21) & 31u; }
    }
    if (!at) return;
    for (uint32_t k = at; k < at + 10u; k++) {
        const uint32_t w = rd32(c.orig_code + 4u * k), d = w & 0xFFFFu;
        if (((w >> 16) & 31u) != impl) continue;
        if (!s_win_mgr  && k < at + 4u && (w >> 26) == 32u && d >= 0x40u && d <= 0x200u) s_win_mgr = d;
        if (!s_win_gate && (w >> 26) == 34u && d >= 0x1000u && d <= 0x1400u) s_win_gate = d;
    }
    if (s_win_mgr || s_win_gate) { s_window = c; ppu_register_function(c.opd, window_render); }
}

/* The view flags' switch: lbz r0,D(r3); cmpwi cr7,r0,0; bne cr7; ori rA,rS,0x14, with
 * an ori rB,rS,4 shortly before. The update is the camera's vtable slot 29. */
void find_mirror() {
    uint32_t off = 0; int hits = 0;
    for (uint32_t ea = kImageLo + 0x30u; ea + 4u <= kImageHi; ea += 4u) {
        const uint32_t w = rd32(ea), l = rd32(ea - 12u);
        if ((w >> 26) != 24u || (w & 0xFFFFu) != 0x14u || (l & 0xFFFF0000u) != 0x88030000u) continue;
        if ((l & 0xFFFFu) < 0x200u || (l & 0xFFFFu) >= 0x800u) continue;
        if (rd32(ea - 8u) != 0x2F800000u || (rd32(ea - 4u) & 0xFFFF0000u) != 0x409E0000u) continue;
        bool four = false;
        for (uint32_t k = 4; k < 12 && !four; k++) {
            const uint32_t v = rd32(ea - 4u * k);
            four = (v >> 26) == 24u && (v & 0xFFFFu) == 4u && ((v >> 21) & 31u) == ((w >> 21) & 31u);
        }
        if (four) { off = l & 0xFFFFu; hits++; }
    }
    uint32_t vts[4] = {};
    if (hits != 1 || find_vtables("N8GTCamera13CameraOnboardE", vts, 4) != 1) return;
    const uint32_t opd = rd32(vts[0] + 8u + 29u * 4u);
    if (!in_image(opd)) return;
    /* Chain onto gt5p_free_look's OPD handler when it owns vtable slot 29 so
     * neither feature overwrites the other's registration or unpatches the OPD.
     * GT5P_CAMERA_HOOK_CHAIN=0 restores independent patching. */
    const char* ch = getenv("GT5P_CAMERA_HOOK_CHAIN");
    uint32_t orig_code = 0;
    if (!(ch && ch[0] == '0') &&
        gt5p_free_look_chain_camera(opd, camera_mirror_pre, camera_mirror_post, &orig_code)) {
        s_nomirror = off;
        s_camera = CarSlot{opd, orig_code, nullptr, false};
        s_camera_chained = true;
        return;
    }
    if (!in_image(rd32(opd))) return;
    s_camera = CarSlot{opd, rd32(opd), lookup_lifted(rd32(opd)), false};
    if (!s_camera.fn) { s_camera = {}; return; }
    s_nomirror = off;
    ppu_register_function(opd, camera_update);
}

/* The mirror's pass is one virtual call between two calls with 0x900 and 0x901:
 * li r3,0x900; bl; ...; bctrl; ...; li r3,0x901. The address after the bctrl is
 * the return address its whole call chain sees. */
void find_mirror_pass() {
    uint32_t ret = 0; int hits = 0;
    for (uint32_t ea = kImageLo; ea + 0x50u <= kImageHi; ea += 4u) {
        if (rd32(ea) != 0x38600900u) continue;
        uint32_t call = 0; int calls = 0; bool end = false;
        for (uint32_t q = ea + 4u; q < ea + 0x48u && !end; q += 4u) {
            const uint32_t w = rd32(q);
            if (w == 0x4E800421u) { call = q; calls++; }
            end = w == 0x38600901u;
        }
        if (end && calls == 1) { ret = call + 4u; hits++; }
    }
    if (hits == 1) s_mirror_view.ret[0] = ret;
}

/* One face of the reflection cube (gt5p_reflect.cpp's function): lbz r0,0x28(r3); ...; li r3,0x4100; ...;
 * li r0,0x4500; ...; bctrl; ...; bctrl; lbz r0,0x28(rN). The two calls draw its two scene lists. */
void find_cube_face() {
    uint32_t ret[2] = {}; int hits = 0;
    for (uint32_t ea = kImageLo; ea + 0x170u <= kImageHi; ea += 4u) {
        if (rd32(ea) != 0x88030028u) continue;
        int stage = 0, calls = 0; uint32_t r[2] = {}; bool end = false;
        for (uint32_t q = ea + 4u; q < ea + 0x168u && !end; q += 4u) {
            const uint32_t w = rd32(q);
            if (stage == 0) stage = w == 0x38604100u;
            else if (stage == 1) { if (w == 0x38004500u) stage = 2; }
            else if (w == 0x4E800421u) { if (calls < 2) r[calls] = q + 4u; calls++; }
            else end = (w & 0xFFE0FFFFu) == 0x88000028u;
        }
        if (end && calls == 2) { ret[0] = r[0]; ret[1] = r[1]; hits++; }
    }
    if (hits == 1) { s_cube_view.ret[0] = ret[0]; s_cube_view.ret[1] = ret[1]; }
}

void discover_targets() {
    /* 1. Car render vtables (slot 0). */
    for (int i = 0; i < kCalls; i++) {
        uint32_t vts[4] = {};
        if (find_vtables(kCallNames[i], vts, 4) != 1) continue;
        const uint32_t opd = rd32(vts[0] + 8u);
        if (!in_image(opd) || count_words(opd) != 1) continue;
        const uint32_t code = rd32(opd);
        void (*fn)(ppu_context*) = lookup_lifted(code);
        if (!fn) continue;
        s_car[i] = CarSlot{opd, code, fn, false};
        ppu_register_function(opd, kCarWraps[i]);
        s_car_found++;
    }

    /* 2. PDIGraphics T (+0x10) and K (+0x14). */
    uint32_t ta = 0, tb = 0, ka = 0, kb = 0;
    const int nta = find_code(kTPickToc, (int)(sizeof(kTPickToc) / sizeof(Pat)), &ta);
    const int ntb = find_code(kTPickAbs, (int)(sizeof(kTPickAbs) / sizeof(Pat)), &tb);
    const int nka = find_code(kKPickToc, (int)(sizeof(kKPickToc) / sizeof(Pat)), &ka);
    const int nkb = find_code(kKPickAbs, (int)(sizeof(kKPickAbs) / sizeof(Pat)), &kb);
    if (nta + ntb == 1 && nka + nkb == 1) {
        if (nta == 1 && nka == 1) {
            uint32_t cb_vts[4] = {};
            const int nvt = find_vtables("N11PDIGraphics8ModelSet8CallbackE", cb_vts, 4);
            uint32_t toc = 0;
            for (int v = 0; v < nvt && !toc; v++) {
                for (int i = 0; i < 64 && !toc; i++) {
                    const uint32_t opd = rd32(cb_vts[v] + 8u + 4u * (uint32_t)i);
                    if (!in_image(opd) || !in_image(rd32(opd))) break;
                    const uint32_t c = rd32(opd);
                    for (int k = 0; k < 256; k++) {
                        if (bl_target(c + 4u * (uint32_t)k) == ta) { toc = rd32(opd + 4u); break; }
                    }
                }
            }
            if (toc) {
                const uint32_t t_ea = rd32(toc + (uint32_t)s16(rd32(ta))) + 0x10u;
                const uint32_t k_ea = rd32(toc + (uint32_t)s16(rd32(ka))) + 0x14u;
                if (k_ea == t_ea + 4u) { s_t_ea = t_ea; s_k_ea = k_ea; }
            }
        } else if (ntb == 1 && nkb == 1) {
            const uint32_t t_ea = (uint32_t)((s16(rd32(tb)) << 16) + s16(rd32(tb + 8u)));
            const uint32_t k_ea = (uint32_t)((s16(rd32(kb)) << 16) + s16(rd32(kb + 16u)));
            if (k_ea == t_ea + 4u) { s_t_ea = t_ea; s_k_ea = k_ea; }
        }
    }

    /* 3. CarGraphics small-car factor (+4). */
    uint32_t sa = 0, sb = 0;
    const int nsa = find_code(kSmallToc, (int)(sizeof(kSmallToc) / sizeof(Pat)), &sa);
    const int nsb = find_code(kSmallAbs, (int)(sizeof(kSmallAbs) / sizeof(Pat)), &sb);
    if (nsa + nsb == 1 && s_car[kCallNormal].opd) {
        const uint32_t sig = nsa ? sa : sb;
        if (calls_into(s_car[kCallNormal].orig_code, 0x400, sig)) {
            if (nsa) {
                const uint32_t toc = rd32(s_car[kCallNormal].opd + 4u);
                s_small_ea = rd32(toc + (uint32_t)s16(rd32(sa))) + 4u;
            } else {
                s_small_ea = (uint32_t)((s16(rd32(sb)) << 16) + s16(rd32(sb + 16u)));
            }
        }
    }

    /* 4. GTCourse::EnvironmentParameterInterface push tail + s_lod_off. */
    int push_hits = 0;
    uint32_t push_ea = 0;
    for (uint32_t ea = kImageLo; ea + 24u <= kImageHi; ea += 4u) {
        if (rd32(ea) != 0xC07F0010u || rd32(ea + 4u) != 0xC09F0014u ||
            (rd32(ea + 8u) & 0xFC000003u) != 0x48000001u) continue;
        uint32_t b = ea + 12u;
        if (rd32(b) == 0xE8410028u) b += 4u;
        if (rd32(b) == 0x887F0018u && (rd32(b + 4u) & 0xFC000003u) == 0x48000001u) {
            push_ea = ea;
            push_hits++;
        }
    }
    if (push_hits == 1) {
        int32_t imms[2] = {};
        int k = 0;
        for (uint32_t ea = push_ea - 4u; ea > push_ea - 0x80u && k < 2; ea -= 4u) {
            const uint32_t w = rd32(ea);
            if ((w & 0xFFE00000u) == 0x3BE00000u && ((w >> 16) & 31u) > 2u) {
                imms[k++] = s16(w);
            }
        }
        if (k == 2) {
            const int32_t lo = imms[0] < imms[1] ? imms[0] : imms[1];
            const int32_t hi = imms[0] < imms[1] ? imms[1] : imms[0];
            if (hi - lo == 0x1C && lo >= 0x1000 && lo <= 0x2000) {
                s_push_tail = push_ea;
                s_lod_off   = (uint32_t)lo;
            }
        }
    }

    if (s_push_tail && s_lod_off) {
        const uint32_t ge = find_typeinfo("N8PDIScene17GlobalEnvironmentE");
        const uint32_t ti = find_typeinfo("N8GTCourse29EnvironmentParameterInterfaceE");
        if (ge && ti) {
            const int off = vmi_base_offset(ti, ge);
            const uint32_t ap = (off > 0 && off <= 0x100) ? find_group(ti, (uint32_t)off) : 0;
            if (ap) {
                const uint32_t opd = rd32(ap + 8u);
                if (in_image(opd) && in_image(rd32(opd)) && count_words(opd) == 1) {
                    const uint32_t code = rd32(opd);
                    if (rd32(code) == (0x38630000u | ((uint32_t)(-off) & 0xFFFFu)) &&
                        (rd32(code + 4u) & 0xFC000003u) == 0x48000000u) {
                        const uint32_t body = branch_target(code + 4u);
                        if (body && in_image(body) && reaches(body, 4, s_push_tail)) {
                            void (*body_fn)(ppu_context*) = lookup_lifted(body);
                            void (*fn)(ppu_context*)      = lookup_lifted(code);
                            const bool thunk_here = !fn;
                            if (thunk_here) fn = body_fn;
                            if (fn && s_env_count < kEnvSlotsMax) {
                                s_env[s_env_count] = EnvSlot{opd, code, (uint32_t)off, thunk_here, fn, false};
                                ppu_register_function(opd, kEnvWraps[s_env_count]);
                                s_env_count++;
                            }
                            /* Also wrap primary vtable slot pointing directly to body. */
                            for (uint32_t v = find_word(ti, kImageLo); v; v = find_word(ti, v + 4u)) {
                                if (rd32(v - 4u) != 0) continue;
                                for (int i = 0; i < 32; i++) {
                                    const uint32_t q = rd32(v + 4u + 4u * (uint32_t)i);
                                    if (!in_image(q) || !in_image(rd32(q))) break;
                                    if (rd32(q) == body && count_words(q) == 1 && body_fn && s_env_count < kEnvSlotsMax) {
                                        s_env[s_env_count] = EnvSlot{q, body, 0, false, body_fn, false};
                                        ppu_register_function(q, kEnvWraps[s_env_count]);
                                        s_env_count++;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (s_push_tail) find_light_shadows();
    find_roughest_bit();
    find_skip_calls();
    find_mirror();
    find_mirror_pass();
    find_cube_face();

    fprintf(stderr, "[lod] discovered: camera-update=0x%08X no-mirror=+0x%X mirror-pass=0x%08X cube-face=0x%08X/%08X\n",
            s_camera.orig_code, s_nomirror, s_mirror_view.ret[0], s_cube_view.ret[0], s_cube_view.ret[1]);
    fprintf(stderr, "[lod] discovered: crowd=0x%08X window=0x%08X (gate 0x%X manager 0x%X) light-shadows=+0x%X roughest=0x%08X/%02X\n",
            s_crowd.orig_code, s_window.orig_code, s_win_gate, s_win_mgr, s_light_sc, s_rough_ea, s_rough_mask);
    fprintf(stderr, "[lod] discovered: cars=%d/4 T=0x%08X K=0x%08X small=0x%08X env_slots=%d lod_off=0x%X\n",
            s_car_found, s_t_ea, s_k_ea, s_small_ea, s_env_count, s_lod_off);
}

int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void arm(uint32_t opd, uint32_t code, bool& armed, bool want) {
    if (!opd || want == armed) return;
    wr32(opd, want ? opd : code);
    armed = want;
}

/* Combine the two layers and point the descriptors that are needed at the
 * wrappers. Under s_cfg_lock. */
void refresh() {
    const Gt5pLodConfig& p = s_player;
    const Gt5pLodConfig& c = s_caps;
    auto least = [](int a, int b) { return a < b ? a : b; };
    auto cap   = [](int a, int b) { return a < 0 ? b : b < 0 ? a : a < b ? a : b; };   /* -1 = none */
    const int  cd = c.car_detail   < 100 ? least(p.car_detail, c.car_detail)     : p.car_detail;
    const int  td = c.track_detail < 100 ? least(p.track_detail, c.track_detail) : p.track_detail;
    const int  sd = least(p.shadow_dist, c.shadow_dist);
    const int  sc = cap(p.shadow_cascades, c.shadow_cascades);
    const int  ls = cap(p.light_shadows, c.light_shadows);
    const bool rm = p.simplest_models || c.simplest_models;
    const bool cs = p.car_shadows && c.car_shadows;
    const bool cr = p.car_reflections && c.car_reflections;
    const bool ss = p.car_shadow_simple || c.car_shadow_simple || s_rt_shadow;
    const bool cw = p.crowd && c.crowd;
    const bool wf = p.window_fx && c.window_fx;
    const bool mi = p.mirror && c.mirror;

    s_car_detail.store(cd, std::memory_order_relaxed);
    s_track_detail.store(td, std::memory_order_relaxed);
    s_simplest.store(rm, std::memory_order_relaxed);
    s_car_shadows.store(cs, std::memory_order_relaxed);
    s_car_reflections.store(cr, std::memory_order_relaxed);
    s_shadow_dist.store(sd, std::memory_order_relaxed);
    s_shadow_cascades.store(sc, std::memory_order_relaxed);
    s_shadow_simple.store(ss, std::memory_order_relaxed);
    s_light_shadows.store(ls, std::memory_order_relaxed);
    s_crowd_on.store(cw, std::memory_order_relaxed);
    s_window_on.store(wf, std::memory_order_relaxed);
    s_mirror_on.store(mi, std::memory_order_relaxed);
    if (!s_inited) return;

    const bool mp = s_mirror_view.active() || s_cube_view.active();
    const bool need_env = s_probe || mp || td != 100 || rm || sd != 100 || sc >= 0 || ls >= 0;
    /* Cars also need wrapping whenever track_detail != 100 so they cancel out
     * the track factor and keep their own car_detail. */
    const bool need_car = s_probe || mp || cd != 100 || td != 100 || !cs || !cr || ss;
    for (CarSlot& k : s_car) arm(k.opd, k.orig_code, k.armed, need_car);
    for (int i = 0; i < s_env_count; i++) arm(s_env[i].opd, s_env[i].orig_code, s_env[i].armed, need_env);
    arm(s_crowd.opd, s_crowd.orig_code, s_crowd.armed, !cw);
    arm(s_window.opd, s_window.orig_code, s_window.armed, !wf);
    if (s_camera_chained) gt5p_free_look_need_camera(!mi);
    else arm(s_camera.opd, s_camera.orig_code, s_camera.armed, !mi);
}

Gt5pLodConfig clamped(Gt5pLodConfig c) {
    c.car_detail   = clamp_int(c.car_detail, 10, 400);
    c.track_detail = clamp_int(c.track_detail, 10, 400);
    c.shadow_dist  = clamp_int(c.shadow_dist, 10, 100);
    if (c.shadow_cascades < 0 || c.shadow_cascades > 4) c.shadow_cascades = -1;
    if (c.light_shadows < 0 || c.light_shadows > 64) c.light_shadows = -1;
    return c;
}

Gt5pLodConfig read_env_config() {
    Gt5pLodConfig c;
    if (const char* e = getenv("GT5P_CAR_DETAIL"))      c.car_detail      = clamp_int(atoi(e), 10, 400);
    if (const char* e = getenv("GT5P_TRACK_DETAIL"))    c.track_detail    = clamp_int(atoi(e), 10, 400);
    if (const char* e = getenv("GT5P_SIMPLEST_MODELS")) c.simplest_models = (e[0] == '1');
    if (const char* e = getenv("GT5P_CAR_SHADOWS"))     c.car_shadows     = (e[0] != '0');
    if (const char* e = getenv("GT5P_CAR_REFLECTIONS")) c.car_reflections = (e[0] != '0');
    if (const char* e = getenv("GT5P_SHADOW_DIST"))     c.shadow_dist     = clamp_int(atoi(e), 10, 100);
    if (const char* e = getenv("GT5P_SHADOW_CASCADES")) {
        int v = atoi(e);
        c.shadow_cascades = (v >= 0 && v <= 4) ? v : -1;
    }
    if (const char* e = getenv("GT5P_CAR_SHADOW_SIMPLE")) c.car_shadow_simple = (e[0] == '1');
    if (const char* e = getenv("GT5P_LIGHT_SHADOWS"))     c.light_shadows     = atoi(e);
    if (const char* e = getenv("GT5P_CROWD"))             c.crowd             = (e[0] != '0');
    if (const char* e = getenv("GT5P_WINDOW_FX"))         c.window_fx         = (e[0] != '0');
    if (const char* e = getenv("GT5P_MIRROR"))            c.mirror            = (e[0] != '0');
    return c;
}

} /* namespace */

void gt5p_lod_init(void) {
    if (s_inited || !vm_base) return;
    s_inited = true;
    const char* pe = getenv("GT5P_LOD_PROBE");
    s_views = (pe && pe[0] == '2');
    s_probe = s_views || (pe && pe[0] == '1');
    discover_targets();
    auto small = [](const char* name, SmallView& v) {
        const char* e = getenv(name);
        if (!e || !*e) return;
        v.detail.store(clamp_int(atoi(e), 10, 100), std::memory_order_relaxed);
        const char* c = strchr(e, ','); v.ab = c && c[1] == '3';
    };
    small("GT5P_MIRROR_DETAIL", s_mirror_view);
    s_cube_view.detail.store(100, std::memory_order_relaxed);
    small("GT5P_REFLECT_DETAIL", s_cube_view);
    gt5p_lod_apply(read_env_config());
}

void gt5p_lod_apply(const Gt5pLodConfig& cfg) {
    std::lock_guard<std::mutex> g(s_cfg_lock);
    s_player = clamped(cfg);
    refresh();
}

void gt5p_lod_set_caps(const Gt5pLodConfig& caps) {
    std::lock_guard<std::mutex> g(s_cfg_lock);
    s_caps = clamped(caps);
    refresh();
}

void gt5p_lod_rt_shadow(bool simple) {
    std::lock_guard<std::mutex> g(s_cfg_lock);
    if (s_rt_shadow == simple) return;
    s_rt_shadow = simple;
    refresh();
}

Gt5pLodConfig gt5p_lod_current(void) {
    std::lock_guard<std::mutex> g(s_cfg_lock);
    return s_player;
}

unsigned gt5p_lod_car_draws(void) { return s_draws.load(std::memory_order_relaxed); }
