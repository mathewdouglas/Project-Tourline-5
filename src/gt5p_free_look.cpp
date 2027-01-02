/* Look around with the right stick (F1 > CONTROLLERS > Look around).
 *
 * GT5P_FREE_LOOK  0 / unset = off
 *                 1 = all around: the view looks where the stick points (right looks right,
 *                     pulled back looks behind), and goes back to the game's camera when it is
 *                     let go. In a race the game itself sees the stick at rest, because GT5's
 *                     default controls accelerate and brake with it.
 *                 2 = left and right only: the stick stays the game's as well.
 * GT5P_FREE_LOOK_TEST=<deg/s>  turns the view steadily without a controller (a test)
 *
 * The driver's seat (F1 > COCKPIT) is moved here too, because the cockpit view's eye is in the
 * same place: GT5P_SEAT_HEIGHT, GT5P_SEAT_FORWARD and GT5P_SEAT_SIDE in centimetres (up, toward
 * the windscreen, to the right) and GT5P_SEAT_TILT in degrees (+ looks up). Only the view from
 * the driver's seat changes. All 0 (the default) leaves the game's own numbers; with
 * GT5P_SEAT_ADJUST=0 nothing here moves the seat.
 *
 * Ported from gt5-recomp (MormonFTP-hub/gt5-recomp, MIT, GT5/src/gt5_cockpit.cpp at v1.1.1:
 * GT5_ORBIT_CAM); see third_party_notices/gt5-recomp-LICENSE.txt. The mechanism and the
 * turning are theirs; the addresses were found again here for the US 01.04 and 02.11
 * executables, and the stick is taken in our cellPad.
 *
 * GTCamera::CameraOnboard owns a race car's camera states, one per mount (0x330 bytes each).
 * Its per-tick update (vtable slot 29) copies the chosen view's state twice, to +0x10 and
 * +0x36F0; the race view is drawn from the copies. A state starts with the eye's matrix (rows
 * right, up, back, position), has the car's place at +0x40 and its mount at +0x300. A table in
 * the executable gives each mount a kind; 3 is the chase view. After the game's update the
 * copies are turned: the chase view as one piece about the upright line through the car, every
 * other race view in place about its own up line. Replay TV cameras and the menus' cameras are
 * other objects. With nothing to turn or move, the game's own numbers stay. Kind 1 is the
 * driver's seat (gt5p_cockpit_fov.cpp).
 *
 * The update's function descriptor is pointed at itself the first time the setting is on, so
 * the vtable call lands in the wrapper registered under that address (as gt5p_cockpit_fov.cpp).
 * Addresses: free_look_* in config/targets.json, checked against guest memory first. */
#include "ppu_context.h"
#include "gt5p_vr.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifndef GT5P_FREE_LOOK_VTABLE
#define GT5P_FREE_LOOK_VTABLE 0
#define GT5P_FREE_LOOK_UPDATE_OPD 0
#define GT5P_FREE_LOOK_UPDATE 0
#define GT5P_FREE_LOOK_MOUNTS 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_free_look_entry;
extern const gt5p_free_look_entry function_table[];
extern const uint64_t function_table_count;
extern uint8_t* vm_base;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void cellPad_set_free_look(int mode);          /* cellPad.c: 1 = in a race the title gets the right stick at rest */
int cellPad_look_stick(float* x, float* y);    /* the physical right stick, -1..1; 0 = no fresh reading */
}

