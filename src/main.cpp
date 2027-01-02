/**
 * Gran Turismo 5 Prologue Recompiled — entry point
 *
 * Brings up the ps3recomp virtual machine, loads EMAIN.ELF at its own
 * addresses, registers the lifted function table, and calls the guest's
 * entry point.
 *
 * There is deliberately no import resolver here. Every one of this title's
 * 439 import thunks was lifted as `ps3_hle_call(<nid>, ctx)` (the lifter's
 * --hle-stubs path, fed by scripts/gen_hle_stubs.py reading the ELF's own
 * module descriptors), so imports resolve by NID inside the runtime with
 * nothing to patch at load time.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>                 /* timeBeginPeriod */
#include <dbghelp.h>                  /* MINIDUMP_TYPE (dbghelp.dll is loaded at a crash) */
#pragma comment(lib, "winmm.lib")
#endif

#include "ps3emu/ps3types.h"
#include "ps3emu/error_codes.h"
#include "ps3emu/module.h"

#include "ppu_context.h"
#include "vm.h"
#include "lv2_syscall_table.h"
#include "sys_ppu_thread.h"   /* g_ppu_threads: the all-threads dump */
#include "sys_mutex.h"        /* g_sys_mutexes: who holds what */

#include "elf_loader.h"
#include "gt5p_settings.h"
#include "gt5p_patches.h"
#include "gt5p_debug_export.h"
#include "gt5p_glyphs.h"
#include "gt5p_keymap.h"
#include "gt5p_dpi.h"
#include "pt5_handover.h"
#include "pt5_wine.h"
#include "gt5p_lod.h"
#include "gt5p_reflect.h"
#include "gt5p_autodetail.h"
#include "gt5p_vr.h"

/* The lifter's function table, defined in the generated sources. Declared here
 * rather than including generated/ppu_recomp.h: that header defines its own
 * ppu_context, which collides with the runtime's. The two layouts are kept
 * identical by the lifter, and this is the only symbol we need from it. */
extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern const func_entry function_table[];
extern const uint64_t   function_table_count;   /* entries, excluding sentinel */
}

/* Definitions the runtime and the HLE libraries declare extern. */
uint8_t* vm_base = nullptr;
ps3_module_registry g_ps3_module_registry = {};

extern "C" {
void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
void ppu_recomp_register(void);           /* installs function_table[] */
void ppu_install_thread_trampoline(void);
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void ppu_hle_register_all(void);          /* generated: src/gen/ppu_hle_nids.cpp */
void gt5p_achievements_install(void);     /* src/gt5p_achievements.cpp */
void ppu_sysprx_register(void);
void ps3_install_guest_ptr_trap(void);
unsigned int ps3_hle_count(void);
void cellfs_set_root_path(const char* root);
void cellfs_add_path_mapping(const char* ps3_prefix, const char* host_path);
void cellGame_init_from_paramsfo(const char* sfo_path);
void cellSpurs_w6_reentry_configure(int verified_v104);
void cellVideoOut_set_resolution(uint8_t resolutionId);   /* cellVideoOut.c */
void vm_write32(uint64_t addr, uint32_t val);   /* big-endian guest store */
uint32_t vm_read32(uint64_t addr);
extern uint32_t ppu_hle_inject_base;      /* HLE-visible GCM window base */
uint32_t ppu_prof_resolve_host(void* ra);  /* host RIP -> guest function addr */
void ppu_ww_dump_tail(void);              /* PPU_WWATCH_TAIL ring, if armed */
void ppu_st_flags_start(void);            /* ppu_fast.h store-flag table below vm_base */
void ppu_fast_check(void);                /* validate ppu_fast assumptions */
int  ppu_stwcx32(uint64_t ea, uint32_t expected, uint32_t val);
void ps3_indirect_call(ppu_context* ctx);
void ps3_hle_call(unsigned nid, ppu_context* ctx);
uint8_t vm_read8(uint64_t addr);
void ppu_guard_page(uint32_t guest_ea);
void vm_write64(uint64_t a, uint64_t v);
void vm_write8(uint64_t a, uint8_t v);
void vm_write16(uint64_t a, uint16_t v);
uint64_t vm_read64(uint64_t a);
extern const char* g_hle_inflight[64];    /* per-thread: HLE currently executing */
void gt5p_spu_register_all(void);         /* generated: src/gen/spu_workloads.c */
void gt5p_audio_select_native(void);      /* CPU-dispatched audio images */
void gt5p_start_present_thread(void);     /* src/gt5p_present.cpp */
}

/* RSX local memory, as cellGcmGetConfiguration reports it (cellGcmSys.c). */
#define GT5P_LOCAL_MEM_BASE 0xC0000000u
#define GT5P_LOCAL_MEM_SIZE 0x10000000u

/* GCM control/label page. cellGcmSys keeps put/get/ref and the label slots
 * here, and the RSX pump reads them every frame. */
#define GT5P_GCM_CTRL_SIZE  0x00010000u

/* argv/envp block handed to the guest _start: 64 KB, zeroed after the ELF
 * is loaded, so it must lie outside the image. Per target (argv_base in
 * config/targets.json): 0x00F00000 sits inside the 01.04 image on code
 * nothing reads, but inside 2.11's it wiped a switch's jump table
 * (0x00F03300), and the switch then jumped into its own table. */
#ifndef GT5P_ARGV_BASE
#define GT5P_ARGV_BASE      0x00F00000u
#endif

/* Main thread stack. The runtime hands ppu_thread stacks out of its own
 * region at 0xD0000000; main is created by us, so it needs one too. 1 MB
 * matches what lv2 gives a title's primary thread. */
#define GT5P_MAIN_STACK_BASE 0xCFE00000u
#define GT5P_MAIN_STACK_SIZE 0x00100000u

static ppu_context g_main_ctx;

extern "C" void gt5p_disc_shaders_image(uint32_t, uint32_t, uint32_t, uint32_t);

extern "C" void gt5p_debug_main(FILE* out)
{
    unsigned tid = (unsigned)g_main_ctx.thread_id;
    fprintf(out, "Main PPU context: tid=%u hle=%s lr=%08llX ctr=%08llX\n",
        tid, tid < 64 && g_hle_inflight[tid] ? g_hle_inflight[tid] : "-",
        (unsigned long long)g_main_ctx.lr, (unsigned long long)g_main_ctx.ctr);
    for (int r = 0; r < 32; r++) fprintf(out, "r%d=%016llX%s", r,
        (unsigned long long)g_main_ctx.gpr[r], r % 4 == 3 ? "\n" : " ");
}

/* How the HLE libraries call back into lifted code (ps3emu/guest_call.h). The
 * runtime leaves the hook NULL and a library that finds it NULL skips its
 * callback without saying so. The disc build needs it at boot:
 * cellGameDataCheckCreate2 hands the title its hard-disk directory through a
 * callback, and without it every path the title built under /dev_hdd0 was
 * missing "game/BCUS98158/USRDIR". Found by comparing against an RPCS3 log. */
extern "C" {
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;            /* libs/system/cellSysutil.c */
uint64_t ppu_guest_call(uint32_t opd, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);   /* ppu_loader.cpp */
void spurs_set_synth_job_done(int on);                             /* cellSpurs.c */
extern "C" void spu_sn_defer_set_default(int ticks);                 /* spu_drain.c */
}
static void gt5p_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1, uint64_t a2,
                              uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6,
                              uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

/* The guest context of whichever thread asks (ppu_loader.cpp). */
extern "C" thread_local ppu_context* g_active_ctx;

/* function_table[] is emitted in ascending address order and
 * sentinel-terminated; function_table_count excludes the sentinel. */
static void (*dispatch_lookup(uint32_t guest_addr))(ppu_context*)
{
    uint64_t lo = 0, hi = function_table_count;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        uint32_t a = (uint32_t)function_table[mid].addr;
        if (a == guest_addr) return function_table[mid].func;
        if (a < guest_addr) lo = mid + 1; else hi = mid;
    }
    return nullptr;
}

/* Nearest lifted function at or below `addr`, for turning a saved return
 * address back into func_XXXXXXXX+offset. */
static uint32_t enclosing_func(uint32_t addr)
{
    uint64_t lo = 0, hi = function_table_count, best = 0;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        uint32_t a = (uint32_t)function_table[mid].addr;
        if (a <= addr) { best = a; lo = mid + 1; } else hi = mid;
    }
    return (uint32_t)best;
}

#ifdef _WIN32
/* GT5P_MAINSTACK=<seconds>: after that long, print the main thread's guest call
 * chain. The lifter's fragment model leaves the ABI back-chain LR slots zero,
 * so walking is useless; scanning the stack for words that land inside a lifted
 * function is not, and a lifted function's name IS its guest address.
 *
 * The runtime has ppu_dump_guest_stack, but it filters to guest < 0x600000 --
 * this title's code runs to 0xBE0AF4, so every address worth seeing here is
 * outside that window. */
#define GT5P_CODE_LO 0x00010000u
#define GT5P_CODE_HI GT5P_CODE_END      /* per build: config/targets.json */

static HANDLE g_main_thread;
static uintptr_t g_last_rip;
static void dump_hostmap(void);

/* GT5P_GUARD=<watch>:<arm>: spin until the guest word at <arm> becomes
 * non-zero, then write-protect <watch>'s page so the runtime's guard handler
 * reports every writer into it.
 *
 * The store watch (LBP_WW) only sees lifted vm_write8/16/32. A 64-bit `std`,
 * an atomic, or a host-side memset lands invisibly -- and this title has a
 * free-list entry whose fields are zeroed at init and read back as -1 with no
 * store in between, which is exactly that shape. */
static DWORD WINAPI guard_arm(LPVOID spec)
{
    uint32_t watch = 0, arm = 0, want = 0;
    int n = sscanf((const char*)spec, "%x:%x:%x", &watch, &arm, &want);
    if (n < 2 || !watch) return 0;
    for (int i = 0; i < 60000 && arm; i++) {
        uint32_t v = vm_read32(arm);
        if (n >= 3 ? (v == want) : (v != 0)) break;
        Sleep(1);
    }
    fprintf(stderr, "[GT5P] arming page guard on 0x%08X ([0x%08X]=0x%08X)\n",
            watch, arm, vm_read32(arm));
    dump_hostmap();
    fflush(stderr);
    ppu_guard_page(watch);
    return 0;
}

/* The page guard reports a writer as a module RVA. Print the RVAs of the
 * runtime entry points a guest store can plausibly come through, so the nearest
 * one below it names the writer without a symbol server. RVAs move between
 * builds, so this has to come from the same run as the guard output. */
static void dump_hostmap(void)
{
    {
        char* mb = (char*)GetModuleHandleA(nullptr);
        struct { const char* n; void* p; } k[] = {
            { "vm_write32",     (void*)&vm_write32     },
            { "vm_read32",      (void*)&vm_read32      },
            { "ppu_stwcx32",    (void*)&ppu_stwcx32    },
            { "ps3_hle_call",   (void*)&ps3_hle_call   },
            { "ps3_indirect",   (void*)&ps3_indirect_call },
            { "ppu_guard_page", (void*)&ppu_guard_page },
            { "vm_write8",      (void*)&vm_write8      },
            { "vm_write16",     (void*)&vm_write16     },
            { "vm_write64",     (void*)&vm_write64     },
            { "vm_read64",      (void*)&vm_read64      },
            { "ppu_register_fn",(void*)&ppu_register_function },
        };
        for (auto& e : k)
            fprintf(stderr, "[hostmap] %-14s rva=0x%llX\n", e.n,
                    (unsigned long long)((char*)e.p - mb));
    }
    fflush(stderr);
}

/* GT5P_THREADS=1: with each main-thread sample, every guest thread the runtime
 * created -- where it is and what it last asked the kernel for -- then every
 * kernel mutex that is held and by whom. A deadlock needs both halves: the
 * waiter names the mutex (r3 of syscall 102), the mutex names its owner, and
 * the owner's line says what it is waiting for in turn. */
