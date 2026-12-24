/* Reflection cube faces over several frames.
 *
 * GT5 redraws all six 256x256 faces of the car reflection cube every frame, each with its own
 * scene walk, SPU jobs and draws. The function hooked here (reflect_face_fn: 01.04 func_00A15554,
 * 02.11 func_008B5A28, called only from the six-face loop) clears one face and draws the scene
 * into it. Returning 1 skips that: no clear and no draws, so the face keeps the picture it had.
 * Every face is its own surface that nothing else writes, and the title filters the lower levels
 * and samples the cube every frame as before.
 *
 *   r3 the renderer's parameters (scene list, second list, near/far, +0x28 self-filter flag)
 *   r5 the cube texture   r7 the face, 0..5 in order
 *
 * The flip count that stands for the guest frame rises by two a frame in GT5 (measured at Monza),
 * so a pass one or two counts after the last one is the next frame.
 *
 * A cube is redrawn in full until it has been drawn in WARM consecutive guest frames, so one-off
 * and first uses (car select, a new screen, a replay cut that rebuilds the renderer) are always
 * complete. A cube drawn more than once in a frame, or by two renderers, is never split.
 *
 * GT5P_REFLECT_FACES=N  faces drawn per frame, 1..6. 6 (default): all, as the game does.
 * GT5P_REFLECT_STATS=1  every 600 frames: faces drawn, faces kept, and full redraws by reason.
 */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ppu_context.h"
#include "gt5p_reflect.h"

extern "C" uint8_t* vm_base;
extern "C" uint32_t cellGcm_flip_request_count(void);

namespace {

constexpr int      kFaces = 6;
constexpr uint32_t kWarm  = 8;

struct Cube {
    uint32_t cube, owner;
    uint32_t frame;     /* guest frame of the last pass */
    uint32_t streak;    /* consecutive frames with exactly one pass by this owner */
    uint32_t next;      /* first face of the next partial pass */
    uint32_t mask;      /* faces to draw in the pass under way */
};

std::atomic<int> s_faces{kFaces};
std::atomic<int> s_cap{kFaces};      /* automatic detail's */
std::atomic<int> s_rt{kFaces};       /* while ray tracing draws the reflections */
bool     s_stats = false;
/* Only the game's frame thread renders, so the table needs no lock. */
Cube     s_cube[4];
uint32_t s_victim;
uint32_t s_drawn, s_kept, s_full, s_partial, s_shared, s_report;

Cube& find(uint32_t cube)
{
    for (Cube& c : s_cube) if (c.cube == cube) return c;
    Cube& c = s_cube[s_victim++ % 4u];
    c = Cube{};
    c.cube = cube;
    return c;
}

uint32_t begin_pass(Cube& c, uint32_t owner, bool self_filter, int faces)
{
    const uint32_t frame = cellGcm_flip_request_count();
    const uint32_t gap = frame - c.frame;
    if (s_stats && s_report % 600u < 6u)
        fprintf(stderr, "[reflect] pass: cube %08X owner %08X (last %08X) frame %u gap %u self-filter %d streak %u\n",
                c.cube, owner, c.owner, frame, gap, self_filter, c.streak);
    if (c.owner == owner && (gap == 1u || gap == 2u) && !self_filter) c.streak++;
    else {
        if (c.owner == owner && gap == 0u) s_shared++;
        c.streak = 0;
    }
    c.owner = owner;
    c.frame = frame;
    if (c.streak < kWarm) { s_full++; c.next = 0; return 0x3Fu; }
    uint32_t mask = 0;
    for (int i = 0; i < faces; i++) mask |= 1u << ((c.next + (uint32_t)i) % kFaces);
    c.next = (c.next + (uint32_t)faces) % kFaces;
    s_partial++;
    return mask;
}

} // namespace

extern "C" int gt5p_reflect_face(void* vctx)
{
    const int set = s_faces.load(std::memory_order_relaxed), cap = s_cap.load(std::memory_order_relaxed);
    const int rt = s_rt.load(std::memory_order_relaxed), low = set < cap ? set : cap, faces = low < rt ? low : rt;
    if (faces >= kFaces && !s_stats) return 0;
    const ppu_context* ctx = (const ppu_context*)vctx;
    const uint32_t face = (uint32_t)ctx->gpr[7];
    if (face >= (uint32_t)kFaces) return 0;
    const uint32_t owner = (uint32_t)ctx->gpr[3];
    Cube& c = find((uint32_t)ctx->gpr[5]);
    if (face == 0) {
        c.mask = begin_pass(c, owner, vm_base[owner + 0x28u] != 0, faces);
        if (s_stats && ++s_report >= 600u) {
            fprintf(stderr, "[reflect] %d a frame: faces drawn %u, kept %u | passes full %u, partial %u, twice in a frame %u\n",
                    faces, s_drawn, s_kept, s_full, s_partial, s_shared);
            s_report = s_drawn = s_kept = s_full = s_partial = s_shared = 0;
        }
    }
    if (c.mask & (1u << face)) { s_drawn++; return 0; }
    s_kept++;
    return 1;
}

void gt5p_reflect_set_faces(int faces)
{
    s_faces.store(faces < 1 ? 1 : faces > kFaces ? kFaces : faces, std::memory_order_relaxed);
}

void gt5p_reflect_cap_faces(int faces)
{
    s_cap.store(faces < 1 ? 1 : faces > kFaces ? kFaces : faces, std::memory_order_relaxed);
}

void gt5p_reflect_rt_faces(int faces)
{
    s_rt.store(faces < 1 ? 1 : faces > kFaces ? kFaces : faces, std::memory_order_relaxed);
}

void gt5p_reflect_init(void)
{
    if (const char* e = getenv("GT5P_REFLECT_STATS")) s_stats = e[0] == '1';
    if (const char* e = getenv("GT5P_REFLECT_FACES")) gt5p_reflect_set_faces(atoi(e));
}
