/* Photo Mode's camera is not taken away while a picture is still drawn from it (issue 108).
 *
 * While a photo is taken, the game draws from a camera of its own (GTRender::FollowCameraAdapter) that
 * hangs in the scene. Its owner, an entry in the game's list of things to do each step, takes it out of
 * the scene and deletes it when it is done, on the thread that runs the game. The frame thread reads
 * the pointer without a reference of its own and uses it for the whole picture, and nothing makes one wait
 * for the other. A picture still running when the camera went called a function of a camera that was gone,
 * and the game ended. (Read from the code and a player's crash report; not seen here in our own photos.)
 *
 * Three hooks from config/targets.json ("camera_keep"): the function that prepares a picture, and the
 * owner's two destructors (without and with giving its memory back). Each is run from here, and a
 * picture and a destructor never run at the same time. Neither waits longer than kLongest: who has the
 * turn for longer than that loses it, so a turn that is never given back costs one wait, not one a picture.
 *
 * GT5P_CAMERA_KEEP=0: as before. 2: as 1, with a line for every camera taken away. */
#ifdef GT5P_CAMERA_KEEP_ADDRS
#include "ppu_context.h"
#include "gt5p_vr.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#pragma comment(lib, "synchronization.lib")

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t function_table_count;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
}

namespace {
constexpr uint32_t kAddr[3] = { GT5P_CAMERA_KEEP_ADDRS };       /* picture, destructor, deleting destructor */
constexpr DWORD kLongest = 1000;         /* ms: longer than a picture that waits for its shaders */
volatile LONG s_busy;                    /* 0, or the thread that prepares a picture or takes a camera away */
volatile LONG s_first;                   /* removals that wait: the next picture lets them go first */
thread_local int t_pass;                 /* the hook has called this function itself: let it run */

int mode() {
    static const int m = [] { const char* e = getenv("GT5P_CAMERA_KEEP"); return e && *e ? atoi(e) : 1; }();
    return m;
}

void (*lifted(int which))(ppu_context*) {
    struct Fns { void (*f[3])(ppu_context*); };
    static const Fns fns = [] {
        Fns r = {};
        for (uint64_t i = 0; i < function_table_count; i++)
            for (int k = 0; k < 3; k++) if (function_table[i].addr == kAddr[k]) r.f[k] = function_table[i].func;
        return r;
    }();
    return fns.f[which];
}

int run_alone(ppu_context* ctx, int which) {
    if (t_pass == which + 1) { t_pass = 0; return 0; }
    if (!mode() || !lifted(which)) return 0;
    const LONG me = (LONG)GetCurrentThreadId();
    if (s_busy == me) return 0;          /* a camera taken away inside a picture: the game's own order */
    ULONGLONG waited = 0;
    bool taken = false;
    if (which) InterlockedIncrement(&s_first);
    for (const ULONGLONG t0 = GetTickCount64();;) {
        LONG held = !which && s_first ? s_busy : InterlockedCompareExchange(&s_busy, me, 0);
        if (!held && (which || s_busy == me)) break;
        waited = GetTickCount64() - t0;
        if (waited >= kLongest) {
            if (InterlockedCompareExchange(&s_busy, me, held) != held) continue;
            taken = true;
            break;
        }
        if (held) WaitOnAddress(&s_busy, &held, sizeof held, 20);
        else SwitchToThread();           /* a removal is about to take its turn */
    }
    if (which) InterlockedDecrement(&s_first);
    static volatile LONG lines;
    if ((which && mode() > 1) || ((taken || (which && waited)) && InterlockedIncrement(&lines) <= 20))
        fprintf(stderr, "[camera-keep] %s, waited %llu ms%s\n",
                which == 0 ? "a picture" : which == 1 ? "photo camera taken away" : "photo camera taken away and deleted",
                waited, taken ? " (the other one was not finished)" : "");
    t_pass = which + 1;
    lifted(which)(ctx);
    while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; t(ctx); }
    if (InterlockedCompareExchange(&s_busy, 0, me) == me) WakeByAddressAll((void*)&s_busy);
    return 1;
}
}

extern "C" int gt5p_camera_picture(void* ctx) {
    ppu_context* c = (ppu_context*)ctx;
    if (t_pass != 1) gt5p_vr_on_camera_picture((int)(int32_t)c->gpr[5]);
    return run_alone(c, 0);
}
extern "C" int gt5p_camera_drop(void* ctx) { return run_alone((ppu_context*)ctx, 1); }
extern "C" int gt5p_camera_drop_delete(void* ctx) { return run_alone((ppu_context*)ctx, 2); }
#endif
