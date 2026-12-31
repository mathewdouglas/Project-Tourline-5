/* The player's car, read from the game once per update of its driver, for the
 * controller (pad_car_feed: DualSense haptics, triggers and lights) and for
 * other programs (GT5P_TELEMETRY).
 *
 * The race engine asks the car's driver for its controls on every step. One of
 * the questions a human driver answers is a one-line getter, used by nothing
 * else; it is answered here, and the car behind the driver is read. Nothing in
 * the game is written.
 *
 * Where things are: scripts/diag/car_data_layout.py finds the classes by their
 * RTTI names and the fields by the game's own getters; car_data in
 * config/targets.json has what differs between versions. The field meanings,
 * the per-wheel block and the checks are from gt5-recomp's gt5_telemetry.cpp
 * (MIT, Copyright (c) 2026 MormonFTP-hub, third_party_notices/).
 *
 * GT5P_CAR_DATA=0: nothing is hooked.
 * GT5P_CAR_AI=1: the AI driver's car is felt too (tests).
 * GT5P_CAR_TRACE=<file>: one line of numbers per update (scripts/test/ds_feel.py --trace).
 * GT5P_TELEMETRY=dirt|outgauge[,address[:port]]: UDP for dashboards, bass
 *   shakers and motion rigs (SimHub and others), in DiRT Rally's format
 *   (extradata 3, port 20777) or Live for Speed's (port 4444). Unset: no
 *   socket is opened. Without an address it goes to this PC only. */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "gt5p_vm_check.h"
#include "ppu_context.h"
#include "pad_car.h"
#include <atomic>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GT5P_CAR_DATA_ADDRS   /* vptrs of CarDriverHuman, CarObject, DirectCarStatus; the getter and its field; gear, redline */
#define GT5P_CAR_DATA_ADDRS 0, 0, 0, 0, 0, 0, 0
#endif

extern "C" {
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
int gt5p_ai_driver_on(void);
}

namespace {
const uint32_t kAddr[] = { GT5P_CAR_DATA_ADDRS };
enum { DRIVER_VPTR, CAR_VPTR, STATUS_VPTR, GETTER, FIELD, GEAR, REDLINE };

/* The same in both versions (car_data_layout.py). */
enum : uint32_t {
    kDriverCar = 0x04, kCarAuto = 0x10, kCarStatus = 0x20, kStatusAuto = 0x14, kAutoState = 0x08, kAutoSpec = 0x0C,
    /* in the car's state */
    kThrottle = 0x600, kBrake = 0x60C, kHandbrake = 0x610, kShiftForced = 0x653, kRpmInt = 0x66A, kOmega = 0x66C,
    kVelocity = 0x7CC, kSpeed = 0x820, kLatG = 0x82C, kSteer = 0x87C,
    /* one block per wheel: front left, front right, rear left, rear right */
    kWheel = 0xD4, kWheelStride = 0x14C,
    kwRoad = 0x00, kwRim = 0x04, kwGrip = 0x08, kwAngle = 0x10, kwSpring = 0xB0, kwLoad = 0xB8, kwGround = 0xC5,
};

uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, vm_base + a, 2); return _byteswap_ushort(v); }
float rdf(uint32_t a) { const uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; }
bool pointer(uint32_t a, uint32_t n = 4)
{
    return !(a & 3) && gt5p_vm::readable(vm_base, a, n);
}
bool within(float v, float lo, float hi) { return v >= lo && v <= hi; }   /* false for NaN */

double now_s()
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}

struct Extra { float steer, lat_g, handbrake; };

/* The car's own numbers, each within what a car can do, and the two the game keeps of the engine's speed agreeing:
 * else the memory is something else. */