namespace {

constexpr uint32_t kImageLo = 0x00010000u, kImageHi = 0x02000000u;
constexpr char kTypeName[] = "N8GTCamera13CameraOnboardE";
constexpr int kSlot = 29;
constexpr uint32_t kCopy[2] = {0x10, 0x36F0};
constexpr uint32_t kStateCar = 0x40, kStateMount = 0x300;
constexpr int kMounts = 16, kKindCockpit = 1, kKindChase = 3;

/* ---- the turning (scripts/test/free_look.py builds this part on its own) ---- */
/* [free-look-math] */
constexpr double kPi = 3.14159265358979323846;
constexpr double kDead = 0.15;              /* the stick's dead zone */
constexpr double kTau = 0.10;               /* seconds the angle takes for two thirds of the way */
constexpr double kNear = 2.5, kFar = 40.0;  /* metres from the car for a chase view to be turned */

double wrap_angle(double a) { return a - 2.0 * kPi * floor(a / (2.0 * kPi) + 0.5); }

/* An angle dt seconds on toward the one wanted; exactly 0 once back within a tenth of a degree. */
double follow(double now, double want, double dt)
{
    if (!(dt > 0.0)) return now;
    const double a = now + (want - now) * (1.0 - exp(-dt / kTau));
    return want == 0.0 && fabs(a) < 0.002 ? 0.0 : a;
}

/* The turn for a stick pointing to ang (0 ahead, + right, half a turn = pulled back) pushed s
 * (0..1) of its way, from the turn now (+ turns the view left). Half pushed is enough for the
 * whole angle. Always the short way, so the stick can go round and round. */
double want_turn(double ang, double s, double now)
{
    const double reach = s >= 0.5 ? 1.0 : s / 0.5;
    const double other = ang > 0.0 ? ang - 2.0 * kPi : ang + 2.0 * kPi;
    double want = -ang * reach;
    if (fabs(other) <= 1.1 * kPi && fabs(wrap_angle(-other * reach - now)) < fabs(wrap_angle(want - now))) want = -other * reach;
    return now + wrap_angle(want - now);
}

/* Where the view should be for a stick reading; mode 2 reads only left and right. */
double stick_turn(int mode, double sx, double sy, double now)
{
    if (mode == 2) {
        const double a = fabs(sx);
        if (!(a > kDead)) return 0.0;
        const double s = a >= 1.0 ? 1.0 : (a - kDead) / (1.0 - kDead);
        return (sx > 0.0 ? -s : s) * kPi / 2.0;
    }
    const double m = hypot(sx, sy);
    if (!(m > kDead)) return 0.0;
    return want_turn(atan2(sx, -sy), m >= 1.0 ? 1.0 : (m - kDead) / (1.0 - kDead), now);
}

/* v turned by ang radians about the unit axis k (right hand). */
void rot(const double k[3], double ang, double v[3])
{
    const double c = cos(ang), s = sin(ang);
    const double kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
    const double x[3] = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
    for (int i = 0; i < 3; i++) v[i] = v[i] * c + x[i] * s + k[i] * kv * (1.0 - c);
}

bool numbers(const float* m, int n)
{
    for (int i = 0; i < n; i++) if (!(fabs((double)m[i]) < 1e6)) return false;
    return true;
}

/* The chase view: eye and direction turned as one piece about the upright line through the car. */
bool turn_about(const float in[16], const float car[3], double yaw, float out[16])
{
    if (!numbers(in, 15) || !numbers(car, 3)) return false;
    double p[3];
    for (int i = 0; i < 3; i++) p[i] = (double)in[12 + i] - (double)car[i];
    const double d = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (!(d >= kNear && d <= kFar)) return false;
    static const double up[3] = {0.0, 1.0, 0.0};
    memcpy(out, in, 16 * sizeof(float));
    for (int r = 0; r < 3; r++) {
        double v[3] = {in[4 * r], in[4 * r + 1], in[4 * r + 2]};
        rot(up, yaw, v);
        for (int i = 0; i < 3; i++) out[4 * r + i] = (float)v[i];
    }
    rot(up, yaw, p);
    for (int i = 0; i < 3; i++) out[12 + i] = (float)((double)car[i] + p[i]);
    return true;
}

/* A view from the car: turned in place about its own up line, as a head turns. */
bool turn_head(const float in[16], double yaw, float out[16])
{
    if (!numbers(in, 15)) return false;
    double k[3] = {in[4], in[5], in[6]};
    const double l = sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
    if (!(l > 0.5 && l < 2.0)) return false;
    for (double& c : k) c /= l;
    double r[3] = {in[0], in[1], in[2]}, b[3] = {in[8], in[9], in[10]};
    rot(k, yaw, r);
    rot(k, yaw, b);
    memcpy(out, in, 16 * sizeof(float));
    for (int i = 0; i < 3; i++) { out[i] = (float)r[i]; out[8 + i] = (float)b[i]; }
    return true;
}

/* Where the driver's seat is moved to: metres along the view's own right, up and forward, and a
 * tilt in radians (+ looks up). */
struct Seat {
    double side, height, forward, tilt;
    bool any() const { return side != 0.0 || height != 0.0 || forward != 0.0 || tilt != 0.0; }
};

/* The view from the driver's seat: the eye moved with the car's own directions, then the head
 * turned about its up line, then the view tilted about its right. */
bool sit(const float in[16], const Seat& seat, double yaw, float out[16])
{
    if (!numbers(in, 15)) return false;
    for (int r = 0; r < 3; r++) {
        const double l = sqrt((double)in[4 * r] * in[4 * r] + (double)in[4 * r + 1] * in[4 * r + 1] + (double)in[4 * r + 2] * in[4 * r + 2]);
        if (!(l > 0.5 && l < 2.0)) return false;
    }
    float m[16];
    memcpy(m, in, sizeof m);
    for (int i = 0; i < 3; i++)
        m[12 + i] = (float)((double)in[12 + i] + seat.side * in[i] + seat.height * in[4 + i] - seat.forward * in[8 + i]);
    if (yaw == 0.0) memcpy(out, m, sizeof m);
    else if (!turn_head(m, yaw, out)) return false;
    if (seat.tilt != 0.0) {
        double k[3] = {out[0], out[1], out[2]};
        const double l = sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
        for (double& c : k) c /= l;
        double u[3] = {out[4], out[5], out[6]}, b[3] = {out[8], out[9], out[10]};
        rot(k, seat.tilt, u);
        rot(k, seat.tilt, b);
        for (int i = 0; i < 3; i++) { out[4 + i] = (float)u[i]; out[8 + i] = (float)b[i]; }
    }
    return true;
}
/* [/free-look-math] */

/* The F1 page writes these on another thread: centimetres and degrees. */
enum { kSeatHeight, kSeatForward, kSeatSide, kSeatTilt, kSeatParts };
constexpr int kSeatMin[kSeatParts] = {-15, -25, -20, -15}, kSeatMax[kSeatParts] = {25, 25, 20, 15};
std::atomic<int> s_seat[kSeatParts];
bool s_seat_allowed = true;                   /* GT5P_SEAT_ADJUST */

Seat seat_now()
{
    int v[kSeatParts];
    for (int i = 0; i < kSeatParts; i++) v[i] = s_seat[i].load(std::memory_order_relaxed);
    return Seat{v[kSeatSide] * 0.01, v[kSeatHeight] * 0.01, v[kSeatForward] * 0.01, v[kSeatTilt] * kPi / 180.0};
}
bool seat_moved()
{
    for (const auto& v : s_seat) if (v.load(std::memory_order_relaxed)) return true;
    return false;
}

void (*s_update)(ppu_context*);
bool s_found, s_wrapped;
std::mutex s_opd_lock;
std::atomic<int> s_mode{0};
double s_test_speed;                          /* GT5P_FREE_LOOK_TEST, radians a second */
int32_t s_mount_id[kMounts], s_mount_kind[kMounts];

/* Secondary hook chained onto GTCamera::CameraOnboard::update (used by
 * gt5p_lod.cpp's mirror toggle so both features share vtable slot 29 instead
 * of overwriting each other's OPD handler or unpatching the OPD). */
using CameraPreFn  = bool (*)(uint32_t cam_ea);
using CameraPostFn = void (*)(uint32_t cam_ea, bool state);
std::atomic<CameraPreFn>  s_ext_pre{nullptr};
std::atomic<CameraPostFn> s_ext_post{nullptr};
bool s_want_freelook = false;
bool s_want_external = false;
bool s_want_seat = false;
bool s_want_vr_cull = false;

std::atomic_flag s_lock = ATOMIC_FLAG_INIT;   /* a split screen's two updates may come from two threads */
std::atomic<bool> s_active{false};            /* turned, or a copy still holds a turned eye */
double s_yaw;
double s_last_t = -1.0;

struct Copy {
    uint32_t st;
    bool turned;               /* it holds written[], made from game[] and car[] */
    float game[16], car[3];
    uint32_t written[16];
};
Copy s_copy[4];
int s_next;

uint32_t rd32(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }
void wr32(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + ea, &v, 4); }
float rdf(uint32_t ea) { const uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }
bool in_image(uint32_t ea, uint32_t n = 4) { return ea >= kImageLo && ea <= kImageHi - n; }