static void dump_threads_and_mutexes(void)
{
    for (int i = 0; i < PPU_THREAD_MAX; i++) {
        ppu_thread_info* t = &g_ppu_threads[i];
        if (t->state != PPU_THREAD_STATE_RUNNING && t->state != PPU_THREAD_STATE_DETACHED)
            continue;
        char chain[400]; chain[0] = 0;
        if (t->host_thread && SuspendThread(t->host_thread) != (DWORD)-1) {
            CONTEXT hc; hc.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(t->host_thread, &hc)) {
                int p = 0;
                for (int f = 0; f < 40 && hc.Rip && p < 340; f++) {
                    uint32_t g = ppu_prof_resolve_host((void*)hc.Rip);
                    if (g) p += snprintf(chain + p, sizeof(chain) - p, " func_%08X", g);
                    else if (f == 0)    /* where exactly, when not in lifted code */
                        p += snprintf(chain + p, sizeof(chain) - p, " <rva:%llX>",
                                      (unsigned long long)(hc.Rip - (DWORD64)GetModuleHandleA(nullptr)));
                    DWORD64 imgBase = 0;
                    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(hc.Rip, &imgBase, nullptr);
                    if (!rf) break;
                    PVOID hd = nullptr; DWORD64 est = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imgBase, hc.Rip, rf,
                                     &hc, &hd, &est, nullptr);
                }
            }
            ResumeThread(t->host_thread);
        }
        /* Lowest word of the stack ever written: how deep it has been, not
         * how deep it is now. Zero free means it reached the bottom, and the
         * page below belongs to another thread. */
        uint32_t low = t->stack_addr;
        for (; t->stack_size && low < t->stack_addr + t->stack_size; low += 4) {
            uint32_t w; memcpy(&w, vm_base + low, 4);
            if (w) break;
        }
        fprintf(stderr, "[thread] tid=%llu name=\"%s\" sp=0x%08X stack=0x%08X+0x%X free=0x%X lr=0x%08X sc=%u r3=0x%08X r4=0x%08X chain:%s\n",
                (unsigned long long)t->ctx.thread_id, t->name, (uint32_t)t->ctx.gpr[1],
                t->stack_addr, t->stack_size, low - t->stack_addr, (uint32_t)t->ctx.lr,
                (uint32_t)t->ctx.gpr[11], (uint32_t)t->ctx.gpr[3],
                (uint32_t)t->ctx.gpr[4], chain);
    }
    for (int i = 0; i < SYS_MUTEX_MAX; i++) {
        sys_mutex_info* m = &g_sys_mutexes[i];
        if (!m->active || m->lock_count <= 0) continue;
        char name[9]; memcpy(name, m->name, 8); name[8] = 0;
        fprintf(stderr, "[mutex] id=%d name=\"%s\" owner_tid=%llu count=%d recursive=%d\n",
                i + 1, name, (unsigned long long)m->owner_tid, m->lock_count, m->recursive);
    }
}

static DWORD WINAPI main_stack_dump(LPVOID secs)
{
  for (;;) {
    Sleep((DWORD)(intptr_t)secs * 1000);

    /* Where is the main thread actually executing? ctx->lr only names the last
     * `bl` the lifted code took, and a function reached by a tail branch, or
     * looping without calling anything, never updates it. Suspending the thread
     * and mapping its RIP back through the function table names the guest
     * function it is *in*. */
    uint32_t live = 0;
    char hoststack[1400]; hoststack[0] = 0;
    if (g_main_thread) {
        CONTEXT hc; hc.ContextFlags = CONTEXT_FULL;
        if (SuspendThread(g_main_thread) != (DWORD)-1) {
            if (GetThreadContext(g_main_thread, &hc)) {
                live = ppu_prof_resolve_host((void*)hc.Rip);
                g_last_rip = (uintptr_t)hc.Rip;

                /* Walk the host stack with the Win64 unwinder and map each
                 * frame back to its guest function. A frame that resolves to
                 * func_00000000 is runtime/library code, and its position in
                 * the chain says which lifted function called into it. */
                int p = 0;
                for (int f = 0; f < 24 && hc.Rip && p < 1250; f++) {
                    uint32_t g = ppu_prof_resolve_host((void*)hc.Rip);
                    p += snprintf(hoststack + p, sizeof(hoststack) - p,
                                  g ? "  func_%08X" : "  <host:%08X>",
                                  g ? g : (unsigned)(hc.Rip & 0xFFFFFFFF));
                    DWORD64 imgBase = 0;
                    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(hc.Rip, &imgBase, nullptr);
                    if (!rf) break;                 /* leaf / no unwind data */
                    PVOID hd = nullptr; DWORD64 est = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imgBase, hc.Rip, rf,
                                     &hc, &hd, &est, nullptr);
                }
            }
            ResumeThread(g_main_thread);
        }
    }

    uint32_t sp = (uint32_t)g_main_ctx.gpr[1];
    fprintf(stderr, "[mainstack] in=func_%08X sp=0x%08X lr=0x%08X ctr=0x%08X r3=0x%08X r31=0x%08X\n",
            live, sp, (uint32_t)g_main_ctx.lr, (uint32_t)g_main_ctx.ctr,
            (uint32_t)g_main_ctx.gpr[3], (uint32_t)g_main_ctx.gpr[31]);
    fprintf(stderr, "[mainstack] in_hle=%s rip=%p\n",
            g_hle_inflight[0] ? g_hle_inflight[0] : "-", (void*)g_last_rip);
    {
        static int once = 0;
        if (!once++)
            fprintf(stderr, "[hostmap] stwcx32=%p indirect=%p hle_call=%p "
                            "read32=%p write32=%p\n",
                    (void*)&ppu_stwcx32, (void*)&ps3_indirect_call,
                    (void*)&ps3_hle_call, (void*)&vm_read32, (void*)&vm_write32);
    }
    fprintf(stderr, "[mainregs]");
    for (int r = 0; r < 32; r++)
        fprintf(stderr, " r%d=%08X", r, (uint32_t)g_main_ctx.gpr[r]);
    fprintf(stderr, "\n[mainregs] [r9]=%08X [r26]=%08X\n",
            vm_read32((uint32_t)g_main_ctx.gpr[9]),
            vm_read32((uint32_t)g_main_ctx.gpr[26]));

    /* GT5P_PEEK=addr[,addr...]: eight guest words at each address, then eight
     * more at whatever the first word points to. addr@offset follows one
     * pointer; addr@@offset follows two before adding offset. */
    if (const char* peek = getenv("GT5P_PEEK")) {
        char buf[512];
        strncpy(buf, peek, sizeof buf - 1); buf[sizeof buf - 1] = 0;
        for (char* tok = strtok(buf, ","); tok; tok = strtok(nullptr, ",")) {
            uint32_t offset = 0;
            int pointer_hops = 1;
            if (char* at = strchr(tok, '@')) {
                *at++ = 0;
                if (*at == '@') { pointer_hops = 2; at++; }
                offset = (uint32_t)strtoul(at, nullptr, 0);
            }
            uint32_t a = (uint32_t)strtoul(tok, nullptr, 0);
            const int levels = pointer_hops + 2;
            for (int level = 0; level < levels && a; level++) {
                fprintf(stderr, "[peek] %08X:", a);
                for (int k = 0; k < 8; k++)
                    fprintf(stderr, " %08X", vm_read32(a + (uint32_t)k * 4));
                /* The same words straight out of the mapping, bypassing
                 * vm_read32 and its instrumentation. If these two lines
                 * disagree, the accessor is lying — and the guest reads the
                 * same lie. */
                fprintf(stderr, "\n[peek] %08X raw:", a);
                for (int k = 0; k < 8; k++) {
                    uint32_t w;
                    memcpy(&w, vm_base + a + (uint32_t)k * 4, 4);
                    fprintf(stderr, " %08X", _byteswap_ulong(w));
                }
                fputc('\n', stderr);
                a = vm_read32(a);
                if (level + 1 == pointer_hops) a += offset;
            }
        }
    }
    /* GT5P_FIND=value: every aligned guest word equal to value in the image
     * and the heaps, as "who points at this" (up to 16 hits). Pages never
     * committed are skipped, so the scan cannot fault them in. */
    if (const char* fv = getenv("GT5P_FIND")) {
        uint32_t want = (uint32_t)strtoul(fv, nullptr, 0);
        static const uint32_t ranges[][2] = {
            {0x00010000u, 0x02000000u}, {0x10000000u, 0x70000000u}, {0xD0000000u, 0xD0200000u}};
        int hits = 0;
        for (auto& r : ranges) {
            for (uint32_t pg = r[0]; pg < r[1] && hits < 16; pg += 0x10000u) {
                MEMORY_BASIC_INFORMATION mi;
                if (!VirtualQuery(vm_base + pg, &mi, sizeof mi) || mi.State != MEM_COMMIT) continue;
                for (uint32_t a = pg; a < pg + 0x10000u && hits < 16; a += 4) {
                    uint32_t w; memcpy(&w, vm_base + a, 4);
                    if (_byteswap_ulong(w) == want) {
                        fprintf(stderr, "[find] %08X at %08X (word at -0x20: %08X)\n", want, a,
                                a >= 0x20 ? vm_read32(a - 0x20) : 0);
                        hits++;
                    }
                }
            }
        }
    }
    /* GT5P_PEEK_R31=off[,off...]: 64 bytes at main's r31 + each (signed, hex)
     * offset, as words and as text. For an object on the heap, whose address
     * moves from run to run but which a parked main still points at. */
    if (const char* pk = getenv("GT5P_PEEK_R31")) {
        char buf[256];
        strncpy(buf, pk, sizeof buf - 1); buf[sizeof buf - 1] = 0;
        for (char* tok = strtok(buf, ","); tok; tok = strtok(nullptr, ",")) {
            uint32_t a = (uint32_t)g_main_ctx.gpr[31] + (uint32_t)strtol(tok, nullptr, 16);
            fprintf(stderr, "[peek31] %08X:", a);
            for (int k = 0; k < 16; k++) fprintf(stderr, " %08X", vm_read32(a + (uint32_t)k * 4));
            fprintf(stderr, "  \"");
            for (int k = 0; k < 64; k++) {
                unsigned char c = vm_base[a + (uint32_t)k];
                fputc(c >= 32 && c < 127 ? c : '.', stderr);
            }
            fprintf(stderr, "\"\n");
        }
    }
    fprintf(stderr, "[hostchain]%s\n", hoststack);
    if (getenv("GT5P_THREADS")) dump_threads_and_mutexes();

    uint32_t last = 0;
    int shown = 0;
    for (int i = 0; i < 2048 && shown < 10; i++) {
        uint32_t w = vm_read32(sp + (uint32_t)i * 4);
        if (w < GT5P_CODE_LO || w >= GT5P_CODE_HI || w == last) continue;
        uint32_t f = enclosing_func(w);
        if (!f || w - f == 0 || w - f >= 0x4000) continue;   /* not a return site */
        fprintf(stderr, "   func_%08X+0x%-5X\n", f, w - f);
        last = w;
        shown++;
    }
    fflush(stderr);
    /* stdout is fully buffered and a boot that never exits is killed from
     * outside, which loses everything still in the buffer -- including the
     * cellFs lines the asset count is taken from. */
    fflush(stdout);
  }
}
#endif

#ifdef _WIN32
/* Commit guest pages on first touch, the way ps3recomp's own boot harness
 * does. A title with its own main() does not get that for free, and any guest
 * access to a page nothing had explicitly committed kills the process instead
 * of just working. Commits are logged -- a page the guest touches that nothing
 * allocated is still worth knowing about; this makes it survivable, not
 * invisible. GT5P_NO_FAULT_COMMIT=1 lets the fault stand. */