bool read_car(uint32_t driver, PadCar* c, Extra* x, uint32_t* state)
{
    if (!pointer(driver, kDriverCar + 4)) return false;
    const uint32_t car = rd32(driver + kDriverCar);
    if (!pointer(car, kCarStatus + kStatusAuto + 4) || rd32(car) != kAddr[CAR_VPTR] || !rd32(car + kCarAuto) || rd32(car + kCarStatus) != kAddr[STATUS_VPTR]) return false;
    const uint32_t a = rd32(car + kCarStatus + kStatusAuto);
    if (!pointer(a, kAutoSpec + 4)) return false;
    const uint32_t p = rd32(a + kAutoState), s = rd32(a + kAutoSpec);
    if (!pointer(p, kSteer + 4) || !pointer(s, kAddr[REDLINE] + 2)) return false;
    const float omega = rdf(p + kOmega), rpm = omega * (60.0f / 6.2831853f);
    c->rpm = rpm; c->speed = rdf(p + kSpeed); c->throttle = rdf(p + kThrottle); c->brake = rdf(p + kBrake);
    c->gear = vm_base[p + kAddr[GEAR]];
    x->steer = rdf(p + kSteer); x->lat_g = rdf(p + kLatG); x->handbrake = rdf(p + kHandbrake);
    if (!within(omega, -50, 2700) || !within(c->speed, -100, 200) || !within(c->throttle, -0.05f, 1.05f) ||
        !within(c->brake, -0.05f, 1.05f) || c->gear > 12 || fabsf(rpm - (float)(int16_t)rd16(p + kRpmInt)) > 250.0f) return false;
    c->rpm = fmaxf(c->rpm, 0); c->speed = fabsf(c->speed);
    c->throttle = fminf(fmaxf(c->throttle, 0), 1); c->brake = fminf(fmaxf(c->brake, 0), 1);
    if (!within(x->steer, -30, 30)) x->steer = 0;
    if (!within(x->lat_g, -500, 500)) x->lat_g = 0;
    if (!within(x->handbrake, 0, 1.05f)) x->handbrake = 0;
    const uint32_t red = rd16(s + kAddr[REDLINE]);
    if (red >= 1000 && red <= 25000) { c->redline = (float)red; c->shift_light = rpm > (float)red || vm_base[p + kShiftForced]; }
    const float v[3] = { rdf(p + kVelocity), rdf(p + kVelocity + 8), -rdf(p + kVelocity + 4) };
    if (fabsf(sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) - c->speed) <= 3.0f + 0.25f * c->speed) { memcpy(c->vel, v, sizeof v); c->has_vel = 1; }
    *state = p;
    return true;
}

/* The wheels. The blocks count once the road's speed under the four has agreed with the car's on straights for two
 * seconds, and never again in this race after it plainly didn't (again: another car or race). */
void read_wheels(uint32_t p, const Extra& x, PadCar* c, bool again)
{
    static int good, bad, bad_corners;
    if (again && bad > 300) good = bad = 0;
    if (again && bad_corners > 300) bad_corners = 0;
    if (bad > 300) return;
    float mid = 0, all = 0;
    bool ok = true, ok_corners = bad_corners <= 300;
    for (int i = 0; i < 4; i++) {
        const uint32_t w = p + kWheel + kWheelStride * (uint32_t)i;
        c->road[i] = rdf(w + kwRoad); c->rim[i] = rdf(w + kwRim);
        ok = ok && within(c->road[i], -150, 150) && within(c->rim[i], -500, 500);
        mid += 0.25f * c->road[i];
        c->load[i] = rdf(w + kwLoad); c->spring[i] = rdf(w + kwSpring); c->angle[i] = rdf(w + kwAngle); c->grip[i] = rdf(w + kwGrip);
        const int ground = vm_base[w + kwGround];
        c->kerb[i] = ground == 2 || ground == 10;
        ok_corners = ok_corners && within(c->load[i], 0, 80000) && within(c->spring[i], -40, 40) && within(c->angle[i], 0, 181) && within(c->grip[i], 0, 2);
        all += c->load[i];
    }
    if (!ok) { bad += 10; return; }
    if (good < 120 || bad) {
        if (c->speed > 5 && fabsf(x.lat_g) < 0.3f) {
            if (fabsf(fabsf(mid) - c->speed) < 0.5f + 0.05f * c->speed) { good++; if (bad) bad--; } else bad += 10;
            if (good == 120)
                fprintf(stderr, "[car] the wheels are read: %.1f m/s, road %.1f %.1f %.1f %.1f, load %.0f %.0f %.0f %.0f N\n", c->speed,
                        c->road[0], c->road[1], c->road[2], c->road[3], c->load[0], c->load[1], c->load[2], c->load[3]);
            if (bad > 300) fprintf(stderr, "[car] the wheels' speeds don't agree with the car's (%.1f and %.1f m/s): not used\n", mid, c->speed);
        }
        if (good < 120) return;
    }
    c->wheels = 1;
    if (ok_corners && all < 120000.0f) { c->corners = 1; if (bad_corners) bad_corners--; }
    else if (bad_corners <= 300 && (bad_corners += 10) > 300) fprintf(stderr, "[car] the wheels' loads and springs make no sense: not used\n");
}

/* ---- UDP ---- */
SOCKET s_sock = INVALID_SOCKET;
sockaddr_in s_to;
int s_format;   /* 1 dirt, 2 outgauge */
void put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
void putf(uint8_t* p, float v) { memcpy(p, &v, 4); }

