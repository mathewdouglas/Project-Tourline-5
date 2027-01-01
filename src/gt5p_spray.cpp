/* How far away cars still throw up spray, dust and tyre smoke (#142).
 *
 * For each car the game takes the distance to the camera and leaves out its effects one by one: some at
 * 96 and 128 m, others at 384 and 512 m, thinning them from 64 m and from 128 m on. Those numbers stand
 * beside each other in the game's data, and only that one function reads them. So they are made larger.
 *
 * GT5P_SPRAY_DISTANCE: percent of the game's distances, 100 (the game's own) to 400. Live from F1.
 * Found by the numbers themselves, which are in both versions once. */
#include "gt5p_vm_check.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" uint8_t* vm_base;

namespace {
/* Four limits, where the thinning starts, and how fast it goes (1/64 and 1/256 a metre). */
const float kGame[7] = {96.0f, 128.0f, 384.0f, 512.0f, 64.0f, 0.015625f, 0.00390625f};
enum : uint32_t { kDataLo = 0x01000000, kDataHi = 0x01C00000 };
uint32_t s_at;
uint32_t be(float f) { uint32_t u; memcpy(&u, &f, 4); return _byteswap_ulong(u); }
} // namespace

bool gt5p_spray_available() { return s_at != 0; }

void gt5p_spray_set(int percent)
{
    if (!s_at) return;
    const float k = (float)(percent < 100 ? 100 : percent > 400 ? 400 : percent) / 100.0f;
    for (int i = 0; i < 7; i++) {
        const uint32_t v = be(i < 5 ? kGame[i] * k : kGame[i] / k);
        memcpy(vm_base + s_at + 4 * i, &v, 4);
    }
}

void gt5p_spray_install()
{
    uint32_t want[7], found = 0;
    for (int i = 0; i < 7; i++) want[i] = be(kGame[i]);
    for (uint32_t page = kDataLo; page < kDataHi; page += 0x1000) {
        if (!gt5p_vm::readable(vm_base, page, 0x1000)) continue;
        for (uint32_t a = page; a < page + 0x1000; a += 4) {
            if (memcmp(vm_base + a, want, 4) || !gt5p_vm::readable(vm_base, a, sizeof want) || memcmp(vm_base + a, want, sizeof want)) continue;
            s_at = a; found++;
        }
    }
    if (found != 1) { s_at = 0; fprintf(stderr, "[spray] the distances were found %u times: left alone\n", found); return; }
    const char* e = getenv("GT5P_SPRAY_DISTANCE");
    const int p = e ? atoi(e) : 100;
    if (p > 100) { gt5p_spray_set(p); fprintf(stderr, "[spray] distances at %d%%\n", p); }
}