extern "C" int ps3_pager_fault(uint32_t addr, int write);   /* ppu_loader.cpp */
extern "C" void (*g_rsx_mem_notice)(int level, unsigned mb_left);   /* rsx_mem_watch.h (PS3_MEM_WATCH) */
extern "C" void gt5p_key_toast(const char* msg);
/* Windows has almost no memory left: tell the player, at most every ten minutes. */
static void mem_notice(int level, unsigned mb_left)
{
    static ULONGLONG at = 0;
    const ULONGLONG t = GetTickCount64();
    if (level < 2 || (at && t - at < 600000u)) return;
    at = t;
    char b[96];
    snprintf(b, sizeof b, "Windows is almost out of memory (%u MB left): please close other programs", mb_left);
    gt5p_key_toast(b);
}
static LONG CALLBACK fault_commit(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t at = (uintptr_t)er->ExceptionInformation[1];
    if (!vm_base || at < (uintptr_t)vm_base || at >= (uintptr_t)vm_base + 0x100000000ull)
        return EXCEPTION_CONTINUE_SEARCH;
    void* page = (void*)(at & ~(uintptr_t)0xFFFF);
    /* A page the title pages itself (lv2 327; PS3_PAGE_FAULT=1): its pager maps
     * and fills it, then the access is retried. The commit below is then a
     * no-op on the mapped page. */
    { if (ps3_pager_fault((uint32_t)(at - (uintptr_t)vm_base), er->ExceptionInformation[0] == 1)) {
          if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE)) vm_page_note((uint32_t)((at - (uintptr_t)vm_base) >> 16));
          return EXCEPTION_CONTINUE_EXECUTION;
      } }
    /* PS3_VM_LAZY (runtime/memory/vm_pages.h): memory the game was given and
     * touches now for the first time. The rest is a page nobody handed out. */
    const uint32_t pageno = (uint32_t)((at - (uintptr_t)vm_base) >> 16);
    const int lazy = vm_page_lazy(pageno);
    if (!vm_page_make(vm_base, pageno)) {
        static LONG told = 0;
        if (InterlockedIncrement(&told) <= 4)
            fprintf(stderr, "[pc-memory] Windows has no memory left for the game (page 0x%04X0000, error %lu): close other programs, "
                            "or let Windows choose the size of its page file\n", pageno, GetLastError());
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (lazy) return EXCEPTION_CONTINUE_EXECUTION;
    static LONG n = 0, limit = -1;   /* GT5P_FAULT_LOG=<n>: log the first n (24) */
    if (limit < 0) { const char* e = getenv("GT5P_FAULT_LOG"); limit = e ? atol(e) : 24; }
    if (InterlockedIncrement(&n) <= limit)
        fprintf(stderr, "[GT5P] faulted in guest page 0x%08X (%s) -- committed (host tid %lu, rip exe+0x%llX)\n",
                (uint32_t)((uintptr_t)page - (uintptr_t)vm_base),
                er->ExceptionInformation[0] == 1 ? "write" : "read", GetCurrentThreadId(),
                (unsigned long long)((uintptr_t)er->ExceptionAddress - (uintptr_t)GetModuleHandleW(NULL)));
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* GT5P_MINIDUMP (on; =0 off): a crash also writes a small minidump
 * (threads, their stacks, loaded modules; no guest memory, which is 4 GB of
 * reservation) to logs\crashdumps\crash-<date>-<time>-<pid>.dmp under the
 * working directory. It stays on the PC: the launcher's report names it but
 * never puts it in the ZIP, as a dump can hold anything the process held.
 * The newest GT5P_MINIDUMP_KEEP (5) are kept. dbghelp.dll is loaded from
 * System32 only at the crash. */
static void write_minidump(EXCEPTION_POINTERS* ep)
{
    const char* e = getenv("GT5P_MINIDUMP");
    if (e && e[0] == '0') return;
    typedef BOOL (WINAPI *WriteDump)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
        PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    HMODULE dbg = LoadLibraryExW(L"dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    WriteDump write = dbg ? (WriteDump)(void*)GetProcAddress(dbg, "MiniDumpWriteDump") : NULL;
    if (!write) { fprintf(stderr, "[GT5P]   minidump: not written (dbghelp.dll unavailable)\n"); return; }
    CreateDirectoryA("logs", NULL);
    CreateDirectoryA("logs\\crashdumps", NULL);
    /* Keep the newest few: names sort by time. */
    int keep = 5;
    if (const char* k = getenv("GT5P_MINIDUMP_KEEP")) keep = atoi(k) > 0 ? atoi(k) : 1;
    {
        char names[64][64]; int n = 0;
        WIN32_FIND_DATAA fd;
        HANDLE f = FindFirstFileA("logs\\crashdumps\\crash-*.dmp", &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do { if (n < 64 && strlen(fd.cFileName) < 64) strcpy(names[n++], fd.cFileName); } while (FindNextFileA(f, &fd));
            FindClose(f);
        }
        qsort(names, n, sizeof names[0], [](const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); });
        for (int i = 0; i + (keep - 1) < n; i++) {   /* leave keep-1, plus this one */
            char old[MAX_PATH]; snprintf(old, sizeof old, "logs\\crashdumps\\%s", names[i]);
            DeleteFileA(old);
        }
    }
    SYSTEMTIME st; GetLocalTime(&st);
    char rel[MAX_PATH];
    snprintf(rel, sizeof rel, "logs\\crashdumps\\crash-%04u%02u%02u-%02u%02u%02u-%lu.dmp",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    HANDLE h = CreateFileA(rel, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "[GT5P]   minidump: not written (could not create %s, error %lu)\n", rel, GetLastError());
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei;
    mei.ThreadId = GetCurrentThreadId(); mei.ExceptionPointers = ep; mei.ClientPointers = FALSE;
    const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
    const BOOL ok = write(GetCurrentProcess(), GetCurrentProcessId(), h, type, &mei, NULL, NULL);
    const DWORD err = ok ? 0 : GetLastError();
    LARGE_INTEGER size; size.QuadPart = 0; GetFileSizeEx(h, &size);
    CloseHandle(h);
    if (!ok) { DeleteFileA(rel); fprintf(stderr, "[GT5P]   minidump: not written (error 0x%08lX)\n", err); return; }
    char full[MAX_PATH];
    const DWORD len = GetFullPathNameA(rel, sizeof full, full, NULL);
    fprintf(stderr, "[GT5P]   minidump: %s (%lld KB)\n", len && len < sizeof full ? full : rel,
            (long long)(size.QuadPart / 1024));
}

static LONG CALLBACK report_crash(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        const char* how = er->ExceptionInformation[0] == 0 ? "read"
                        : er->ExceptionInformation[0] == 1 ? "write" : "execute";
        uintptr_t at = (uintptr_t)er->ExceptionInformation[1];
        fprintf(stderr, "\n[GT5P] ACCESS VIOLATION: %s at host 0x%llX", how,
                (unsigned long long)at);
        if (vm_base && at >= (uintptr_t)vm_base && at < (uintptr_t)vm_base + 0x100000000ull)
            fprintf(stderr, " = GUEST 0x%08X", (uint32_t)(at - (uintptr_t)vm_base));
        fprintf(stderr, " (thread %lu)\n", GetCurrentThreadId());
    } else {
        /* A stack overflow (0xC00000FD) lands here too; say so, and on which
         * host thread, or the report starts at the fault chain unexplained. */
        fprintf(stderr, "\n[GT5P] EXCEPTION 0x%08lX at exe+0x%llX (thread %lu)\n",
                (unsigned long)er->ExceptionCode,
                (unsigned long long)((uintptr_t)er->ExceptionAddress - (uintptr_t)GetModuleHandleW(NULL)),
                GetCurrentThreadId());
    }
    /* Name the module (exe or DLL: a graphics driver, an overlay, antivirus
     * hook) the fault is in, so a report says whose code it was
     * (GT5P_CRASH_MODULE=0 off). The launcher's
     * report puts a DLL's name in its title (launcher/crash_report.h). */
    if (!(getenv("GT5P_CRASH_MODULE") && getenv("GT5P_CRASH_MODULE")[0] == '0')) {
        auto module_of = [](uintptr_t pc, char* name, size_t n, uintptr_t* base) {
            HMODULE m = nullptr; name[0] = 0; *base = 0;
            if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    (LPCSTR)pc, &m) || !m) return false;
            char path[MAX_PATH];
            const DWORD len = GetModuleFileNameA(m, path, sizeof path);
            if (!len || len >= sizeof path) return false;
            const char* slash = strrchr(path, '\\');
            snprintf(name, n, "%s", slash ? slash + 1 : path);
            *base = (uintptr_t)m;
            return true;
        };
        char name[MAX_PATH]; uintptr_t mbase = 0;
        const uintptr_t pc = (uintptr_t)er->ExceptionAddress;
        if (module_of(pc, name, sizeof name, &mbase))
            fprintf(stderr, "[GT5P]   faulting module: %s+0x%llX\n", name, (unsigned long long)(pc - mbase));
        else
            fprintf(stderr, "[GT5P]   faulting module: none (address 0x%llX is in no loaded module)\n",
                    (unsigned long long)pc);
        /* A fault inside a DLL (the C runtime, the driver) was usually passed
         * bad data by the game: name the first frame back in the exe. */
        const uintptr_t exe = (uintptr_t)GetModuleHandleW(NULL);
        CONTEXT hc = *ep->ContextRecord;
        for (int f = 0; mbase != exe && f < 32 && hc.Rip; f++) {
            if (module_of(hc.Rip, name, sizeof name, &mbase) && mbase == exe) {
                fprintf(stderr, "[GT5P]   first exe frame: exe+0x%llX (frame %d)\n",
                        (unsigned long long)(hc.Rip - exe), f);
                break;
            }
            DWORD64 imgBase = 0;
            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(hc.Rip, &imgBase, nullptr);
            if (!rf) break;
            PVOID hd = nullptr; DWORD64 est = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imgBase, hc.Rip, rf, &hc, &hd, &est, nullptr);
        }
    }
    { PWSTR nm = nullptr;
      if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &nm)) && nm) {
          fprintf(stderr, "[GT5P]   host thread name: %ls\n", nm);
          LocalFree(nm);
      } }
    /* The registers below are the main thread's, which is not much use when a
     * worker faults. Name the guest function the faulting thread is in, and
     * its callers, by unwinding the host stack -- same method as
     * main_stack_dump. */
    {
        CONTEXT hc = *ep->ContextRecord;
        fprintf(stderr, "[GT5P]   fault chain:");
        for (int f = 0; f < 16 && hc.Rip; f++) {
            uint32_t g = ppu_prof_resolve_host((void*)hc.Rip);
            if (g) fprintf(stderr, " func_%08X", g);
            else   fprintf(stderr, " <host:%08X>", (unsigned)(hc.Rip & 0xFFFFFFFF));
            DWORD64 imgBase = 0;
            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(hc.Rip, &imgBase, nullptr);
            if (!rf) break;
            PVOID hd = nullptr; DWORD64 est = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imgBase, hc.Rip, rf, &hc, &hd, &est, nullptr);
        }
        fputc('\n', stderr);
        /* The names above are the nearest PPU function, which is wrong for
         * lifted SPU code and the runtime: the raw offsets go through
         * scripts/diag/maplook.py with build/gt5.map. */
        hc = *ep->ContextRecord;
        const uintptr_t base = (uintptr_t)GetModuleHandleW(NULL);
        fprintf(stderr, "[GT5P]   host chain (exe+):");
        for (int f = 0; f < 24 && hc.Rip; f++) {
            fprintf(stderr, " %llX", (unsigned long long)(hc.Rip - base));
            DWORD64 imgBase = 0;
            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(hc.Rip, &imgBase, nullptr);
            if (!rf) break;
            PVOID hd = nullptr; DWORD64 est = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imgBase, hc.Rip, rf, &hc, &hd, &est, nullptr);
        }
        fputc('\n', stderr);
    }
    /* Prefer the thread-local context; a host worker can fault outside the
     * guest trampoline, so fall back to the PPU thread table by host TID. */
    ppu_context* fault_ctx = g_active_ctx;
    if (!fault_ctx) {
        DWORD host_tid = GetCurrentThreadId();
        for (int i = 0; i < PPU_THREAD_MAX; i++) {
            if (g_ppu_threads[i].state != PPU_THREAD_STATE_FREE &&
                g_ppu_threads[i].host_tid == host_tid) {
                fault_ctx = &g_ppu_threads[i].ctx;
                break;
            }
        }
    }
    if (ppu_context* c = fault_ctx) {
        fprintf(stderr, "[GT5P]   faulting thread regs: tid=%llu cia=%08X lr=%08X ctr=%08X",
                (unsigned long long)c->thread_id, (uint32_t)c->cia,
                (uint32_t)c->lr, (uint32_t)c->ctr);
        for (int r = 0; r < 32; r++)
            fprintf(stderr, "%s r%d=%llX", r % 8 == 0 ? "\n[GT5P]    " : "", r,
                    (unsigned long long)c->gpr[r]);
        fputc('\n', stderr);
        /* The host unwind above stops after 16 frames, which in a runaway
         * recursion is 16 copies of one name. The guest stack still holds the
         * whole story: follow its back chain and print each return address
         * once per run of repeats, so the frames under the recursion show. */
        if (vm_base) {
            auto rd32 = [](uint64_t ea) -> uint32_t {
                const uint8_t* p = vm_base + (uint32_t)ea;
                return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
            };
            uint32_t sp = (uint32_t)c->gpr[1], last = 0, run = 0, stride = 0; int shown = 0;
            fprintf(stderr, "[GT5P]   guest back chain from sp=%08X:", sp);
            for (uint32_t n = 0; n < 8000000u && sp >= 0x10000u && shown < 28; n++) {
                uint32_t up = rd32((uint64_t)sp + 4);          /* low word of the 64-bit back chain */
                if (up <= sp || up - sp > 0x100000u) {
                    /* A recursion this deep runs off its own stack into
                     * memory other threads write. Step over the damage at the
                     * frame size seen so far. */
                    if (!stride || n < 16) break;
                    up = sp + stride;
                    if (shown < 27 && !run) { fprintf(stderr, " [chain broken at %08X]", sp); }
                }
                stride = up - sp;
                uint32_t lr = rd32((uint64_t)up + 0x14);       /* saved LR in the caller's frame */
                if (lr == last) run++;
                else {
                    if (run) fprintf(stderr, " (x%u)", run + 1);
                    fprintf(stderr, " %08X@%08X", lr, up); last = lr; run = 0; shown++;
                }
                sp = up;
            }
            if (run) fprintf(stderr, " (x%u)", run + 1);
            fprintf(stderr, "; stopped at sp=%08X [sp]=%08X %08X\n", sp, rd32(sp), rd32((uint64_t)sp + 4));
            /* What lies above the last frame followed, raw: 96 words. */
            fprintf(stderr, "[GT5P]   stack above %08X:", sp);
            for (int k = 0; k < 96; k++) {
                if (k % 8 == 0) fprintf(stderr, "\n[GT5P]     +%03X:", k * 4);
                fprintf(stderr, " %08X", rd32((uint64_t)sp + k * 4));
            }
            fputc('\n', stderr);
            /* Return addresses near the object in r3: when it is a local of
             * the function that started the recursion, its callers' saved LRs
             * are just above it. Word pairs (0, code address) only. */
            { uint32_t o2 = (uint32_t)c->gpr[3] & ~7u;
              if (o2 >= 0x10000u) {
                  fprintf(stderr, "[GT5P]   code addresses on the stack around r3:");
                  for (uint32_t a = o2 - 0x600u; a < o2 + 0x2000u; a += 8) {
                      uint32_t hi = rd32(a), lo = rd32((uint64_t)a + 4);
                      if (!hi && lo >= 0x00010000u && lo < 0x00E40000u && !(lo & 3u))
                          fprintf(stderr, " %08X@%+d", lo, (int)(a - o2));
                  }
                  fputc(10, stderr);
              } }
            uint32_t o = (uint32_t)c->gpr[3];
            if (o >= 0x10000u) {
                fprintf(stderr, "[GT5P]   [r3=%08X]:", o);
                for (int k = 0; k < 12; k++) fprintf(stderr, " %08X", rd32((uint64_t)o + k * 4));
                fputc('\n', stderr);
            }
        }
    }
    ppu_ww_dump_tail();   /* PPU_WWATCH_TAIL=1: the last writes to the watched address */
    fprintf(stderr, "[GT5P]   r1(SP)=0x%08X r2(TOC)=0x%08X r3=0x%08X LR=0x%08X CTR=0x%08X\n",
            (uint32_t)g_main_ctx.gpr[1], (uint32_t)g_main_ctx.gpr[2],
            (uint32_t)g_main_ctx.gpr[3], (uint32_t)g_main_ctx.lr,
            (uint32_t)g_main_ctx.ctr);
    fflush(stderr);
    /* Last: the text above is what a report reads, and must not wait on it. */
    write_minidump(ep);
    fflush(stderr);
    fflush(stdout);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