void udp_open()
{
    const char* e = getenv("GT5P_TELEMETRY");
    if (!e || !*e || !strcmp(e, "0")) return;
    char text[128], shown[64];
    snprintf(text, sizeof text, "%s", e);
    char* addr = strchr(text, ',');
    if (addr) *addr++ = 0;
    const int format = !strcmp(text, "dirt") ? 1 : !strcmp(text, "outgauge") ? 2 : 0;
    int port = format == 2 ? 4444 : 20777;
    if (addr) if (char* colon = strrchr(addr, ':')) { *colon = 0; port = atoi(colon + 1); }
    memset(&s_to, 0, sizeof s_to);
    s_to.sin_family = AF_INET;
    s_to.sin_port = htons((u_short)port);
    WSADATA wsa;
    if (!format || port < 1 || port > 65535 || WSAStartup(MAKEWORD(2, 2), &wsa) ||
        inet_pton(AF_INET, addr && *addr ? addr : "127.0.0.1", &s_to.sin_addr) != 1) {
        fprintf(stderr, "[car] GT5P_TELEMETRY must be dirt or outgauge, then optionally ,address:port\n");
        return;
    }
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock == INVALID_SOCKET) return;
    u_long nb = 1;
    ioctlsocket(s_sock, FIONBIO, &nb);
    s_format = format;
    inet_ntop(AF_INET, &s_to.sin_addr, shown, sizeof shown);
    fprintf(stderr, "[car] telemetry: %s to %s:%d\n", text, shown, port);
}

void udp_send(const PadCar& c, const Extra& x)
{
    static double start, last_t, travel;
    static float last_speed, lon;
    uint8_t out[264] = {0};
    int n;
    if (start == 0 || c.t - last_t > 1.0) { if (start == 0) start = c.t; last_speed = c.speed; lon = 0; travel = 0; }
    const float dt = (float)(c.t - last_t);
    if (dt > 0.001f && dt < 0.2f) {
        lon += ((c.speed - last_speed) / dt / 9.80665f - lon) * (dt / (dt + 0.05f));
        travel += c.speed * dt;
    }
    last_t = c.t; last_speed = c.speed;
    if (s_format == 1) {   /* 66 floats; what the game doesn't tell stays 0 */
        float f[66] = {0};
        f[0] = (float)(c.t - start); f[3] = (float)travel; f[7] = c.speed;
        if (c.has_vel) memcpy(f + 8, c.vel, sizeof c.vel);
        f[11] = f[16] = 1;                                     /* a level car pointing along z */
        static const int kOrder[4] = { 2, 3, 0, 1 };           /* there: rear left, rear right, front left, front right */
        for (int i = 0; i < 4; i++) {
            if (c.corners) f[21 + i] = c.spring[kOrder[i]] * 1000.0f;   /* mm/s */
            if (c.wheels) f[25 + i] = fabsf(c.rim[kOrder[i]]);
        }
        f[29] = c.throttle; f[30] = fminf(fmaxf(x.steer, -1), 1); f[31] = c.brake;
        f[33] = c.gear ? (float)c.gear : -1.0f; f[34] = x.lat_g; f[35] = lon;
        f[37] = c.rpm / 10; f[38] = 1; f[63] = c.redline / 10;
        memcpy(out, f, sizeof f);
        n = 264;
    } else {
        put32(out, (uint32_t)((c.t - start) * 1000));
        memcpy(out + 4, "GT5", 4);
        out[9] = 0xC0;                                         /* km/h, bar */
        out[10] = (uint8_t)(c.gear ? c.gear + 1 : 0);          /* 0 reverse, 1 neutral, 2 first */
        putf(out + 12, c.speed); putf(out + 16, c.rpm);
        put32(out + 40, 1 | 4);                                /* lights it can show: shift, handbrake */
        put32(out + 44, (c.shift_light ? 1u : 0u) | (x.handbrake > 0.5f ? 4u : 0u));
        putf(out + 48, c.throttle); putf(out + 52, c.brake);
        n = 92;
    }
    sendto(s_sock, (const char*)out, n, 0, (const sockaddr*)&s_to, sizeof s_to);
}

/* ---- */
/* GT5P_INPUT_TRACE=<file>: where the player's controls are on their way, for the delay between the controller and the screen
 * (for scripts/test/input_delay.py). A thread looks twice a millisecond and notes, in ms of the same clock as
 * PAD_LAG_TEST's and RSX_CAM_LOG's, when each of these changed: pad (what the game keeps of the controller), brake and steer (in the
 * car's own numbers) and speed. A test only. */