int mount_kind(int32_t mount)
{
    if (mount < 0) return -1;
    for (int i = 0; i < kMounts; i++) if (s_mount_id[i] == mount) return s_mount_kind[i];
    return -1;
}

/* Once per camera update; its two copies, and two players' cars, share a step within 4 ms. */
void step()
{
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    const double now = duration<double>(steady_clock::now() - t0).count();
    if (s_last_t >= 0.0 && now - s_last_t < 0.004) return;
    double dt = s_last_t < 0.0 ? 0.0 : now - s_last_t;
    s_last_t = now;
    if (dt > 0.1) dt = 0.1;                   /* after a pause or a load: no jump */
    const int mode = s_mode.load(std::memory_order_relaxed);
    if (mode && s_test_speed != 0.0) { s_yaw = wrap_angle(s_yaw + s_test_speed * dt); return; }
    double want = 0.0;
    float sx = 0.f, sy = 0.f;
    if (mode && cellPad_look_stick(&sx, &sy)) want = stick_turn(mode, sx, sy, s_yaw);
    s_yaw = wrap_angle(follow(s_yaw, want, dt));
}

void put(uint32_t st, const float m[16], uint32_t raw[16])
{
    for (int i = 0; i < 16; i++) {
        uint32_t u;
        memcpy(&u, &m[i], 4);
        wr32(st + 4 * i, u);
        if (raw) raw[i] = u;
    }
}