static void setup_argv(const char* argv0)
{
    /* PS3 _start ABI: r3 = argc, r4 = argv, r5 = envp. A PS3 title derives its
     * content directory from argv[0], so passing none leaves it with no data
     * path at all. /app_home is the prefix ppu_fs.cpp strips before appending
     * the rest to the VFS root. */
    vm_commit(GT5P_ARGV_BASE, 0x10000u);
    memset(vm_base + GT5P_ARGV_BASE, 0, 0x10000u);

    /* argv is an array of 64-bit pointers, not 32-bit.
     *
     * The guest CRT's first act (func_00010368) is
     *
     *     r10 = argv + 4;  r28 = argv;
     *     do { r0 = [r10]; [r28] = r0; r10 += 8; r28 += 4; } while (++i < argc);
     *
     * -- read at stride 8, write at stride 4, i.e. compact an array of 64-bit
     * pointers into 32-bit ones by keeping each low half. It does the same to
     * envp immediately after. Writing 32-bit entries here made it read every
     * other slot: argv[0] came out as our argv[1] and the rest as NULL, so the
     * title had never seen a single argument -- including its own path. */
    uint32_t str_ea = GT5P_ARGV_BASE + 0x100;
    strcpy((char*)(vm_base + str_ea), argv0);
    vm_write64(GT5P_ARGV_BASE + 0, str_ea);   /* argv[0] */

    /* GT5P is configured by its command line, and it is not optional.
     *
     * func_00013C98(name, buf, len) fetches a setting, and it is a plain argv
     * scan: strlen(name), then for each argv[i] check argv[i][strlen(name)]
     * == '=', i.e. tokens of the form name=value. Its first act is
     *
     *     if (argc <= 1) return 0;
     *
     * so with only argv[0] every setting comes back missing. The filesystem
     * setup (func_00014B58) asks for `boot_from` first and returns immediately
     * when it is absent -- which is why no file device is ever constructed, why
     * PDIPFS is never mounted, and why the application script cannot be found.
     *
     * The accepted values sit next to the key in .rodata:
     *     0x00E98350 "boot_from"   0x00E98360 "bdvd"
     *                              0x00E98368 "gamedata"
     *                              0x00E98378 "hddgame"
     * and the path it builds from there is "/dev_bdvd/PS3_GAME/USRDIR" + "/" +
     * "PDIPFS", which is exactly what cellFs serves. GT5P_ARGS overrides the
     * whole list (space-separated) for experimenting with the other two. */
    const char* extra = getenv("GT5P_ARGS");
    /* gamedata, not bdvd. All three are accepted, but they select different
     * volume formats: bdvd looks for USRDIR/GT.VOL (the retail disc layout)
     * and gamedata looks for PDIPFS, which is what the PSN package ships. */
    if (!extra || !*extra) extra = "boot_from=" GT5P_BOOT_FROM;

    char args[512];
    strncpy(args, extra, sizeof args - 1);
    args[sizeof args - 1] = '\0';

    uint32_t argc_out = 1;
    uint32_t next_str = str_ea + 0x80;
    for (char* tok = strtok(args, " \t"); tok && argc_out < 30;
         tok = strtok(nullptr, " \t")) {
        strcpy((char*)(vm_base + next_str), tok);
        vm_write64(GT5P_ARGV_BASE + argc_out * 8, next_str);
        next_str += (uint32_t)strlen(tok) + 1;
        next_str = (next_str + 15) & ~15u;
        argc_out++;
    }
    vm_write64(GT5P_ARGV_BASE + argc_out * 8, 0);   /* argv[argc] = NULL */

    uint32_t envp_ea = GT5P_ARGV_BASE + 0x600;
    vm_write64(envp_ea, 0);                   /* envp[0] = NULL, also 64-bit */

    g_main_ctx.gpr[3] = argc_out;
    g_main_ctx.gpr[4] = GT5P_ARGV_BASE;
    g_main_ctx.gpr[5] = envp_ea;
    printf("[GT5P] argv[0] = \"%s\" (argc=%u", argv0, argc_out);
    for (uint32_t i = 1; i < argc_out; i++)
        printf(", \"%s\"", (const char*)(vm_base + vm_read32(GT5P_ARGV_BASE + i * 4)));
    printf(")\n");
}

/* Once host/guest workers exist, the VM belongs to the process. Presentation,
 * vblank, UI, audio and diagnostic workers can still use it after the guest
 * entry returns. Keep it mapped until process termination has stopped those
 * threads; freeing it first raced the FIFO control-word read (issue #23).
 * The pre-worker ELF/entry validation failures may still use vm_shutdown(). */
[[noreturn]] static void finish_process(unsigned code)
{
    fflush(stdout); fflush(stderr);
    gt5p_debug_shutdown();
#ifdef _WIN32
    ExitProcess(code);
#else
    std::_Exit((int)code);
#endif
}

/* Closing the game window ends the game. Nothing else did: the title's
 * threads kept running with no window. The log is flushed first. */
extern "C" void (*rsx_d3d12_on_close)(void);
static void window_closed(void)
{
    printf("[GT5P] window closed; exiting\n");
    finish_process(0);
}

/* Run from anywhere. The game is found by paths relative to the working
 * directory (input/EMAIN.ELF, input/pkg/, gamedata/), which is the project
 * root when a script starts the port. Started any other way -- double-clicked
 * in build/, say -- the working directory is wherever the exe is, nothing is
 * found, and the port used to exit at once. So when the default executable is
 * not where the working directory says, look for it upwards from the exe's
 * own folder and work from there. GT5P_ROOT names the folder outright.
 * Returns 0 when the game cannot be found. */
static int locate_project_root(void)
{
    const char* forced = getenv("GT5P_ROOT");
    if (forced && *forced) {
        if (!SetCurrentDirectoryA(forced)) {
            fprintf(stderr, "[GT5P] ERROR: GT5P_ROOT=\"%s\" is not a folder\n", forced);
            return 0;
        }
        return 1;
    }
    if (GetFileAttributesA("input\\EMAIN.ELF") != INVALID_FILE_ATTRIBUTES) return 1;
    char dir[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, dir, sizeof dir);
    if (!n || n >= sizeof dir) return 0;
    for (int up = 0; up < 5; up++) {
        char* cut = strrchr(dir, '\\');
        if (!cut) break;
        *cut = 0;                       /* the exe's folder, then its parents */
        char probe[MAX_PATH + 32];
        snprintf(probe, sizeof probe, "%s\\input\\EMAIN.ELF", dir);
        if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
            SetCurrentDirectoryA(dir);
            printf("[GT5P] working from %s\n", dir);
            return 1;
        }
    }
    return 0;
}

