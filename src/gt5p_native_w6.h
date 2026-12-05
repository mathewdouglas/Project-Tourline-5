#pragma once
#include <cstdint>

/*
 * Offline native scene compiler for GT5 01.04 W6 (b0173BF00): two pass shapes, an
 * instanced static-mesh MDL3 pass and a node-list depth pass. Not in the build and
 * never run in the game.
 *
 * It replaces exactly the body's pass function (LS 0x5158, one caller, returning
 * to 0x42FC). The lifted init before it (manager tags, first slab, context
 * relocation) and the lifted finish after it (final flush, tail return, barrier,
 * jump, tag release, manager hand-off) are kept.
 *
 *   - recognize: reads only. Every decision to decline is made here.
 *   - pass: the same recognition, then the operation in the body's own read,
 *     emission and effect order, in place on local store. Shared state is
 *     touched only through the sink (lock-line get/put, DMA put).
 *   - Instance blocks and matrices, list entries and submesh records (node-list pass)
 *     are read where the body reads them. Other model assets are read once, before
 *     the first effect.
 *
 * docs/v035-scene-producer-contract.md, Milestones 3 and 4, has the contract.
 */

enum class W6Status : int {
    kOk = 0,
    kDeclinedNotMdl3,
    kDeclinedModelTables,
    kDeclinedContext,
    kDeclinedResources,
    kDeclinedPassHeader,
    kDeclinedInstanceChain,
    kDeclinedCamera,
    kDeclinedNode,
    kDeclinedSubmesh,
    kDeclinedMaterial,
    kDeclinedProgram,
    kDeclinedGuestReadFailed,
    kDeclinedAlias,
    kDeclinedAllocatorRoom,
    /* After effects: there is no way back to the lifted body from these. */
    kErrorAllocatorFailed,
    kErrorInputChanged,
    kErrorEffectSinkFailed,
    /* Structural subdivisions of the historical compound model-table gate.
     * Appended so private observation tools retain the old numeric values. */
    kDeclinedModelSignature,
    kDeclinedModelRelocation,
    kDeclinedModelOptionalTables,
    kDeclinedModelTableLayout,
    kDeclinedModelExpressionShape,
    kDeclinedModelExpressionProgram,
    kDeclinedModelPointers,
    /* After effects, like the kError group: a record read at its own time holds a value this
     * shape does not support. There is no continuation. */
    kErrorLateInputUnsupported,
};

const char* gt5p_native_w6_status_str(W6Status st);

struct W6GuestMem {
    virtual ~W6GuestMem() = default;
    /* Exactly `size` guest bytes; false if any is unmapped. Takes no reservation. */
    virtual bool read(uint32_t ea, void* dst, uint32_t size) = 0;
};

/* Local-store addresses, as the MFC takes them. `tag` on the lock-line calls is
 * the channel's latched value; the command does not use it. */
struct W6EffectSink {
    virtual ~W6EffectSink() = default;
    virtual bool getllar(uint32_t lsa, uint32_t ea, uint32_t tag) = 0;
    virtual int  putllc(uint32_t lsa, uint32_t ea, uint32_t tag) = 0; /* 1 committed, 0 lost, -1 error */
    virtual bool put(uint32_t lsa, uint32_t ea, uint32_t size, uint32_t tag) = 0;
};

struct W6PassEntry {
    uint32_t pass_ea = 0;  /* r3 at 0x5158 */
    uint32_t model_ls = 0; /* r4: model header in local store */
    uint32_t mfc_tag = 0;  /* MFC tag channel, in and out */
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
    /* All failed structural groups, not time attribution or later eligibility.
     * Bit order follows the seven structural statuses appended above. */
    uint32_t model_gate_mask = 0;
    bool     effects_started = false;
    W6Status status = W6Status::kOk;
};

/* Continuation study (offline, node-list pass only; docs: Milestone 4, continuation). The native prefix stops and leaves the
 * lifted pass's own state for one of three registered entries:
 *   0x157E0  between list entries: every effect of entry n-1 done, no read of entry n begun (forced cuts only: a
 *            demonstrator of the state, never chosen by looking at what the entry will read)
 *   0x15334  the list index of entry n has been read (its only read, kept in r98), nothing else of the entry was done
 *   0x11F40  inside an entry: one submesh record has been read (its only read, kept in local store), nothing of that
 *            submesh operation was done, everything before it was */
struct W6Handoff {
    static constexpr uint32_t kResumePc = 0x157E0u; /* registered */
    static constexpr uint32_t kIndexPc = 0x15334u;  /* registered */
    static constexpr uint32_t kMidPc = 0x11F40u;    /* registered */
    static constexpr uint32_t kMaterialPc = 0x17DA8u; /* registered */
    static constexpr uint32_t kTexturePc = 0xF4A0u;   /* registered */
    static constexpr uint32_t kReturnPc = 0x549Cu;  /* registered; the lifted return address 0x5450 is a branch to it and is not */
    uint32_t stop_at = 0xFFFFFFFFu; /* hand off before this list entry (the count: after the last) */
    uint32_t stop_index = 0xFFFFFFFFu; /* hand off after reading this list entry's index */
    uint32_t stop_visit = 0xFFFFFFFFu; /* hand off inside an entry, at this submesh operation (counted over the pass) */
    uint32_t stop_material = 0xFFFFFFFFu; /* hand off after this submesh operation's material record is read (when it reads one) */
    uint32_t stop_texture = 0xFFFFFFFFu; /* hand off after this submesh operation's texture record is read (when it reads one) */
    bool     mid_entry = false;     /* hand off at a submesh, material or texture record that is no longer supported, and at a changed index */
    uint32_t gpr[128][4]{};         /* in: at 0x5158; out, when taken: at kResumePc (preferred word first) */
    bool     taken = false;
    uint32_t pc = 0;                /* kResumePc, kIndexPc or kMidPc */
    uint32_t entry = 0, visit = 0;
    uint32_t ls_bytes = 0;          /* local store written to build the state */
};

W6Status gt5p_native_w6_pass_handoff(uint8_t* ls, W6PassEntry& entry, W6GuestMem& mem, W6EffectSink& sink,
                                     W6Handoff& handoff, W6CompileStats* out = nullptr);
W6Status gt5p_native_w6_recognize(const uint8_t* ls, const W6PassEntry& entry, W6GuestMem& mem,
                                  W6CompileStats* out = nullptr);
W6Status gt5p_native_w6_pass(uint8_t* ls, W6PassEntry& entry, W6GuestMem& mem, W6EffectSink& sink,
                             W6CompileStats* out = nullptr);