void turn_copy(uint32_t st, double vr_yaw, double& vr_applied_out)
{
    Copy* c = nullptr;
    for (Copy& x : s_copy) if (x.st == st) c = &x;
    if (!c) {
        c = &s_copy[s_next];
        s_next = (s_next + 1) & 3;
        memset(c, 0, sizeof *c);
        c->st = st;
    }
    uint32_t cur[16];
    for (int i = 0; i < 16; i++) cur[i] = rd32(st + 4 * i);
    /* The game builds the copies again every tick; one that still holds what was written here
     * is turned from the game's own eye behind it (never twice), or given that back. */
    const bool stale = c->turned && !memcmp(cur, c->written, sizeof cur);
    float eye[16], car[3], out[16];
    if (stale) {
        memcpy(eye, c->game, sizeof eye);
        memcpy(car, c->car, sizeof car);
    } else {
        memcpy(eye, cur, sizeof eye);
        for (int i = 0; i < 3; i++) car[i] = rdf(st + kStateCar + 4 * i);
    }
    c->turned = false;
    const int kind = mount_kind((int32_t)rd32(st + kStateMount));
    const Seat seat = kind == kKindCockpit ? seat_now() : Seat{};
    const double use_vr = (vr_yaw != 0.0 && kind >= 0 && kind != kKindChase) ? vr_yaw : 0.0;
    bool ok = false;
    if (seat.any()) {
        float tmp[16];
        ok = sit(eye, seat, s_yaw, tmp);
        if (ok) {
            if (use_vr != 0.0) ok = turn_head(tmp, use_vr, out);
            else memcpy(out, tmp, sizeof out);
        }
    } else if (kind >= 0 && kind == kKindChase) {
        ok = s_yaw != 0.0 && turn_about(eye, car, s_yaw, out);
    } else if (kind >= 0 && (s_yaw != 0.0 || use_vr != 0.0)) {
        ok = turn_head(eye, s_yaw + use_vr, out);
    }
    if (!ok) {
        if (stale) put(st, eye, nullptr);
        return;
    }
    if (use_vr != 0.0) vr_applied_out = use_vr;
    put(st, out, c->written);
    memcpy(c->game, eye, sizeof eye);
    memcpy(c->car, car, sizeof car);
    c->turned = true;
    static unsigned said;
    static bool said_seat;
    if (seat.any() && !said_seat) {
        said_seat = true;
        fprintf(stderr, "[free-look] the driver's seat is moved: eye %.2f %.2f %.2f to %.2f %.2f %.2f\n",
                eye[12], eye[13], eye[14], out[12], out[13], out[14]);
    }
    if (s_yaw != 0.0 && kind < 32 && !(said & (1u << kind))) {
        said |= 1u << kind;
        fprintf(stderr, "[free-look] view of kind %d turned for the first time\n", kind);
    }
}