/* The runtime's default settings, handed to it as environment variables that
 * are not already set. An entry whose value is empty or whose condition is
 * false is skipped. This is one table and one loop rather than a run of
 * getenv/_putenv_s pairs in main: that run, together with the startup code,
 * scored as "Gen:Variant.Lazy" in Bitdefender's static heuristic (VirusTotal,
 * release 0.1.2; byte bisection of gt5.exe). Same variables, same values,
 * same precedence as before.
 *
 * - PS3_PPU_PRIO_SCHED=2: guest threads scheduled by their PS3 priority on two
 *   host cores; left to the host, about one boot in four failed during sound
 *   start-up (Phase 22). Must be set before the first runtime thread.
 * - PS3_PPU_CORES=topo-ht: separate physical cores, both hardware threads of
 *   each (Phases 91, 102). =3 old placement, =topo one thread per core.
 * - PS3_PPU_PRIO_LOW=above, GT5 only: the guest's lowest band (priority
 *   above 1001, where GT5 puts its frame thread at 2240) runs above normal
 *   instead of IDLE. At IDLE the frame thread got no CPU for 150-360 ms in
 *   the worst race frames while other programs and the shader builders ran
 *   (WPR trace, docs/progress-gt5.md). LOWEST was enough while its two cores
 *   were its own; now that the lanes share them it once got no CPU for
 *   half a second (8 logical CPUs). =lowest the level of 0.8.1, =idle the
 *   one before.
 *   PS3_PPU_PRIO_LOW_MAX=2240: only up to the frame thread's priority; the
 *   whole band (=0) cost about 1 FPS in quiet races.
 *   PS3_PPU_PRIO_REST=below: the rest of the band. The frame thread goes to
 *   2944 for a moment in every picture and waits for workers at 2614-2629; at
 *   idle (the level before 0.8.10) it stood still for seconds while another
 *   program kept the CPUs busy, in menus too.
 * - PS3_USLEEP_SKIP_LR: skip the title's frame-pacer sleep (Phase 106);
 *   GT5P_PACER_PAD=1 keeps it.
 * - PAD_MILESTONE_FILES, RSX_SCOPE_LABELS, GT5P_SCREEN_ROLES,
 *   GT5P_TOP_MENU_WORD: the target's measured screen files, so race pipelines
 *   are learned and prepared and the settings page knows the screens
 *   (GT5 Phase 36); GT5P_RACE_SCOPE=0 leaves them unset.
 * - GT5P_LISTBOX_VTABLE / _RANGE: the settings page's race-pause check (Phase 117).
 * - GT5P_RC_VTABLE: the menu render context, for the PC mouse pointer
 *   (gt5p_mouse.cpp, render_context_vtable); GT5P_RC_SHIFT its field shift
 *   from 01.04 (render_context_shift: 2.11 "4,0").
 * - GT5P_PROJECT_VTABLE: the title's UI project containers; the Options hint
 *   follows OptionProject instead of screen files (2.11, Master Mod).
 * - PAD_AUTO_INSTALL: the target's install marker (install_prompt_file). On
 *   a first boot the runtime answers the title's optional data-install prompt
 *   with Yes and closes its "Installation complete" dialog, so every player
 *   gets the install; with records on (PS3_FS_VOLMAP) it stores links to
 *   GT.VOL, not copies. GT5P_AUTO_INSTALL=0 leaves the prompt to the player.
 * - SPURS_READY_GATE=1: run a workload only while its ready count is nonzero
 *   (Phase 39).
 * - GT5 only (docs/progress-gt5.md): PS3_LWCOND_REAL (Phase 3),
 *   PS3_USER_MEM_ACCOUNT, PS3_PAGE_FAULT=2, PS3_MMAPPER_LV2_AREA (Phase 9;
 *   PS3_MMAPPER_SHM=1 still corrupts the heap), PS3_TIMER_ONESHOT,
 *   GCM_SUBCH1_M2MF (Phase 21), GCM_PARK_TIMEOUT_MS=3000 (Phase 23).
 * - SPURS_LANE_PIN=2: render lanes on cores of their own (Phase 64).
 * - SPURS_LANE_STAGGER_MS=0, GT5 only: start all of a job list's lanes
 *   together (GT5 Phase 44); unless either stagger variable is set.
 * - SPURS_LANE_PIN_SCOPE=1, GT5 with race scope: outside races pin workload
 *   4's lanes (the car list's render pass) instead of 0 and 1 (GT5 Phase 46);
 *   =0 the fixed SPURS_LANE_CPU_WIDS set.
 * - SPURS_LANE_RACE_FREE=0,1,6, GT5 with race scope: in a race the lanes of
 *   workloads 0, 1 and 6 run above normal on any CPU (empty = 0 and 1 pinned, 6 at
 *   normal, as before). They build the
 *   next frame's scene, and pinned ones waited up to 14 ms for whatever held their CPU.
 * - SPURS_LANE_RETRY=0, GT5 only: a lane that finds no job leaves instead of
 *   sleeping 1 ms and retrying. The runtime's SPURS_LANE_JOIN (default on)
 *   sends lanes back while the ready count stands, as idle SPUs would; the
 *   retries kept 2.11's car-list workload busy after its pass and put a
 *   ready unit back that started an empty pass (Zonda R ~26 -> ~33 FPS;
 *   01.04 car list and race unchanged).
 * - SPURS_KEVLOG=4, GT5 only: workload 4 (the car render list) keeps its last
 *   256 kicks, passes, lane exits and joins for the stall dump, to settle the
 *   2.11 GPUSyncArray freeze (issues #28/#36/#38/#39/#47); =-1 off.
 * - RSX_SHADER_ASYNC=1: shaders compile on background threads (Phase 65).
 * - GT5 only: RSX_SHADER_INTERP=1 and RSX_SHADER_INTERP_VP=1, the shader
 *   interpreters stand in for draws whose pipeline is still being built,
 *   with their pipelines created off the frame and kept on disk
 *   (RSX_SHADER_INTERP_PSO_ASYNC=1, RSX_SHADER_INTERP_PSO_DISK=1). Cold
 *   cache: 90% fewer draws left out, offscreen waits 1.2 s -> 0.2 s
 *   (docs/progress-gt5.md, "C"). RSX_SHADER_INTERP=0 turns them off.
 * - GT5P_LOW_END=1 (performance.low_end, F1 PERFORMANCE > Low-end PC; off
 *   by default, not yet measured on a weak PC): the port's own extras that
 *   no setting on the page covers, set lower for machines short of RAM,
 *   cores or GPU:
 *   (Not RSX_PSO_RESIDENT_MAX=4096 any more: it saves about 1.2 GB of heap in
 *   a Monza race but evicts pipelines the race keeps using; on 4 cores / 8
 *   threads, Low-end with it ran 40.8 FPS against 47.4 without, replay
 *   13 -> 18 ms a frame, 2026-11-29.)
 *   - RSX_RACE_PREWARM_THREADS=2 (4): race-loading pipeline helpers;
 *   - RSX_SHADER_WORKERS_RACE=1 (2): concurrent compiles during a race;
 *   - RSX_SHADOW_SOFT=0: the console's shadow compare alone, not four.
 *   Each still yields to its own variable. Switching it on in F1 also lowers
 *   the page's own picture settings once (gt5p_settings_ui.cpp).
 * The settings file, loaded earlier, has already set any it covers. */
static void apply_env_defaults()
{
    /* Default-off scheduler experiment. Runtime also verifies the registration. */
    cellSpurs_w6_reentry_configure(!strcmp(GT5P_TARGET_KEY,"BCUS98114-v104"));
    const bool gt5 = !strcmp(GT5P_TITLE_ID, "BCUS98114");
    const char* pad = getenv("GT5P_PACER_PAD");
    const bool pacer = !(pad && pad[0] == '1');
    const char* scope = getenv("GT5P_RACE_SCOPE");
    const bool stagger = gt5 && !getenv("SPURS_LANE_STAGGER_US");
    const bool race_scope = GT5P_SCREEN_FILES[0] && GT5P_SCOPE_LABELS[0] && !(scope && scope[0] == '0');
    const char* ai = getenv("GT5P_AUTO_INSTALL");
    const bool auto_install = !(ai && ai[0] == '0');
    const char* le = getenv("GT5P_LOW_END");
    const bool low_end = le && le[0] == '1';
    /* GT5P_FEW_CPUS (on; =0 off): with four logical CPUs or fewer for this
     * process, guest threads keep normal host priority (PS3_PPU_PRIO_SCHED=0).
     * Measured 2026-11-29 with GT5P_CPU_MASK=55 (4 cores) and =0F (2 cores,
     * 4 threads): with the priority mapping the boot stops at the opening
     * movie's first picture in 9 of 9 runs, three host threads spinning (two
     * spu-async workloads and the loader retrying its movie tasks) while the
     * lowered guest thread they wait for never runs; PS3_PPU_CORES,
     * SPURS_LANE_PIN=0 and PS3_PPU_PRIO_LOW_MAX=0 did not help. Without the
     * mapping 4 of 4 boots reached the menu and a Monza race. */
    int ncpu = 0;
    DWORD_PTR pm_full = 0, sm_full = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &pm_full, &sm_full)) {
        for (DWORD_PTR t = pm_full; t; t &= t - 1) ncpu++;
    }
    const char* fc = getenv("GT5P_FEW_CPUS");
    const bool few_cpus = ncpu > 0 && ncpu <= 4 && !(fc && fc[0] == '0');
    if (few_cpus) fprintf(stderr, "[GT5P] %d logical CPUs: guest thread priorities not mapped (GT5P_FEW_CPUS=0 maps them)\n", ncpu);
    char walker_hex[20] = "", prep_hex[20] = "";
    if (gt5 && ncpu >= 10 && pm_full) {
        int hi = 0;
        for (int b = 0; b < 64; ++b) if ((pm_full >> b) & 1ull) hi = b;
        const DWORD_PTR wm = (DWORD_PTR)1ull << hi;
        const DWORD_PTR pcore = (DWORD_PTR)3ull << (hi & ~1);
        const DWORD_PTR am = pm_full & ~pcore;
        snprintf(walker_hex, sizeof(walker_hex), "%llX", (unsigned long long)wm);
        if (am) snprintf(prep_hex, sizeof(prep_hex), "%llX", (unsigned long long)am);
    }
    const struct { const char* name; const char* value; bool when; } defaults[] = {
        {"PS3_PPU_PRIO_SCHED",   few_cpus ? "0" : "2", true},
        /* SPU_IB_DIRECT (runtime + post-lift scripts/spu_ib_direct.py): computed
         * SPU branches and W6 in-TU IB/bisl tables jump straight to their target. */
        {"SPU_IB_DIRECT",        "1",                gt5 || few_cpus},
        /* 0.6.0 active render + SPU performance defaults (explicit =0 rolls back). */
        {"RSX_PACKET_STATE",     "1",                gt5},
        {"RSX_TS_HASH",          "1",                gt5},
        {"RSX_ASYNC_PREP",       "1",                gt5 && !few_cpus},
        {"RSX_ASYNC_PREP_PRIO",  "above",            gt5 && ncpu >= 10},
        {"RSX_ASYNC_PREP_CPUS",  prep_hex,           gt5 && ncpu >= 10 && prep_hex[0] != '\0'},
        {"GT5P_WALKER_CPUS",     walker_hex,         gt5 && ncpu >= 10 && walker_hex[0] != '\0'},
        {"GT5P_W6_SPLIT",        "3",                gt5 && ncpu >= 6},
        /* Car geometry as soon as it is safe, and before the frame wait; the replay's texture tables on
         * a thread of their own. Monza, 12 threads, 3 runs a side: 71.3 -> 75.0 -> 76.6 FPS and the
         * slowest 1% of frames 23.8 -> 23.4 -> 21.2 ms. With 8 threads the CPU is full: nothing. */
        {"GT5P_CAR_GATE",        "1",                gt5 && ncpu >= 10},
        {"GT5P_EARLY_GEOMETRY",  "1",                gt5 && ncpu >= 10},
        {"RSX_PREDRAW_THREAD",   "1",                gt5 && ncpu >= 10},
        /* SPU lanes, the walker and replay may run on the guest PPU threads' two cores.
         * Kept off them (=1), those four logical CPUs sat about 90% idle while the frame's SPU
         * chain queued for the rest: crowded Monza, 4 cores / 8 threads 43 -> 60 FPS
         * (63 with three W6 lanes), 6 / 12 threads 65 -> 71 (2026-12-23). */
        {"PS3_HOST_AVOID_PPU",   "0",                gt5},
        {"GT5P_NATIVE_W4_VM",    "1",                gt5},
        {"GT5P_W4_VM_FMA",       "1",                gt5},
        /* RSX_IX_FAST and RSX_VCB_WB (runtime, on) were off here with up to four CPUs, and the
         * two above too: slower there before the lanes shared the PPU cores. Now all four
         * together: 42.7 -> 48.6 FPS, five rounds at 4 cores / 4 threads (2026-12-24). */
        /* Frames in flight showed no gain on four CPUs (36.1 against 38.4 FPS, runs
         * from 34 to 42): the old wait stays there until that is settled. */
        {"RSX_FRAMES_IN_FLIGHT", "1",                gt5 && ncpu > 0 && ncpu <= 4},
        {"PS3_PPU_CORES",        "topo-ht",          true},
        {"PS3_PPU_PRIO_LOW",     "above",            gt5},
        {"PS3_PPU_PRIO_LOW_MAX", "2240",             gt5},
        {"PS3_PPU_PRIO_REST",    "below",            gt5},
        /* The controller is read this many ms before the game's step begins (sys_timer.c); 0 on its own clock. */
        {"PAD_READ_LATE",        "1.5",              gt5},
        /* A finished picture is shown at once (gt5p_present.cpp). 02.11: 9 ms less delay too, but 44 to 60 of 2,400
         * pictures late against 1 to 6 (Monza, 2027-01-01); 01.04 with four CPUs: 52 against none. */
        {"GT5P_SHOW_EARLY",      strcmp(GT5P_TARGET_KEY, "BCUS98114-v211") && !(ncpu > 0 && ncpu <= 4) ? "1" : "0", gt5},
        {"PS3_USLEEP_SKIP_LR",   GT5P_PACER_LR,      pacer},
        {"PAD_MILESTONE_FILES",  GT5P_SCREEN_FILES,  race_scope},
        {"RSX_SCOPE_LABELS",     GT5P_SCOPE_LABELS,  race_scope},
        {"GT5P_SCREEN_ROLES",    GT5P_SCREEN_ROLES,  race_scope},
        {"GT5P_TOP_MENU_WORD",   GT5P_TOP_MENU_WORD, race_scope},
        {"GT5P_OPTIONS_WORD",    GT5P_OPTIONS_WORD,  race_scope},
        {"GT5P_PROJECT_VTABLE",  GT5P_PROJECT_VT,    race_scope},
        {"GT5P_LISTBOX_VTABLE",  GT5P_LISTBOX_VT,    true},
        {"GT5P_LISTBOX_RANGE",   GT5P_LISTBOX_RANGE, true},
#ifndef GT5P_MOUSE_VIEW_DEF
#define GT5P_MOUSE_VIEW_DEF ""
#endif
#ifndef GT5P_MOUSE_CLIP_DEF
#define GT5P_MOUSE_CLIP_DEF ""
#endif
#ifndef GT5P_MOUSE_OPTIONS_DEF
#define GT5P_MOUSE_OPTIONS_DEF ""
#endif
#ifndef GT5P_MOUSE_PHOTO_DEF
#define GT5P_MOUSE_PHOTO_DEF ""
#endif
#ifndef GT5P_MOUSE_SCALE_DEF
#define GT5P_MOUSE_SCALE_DEF ""
#endif
#ifndef GT5P_MOUSE_SLIDER_DEF
#define GT5P_MOUSE_SLIDER_DEF ""
#endif
#ifndef GT5P_MOUSE_LB_HOOKS_DEF
#define GT5P_MOUSE_LB_HOOKS_DEF ""
#endif
        {"GT5P_RC_VTABLE",       GT5P_RC_VT,         true},
        {"GT5P_RC_SHIFT",        GT5P_RC_SHIFT,      true},
        {"GT5P_MOUSE_LB_HOOKS",  GT5P_MOUSE_LB_HOOKS_DEF, true},
        {"GT5P_MOUSE_SLIDER",    GT5P_MOUSE_SLIDER_DEF, true},
        {"GT5P_MOUSE_OPTIONS",   GT5P_MOUSE_OPTIONS_DEF, true},
        {"GT5P_MOUSE_PHOTO_AT",  GT5P_MOUSE_PHOTO_DEF, true},
        {"GT5P_MOUSE_SCALE",     GT5P_MOUSE_SCALE_DEF, true},
        {"GT5P_MOUSE_CLIP",      GT5P_MOUSE_CLIP_DEF, true},
        {"GT5P_MOUSE_VIEW",      GT5P_MOUSE_VIEW_DEF, true},
        {"PAD_AUTO_INSTALL",     GT5P_INSTALL_PROMPT_FILE, auto_install},
        {"SPURS_READY_GATE",     "1",                true},
        {"PS3_LWCOND_REAL",      "1",                gt5},
        {"PS3_USER_MEM_ACCOUNT", "1",                gt5},
        {"PS3_TIMER_ONESHOT",    "1",                gt5},
        {"PS3_PAGE_FAULT",       "2",                gt5},
        {"PS3_MMAPPER_LV2_AREA", "1",                gt5},
        {"GCM_SUBCH1_M2MF",      "1",                gt5},
        {"GCM_PARK_TIMEOUT_MS",  "3000",             gt5},
        {"SPURS_LANE_PIN",       "2",                true},
        {"SPURS_LANE_STAGGER_MS", "0",               stagger},
        {"SPURS_LANE_PIN_SCOPE", "1",                gt5 && race_scope},
        {"SPURS_LANE_RACE_FREE", "0,1,6",            gt5 && race_scope},
        {"SPURS_LANE_RETRY",     "0",                gt5},
        {"SPURS_SPU_KICK_WAKE",  "1",                gt5},
        {"SPURS_KEVLOG",         "4",                gt5},
        {"RSX_SHADER_ASYNC",     "1",                true},
        {"RSX_SHADER_INTERP",    "1",                gt5},
        {"RSX_SHADER_INTERP_VP", "1",                gt5},
        {"RSX_SHADER_INTERP_PSO_ASYNC", "1",         gt5},
        {"RSX_SHADER_INTERP_PSO_DISK",  "1",         gt5},
        {"RSX_SHADER_INTERP_CLASSES_BUILTIN", "1",   gt5},
        {"RSX_RACE_PREWARM_THREADS", "2",            low_end},
        {"RSX_SHADER_WORKERS_RACE",  "1",            low_end},
        {"RSX_SHADOW_SOFT",      "0",                low_end},
    };
    for (const auto& d : defaults)
        if (d.when && d.value[0] && !getenv(d.name)) _putenv_s(d.name, d.value);
}


