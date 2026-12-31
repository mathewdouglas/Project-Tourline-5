/* Offline test of rsx_depth_list.h (scripts/test/depth_list.py builds and runs it). */
#include <stdio.h>
#include <stdint.h>
typedef uint32_t u32; typedef uint64_t u64;
#include "rsx_depth_list.h"
static u32 t_off, t_len;      /* a colour target drawn in this frame */
static int in_target(u32 raw) { return raw > t_off && raw < t_off + t_len; }
static int bad;
#define CHECK(what, c) do { if (!(c)) { bad++; printf("WRONG: %s\n", what); } } while (0)

int main(void)
{
    for (int live = 0; live < 2; live++) {
        ZsEnt z[ZS_MAX]; int n = 0; u64 f = 1000; t_off = t_len = 0;
        #define FIND(raw) zs_lookup(z, n, live, f, raw, in_target)
        /* The scene's depth, read by a later pass of the same frame and of the next. */
        zs_note(z, &n, live, f, 0x2420000, 0x1980000, 1280, 1080, 3);
        CHECK("same frame", FIND(0x2420000) == 0);
        zs_note(z, &n, live, f, 0x2420000, 0, 1920, 1080, 0);
        CHECK("the display does not take the scene's place", z[0].rt == 0x1980000 && z[0].w == 1280);
        f++; CHECK("next frame", FIND(0x2420000) == 0);
        CHECK("another address", FIND(0x2420400) == -1);

        /* Issue #142: six faces of 128 pixels with their levels, then their depth buffer; later six of 256. */
        const u32 cube = 0x4D40000, small_z = cube + 6 * 255 * 512 * 2, big_face = 511 * 1024;
        const u32 level7 = cube + 2 * big_face + 508 * 1024;
        CHECK("the two addresses are one", small_z == level7);
        zs_note(z, &n, live, f, small_z, cube, 128, 128, 0);
        CHECK("the small cube's depth", FIND(small_z) == 1);
        t_off = cube + 2 * big_face; t_len = big_face;
        f += 1;    CHECK("depth of the frame before, under a target's empty rows", FIND(small_z) == 1);
        f += 2;    CHECK("level right after the change", FIND(level7) == (live ? -1 : 1));
        t_len = 0;
        f += 5000; CHECK("level long after the change", FIND(level7) == (live ? -1 : 1));
        /* A depth buffer comes back to that address with another target. */
        zs_note(z, &n, live, f, small_z, 0x9000000, 512, 512, 0);
        CHECK("found again", FIND(small_z) == 1);
        CHECK("with its new size", z[1].w == (live ? 512u : 128u));

        /* More than eight surfaces since the start. */
        for (u32 i = 0; i < 12; i++) { f++; zs_note(z, &n, live, f, 0xA000000 + i * 0x10000, 0x100 + i, 64, 64, 0); }
        CHECK("never more than eight", n == ZS_MAX);
        CHECK("the newest is in it", (FIND(0xA000000 + 11 * 0x10000) >= 0) == live);
        for (int a = 0; a < n; a++) for (int b = 0; b < a; b++) CHECK("no address twice", z[a].off != z[b].off);
        /* Nine in one frame: the ones already in use stay. */
        f++; const int was = n;
        for (int i = 0; i < was; i++) zs_note(z, &n, live, f, z[i].off, z[i].rt, 64, 64, 0);
        CHECK("a ninth of the same frame is left out", !zs_note(z, &n, live, f, 0xB000000, 1, 64, 64, 0) && n == ZS_MAX && FIND(0xB000000) == -1);
    }
    printf(bad ? "%d wrong\n" : "depth_list: all right\n", bad);
    return bad != 0;
}