void update_hook(ppu_context* ctx)
{
    const uint32_t self = (uint32_t)ctx->gpr[3];
    const CameraPreFn  pre  = s_ext_pre.load(std::memory_order_acquire);
    const CameraPostFn post = s_ext_post.load(std::memory_order_acquire);
    const bool ext_state = pre ? pre(self) : false;
    s_update(ctx);
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
    if (post) post(self, ext_state);
    if (self < kImageLo || self >= 0xF0000000u - 0x4000u) return;
    const bool vr_cull = gt5p_vr_cull_head_enabled();
    if (!s_mode.load(std::memory_order_relaxed) && !s_active.load(std::memory_order_relaxed) && !seat_moved() && !vr_cull) return;
    while (s_lock.test_and_set(std::memory_order_acquire)) {}
    step();
    const double vr_yaw = vr_cull ? (double)gt5p_vr_cull_yaw() : 0.0;
    double vr_applied = 0.0;
    turn_copy(self + kCopy[0], vr_yaw, vr_applied);
    turn_copy(self + kCopy[1], vr_yaw, vr_applied);
    if (vr_cull) gt5p_vr_note_cull_yaw((float)vr_applied);
    bool any = s_yaw != 0.0 || vr_applied != 0.0;
    for (const Copy& c : s_copy) any = any || c.turned;
    s_active.store(any, std::memory_order_relaxed);
    s_lock.clear(std::memory_order_release);
}

/* Every pinned address agrees with what is in guest memory. */
const char* verify()
{
    const uint32_t vt = GT5P_FREE_LOOK_VTABLE, opd = GT5P_FREE_LOOK_UPDATE_OPD;
    const uint32_t code = GT5P_FREE_LOOK_UPDATE, mounts = GT5P_FREE_LOOK_MOUNTS;
    if (!vt || !opd || !code || !mounts) return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt, 8 + (kSlot + 1) * 4) || !in_image(opd, 8) || !in_image(code) || !in_image(mounts, 8 * kMounts))
        return "an address is outside the executable";
    if (rd32(vt) != 0) return "vtable header";
    const uint32_t ti = rd32(vt + 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kTypeName) || memcmp(vm_base + name, kTypeName, sizeof kTypeName) != 0)
        return "vtable is not GTCamera::CameraOnboard's";
    if (rd32(vt + 8 + kSlot * 4) != opd || rd32(opd) != code) return "update() slot";
    static const uint32_t start[8] = {0, 0, 26, 1, 1, 3, 6, 5};
    for (int i = 0; i < 8; i++) if (rd32(mounts + 4 * i) != start[i]) return "table of mounts";
    for (int i = 0; i < kMounts; i++) {
        s_mount_id[i] = (int32_t)rd32(mounts + 8 * i);
        s_mount_kind[i] = (int32_t)rd32(mounts + 8 * i + 4);
    }
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == code) s_update = function_table[i].func;
    return s_update ? nullptr : "update() is not in the lifted code";
}

}  // namespace

bool gt5p_free_look_available() { return s_found; }

bool gt5p_free_look_chain_camera(uint32_t opd, bool (*pre)(uint32_t), void (*post)(uint32_t, bool), uint32_t* orig_code_out)
{
    if (!s_found || opd != GT5P_FREE_LOOK_UPDATE_OPD) return false;
    std::lock_guard<std::mutex> g(s_opd_lock);
    s_ext_post.store(post, std::memory_order_release);
    s_ext_pre.store(pre, std::memory_order_release);
    if (orig_code_out) *orig_code_out = GT5P_FREE_LOOK_UPDATE;
    return true;
}