/* GT5P_CPU_MASK=<hex>: run the game on those logical CPUs only, set before any
 * thread starts. For measuring a smaller CPU on a bigger one (for example
 * F = four logical CPUs, FF = eight): the PPU and SPU-lane placement then
 * pick cores inside the mask (ps3recomp PS3_CORES_PROCESS_MASK), and the
 * helper counts that would read the whole machine's CPU count default to the
 * mask's instead (RSX_SHADER_WORKERS half, RSX_SHADER_WARMUP_THREADS all but
 * one, RSX_PSO_DEMAND_THREADS 1-3, as the backend computes them). Unset: the
 * whole machine, as before. Not a full emulation: cache sizes, clocks and
 * the other programs on the PC stay as they are. */
extern "C" void gt5p_geotrace_start(void);
extern "C" void gt5p_pprof_start(void);
extern "C" void gt5p_framerec_start(void);
extern "C" void gt5p_chainrec_start(void);
static void apply_cpu_mask()
{
    const char* e = getenv("GT5P_CPU_MASK");
    if (!e || !*e) return;
    const DWORD_PTR want = (DWORD_PTR)strtoull(e, nullptr, 16);
    DWORD_PTR proc = 0, sys = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) sys = ~(DWORD_PTR)0;
    const DWORD_PTR m = want & sys;
    if (!m || !SetProcessAffinityMask(GetCurrentProcess(), m)) {
        fprintf(stderr, "[GT5P] GT5P_CPU_MASK=%s: not applied (system mask %llX)\n", e, (unsigned long long)sys);
        return;
    }
    int n = 0;
    for (DWORD_PTR b = m; b; b &= b - 1) n++;
    auto def = [](const char* k, int v) {
        if (getenv(k)) return;
        char b[16]; snprintf(b, sizeof b, "%d", v); _putenv_s(k, b);
    };
    def("RSX_SHADER_WORKERS", n / 2 < 2 ? 2 : n / 2);
    def("RSX_SHADER_WARMUP_THREADS", n - 1 < 1 ? 1 : n - 1);
    def("RSX_PSO_DEMAND_THREADS", n >= 8 ? 3 : n >= 6 ? 2 : 1);
    fprintf(stderr, "[GT5P] GT5P_CPU_MASK: %d logical CPUs (mask %llX)\n", n, (unsigned long long)m);
}

int main(int argc, char* argv[])
{
    /* Buffer both streams, first thing: setvbuf has to come before any output.
     * Unbuffered stdio issues a write per conversion, so with several guest
     * threads logging at once lines interleave mid-token and a message that IS
     * in the log reads as absent to grep. The crash filter flushes, so a fault
     * still shows the tail; the flush thread below covers a killed run. */
    static char out_buf[1 << 16], err_buf[1 << 16];
    setvbuf(stdout, out_buf, _IOFBF, sizeof out_buf);
    setvbuf(stderr, err_buf, _IOFBF, sizeof err_buf);

    /* Started without the launcher, and the game is nowhere: the launcher takes
     * over (PT5_HANDOVER=0: not). Before the settings, which it reads itself. */
    { int code = 0; if (pt5_handover::run(argc, code)) return code; }

    /* gt5p_settings.toml, before anything below reads the environment: the
     * settings are handed to the runtime as environment variables that are
     * not already set (see gt5p_settings.h). */
    /* The opening movie's screen for "Skip opening movie", before the
     * settings turn that option into PAD_SKIP_MOVIE. */
    if (GT5P_MOVIE_SCREEN[0] && !getenv("GT5P_MOVIE_SCREEN")) _putenv_s("GT5P_MOVIE_SCREEN", GT5P_MOVIE_SCREEN);
    gt5p_settings_load();
    apply_cpu_mask();   /* GT5P_CPU_MASK, before any thread starts */
    gt5p_geotrace_start();   /* GT5P_GEOTRACE (src/gt5p_geotrace.cpp) */
    gt5p_pprof_start();      /* GT5P_PPROF (src/gt5p_pprof.cpp) */
    gt5p_framerec_start();   /* GT5P_FRAMEREC (src/gt5p_framerec.cpp) */
    gt5p_chainrec_start();   /* GT5P_CHAIN_REC (src/gt5p_chainrec.cpp) */
    /* Real pixels at any Windows display scale (#97), before any window. */
    gt5p_dpi::make_process_aware();

    /* Quiet for every launch path, including IDE output pipes and the debug
     * export's log pipes. The runtime otherwise treats redirected stderr as
     * an opt-in to per-job logging: thousands of writes/flushes per second
     * contend with audio and rendering. PS3_VERBOSE=1 explicitly restores it. */
    const bool by_hand = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_CHAR;
    if (!getenv("PS3_VERBOSE")) _putenv_s("PS3_VERBOSE", "0");

    if (argc <= 1 && !locate_project_root()) {
        const char* msg = pt5_handover::launcher_gone(pt5_handover::own_folder()) ?
            "tourline5.exe is missing from the game's folder. It starts the game.\n\n"
            "Your antivirus may have removed it. Restore it there, or extract the\n"
            "ZIP again, and then start tourline5.exe. Your saves and settings are kept." :
            "The game files were not found.\n\n"
            "Run tourline5.exe to select your storage and game files.\n"
            "It is beside this engine in a source build, or one folder above\n"
            "the runtime folder in a player package.\n\n"
            "Developer launches can still use the project layout: a folder holding\n"
            "input\\EMAIN.ELF (the decrypted executable) and input\\pkg\\\n"
            "(PARAM.SFO and USRDIR). It looks in the current folder and in the\n"
            "folders above the exe. Set GT5P_ROOT to that folder to name it.";
        fprintf(stderr, "[GT5P] ERROR: %s\n", msg);
        if (by_hand) MessageBoxA(NULL, msg, "Project Tourline 5", MB_OK | MB_ICONERROR);
        return EXIT_FAILURE;
    }

    rsx_d3d12_on_close = window_closed;
    gt5p_debug_init();
    gt5p_keymap_init();   /* the keyboard's bindings ([keyboard], PAD_KEYMAP) */
    gt5p_glyphs_init();   /* button prompts for the device in use (GT5P_GLYPHS=0: off) */

    apply_env_defaults();

    /* Those guest threads share four logical CPUs, and PS3_PPU_PRIO_SCHED (apply_env_defaults) gives most of them normal host
     * priority or less (in Prologue the thread that prepares frames is "normal", the title's timer service "idle"; GT5's
     * frame thread sits in the idle band, which no class lifts, hence PS3_PPU_PRIO_LOW=lowest for GT5).
     * In a normal-class process any other program's CPU work that Windows places on those CPUs runs at the
     * same level or above and takes whole scheduler slices from them, while the rest of the machine is
     * idle for them because they may not move: runs of 100 to 300 ms frames with the renderer waiting for
     * commands (Phase 237). One class up, every game thread except the idle band is above an ordinary
     * program's threads and the order among the game's own threads is unchanged.
     * GT5P_PRIORITY_CLASS=normal for the old class, =high for one more. Not for offline preparation. */
    { const char* cls = getenv("GT5P_PRIORITY_CLASS");
      const char* offline = getenv("GT5P_SHADER_PRECOMPILE_ONLY");
      const DWORD want = cls && !_stricmp(cls, "normal") ? 0
                       : cls && !_stricmp(cls, "high")   ? HIGH_PRIORITY_CLASS
                       : ABOVE_NORMAL_PRIORITY_CLASS;
      if (want && !(offline && offline[0] && strcmp(offline, "0")) && SetPriorityClass(GetCurrentProcess(), want))
          fprintf(stderr, "[sched] process priority class: %s\n", want == HIGH_PRIORITY_CLASS ? "high" : "above normal"); }

    /* Ask for 1 ms timer resolution. Without it Sleep(1) lasts about 15.6 ms
     * on Windows, and the runtime paces the SPU job poll, the present thread
     * and guest usleep with short sleeps: the agreement screen ran at 12.8
     * frames a second, exactly five such sleeps a frame (docs/progress.md,
     * Phase 27). GT5P_TIMER_RES=0 leaves the system default, to compare. */
    {
        const char* tr = getenv("GT5P_TIMER_RES");
        if (!tr || tr[0] != '0') timeBeginPeriod(1);
    }

    /* Log Wine / Proton once so Linux reports show the compatibility layer immediately. */
    {
        char wine[160] = {};
        if (pt5_wine_describe(wine, sizeof wine))
            fprintf(stderr, "[wine] %s (PT5_WINE=0 to force native Windows paths)\n", wine);
    }

    /* Windows 11 may run a program at reduced speed, and ignore the resolution
     * above, while another window covers it or has the focus (a handheld's quick
     * menu does that). Ask it not to. GT5P_POWER_THROTTLE=1 leaves it to Windows.
     * Loaded dynamically and skipped under Wine (unless GT5P_POWER_THROTTLE=0). */
    {
        const char* pt = getenv("GT5P_POWER_THROTTLE");
        const bool skip_wine = pt5_wine_active() && !(pt && pt[0] == '0' && !pt[1]);
        if (!skip_wine && (!pt || pt[0] != '1')) {
            using SetProcInfoFn = BOOL (WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
            auto set_pi = (SetProcInfoFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
            if (set_pi) {
                PROCESS_POWER_THROTTLING_STATE s = {};
                s.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
                s.ControlMask = 0x1u | 0x4u;   /* execution speed, ignore timer resolution */
                if (!set_pi(GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof s)) {
                    s.ControlMask = 0x1u;      /* Windows 10 knows only the first */
                    set_pi(GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof s);
                }
            }
        }
    }

    /* A run that is killed, as the test scripts stop one, loses whatever is
     * still in those buffers: up to 64 KB, which hid everything the title
     * logged after choosing a manufacturer (Phase 41). Flush both every
     * GT5P_FLUSH_MS (default 1000; 0 turns it off). */
    {
        const char* fe = getenv("GT5P_FLUSH_MS");
        static DWORD flush_ms = fe ? (DWORD)strtoul(fe, nullptr, 10) : 1000;
        if (flush_ms)
            CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                for (;;) { Sleep(flush_ms); fflush(stdout); fflush(stderr); }
            }, nullptr, 0, nullptr);
    }

    /* GT5P_HEAP_LOG=<seconds>: the process heap's summary on stderr that often
     * (off unless set; the walk locks the heap for tens of ms). */
    if (const char* hl = getenv("GT5P_HEAP_LOG")) {
        static DWORD heap_s = (DWORD)strtoul(hl, nullptr, 10);
        if (heap_s)
            CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                for (;;) { Sleep(heap_s * 1000u); fprintf(stderr, "[heap] "); gt5p_heap_summary(stderr); }
            }, nullptr, 0, nullptr);
    }

    printf("=== Gran Turismo 5 Prologue Recompiled ===\n");
    printf("Built with ps3recomp | %llu lifted functions\n\n",
           (unsigned long long)function_table_count);

