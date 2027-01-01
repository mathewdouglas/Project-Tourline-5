/* Wheel offset (#147): the wheels of the player's car stand further out or in.
 *
 * The game's picture asks the car's own numbers where each wheel stands: how far to the side,
 * how high, how far along. Only the picture asks with this function (the forces use the numbers
 * themselves), so moving the answer moves the drawn wheels with their brakes, their shadow and
 * the marks they leave, and the car drives exactly as before.
 *
 * GT5P_WHEEL_FRONT, GT5P_WHEEL_REAR: millimetres outward (negative: inward), -60 to 120, 0 the
 * game's own. GT5P_WHEEL_CARS 0 the player's car, 1 every car. GT5P_WHEEL_OFFSET=0: the game's
 * function answers alone; 3: on and off every 4 seconds, for tests. The function's address: ppu_native_hooks in config/targets.json. */
#include "gt5p_vm_check.h"
#include "ppu_context.h"
#include <atomic>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" {
extern uint8_t* vm_base;
uint32_t gt5p_player_body(void);          /* gt5p_ai_driver.cpp */
}

namespace {
enum : uint32_t { kWheels = 0x08, kFirst = 0x70, kStride = 0x14C, kSide = 0x0C };   /* the same in both versions */
std::atomic<int> s_mm[2], s_cars{0};
int s_allowed = 1;                        /* GT5P_WHEEL_OFFSET */
uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
int env_mm(const char* name)
{
    const char* e = getenv(name);
    const int v = e ? atoi(e) : 0;
    return v < -60 ? -60 : v > 120 ? 120 : v;
}
} // namespace

/* For F1: part 0 the front wheels and 1 the rear ones (mm), 2 every car. */
bool gt5p_wheel_offset_available() { return s_allowed != 0; }
void gt5p_wheel_offset_set(int part, int value) { (part == 2 ? s_cars : s_mm[part & 1]).store(value); }

/* f1 = how far wheel r4 (front left, front right, rear left, rear right) of body r3 stands to the side. */
extern "C" int gt5p_wheel_side(void* p)
{
    ppu_context* c = (ppu_context*)p;
    const uint32_t body = (uint32_t)c->gpr[3], wheel = (uint32_t)c->gpr[4];
    if (wheel > 3 || !s_allowed || (s_allowed == 3 && (GetTickCount64() >> 12 & 1))) return 0;
    const int mm = s_mm[wheel >> 1].load(std::memory_order_relaxed);
    if (!mm || (!s_cars.load(std::memory_order_relaxed) && body != gt5p_player_body())) return 0;
    if (!gt5p_vm::readable(vm_base, body + kWheels, 4)) return 0;
    const uint32_t at = rd32(body + kWheels) + kFirst + kStride * wheel, u = rd32(at + kSide);
    float side;
    memcpy(&side, &u, 4);
    c->gpr[3] = at;
    c->fpr[1] = side + (side < 0 ? -0.001f : 0.001f) * (float)mm;
    return 1;
}

void gt5p_wheels_install()
{
    const char* e = getenv("GT5P_WHEEL_OFFSET");
    if (e) s_allowed = atoi(e);
    gt5p_wheel_offset_set(0, env_mm("GT5P_WHEEL_FRONT"));
    gt5p_wheel_offset_set(1, env_mm("GT5P_WHEEL_REAR"));
    if ((e = getenv("GT5P_WHEEL_CARS"))) s_cars.store(atoi(e));
}
