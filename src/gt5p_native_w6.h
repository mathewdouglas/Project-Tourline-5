#pragma once
#include <cstdint>
#include <functional>

/*
 * Offline-first native Variant-A complete-operation scene compiler for GT5 01.04
 * W6 (b0173BF00): instanced static-mesh MDL3 RSX pass.
 *
 * Design contract (docs/v035-scene-producer-contract.md):
 *   - Pure host C++ semantic implementation: computes RSX commands directly
 *     from typed guest descriptors and camera/instance inputs.
 *   - NO playback of recorded PUTs, NO calls into lifted b0173BF00 functions,
 *     NO generic instruction interpreter.
 *   - Explicit checked guest-memory reader (W6GuestMem): never assumes an
 *     unchecked flat vm_base + ea mapping.
 *   - Explicit external-effect sink (W6EffectSink): preserves ORIGINAL
 *     0x41326000 allocator GETLLAR/PUTLLC calls, visibility atomics, PUT
 *     transfers, MFC_BARRIER, and final 4-byte GCM JUMP in exact order
 *     (no allocator batching or consumer bypass).
 *   - Preflight eligibility runs BEFORE any W6EffectSink call; unsupported
 *     jobs decline cleanly with 0 emitted side effects.
 */

enum class W6Status : int {
    kOk = 0,
    kDeclinedNotMdl3 = 1,
    kDeclinedNotInstancedPass = 2,
    kDeclinedUnsupportedState = 3,
    kDeclinedUnsupportedUniform = 4,
    kDeclinedUnsupportedDraw = 5,
    kDeclinedGuestReadFailed = 6,
    kErrorAllocatorFailed = 7,
    kErrorEffectSinkFailed = 8,
};

const char* gt5p_native_w6_status_str(W6Status st);

struct W6GuestMem {
    virtual ~W6GuestMem() = default;
    /* Read exactly `size` big-endian guest bytes from `ea` into `dst`.
     * Returns false if any byte is unmapped or out of bounds. */
    virtual bool read(uint32_t ea, void* dst, uint32_t size) = 0;
};

struct W6EffectSink {
    virtual ~W6EffectSink() = default;

    /* Atomic 128-byte RMW (GETLLAR -> mutator -> PUTLLC, retried until it commits)
     * at 128-byte-aligned `ea`. `mutator(line)` may run several times; it returns
     * true to commit, false to leave the line as read (no PUTLLC, still success).
     * Returns false only when the line cannot be accessed. */
    virtual bool atomic_rmw(uint32_t ea, uint32_t tag,
                            const std::function<bool(uint8_t line[128])>& mutator) = 0;

    /* Execute a read-only 128-byte GETLLAR at `ea` with DMA `tag`. */
    virtual bool atomic_read_line(uint32_t ea, uint32_t tag, uint8_t out_line[128]) = 0;

    /* Emit a guest-visible MFC PUT of `size` bytes from `data` to `ea` on `tag`. */
    virtual bool put_bytes(uint32_t ea, uint32_t tag, const void* data, uint32_t size) = 0;

    /* Emit an MFC_BARRIER on `tag`. */
    virtual bool mfc_barrier(uint32_t tag) = 0;
};

struct W6CompileStats {
    uint32_t instances_total = 0;
    uint32_t instances_drawn = 0;
    uint32_t instances_culled = 0;
    uint32_t rsx_primary_words = 0;
    uint32_t rsx_secondary_words = 0;
    uint32_t primary_puts = 0;
    uint32_t secondary_puts = 0;
    uint32_t allocator_atomics = 0;
    uint32_t visibility_atomics = 0;
    uint32_t guest_reads = 0;
    uint32_t guest_read_bytes = 0;
    uint32_t first_slab_ea = 0;
    uint32_t jump_patch_ea = 0;
    uint32_t jump_word = 0;
    W6Status status = W6Status::kOk;
};

/*
 * Compile one Variant-A W6 instanced static-mesh MDL3 job from `init_ls`
 * (the 256 KiB SPU Local Store snapshot at wwsjob 0x31B0 body entry) plus
 * checked guest memory `mem`, emitting all guest-visible effects to `sink`.
 */
W6Status gt5p_native_w6_compile_variant_a(const uint8_t init_ls[262144],
                                          W6GuestMem& mem,
                                          W6EffectSink& sink,
                                          W6CompileStats* out_stats = nullptr);