#ifdef _WIN32
    ps3_install_guest_ptr_trap();
    g_rsx_mem_notice = mem_notice;
    if (!getenv("GT5P_NO_FAULT_COMMIT")) {
        AddVectoredExceptionHandler(1, fault_commit);
        g_vm_lazy_on = 1;                                    /* PS3_VM_LAZY=0 turns it off again, vm_init */
    }
    SetUnhandledExceptionFilter(report_crash);
    /* GT5P_CRASH_TEST=<ms>: after that delay a host thread raises a write
     * access violation at a host address outside guest memory (a real write
     * to a low address could be taken by the guest-pointer trap), to try the
     * crash path end to end: report_crash, then the launcher's crash report.
     * Off unless set. */
    if (const char* ct = getenv("GT5P_CRASH_TEST")) {
        static DWORD delay_ms = (DWORD)strtoul(ct, nullptr, 10);
        CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
            Sleep(delay_ms);
            fprintf(stderr, "[GT5P] GT5P_CRASH_TEST: crashing on purpose\n");
            const ULONG_PTR info[2] = {1, (ULONG_PTR)0xDEAD0000DEAD0000ull};
            RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 2, info);
            return 0;
        }, nullptr, 0, nullptr);
    }
#endif

    /* Move the HLE-visible GCM window (labels, control register, and the 16 KB
     * of offset tables) off this title's heap. The selected base is in
     * config/targets.json; it must be set before any guest code. */
    ppu_hle_inject_base = GT5P_GCM_CTRL_BASE;

    if (int32_t rc = vm_init()) {
        fprintf(stderr, "[GT5P] ERROR: VM init failed (0x%08X)\n", (unsigned)rc);
        return EXIT_FAILURE;
    }
    printf("[GT5P] VM initialised (base=%p)\n", (void*)vm_base);
    ppu_st_flags_start();
    ppu_fast_check();

    vm_commit(0, 0x10000);                                   /* null-page guard  */
    vm_commit(GT5P_GCM_CTRL_BASE, GT5P_GCM_CTRL_SIZE);
    memset(vm_base + GT5P_GCM_CTRL_BASE, 0, GT5P_GCM_CTRL_SIZE);
    vm_commit_lazy(GT5P_LOCAL_MEM_BASE, GT5P_LOCAL_MEM_SIZE); /* RSX local memory */
    printf("[GT5P] GCM control page + %u MB RSX local memory %s\n", GT5P_LOCAL_MEM_SIZE / (1024 * 1024),
           g_vm_lazy_on ? "(taken from the PC as the game fills it, PS3_VM_LAZY)" : "committed");

    /* NPUA80075 is an HDD title (PARAM.SFO CATEGORY=HG), so the disc, hdd-game
     * and app_home roots all have to land on the extracted package. */
    {
        const char* vfs = getenv("PS3_VFS_ROOT");
        if (!vfs || !*vfs) vfs = ".";
        cellfs_set_root_path(vfs);

        /* GT5P_GAME_DIR: the folder holding PARAM.SFO and USRDIR, relative to
         * the root and with a trailing slash. */
        static char game_dir[512], pdipfs_dir[600];
        const char* gd = getenv("GT5P_GAME_DIR");
        snprintf(game_dir, sizeof game_dir, "%s", gd && *gd ? gd : "input/pkg/");
        snprintf(pdipfs_dir, sizeof pdipfs_dir, "%sUSRDIR/PDIPFS/", game_dir);

        cellfs_add_path_mapping("/dev_bdvd/PS3_GAME/",          game_dir);
        /* GT5P_GT_VOL: GT.VOL's host file when it is not in the game folder.
         * The launcher joins a dump split for a FAT32 drive (GT.VOL.66600 ...)
         * into its storage folder and names the result here. The longest
         * mapping prefix wins, so only this one file moves. */
        static char gt_vol[512];
        if (const char* v = getenv("GT5P_GT_VOL"); v && *v) {
            snprintf(gt_vol, sizeof gt_vol, "%s", v);
            cellfs_add_path_mapping("/dev_bdvd/PS3_GAME/USRDIR/GT.VOL", gt_vol);
            cellfs_add_path_mapping("/app_home/USRDIR/GT.VOL",          gt_vol);
            printf("[GT5P] GT.VOL -> %s (joined split dump)\n", gt_vol);
        }
        /* GT5P_DISC_IMAGE: the player's decrypted disc image (.iso). The game folder then holds the disc's small
         * files, and a record (volmap.h) for each large one that says where in the image it is. */
        static char image[512];
        if (const char* v = getenv("GT5P_DISC_IMAGE"); v && *v) {
            snprintf(image, sizeof image, "%s", v);
            cellfs_add_path_mapping("/dev_bdvd/disc.iso", image);
            printf("[GT5P] disc image -> %s\n", image);
        }
#ifdef GT5P_HDD_TITLE
        cellfs_add_path_mapping("/dev_hdd0/game/" GT5P_TITLE_ID "/", game_dir);
#endif
        cellfs_add_path_mapping("/app_home/",                   game_dir);
        cellfs_add_path_mapping("/dev_hdd0/",                   "gamedata/dev_hdd0/");
        /* With boot_from=gamedata the title opens its packed volume by a
         * RELATIVE path -- "PDIPFS/K/4D" -- because on hardware the process's
         * working directory is its own USRDIR. Nothing here has a cwd, so map
         * the prefix explicitly. */
        cellfs_add_path_mapping("PDIPFS/",                      pdipfs_dir);
        printf("[GT5P] cellFs root=\"%s\" (%s game dir -> %s)\n", vfs, GT5P_TITLE_ID, game_dir);

        /* Give cellGame the real ids. Without this the HLE answers every
         * cellGame/cellDiscGame query with its built-in fallback, and this
         * title's boot was being told its id is "BLES00000" when PARAM.SFO
         * says NPUA80075 -- which matters the moment anything builds a path
         * from it (/dev_hdd0/game/<id>/...). */
        {
            char sfo[512];
            /* The player launcher supplies an absolute GT5P_GAME_DIR while
             * PS3_VFS_ROOT points at writable user data on another drive.
             * Match cellFs's absolute-mapping handling for this direct read. */
            const bool absolute_game_dir = game_dir[0] == '/' || game_dir[0] == '\\' ||
                (game_dir[0] && game_dir[1] == ':' &&
                 (game_dir[2] == '/' || game_dir[2] == '\\'));
            if (absolute_game_dir) snprintf(sfo, sizeof sfo, "%sPARAM.SFO", game_dir);
            else snprintf(sfo, sizeof sfo, "%s/%sPARAM.SFO", vfs, game_dir);
            cellGame_init_from_paramsfo(sfo);
        }
    }

    /* GT5P_VR=1: configure OpenXR VR (720p 3D Frame Packing 1280x1470).
     * When off (default), video resolution behaves identically to 2D. */
    gt5p_vr_configure_env();
    const int res = gt5p_settings().resolution;
    const bool res1440 = res == 1440, res_hi = res > 1080;
    if (gt5p_vr_enabled()) {
        cellVideoOut_set_resolution(0x81 /* CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING */);
        printf("[GT5P] reporting a 1280x1470 3D display (OpenXR VR)\n");
    } else {
        /* video.resolution = "1080p": tell the game the display is 1080p. The
         * runtime reports 720p unless told otherwise, and the game renders at what
         * it is told; it supported 1080p on the console. The present window
         * follows (gt5p_present.cpp). */
        if (res >= 1080) {
            cellVideoOut_set_resolution(1 /* CELL_VIDEO_OUT_RESOLUTION_1080 */);
            printf("[GT5P] reporting a 1920x1080 display\n");
        }
        /* 1440p and 2160p (4K): the game is told 1080p and lays out and frames
         * everything as it would there; the backend renders its full-screen
         * surfaces that many rows tall (RSX_RENDER_HEIGHT), so the picture is the
         * same, natively sharper. The window is 2560x1440 / 3440x1440 ultrawide,
         * or 3840x2160 / 5120x2160. GT5P_RENDER_NATIVE=0: render at 1080p and let
         * the output pass scale it up instead. */
        if (res_hi && !getenv("RSX_OUTPUT_SIZE")) {
            const char* uw = getenv("GT5P_ULTRAWIDE");
            const bool w = uw && uw[0] && uw[0] != '0';
            _putenv_s("RSX_OUTPUT_SIZE", res1440 ? (w ? "3440x1440" : "2560x1440") : (w ? "5120x2160" : "3840x2160"));
        }
        { const char* nat = getenv("GT5P_RENDER_NATIVE");
          if (res_hi && !(nat && nat[0] == '0') && !getenv("RSX_RENDER_HEIGHT"))
              _putenv_s("RSX_RENDER_HEIGHT", res1440 ? "1440" : "2160"); }
        /* GT5 at 1080p draws its race into a 1280x1080 surface and stretches it
         * to 1920: soft, stair-stepped edges. With the scaling paths on at 1080
         * rows (no extra rows) the backend draws that surface 1920 wide
         * (RSX_RACE_FULLWIDTH; =0 keeps 1280). docs/progress-gt5.md, Phase 27. */
        if (!strcmp(GT5P_TITLE_ID, "BCUS98114") && res == 1080 && !getenv("RSX_RENDER_HEIGHT"))
            _putenv_s("RSX_RENDER_HEIGHT", "1080");
    }

    lv2_register_all_syscalls(&g_lv2_syscalls);

    const char* elf_path = argc > 1 ? argv[1] : "input/EMAIN.ELF";
    printf("[GT5P] Loading ELF: %s\n", elf_path);
    ElfLoadResult elf = load_elf_into_vm(elf_path);
    if (!elf.success) {
        fprintf(stderr, "[GT5P] ERROR: failed to load %s\n", elf_path);
        vm_shutdown();
        return EXIT_FAILURE;
    }
    /* The executable's own shader tables, for the disc shader pass (gt5p_disc_shaders.cpp). */
    gt5p_disc_shaders_image(elf.code_base, elf.code_size, elf.data_base, elf.data_size);
    /* GT5P_POKE_BOOT=addr=value[,...]: write guest words (hex, as the guest
     * reads them) into the loaded image before it runs. A diagnostic, for
     * data the title reads once at start (Phase 121's aspect table). */
    if (const char* e = getenv("GT5P_POKE_BOOT")) {
        for (const char* p = e; p && *p;) {
            char* q = nullptr;
            const uint32_t a = (uint32_t)strtoul(p, &q, 16);
            if (q && *q == '=') {
                const uint32_t v = (uint32_t)strtoul(q + 1, &q, 16);
                const uint32_t be = _byteswap_ulong(v);
                memcpy(vm_base + a, &be, 4);
                printf("[GT5P] poke 0x%08X = 0x%08X\n", a, v);
            }
            p = q ? strchr(q, ',') : nullptr; if (p) p++;
        }
    }

    /* GT5P_ULTRAWIDE=1: a 21:9 picture. The title takes its aspect ratios once,
     * at boot, from two constants (docs/plan-ultrawide.md): aspect_16_9_float
     * for its cameras and the race HUD (64/27 there: a 21:9 projection, the
     * same vertical field of view), ui_aspect_16_9_float for the menus' 2D
     * layout (centred at 16:9 proportions). A third,
     * scene_camera_aspect_16_9_float, is the scene cameras' (the main menu's
     * background, the dealer, the pit), set through func_005E8020;
     * GT5P_ULTRAWIDE_CAM=0 leaves it. The window is made 21:9 too
     * (RSX_ULTRAWIDE, read by the backend). GT5P_ULTRAWIDE_UI=0 leaves the
     * menus' constant alone (stretched menus). */
    { const char* uw = getenv("GT5P_ULTRAWIDE");
      if (uw && uw[0] && uw[0] != '0' && GT5P_ASPECT_ADDR[0]) {
          const char* ui = getenv("GT5P_ULTRAWIDE_UI");
          const char* cam = getenv("GT5P_ULTRAWIDE_CAM");
          const char* addrs[3] = { GT5P_ASPECT_ADDR, (ui && ui[0] == '0') ? "" : GT5P_UI_ASPECT_ADDR,
                                   (cam && cam[0] == '0') ? "" : GT5P_CAM_ASPECT_ADDR };
          /* Each may list several addresses ("0x...,0x..."): 2.11 keeps two
           * copies of the menus' and the scene cameras' constants. */
          for (const char* as : addrs) {
            for (const char* p = as; p && *p;) {
              char* q = nullptr;
              const uint32_t a = (uint32_t)strtoul(p, &q, 16);
              p = q ? strchr(q, ',') : nullptr; if (p) p++;
              if (!a) continue;
              uint32_t cur; memcpy(&cur, vm_base + a, 4);
              if (_byteswap_ulong(cur) == 0x3FE38E39u) {          /* 16/9, as expected */
                  /* 64/27 (2560x1080, 5120x2160), or 43/18 for 3440x1440. */
                  const uint32_t be = _byteswap_ulong(res1440 ? 0x4018E38Eu : 0x4017B426u);
                  memcpy(vm_base + a, &be, 4);
                  printf("[GT5P] ultrawide: 21:9 aspect at 0x%08X\n", a);
              } else fprintf(stderr, "[GT5P] ultrawide: 0x%08X is not 16/9 (%08X); not patched\n", a, _byteswap_ulong(cur));
            }
          }
          /* Rendered natively 21:9 (RSX_ULTRAWIDE=2) unless GT5P_ULTRAWIDE=
           * anamorphic (=1: the swap chain stretches a 16:9 frame). */
          if (!getenv("RSX_ULTRAWIDE")) _putenv_s("RSX_ULTRAWIDE", (uw[0] == 'a' || uw[0] == 'A') ? "1" : "2");
          if (res1440 && !getenv("RSX_ULTRAWIDE_ASPECT")) _putenv_s("RSX_ULTRAWIDE_ASPECT", "2.3888889");
          /* Full-screen 2D layers stretched to the 21:9 edges belong to the
           * menus' centred layout. */
          if (ui && ui[0] == '0' && !getenv("RSX_ULTRAWIDE_EDGES")) _putenv_s("RSX_ULTRAWIDE_EDGES", "0");
      } }
    gt5p_patches_apply_boot();

    gt5p_achievements_install();
    ppu_hle_register_all();
    ppu_sysprx_register();
    printf("[HLE] ps3recomp NID registry: %u handlers\n", ps3_hle_count());

    ppu_recomp_register();
    extern void gt5p_controls_install();
    gt5p_controls_install();
    extern void gt5p_mouse_install();
    gt5p_mouse_install();
    gt5p_patches_install_postfx();
    extern void gt5p_ai_driver_install();
    gt5p_ai_driver_install();
    extern void gt5p_hud_install();
    gt5p_hud_install();
    extern void gt5p_car_data_install();
    gt5p_car_data_install();
    extern void gt5p_guest_timing_install();
    gt5p_guest_timing_install();
    extern void gt5p_unpark_start(void);
    gt5p_unpark_start();
    extern void gt5p_cockpit_fov_install();
    gt5p_cockpit_fov_install();
    extern void gt5p_free_look_install();
    gt5p_free_look_install();
    gt5p_vr_install();
    extern void gt5p_wheels_install();
    gt5p_wheels_install();
    extern void gt5p_spray_install();
    gt5p_spray_install();
    extern void gt5p_ra_install();
    gt5p_ra_install();
    extern void gt5p_syncwait_install();
    gt5p_syncwait_install();
    ppu_install_thread_trampoline();
    if (!getenv("GT5P_NO_GUEST_CALLER")) g_ps3_guest_caller = gt5p_guest_caller;
    /* Whether the runtime invents a completion event for each SPURS job. This
     * build's jobs send their own (config/targets.json). GT5's stand-ins
     * reached its SPU printf queue and sound query queue on every sound pass,
     * and the music stopped after a second: GT5P_SPURS_SYNTH_DONE=1|0
     * overrides the build's setting. */
    { const char* e = getenv("GT5P_SPURS_SYNTH_DONE");
      spurs_set_synth_job_done(e ? (e[0] != '0') : GT5P_SPURS_SYNTH_DONE); }
    /* Ticks a DMA-list stall-and-notify interrupt is held off
     * (config/targets.json spu_sn_defer; SPU_SN_DEFER=<n> overrides). */
    spu_sn_defer_set_default(GT5P_SPU_SN_DEFER);
    gt5p_spu_register_all();   /* after the ELF load: fingerprints the loaded image */
    gt5p_lod_init();           /* live LOD / shadow-pass hooks (neutral at default) */
    gt5p_reflect_init();       /* reflection cube faces per frame (all, by default) */
    gt5p_autodetail_init(gt5p_settings_path().c_str());    /* hold the frame rate by lowering detail (off by default) */
    gt5p_audio_select_native(); /* before any SPU job or lookup cache can run */

    uint32_t entry_addr = (uint32_t)elf.func_addr;
    auto entry_func = dispatch_lookup(entry_addr);
    if (!entry_func) {
        fprintf(stderr, "[GT5P] ERROR: entry 0x%08X is not in the lifted function "
                        "table.\n", entry_addr);
        vm_shutdown();
        return EXIT_FAILURE;
    }

    g_main_ctx.gpr[2] = elf.toc;
    g_main_ctx.gpr[7] = 1;                /* main PPU id for sys_initialize_tls */
    g_main_ctx.gpr[8] = elf.tls_vaddr;
    g_main_ctx.gpr[9] = elf.tls_filesz;
    g_main_ctx.gpr[10] = elf.tls_memsz;
    g_main_ctx.gpr[12] = 0x100000;         /* LV2 page size used by the CRT */

    /* Give the main thread an identity. ps3recomp's own loader does this; a
     * title with its own main() has to. Left at 0, main is the one thread the
     * kernel objects cannot tell from "nobody": sys_mutex uses owner 0 as its
     * free marker, and sys_ppu_thread_get_id reports a sentinel. The first
     * thread the title creates also took slot 0 and id 1 -- main's by rights.
     * GT5P_NO_MAIN_ID=1 restores the old behaviour for comparison. */
    if (!getenv("GT5P_NO_MAIN_ID")) {
        g_main_ctx.thread_id = ppu_thread_register_main();
        /* 1001 is the primary priority in this executable's process
         * parameters (RPCS3 logs it at load). The title compares the
         * priorities of the threads it creates against it. */
        ppu_thread_set_main_priority(1001);
        /* GT5P_PRIO_HANDOFF=1: make a thread that creates a higher-priority
         * one wait until it first blocks, as lv2 would. An experiment, off by
         * default: measured, it did not remove the boot's bad runs. */
        ppu_thread_set_prio_handoff(getenv("GT5P_PRIO_HANDOFF") ? 1 : 0);
    }

    /* Give the main thread an actual stack.
     *
     * g_main_ctx is zero-initialised and nothing ever set gpr[1], so the guest
     * started with SP = 0 and its first `stdu r1, -0x90(r1)` wrapped to
     * 0xFFFFFF70. Main's whole call stack has been living in the last few KB of
     * the 32-bit address space by accident -- outside the runtime's stack region
     * (0xD0000000, 256 MB), outside anything deliberately mapped, and reachable
     * only because the fault handler commits pages on demand.
     *
     * It half-works, which is why it survived this long: main can read back what
     * main wrote. But a worker thread reading an object in one of main's frames
     * gets a different answer -- the async file layer's request object reads
     * [obj+0x64] == 4 on main immediately after its constructor and 0 on the
     * worker, which is what stalls the sixth load. */
    {
        const uint32_t stack_size = GT5P_MAIN_STACK_SIZE;
        const uint32_t stack_base = GT5P_MAIN_STACK_BASE;
        vm_commit(stack_base, stack_size);
        memset(vm_base + stack_base, 0, stack_size);
        /* 16-byte aligned, with room for the caller's frame header, and a NULL
         * back-chain word so a stack walk terminates instead of wandering. */
        uint32_t sp = (stack_base + stack_size - 0x200) & ~0xFu;
        vm_write64(sp, 0);
        g_main_ctx.gpr[1] = sp;
        printf("[GT5P] main stack 0x%08X..0x%08X, SP=0x%08X\n",
               stack_base, stack_base + stack_size, sp);
    }
    /* argv[0] is not cosmetic here: the filesystem setup strcmps it against
     * "/dev_bdvd/PS3_GAME/USRDIR/EMAIN.SELF" to decide it is looking at its own
     * disc layout. With /app_home it takes a different branch and never opens
     * the volume at all. */
    setup_argv(getenv("PS3_ARGV0") && *getenv("PS3_ARGV0")
                   ? getenv("PS3_ARGV0")
                   : "/dev_bdvd/PS3_GAME/USRDIR/EMAIN.SELF");