void gt5p_free_look_need_camera(bool want)
{
    if (!s_found) return;
    std::lock_guard<std::mutex> g(s_opd_lock);
    s_want_external = want;
    if ((s_want_freelook || s_want_external || s_want_seat || s_want_vr_cull) && !s_wrapped) {
        wr32(GT5P_FREE_LOOK_UPDATE_OPD, GT5P_FREE_LOOK_UPDATE_OPD);
        s_wrapped = true;
    }
}

void gt5p_free_look_set(int mode)
{
    if (!s_found) return;
    mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    {
        std::lock_guard<std::mutex> g(s_opd_lock);
        s_want_freelook = (mode != 0);
        if ((s_want_freelook || s_want_external || s_want_seat || s_want_vr_cull) && !s_wrapped) {
            wr32(GT5P_FREE_LOOK_UPDATE_OPD, GT5P_FREE_LOOK_UPDATE_OPD);
            s_wrapped = true;
        }
    }
    cellPad_set_free_look(mode);
    if (s_mode.exchange(mode) != mode)
        printf("[free-look] the right stick %s\n", mode == 1 ? "looks all around" : mode == 2 ? "looks left and right" : "is the game's");
}

/* part: 0 height, 1 forward, 2 side (cm), 3 tilt (degrees). Live. */
void gt5p_seat_set(int part, int value)
{
    if (!s_found || !s_seat_allowed || part < 0 || part >= kSeatParts) return;
    value = value < kSeatMin[part] ? kSeatMin[part] : value > kSeatMax[part] ? kSeatMax[part] : value;
    if (s_seat[part].exchange(value) == value) return;
    std::lock_guard<std::mutex> g(s_opd_lock);
    s_want_seat = seat_moved();
    if (s_want_seat && !s_wrapped) {
        wr32(GT5P_FREE_LOOK_UPDATE_OPD, GT5P_FREE_LOOK_UPDATE_OPD);
        s_wrapped = true;
    }
}
bool gt5p_seat_available() { return s_found && s_seat_allowed; }

void gt5p_free_look_install()
{
    const char* e = getenv("GT5P_FREE_LOOK");
    const int mode = e ? atoi(e) : 0;
    if (const char* why = verify()) {
        if (GT5P_FREE_LOOK_VTABLE || mode) fprintf(stderr, "[free-look] %s: unavailable\n", why);
        return;
    }
    ppu_register_function(GT5P_FREE_LOOK_UPDATE_OPD, update_hook);
    s_found = true;
    if (const char* t = getenv("GT5P_FREE_LOOK_TEST")) s_test_speed = atof(t) * kPi / 180.0;
    gt5p_free_look_set(mode);
    if (const char* a = getenv("GT5P_SEAT_ADJUST")) s_seat_allowed = a[0] != '0';
    static const char* const kSeatEnv[kSeatParts] = {"GT5P_SEAT_HEIGHT", "GT5P_SEAT_FORWARD", "GT5P_SEAT_SIDE", "GT5P_SEAT_TILT"};
    for (int i = 0; i < kSeatParts; i++)
        if (const char* v = getenv(kSeatEnv[i])) gt5p_seat_set(i, atoi(v));
    if (gt5p_vr_cull_head_enabled()) {
        std::lock_guard<std::mutex> g(s_opd_lock);
        s_want_vr_cull = true;
        if (!s_wrapped) {
            wr32(GT5P_FREE_LOOK_UPDATE_OPD, GT5P_FREE_LOOK_UPDATE_OPD);
            s_wrapped = true;
        }
        printf("[free-look] VR frustum-cull head yaw alignment active (GT5P_VR_CULL_HEAD=1)\n");
    }
    if (seat_moved())
        printf("[free-look] driver's seat: %+d cm up, %+d cm forward, %+d cm right, %+d degrees up\n", s_seat[kSeatHeight].load(),
               s_seat[kSeatForward].load(), s_seat[kSeatSide].load(), s_seat[kSeatTilt].load());
}