enum { kPadObject = 0x3348, kPadState = 0x284 };                /* 01.04 */
std::atomic<uint32_t> s_watch_driver{0}, s_watch_state{0};
FILE* s_watch;
DWORD WINAPI watch_thread(LPVOID)
{
    HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    uint8_t pad[0x40] = {}, now[0x40];
    uint32_t brake = 0, steer = 0, pos = 0; unsigned n = 0;
    for (;;) {
        LARGE_INTEGER due; due.QuadPart = -5000;
        if (!t || !SetWaitableTimer(t, &due, 0, nullptr, nullptr, FALSE)) return 0;
        WaitForSingleObject(t, 100);
        const uint32_t d = s_watch_driver.load(), p = s_watch_state.load();
        if (!d || !p || !pointer(d, kPadObject + 4) || !pointer(p, kSteer + 4)) continue;
        const uint32_t o = rd32(d + kPadObject), q = pointer(o, kPadState + 4) ? rd32(o + kPadState) : 0;
        const double ms = now_s() * 1000.0;
        if (pointer(q, 4 + sizeof now)) {
            memcpy(now, vm_base + q + 4, sizeof now);
            for (unsigned i = 0; i < sizeof now; i++) if (now[i] != pad[i]) fprintf(s_watch, "%.3f pad %u %u\n", ms, i, now[i]);
            memcpy(pad, now, sizeof pad);
        }
        const uint32_t b = rd32(p + kBrake), s = rd32(p + kSteer), v = rd32(p + kSpeed);
        if (b != brake) fprintf(s_watch, "%.3f brake 0 %.4f\n", ms, rdf(p + kBrake));
        if (s != steer) fprintf(s_watch, "%.3f steer 0 %.5f\n", ms, rdf(p + kSteer));
        if (v != pos) fprintf(s_watch, "%.3f speed 0 %.4f\n", ms, rdf(p + kSpeed));
        brake = b; steer = s; pos = v;
        if (++n % 1000 == 0) fflush(s_watch);
    }
}

FILE* s_trace;
bool s_ai_felt;

void update(uint32_t driver)
{
    static std::atomic_flag busy = ATOMIC_FLAG_INIT;            /* split screen: two drivers, maybe on two threads */
    static uint32_t s_who;
    static double s_last;
    if (!pointer(driver) || rd32(driver) != kAddr[DRIVER_VPTR]) return;
    if (busy.test_and_set(std::memory_order_acquire)) return;
    const double now = now_s();
    PadCar c;
    Extra x;
    uint32_t p = 0;
    memset(&c, 0, sizeof c);
    /* One car: the first seen, until it has been quiet for half a second. */
    if ((driver == s_who || now - s_last > 0.5) && now - s_last >= 0.004 && read_car(driver, &c, &x, &p)) {
        const bool again = driver != s_who || now - s_last > 2.0;
        s_who = driver; s_last = now;
        if (s_watch) { s_watch_driver.store(driver); s_watch_state.store(p); }
        c.t = now;
        read_wheels(p, x, &c, again);
        const int ai = gt5p_ai_driver_on();
        pad_car_feed(&c, !ai || s_ai_felt);
        if (s_format) udp_send(c, x);
        if (s_trace) {
            fprintf(s_trace, "%.4f,%d,%.3f,%.3f,%.3f,%.0f,%.0f,%d,%d,%.4f,%.4f,%.4f", now, !ai, c.speed, c.throttle, c.brake, c.rpm, c.redline, c.gear, c.shift_light, c.vel[0], c.vel[1], c.vel[2]);
            for (int i = 0; i < 4; i++) fprintf(s_trace, ",%.3f,%.3f,%.0f,%.4f,%.3f,%.3f,%d", c.road[i], c.rim[i], c.load[i], c.spring[i], c.angle[i], c.grip[i], vm_base[p + kWheel + kWheelStride * (uint32_t)i + kwGround]);
            fputc('\n', s_trace);
        }
    }
    busy.clear(std::memory_order_release);
}

void getter_hook(ppu_context* c)
{
    const uint32_t self = (uint32_t)c->gpr[3];
    c->gpr[3] = vm_base[self + kAddr[FIELD]];                   /* the getter itself */
    update(self);
}
bool s_on;
} // namespace

/* While the AI drives, nobody asks the human driver (gt5p_ai_driver.cpp calls instead). */
extern "C" void gt5p_car_data_poll(uint32_t human_driver) { if (s_on) update(human_driver); }

void gt5p_car_data_install()
{
    const char* e = getenv("GT5P_CAR_DATA");
    const uint32_t code = kAddr[GETTER];
    if (!code || (e && !strcmp(e, "0"))) return;
    /* lbz r3,FIELD(r3); blr */
    if (rd32(code) != (0x88630000u | kAddr[FIELD]) || rd32(code + 4) != 0x4E800020u) {
        fprintf(stderr, "[car] the driver's code is not the one measured: no car data\n");
        return;
    }
    s_ai_felt = (e = getenv("GT5P_CAR_AI")) && !strcmp(e, "1");
    if ((e = getenv("GT5P_CAR_TRACE")) && *e) s_trace = fopen(e, "w");
    if ((e = getenv("GT5P_INPUT_TRACE")) && *e && (s_watch = fopen(e, "w")))
        if (HANDLE h = CreateThread(nullptr, 64 * 1024, watch_thread, nullptr, 0, nullptr)) CloseHandle(h);
    udp_open();
    ppu_register_function(code, getter_hook);
    s_on = true;
}