#ifdef _WIN32
    if (getenv("GT5P_HOSTMAP")) dump_hostmap();

    if (const char* secs = getenv("GT5P_MAINSTACK")) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(),
                        GetCurrentProcess(), &g_main_thread,
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
        CreateThread(nullptr, 0, main_stack_dump,
                     (LPVOID)(intptr_t)atoi(secs), 0, nullptr);
    }
#endif

#ifdef _WIN32
    if (char* g = getenv("GT5P_GUARD"))
        CreateThread(nullptr, 0, guard_arm, g, 0, nullptr);
#endif

    gt5p_start_present_thread();

    if (const char* only = getenv("GT5P_SHADER_PRECOMPILE_ONLY"); only && !strcmp(only, "1")) {
        printf("[shader-library] offline preparation returned; guest entry was not executed\n");
        const char* flush = getenv("GT5P_OFFLINE_FLUSH");
        if (!(flush && !strcmp(flush, "0"))) { fflush(stderr); fflush(stdout); }
        return 0;
    }

    printf("[GT5P] Executing 0x%08X (TOC 0x%08X)...\n\n",
           entry_addr, (uint32_t)elf.toc);
    fflush(stdout);

    g_active_ctx = &g_main_ctx;
    entry_func(&g_main_ctx);
    while (g_trampoline_fn) {
        void (*trampoline)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        trampoline(&g_main_ctx);
    }

    printf("\n[GT5P] Guest returned. r3=0x%llX\n",
           (unsigned long long)g_main_ctx.gpr[3]);
    fprintf(stderr, "[guest-exit] entry returned: title=%s r3=0x%llX lr=0x%08X sp=0x%08X; "
                    "ending process with guest memory still mapped\n",
            GT5P_TITLE_ID, (unsigned long long)g_main_ctx.gpr[3],
            (unsigned)g_main_ctx.lr, (unsigned)g_main_ctx.gpr[1]);
    finish_process(EXIT_SUCCESS);
}
