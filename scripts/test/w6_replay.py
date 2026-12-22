"""Recorded-MFC transcript replay over complete captured W6 job spans.

Success means output/atomic-intent transcript agreement under supplied read and
atomic-status responses. The harness substitutes channel/drain behavior and
omits selected manager-prefetch events. Final GPR/LS differences are reported,
not part of acceptance: this is not full-state, IRQ or concurrency parity.

Usage:
  .venv\\Scripts\\python scripts\\test\\w6_replay.py --analyze scratch/pv/w6_fixtures
  .venv\\Scripts\\python scripts\\test\\w6_replay.py --replay  scratch/pv/w6_fixtures
"""
import argparse
import collections
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RUNTIME = ROOT / 'scratch' / 'runtime'
W6_SRC = ROOT / 'generated' / 'spu_lifted' / 'b0173BF00' / 'spu_recomp.c'
WWS_SRC = ROOT / 'generated' / 'spu_lifted' / 'wwsjob' / 'spu_recomp.c'
CLANG_CL = pathlib.Path(r'C:\Program Files\LLVM\bin\clang-cl.exe')

HDR_FMT = '<8Ii9I4Q6I'
HDR_SIZE = struct.calcsize(HDR_FMT)
assert HDR_SIZE == 128

OP_FMT = '<8I'
OP_SIZE = struct.calcsize(OP_FMT)
assert OP_SIZE == 32


def be32(buf: bytes, off: int) -> int:
    return struct.unpack_from('>I', buf, off & 0x3FFFC)[0]


def load_fixture(path: pathlib.Path):
    raw = path.read_bytes()
    hdr_vals = struct.unpack_from(HDR_FMT, raw, 0)
    hdr = {
        'magic': hdr_vals[0], 'version': hdr_vals[1], 'job_seq': hdr_vals[2],
        'wws_slot': hdr_vals[3], 'hd_q': hdr_vals[4], 'job_idx': hdr_vals[5],
        'desc_ea': hdr_vals[6], 'desc_size': hdr_vals[7], 'body_img': hdr_vals[8],
        'body_src_ea': hdr_vals[9], 'tok': hdr_vals[10], 'init_pc': hdr_vals[11],
        'init_image_id': hdr_vals[12], 'init_int_enable': hdr_vals[13],
        'init_event_mask': hdr_vals[14], 'final_pc': hdr_vals[15],
        'num_ops': hdr_vals[16], 'truncated': hdr_vals[17],
        'qpc_freq': hdr_vals[18], 'qpc_start': hdr_vals[19],
        'qpc_end': hdr_vals[20], 'thread_cpu_ns': hdr_vals[21],
    }
    assert hdr['magic'] == 0x58463657, f'Bad magic in {path}'
    off = HDR_SIZE
    init_ls = raw[off:off + 262144]; off += 262144
    init_gpr = raw[off:off + 2048]; off += 2048
    ops = []
    for _ in range(hdr['num_ops']):
        seq, cmd, lsa, ea, size, tag, astat, pbytes = struct.unpack_from(OP_FMT, raw, off)
        off += OP_SIZE
        payload = raw[off:off + pbytes]
        off += pbytes
        ops.append((seq, cmd, lsa, ea, size, tag, astat, payload))
    final_ls = raw[off:off + 262144]; off += 262144
    final_gpr = raw[off:off + 2048]; off += 2048
    assert off == len(raw), f'Trailing bytes in {path}: {len(raw) - off}'
    return hdr, init_ls, init_gpr, ops, final_ls, final_gpr


def analyze_dir(fdir: pathlib.Path):
    files = sorted(fdir.glob('w6_job_*.bin'))
    if not files:
        print(f'No w6_job_*.bin files in {fdir}')
        return 1
    print(f'=== W6 Complete-Operation Fixture Contract Analysis ({len(files)} jobs in {fdir}) ===')
    for fp in files:
        hdr, init_ls, init_gpr, ops, final_ls, final_gpr = load_fixture(fp)
        wall_us = (hdr['qpc_end'] - hdr['qpc_start']) * 1e6 / hdr['qpc_freq'] if hdr['qpc_freq'] else 0.0
        cpu_us = hdr['thread_cpu_ns'] / 1000.0
        slot = hdr['wws_slot']
        eb = 0xEB0 + slot * 256
        dmas = [(be32(init_ls, eb + i * 8), be32(init_ls, eb + i * 8 + 4)) for i in range(4)]
        ud_lsa = be32(init_ls, 0x1350) & 0x3FFFC
        uds = [be32(init_ls, ud_lsa + i * 4) for i in range(6)]
        rsx_jmp_ea = be32(final_ls, 0x39BDC)

        gets, puts, atoms, others = [], [], [], []
        seen_bytes = {}  # ea -> bytes (for immutable vs mutated re-read check)
        reread_same = 0
        reread_diff = 0
        diff_eas = set()

        for seq, cmd, lsa, ea, size, tag, astat, payload in ops:
            base = cmd & 0xFF
            if base in (0x40, 0x41, 0x42):
                gets.append((seq, cmd, lsa, ea, size, payload))
                key = (ea, size)
                if key in seen_bytes:
                    if seen_bytes[key] == payload:
                        reread_same += 1
                    else:
                        reread_diff += 1
                        diff_eas.add(ea)
                else:
                    seen_bytes[key] = payload
            elif base in (0x20, 0x21, 0x22):
                puts.append((seq, cmd, lsa, ea, size, payload))
            elif base in (0xD0, 0xB4, 0xB0, 0xB8):
                atoms.append((seq, cmd, lsa, ea, size, astat, payload))
            else:
                others.append((seq, cmd, lsa, ea, size))

        print(f'\n--- {fp.name} ({fp.stat().st_size/1024:.1f} KiB) ---')
        print(f'  id: slot={slot} hd_q=0x{hdr["hd_q"]:08X} job_idx={hdr["job_idx"]} desc_ea=0x{hdr["desc_ea"]:08X} sz={hdr["desc_size"]} body=0x{hdr["body_src_ea"]:08X} (img={hdr["body_img"]})')
        print(f'  timing: wall={wall_us:.1f} us, thread_cpu={cpu_us:.1f} us, ops={hdr["num_ops"]} (trunc={hdr["truncated"]})')
        print(f'  in_dma[0..3]: ' + ', '.join(f'0x{ea:08X}[{sz}]' for sz, ea in dmas if ea or sz))
        print(f'  in_userData[0..5] (@0x{ud_lsa:05X}): ' + ' '.join(f'{u:08X}' for u in uds))
        get_bytes = sum(len(x[5]) for x in gets)
        put_bytes = sum(len(x[5]) for x in puts)
        sz_hist = collections.Counter(x[4] for x in gets).most_common(6)
        print(f'  GETs: {len(gets)} ops ({get_bytes} B, {len(seen_bytes)} unique (ea,sz), reread_same={reread_same}, reread_diff={reread_diff}, diff_eas={[hex(e) for e in sorted(diff_eas)[:5]]})')
        print(f'    top GET sizes: {sz_hist}')

        # Classify PUTs: W5 job descriptors (contains 0x01968CC0), GCM 4B jump, RSX cmdbuf, other
        w5_descs = []
        gcm_jmps = []
        other_puts = []
        for seq, cmd, lsa, ea, size, payload in puts:
            if size >= 16 and b'\x01\x96\x8c\xc0' in payload:
                w5_descs.append((seq, ea, size, payload))
            elif size == 4 and ea == rsx_jmp_ea:
                gcm_jmps.append((seq, ea, payload))
            else:
                other_puts.append((seq, ea, size))
        print(f'  PUTs: {len(puts)} ops ({put_bytes} B) | W5_job_descs={len(w5_descs)} | GCM_jump_4B={len(gcm_jmps)} (ea=0x{rsx_jmp_ea:08X}) | other_PUTs={len(other_puts)} ({sum(x[2] for x in other_puts)} B)')
        for seq, ea, sz, pl in w5_descs[:4]:
            words = [struct.unpack_from('>I', pl, i)[0] for i in range(0, min(len(pl), 80), 4)]
            print(f'    W5_desc seq={seq} ea=0x{ea:08X} sz={sz}: ' + ' '.join(f'{w:08X}' for w in words[:12]))
        if other_puts:
            op_sz = collections.Counter(x[2] for x in other_puts).most_common(6)
            print(f'    other PUT sizes: {op_sz}; first 4 EAs: {[f"0x{x[1]:08X}[{x[2]}]" for x in other_puts[:4]]}')

        atom_eas = collections.Counter((x[3], x[1]) for x in atoms)
        retries = sum(1 for x in atoms if x[1] == 0xB4 and x[5] != 0)
        print(f'  ATOMICS: {len(atoms)} ops (PUTLLC retries={retries})')
        for (ea, cmd), cnt in atom_eas.most_common(12):
            cname = {0xD0: 'GETLLAR', 0xB4: 'PUTLLC', 0xB0: 'PUTLLUC', 0xB8: 'PUTQLLUC'}.get(cmd, f'0x{cmd:02X}')
            print(f'    ea=0x{ea:08X} {cname:7s}: {cnt}')
        if others:
            print(f'  OTHER MFC cmds: {collections.Counter(x[1] for x in others)}')
    return 0


HARNESS_C = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"

extern void gt5p_wwsjob_spu_recomp_register(void);
extern void gt5p_b0173BF00_spu_recomp_register(void);

typedef struct {
    uint32_t magic, version, job_seq, wws_slot, hd_q, job_idx, desc_ea, desc_size;
    int32_t  body_img;
    uint32_t body_src_ea, tok, init_pc, init_image_id, init_int_enable, init_event_mask, final_pc;
    uint32_t num_ops, truncated;
    uint64_t qpc_freq, qpc_start, qpc_end, thread_cpu_ns;
    uint32_t reserved[6];
} FixtureHeader;

typedef struct {
    uint32_t seq, cmd, lsa, ea, size, tag, atomic_stat, payload_bytes;
} MfcOpHeader;

typedef struct {
    MfcOpHeader h;
    const uint8_t* payload;
} OpRec;

/* Global runtime symbols expected by lifted SPU TUs */
typedef void (*spu_fn)(spu_context*);
volatile int g_spu_fast = 1;
volatile int g_spu_chain_back = 1;
int g_spu_drain_ret_fast = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
int g_spu_ib_direct = 0;
volatile int g_yz_lockstep_on = 0;
volatile int g_spu_tlc_fast = 0;
void* volatile g_pm_flow_ctx = NULL;
volatile int g_spu_task_any = 0;
__declspec(thread) uint32_t g_spu_recent_n = 0;
__declspec(thread) uint32_t g_spu_recent[256];
int spu_ib_direct_init(void) { g_spu_ib_direct = 0; return 0; }
void spu_halt(spu_context* ctx) { ctx->status = SPU_STATUS_STOPPED_BY_HALT; }
__declspec(thread) spu_fn g_spu_trampoline_fn = NULL;
int spu_ib_direct_ok_slow(spu_context* ctx, uint32_t site, uint32_t target) {
    (void)ctx; return ((site < 0x4000u) == (target < 0x4000u));
}

static spu_fn s_wws_tbl[65536];
static spu_fn s_w6_tbl[65536];
static int s_reg_phase = 0; /* 0 = wwsjob, 1 = b0173BF00 */

void spu_register_function(uint32_t addr, spu_fn fn) {
    uint32_t idx = (addr & 0x3FFFCu) >> 2;
    if (s_reg_phase == 0) s_wws_tbl[idx] = fn;
    else s_w6_tbl[idx] = fn;
}
void spu_register_image(int image_id, const char* name) { (void)image_id; (void)name; }
void spu_register_image_source(int image_id, uint32_t ea, uint32_t size) { (void)image_id; (void)ea; (void)size; }
void spu_set_image_id(int image_id) { (void)image_id; }

static spu_fn lookup_fn(uint32_t pc) {
    uint32_t idx = (pc & 0x3FFFCu) >> 2;
    if (pc < 0x4000u) return s_wws_tbl[idx];
    return s_w6_tbl[idx];
}

void spu_indirect_branch(spu_context* ctx) {
    if ((ctx->pc & 0x3FFFCu) == SPURS_PM_SELECT_WORKLOAD_LS) {
        memset(&ctx->gpr[3], 0, 16);
        ctx->pc = ctx->gpr[0]._u32[0] & 0x3FFFCu;
        g_spu_trampoline_fn = lookup_fn(ctx->pc);
        return;
    }
    g_spu_trampoline_fn = lookup_fn(ctx->pc);
}

static int s_replay_done = 0;

void spu_drain_call_impl(spu_context* ctx, uint32_t ret_pc) {
    while (!s_replay_done && ctx->status == SPU_STATUS_RUNNING) {
        if ((ctx->pc & 0x3FFFCu) == (ret_pc & 0x3FFFCu)) {
            g_spu_trampoline_fn = NULL;
            return;
        }
        if (g_spu_trampoline_fn) {
            spu_fn f = g_spu_trampoline_fn;
            g_spu_trampoline_fn = NULL;
            f(ctx);
        } else {
            spu_fn f = lookup_fn(ctx->pc);
            if (!f) {
                fprintf(stderr, "REPLAY FATAL: drain missing fn at pc=0x%05X (ret=0x%05X)\n", ctx->pc, ret_pc);
                exit(2);
            }
            f(ctx);
        }
    }
}

void spu_stop(spu_context* ctx) { ctx->status = SPU_STATUS_STOPPED_BY_STOP; }
void spu_img_restore_slow(spu_context* ctx, int32_t saved_id) { ctx->image_id = saved_id; }

/* Native hooks: force lifted execution for scene DMA/gather; halt cleanly at wwsjob 0x3298 */
int gt5p_scene_23340(spu_context* ctx) { (void)ctx; return 0; }
int gt5p_scene_gather_1105c(spu_context* ctx) { (void)ctx; return 0; }
void gt5p_chain_slot_claim(spu_context* ctx) { (void)ctx; }
void gt5p_chain_body_start(spu_context* ctx) { (void)ctx; }
static uint8_t s_end_ls[262144];
static uint8_t s_end_gpr[2048];

void gt5p_chain_body_end(spu_context* ctx) {
    if (!s_replay_done) {
        memcpy(s_end_ls, ctx->ls_store, 262144);
        memcpy(s_end_gpr, ctx->gpr, 2048);
        s_replay_done = 1;
        ctx->status = SPU_STATUS_STOPPED_BY_STOP;
    }
}
void gt5p_chain_job_done(spu_context* ctx) { (void)ctx; }
void gt5p_chain_dep_dec(spu_context* ctx) { (void)ctx; }
void gt5p_chain_dep_exit(spu_context* ctx) { (void)ctx; }
void gt5p_chain_ready_store(spu_context* ctx) { (void)ctx; }
void gt5p_chain_w6_push(spu_context* ctx) { (void)ctx; }

/* Replay MFC state */
static OpRec* s_ops = NULL;
static uint32_t s_num_ops = 0;
static uint32_t s_op_idx = 0;
static uint32_t s_put_verified = 0;
static uint32_t s_put_bytes_verified = 0;
static uint32_t s_atom_verified = 0;
static uint32_t s_get_served = 0;
static uint32_t s_irq_skipped = 0;
static uint32_t s_mismatches = 0;
static uint32_t s_dec_val = 0x7FFFFFFFu;

static int is_wws_irq_prefetch(const MfcOpHeader* h) {
    /* Exact proven wwsjob next-job IRQ prefetch events only (NOT a broad <0x4000 mask):
     *   1) GETLLAR/PUTLLC on W6 queue hd_ea (0x019E1700), lsa=0x00080, size=128, tag=7
     *   2) Next-job 80-byte descriptor GET into wwsjob LS 0x00C00, size=80, tag=0
     *   3) Next-job 128-byte queue-list block GET into wwsjob LS 0x00D00, size=128, tag=8 */
    if (h->ea == 0x019E1700u && h->lsa == 0x00080u && h->size == 128u &&
        (h->cmd == 0xD0u || h->cmd == 0xB4u)) return 1;
    if (h->lsa == 0x00C00u && h->size == 80u && h->tag == 0u &&
        (h->cmd == 0x40u || h->cmd == 0x41u || h->cmd == 0x42u)) return 1;
    if (h->lsa == 0x00D00u && h->size == 128u && h->tag == 8u &&
        (h->cmd == 0x40u || h->cmd == 0x41u || h->cmd == 0x42u)) return 1;
    return 0;
}

static uint32_t ls_be32(const uint8_t* ls, uint32_t addr) {
    uint32_t a = addr & 0x3FFFCu;
    return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a+1] << 16) |
           ((uint32_t)ls[a+2] << 8) | (uint32_t)ls[a+3];
}

static void check_or_serve_single(spu_context* ctx, uint32_t expect_cmd,
                                  uint32_t lsa, uint32_t ea, uint32_t size,
                                  uint32_t tag, int is_put, int is_atom) {
    while (s_op_idx < s_num_ops &&
           (s_ops[s_op_idx].h.cmd != expect_cmd || s_ops[s_op_idx].h.ea != ea) &&
           is_wws_irq_prefetch(&s_ops[s_op_idx].h)) {
        s_op_idx++;
        s_irq_skipped++;
    }
    if (s_op_idx >= s_num_ops) {
        fprintf(stderr, "REPLAY ERR: extra MFC op cmd=0x%X ea=0x%08X sz=%u past num_ops=%u\n",
                expect_cmd, ea, size, s_num_ops);
        s_mismatches++;
        return;
    }
    OpRec* r = &s_ops[s_op_idx++];
    int tag_ok = is_atom ? 1 : (r->h.tag == tag);
    if (r->h.cmd != expect_cmd || r->h.lsa != lsa || r->h.ea != ea || r->h.size != size || !tag_ok) {
        fprintf(stderr, "REPLAY MISMATCH at op %u: got (cmd=0x%X lsa=0x%05X ea=0x%08X sz=%u tag=%u) "
                        "rec (cmd=0x%X lsa=0x%05X ea=0x%08X sz=%u tag=%u)\n",
                r->h.seq, expect_cmd, lsa, ea, size, tag,
                r->h.cmd, r->h.lsa, r->h.ea, r->h.size, r->h.tag);
        s_mismatches++;
        if (s_mismatches > 10) exit(3);
    }
    if (is_put) {
        uint32_t n = r->h.payload_bytes;
        uint32_t diffs = 0;
        for (uint32_t k = 0; k < n; ++k) {
            uint8_t got = ctx->ls[(lsa + k) & 0x3FFFFu];
            if (got != r->payload[k]) {
                if (diffs < 4) {
                    fprintf(stderr, "  BYTE DIFF op=%u cmd=0x%X ea=0x%08X+%u: got=%02X rec=%02X\n",
                            r->h.seq, expect_cmd, ea, k, got, r->payload[k]);
                }
                diffs++;
            }
        }
        if (diffs) {
            fprintf(stderr, "REPLAY OUTPUT DIFF at op %u (cmd=0x%X ea=0x%08X sz=%u): %u/%u bytes differ\n",
                    r->h.seq, expect_cmd, ea, size, diffs, n);
            s_mismatches++;
            if (s_mismatches > 10) exit(3);
        } else {
            if (is_atom) s_atom_verified++;
            else { s_put_verified++; s_put_bytes_verified += n; }
        }
        if (is_atom) ctx->atomic_stat = r->h.atomic_stat;
    } else {
        uint32_t n = r->h.payload_bytes;
        for (uint32_t k = 0; k < n; ++k) {
            ctx->ls[(lsa + k) & 0x3FFFFu] = r->payload[k];
        }
        if (is_atom) {
            ctx->atomic_stat = r->h.atomic_stat;
            s_atom_verified++;
        } else {
            s_get_served++;
        }
    }
}

void spu_wrch(spu_context* ctx, uint32_t channel, u128 value) {
    uint32_t v = value._u32[0];
    switch (channel) {
    case MFC_LSA: ctx->mfc_lsa = v; return;
    case MFC_EAH: ctx->mfc_eah = v; return;
    case MFC_EAL: ctx->mfc_eal = v; return;
    case MFC_Size: ctx->mfc_size = v; return;
    case MFC_TagID: ctx->mfc_tag = v & 0x1Fu; return;
    case MFC_WrTagMask: ctx->mfc_tag_mask = v; return;
    case MFC_WrTagUpdate: ctx->mfc_tag_status = ctx->mfc_tag_mask; return;
    case SPU_WrDec: s_dec_val = v; return;
    case SPU_WrEventMask: ctx->event_mask = v; return;
    case SPU_WrEventAck: ctx->event_status &= ~v; return;
    case MFC_Cmd: break;
    default:
        fprintf(stderr, "REPLAY FATAL: unhandled spu_wrch channel=%u val=0x%08X\n", channel, v);
        exit(4);
    }
    uint32_t cmd = v;
    uint32_t lsa = ctx->mfc_lsa & 0x3FFFFu;
    uint32_t ea  = ctx->mfc_eal;
    uint32_t sz  = ctx->mfc_size;
    uint32_t tag = ctx->mfc_tag & 0x1Fu;
    if (cmd == 0x20u || cmd == 0x21u || cmd == 0x22u) {
        check_or_serve_single(ctx, cmd, lsa, ea, sz, tag, 1, 0);
    } else if (cmd == 0x40u || cmd == 0x41u || cmd == 0x42u) {
        check_or_serve_single(ctx, cmd, lsa, ea, sz, tag, 0, 0);
    } else if (cmd == 0xD0u) {
        check_or_serve_single(ctx, cmd, lsa & 0x3FF80u, ea & ~127u, 128u, tag, 0, 1);
    } else if (cmd == 0xB4u || cmd == 0xB0u || cmd == 0xB8u) {
        check_or_serve_single(ctx, cmd, lsa & 0x3FF80u, ea & ~127u, 128u, tag, 1, 1);
    } else if (cmd == 0x24u || cmd == 0x25u || cmd == 0x26u ||
               cmd == 0x44u || cmd == 0x45u || cmd == 0x46u) {
        int is_put = (cmd < 0x40u);
        uint32_t base_cmd = (cmd & ~0x04u) | 0x100u;
        uint32_t num_el = sz / 8u;
        uint32_t list_lsa = ea & 0x3FFFFu;
        uint32_t cur_lsa = lsa;
        for (uint32_t i = 0; i < num_el; ++i) {
            uint32_t sf = ls_be32(ctx->ls, list_lsa + i * 8u);
            uint32_t eal = ls_be32(ctx->ls, list_lsa + i * 8u + 4u);
            uint32_t xsz = sf & 0x7FFFu;
            if (xsz) {
                uint32_t tlsa = ((cur_lsa & ~15u) | (eal & 15u)) & 0x3FFFFu;
                check_or_serve_single(ctx, base_cmd, tlsa, eal, xsz, tag, is_put, 0);
                cur_lsa = ((cur_lsa & ~15u) + ((xsz + 15u) & ~15u)) & 0x3FFFFu;
            }
            if (sf >> 31) break;
        }
    } else if (cmd == 0xC0u || cmd == 0xC8u || cmd == 0xCCu) {
        check_or_serve_single(ctx, cmd, lsa, ea, sz, tag, 0, 0);
    } else {
        fprintf(stderr, "REPLAY FATAL: unhandled MFC_Cmd=0x%02X ea=0x%08X sz=%u\n", cmd, ea, sz);
        exit(4);
    }
}

u128 spu_rdch(spu_context* ctx, uint32_t channel) {
    u128 r; memset(&r, 0, sizeof(r));
    switch (channel) {
    case MFC_RdTagStat: r._u32[0] = ctx->mfc_tag_status; break;
    case MFC_RdAtomicStat: r._u32[0] = ctx->atomic_stat; break;
    case MFC_RdTagMask: r._u32[0] = ctx->mfc_tag_mask; break;
    case SPU_RdDec: s_dec_val -= 1000u; r._u32[0] = s_dec_val; break;
    case SPU_RdMachStat: r._u32[0] = ctx->int_enable ? 1u : 0u; break;
    default:
        fprintf(stderr, "REPLAY FATAL: unhandled spu_rdch channel=%u\n", channel);
        exit(4);
    }
    return r;
}

uint32_t spu_rchcnt(spu_context* ctx, uint32_t channel) {
    (void)ctx;
    switch (channel) {
    case MFC_WrTagUpdate:
    case MFC_RdTagStat:
    case MFC_RdAtomicStat:
        return 1u;
    default:
        fprintf(stderr, "REPLAY FATAL: unhandled spu_rchcnt channel=%u\n", channel);
        exit(4);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: w6_replay <fixture.bin>\n"); return 1; }
    s_reg_phase = 0; gt5p_wwsjob_spu_recomp_register();
    s_reg_phase = 1; gt5p_b0173BF00_spu_recomp_register();

    FILE* f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz < (long)(sizeof(FixtureHeader) + 262144 * 2 + 2048 * 2)) {
        fprintf(stderr, "malformed/short fixture %s (%ld B)\n", argv[1], fsz);
        return 1;
    }
    uint8_t* raw = (uint8_t*)malloc((size_t)fsz);
    if (fread(raw, 1, (size_t)fsz, f) != (size_t)fsz) {
        fprintf(stderr, "short read on %s\n", argv[1]);
        free(raw); fclose(f); return 1;
    }
    fclose(f);

    FixtureHeader hdr;
    memcpy(&hdr, raw, sizeof(hdr));
    if (hdr.magic != 0x58463657u || hdr.version != 1u || hdr.truncated) {
        fprintf(stderr, "invalid/truncated fixture %s\n", argv[1]);
        free(raw); return 1;
    }
    size_t off = sizeof(hdr);
    const uint8_t* init_ls = raw + off; off += 262144;
    const uint8_t* init_gpr = raw + off; off += 2048;

    s_num_ops = hdr.num_ops;
    s_ops = (OpRec*)calloc(s_num_ops ? s_num_ops : 1, sizeof(OpRec));
    for (uint32_t i = 0; i < s_num_ops; ++i) {
        if (off + sizeof(MfcOpHeader) > (size_t)fsz) {
            fprintf(stderr, "truncated op header %u in %s\n", i, argv[1]);
            free(s_ops); free(raw); return 1;
        }
        memcpy(&s_ops[i].h, raw + off, sizeof(MfcOpHeader));
        off += sizeof(MfcOpHeader);
        if (off + s_ops[i].h.payload_bytes > (size_t)fsz) {
            fprintf(stderr, "truncated op payload %u in %s\n", i, argv[1]);
            free(s_ops); free(raw); return 1;
        }
        s_ops[i].payload = raw + off;
        off += s_ops[i].h.payload_bytes;
    }
    if (off + 262144 + 2048 != (size_t)fsz) {
        fprintf(stderr, "fixture size mismatch %s (expect %zu got %ld)\n", argv[1], off + 262144 + 2048, fsz);
        free(s_ops); free(raw); return 1;
    }
    const uint8_t* final_ls = raw + off; off += 262144;
    const uint8_t* final_gpr = raw + off; off += 2048;

    static spu_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ls = ctx.ls_store;
    memcpy(ctx.ls_store, init_ls, 262144);
    memcpy(ctx.gpr, init_gpr, 2048);
    ctx.pc = 0x31B0u; /* gt5p_chain_body_start is always invoked at entry of wwsjob 0x31B0 */
    ctx.image_id = (int32_t)hdr.init_image_id;
    ctx.int_enable = hdr.init_int_enable;
    ctx.event_mask = hdr.init_event_mask;
    ctx.status = SPU_STATUS_RUNNING;

    s_op_idx = 0; s_replay_done = 0; s_mismatches = 0; s_irq_skipped = 0;
    s_put_verified = 0; s_put_bytes_verified = 0; s_atom_verified = 0; s_get_served = 0;

    spu_fn entry = lookup_fn(ctx.pc);
    if (!entry) { fprintf(stderr, "missing entry pc=0x%05X\n", ctx.pc); return 2; }
    g_spu_trampoline_fn = entry;
    while (!s_replay_done && ctx.status == SPU_STATUS_RUNNING) {
        if (g_spu_trampoline_fn) {
            spu_fn fn = g_spu_trampoline_fn;
            g_spu_trampoline_fn = NULL;
            fn(&ctx);
        } else {
            spu_fn fn = lookup_fn(ctx.pc);
            if (!fn) { fprintf(stderr, "missing fn at pc=0x%05X\n", ctx.pc); return 2; }
            fn(&ctx);
        }
    }

    /* Source-backed live handoff check at wwsjob 0x3298:
     *   - Callee-saved GPRs (r1 + r80..r127) MUST match 0 diffs (r0..r79 are dead volatile at 0x3298).
     *   - Active slot manager LS (0x12E0, 0x1270, 0x1280, 0xDF0+slot*64, 0xEB0+slot*256, 0x1440+slot*32)
     *     MUST match 0 diffs. */
    uint32_t gpr_live_diffs = 0, gpr_vol_diffs = 0;
    for (int i = 0; i < 128; ++i) {
        if (memcmp(s_end_gpr + i * 16, final_gpr + i * 16, 16) != 0) {
            if (i == 1 || i >= 80) gpr_live_diffs++;
            else gpr_vol_diffs++;
        }
    }
    uint32_t ls_handoff_diffs = 0, ls_mgr_other_diffs = 0, ls_body_diffs = 0;
    const uint32_t slot = hdr.wws_slot;
    for (uint32_t i = 0; i < 262144; ++i) {
        if (s_end_ls[i] != final_ls[i]) {
            int in_handoff = (i >= 0x12E0u && i < 0x12F0u) ||
                             (i >= 0x1270u && i < 0x1290u) ||
                             (slot < 3u && i >= 0xDF0u + slot * 64u && i < 0xDF0u + (slot + 1u) * 64u) ||
                             (slot < 3u && i >= 0xEB0u + slot * 256u && i < 0xEB0u + (slot + 1u) * 256u) ||
                             (slot < 3u && i >= 0x1440u + slot * 32u && i < 0x1440u + (slot + 1u) * 32u);
            if (in_handoff) {
                if (ls_handoff_diffs < 16)
                    fprintf(stderr, "  HANDOFF_LS_DIFF @0x%04X: got=%02X rec=%02X\n", i, ctx.ls_store[i], final_ls[i]);
                ls_handoff_diffs++;
            }
            else if (i < 0x4000u) ls_mgr_other_diffs++;
            else ls_body_diffs++;
        }
    }

    while (s_op_idx < s_num_ops && is_wws_irq_prefetch(&s_ops[s_op_idx].h)) {
        s_op_idx++;
        s_irq_skipped++;
    }
    int pass = (s_replay_done && s_mismatches == 0 && s_op_idx == s_num_ops &&
                gpr_live_diffs == 0 && ls_handoff_diffs == 0);
    printf("[%s] %s | ops=%u/%u (irq_pref=%u) gets=%u puts=%u (%u B) atomics=%u | mismatches=%u | "
           "handoff(gpr=%u ls=%u) dead(vol_gpr=%u mgr_irq_ls=%u body_ls=%u)\n",
           pass ? "TRANSCRIPT_HANDOFF_MATCH" : "TRANSCRIPT_FAIL", argv[1], s_op_idx, s_num_ops, s_irq_skipped,
           s_get_served, s_put_verified, s_put_bytes_verified, s_atom_verified,
           s_mismatches, gpr_live_diffs, ls_handoff_diffs, gpr_vol_diffs, ls_mgr_other_diffs, ls_body_diffs);
    free(s_ops);
    free(raw);
    return pass ? 0 : 1;
}
'''


def _write_tampered(base_path: pathlib.Path, out_path: pathlib.Path, mode: str):
    hdr, init_ls, init_gpr, ops, final_ls, final_gpr = load_fixture(base_path)
    ops = [list(o) for o in ops]
    if mode == 'tamper_put_byte':
        for o in ops:
            if (o[1] & 0xFF) in (0x20, 0x21, 0x22) and len(o[7]) > 0:
                b = bytearray(o[7]); b[0] ^= 0xFF; o[7] = bytes(b); break
    elif mode == 'tamper_put_ea':
        for o in ops:
            if (o[1] & 0xFF) in (0x20, 0x21, 0x22):
                o[3] ^= 0x10; break
    elif mode == 'tamper_put_lsa':
        for o in ops:
            if (o[1] & 0xFF) in (0x20, 0x21, 0x22):
                o[2] ^= 0x10; break
    elif mode == 'tamper_put_tag':
        for o in ops:
            if (o[1] & 0xFF) in (0x20, 0x21, 0x22):
                o[5] = (o[5] + 1) & 0x1F; break
    elif mode == 'swap_op_order':
        for i in range(len(ops) - 1):
            if (ops[i][1] & 0xFF) == 0x40 and (ops[i+1][1] & 0xFF) == 0x40 and ops[i][3] != ops[i+1][3]:
                ops[i], ops[i+1] = ops[i+1], ops[i]; break
    elif mode == 'tamper_atomic_stat':
        for o in ops:
            if (o[1] & 0xFF) == 0xB4 and o[3] != 0x019E1700:
                o[6] = 1; break
    elif mode == 'unrecognized_skip':
        # Inject fake GET at lsa=0x01000 (must NOT be silently skipped by exact IRQ filter)
        ops.insert(0, [999999, 0x40, 0x01000, 0x40000000, 16, 1, 0, b'\x00' * 16])
    elif mode == 'truncated_file':
        out_path.write_bytes(base_path.read_bytes()[:-100])
        return
    raw_hdr = struct.pack(
        HDR_FMT,
        hdr['magic'], hdr['version'], hdr['job_seq'], hdr['wws_slot'],
        hdr['hd_q'], hdr['job_idx'], hdr['desc_ea'], hdr['desc_size'],
        hdr['body_img'], hdr['body_src_ea'], hdr['tok'], hdr['init_pc'],
        hdr['init_image_id'], hdr['init_int_enable'], hdr['init_event_mask'],
        hdr['final_pc'], len(ops), hdr['truncated'],
        hdr['qpc_freq'], hdr['qpc_start'], hdr['qpc_end'], hdr['thread_cpu_ns'],
        0, 0, 0, 0, 0, 0,
    )
    buf = bytearray(raw_hdr)
    buf += init_ls
    buf += init_gpr
    for o in ops:
        buf += struct.pack(OP_FMT, o[0], o[1], o[2], o[3], o[4], o[5], o[6], len(o[7]))
        buf += o[7]
    buf += final_ls
    buf += final_gpr
    out_path.write_bytes(bytes(buf))


def replay_dir(fdir: pathlib.Path, self_test: bool = False, timeout_s: int = 15):
    files = sorted(fdir.glob('w6_job_*.bin'))
    if not files:
        print(f'No w6_job_*.bin files in {fdir}')
        return 1
    with tempfile.TemporaryDirectory(prefix='w6_replay_') as td:
        tdir = pathlib.Path(td)
        hc = tdir / 'harness.c'
        hc.write_text(HARNESS_C, encoding='utf-8')
        exe = tdir / 'w6_replay.exe'
        inc = [
            f'-I{RUNTIME / "include"}',
            f'-I{RUNTIME / "runtime" / "spu"}',
            f'-I{RUNTIME / "runtime" / "ppu"}',
            f'-I{ROOT / "src"}',
        ]
        vcvars = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
        bat = tdir / 'build.cmd'
        bat.write_text(
            f'@echo off\r\n'
            f'call "{vcvars}" >nul\r\n'
            f'"{CLANG_CL}" /nologo /O2 /Ob2 /DNDEBUG /std:c17 -MD -msse4.1 '
            f'-D_CRT_SECURE_NO_WARNINGS -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES '
            + ' '.join(f'"{x}"' for x in inc) + ' '
            f'"{hc}" "{WWS_SRC}" "{W6_SRC}" /Fe:"{exe}"\r\n',
            encoding='utf-8',
        )
        print('Compiling executable W6+wwsjob reference replay harness...')
        r = subprocess.run(['cmd', '/c', str(bat)], capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            print('COMPILE FAILED:\n', r.stdout, r.stderr)
            return 1
        print(f'Compiled {exe.name} cleanly; replaying {len(files)} real complete W6 operations...')
        fails = 0
        for fp in files:
            rr = subprocess.run([str(exe), str(fp)], capture_output=True, text=True, timeout=timeout_s)
            print(rr.stdout.strip())
            if rr.stderr.strip():
                print('  STDERR:', rr.stderr.strip()[:400])
            if rr.returncode != 0:
                fails += 1
        print(f'=== REPLAY SUMMARY: {len(files) - fails}/{len(files)} transcripts+handoff matched ===')

        if self_test:
            neg_modes = [
                'tamper_put_byte', 'tamper_put_ea', 'tamper_put_lsa', 'tamper_put_tag',
                'swap_op_order', 'tamper_atomic_stat', 'unrecognized_skip', 'truncated_file',
            ]
            neg_pass = 0
            print(f'\n=== NEGATIVE ORACLE SELF-TESTS ({len(neg_modes)} cases on {files[0].name}) ===')
            for mode in neg_modes:
                tf = tdir / f'neg_{mode}.bin'
                _write_tampered(files[0], tf, mode)
                rr = subprocess.run([str(exe), str(tf)], capture_output=True, text=True, timeout=timeout_s)
                if rr.returncode != 0:
                    neg_pass += 1
                    print(f'  [PASS-REJECTED] {mode:20s} rc={rr.returncode}')
                else:
                    print(f'  [FAIL-ACCEPTED] {mode:20s} rc=0 (ORACLE MISSED TAMPER!)')
                    fails += 1
            print(f'=== NEGATIVE ORACLE SUMMARY: {neg_pass}/{len(neg_modes)} rejected ===')
        return 0 if fails == 0 else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--analyze', type=pathlib.Path)
    ap.add_argument('--replay', type=pathlib.Path)
    ap.add_argument('--self-test', action='store_true')
    ap.add_argument('--timeout', type=int, default=15)
    args = ap.parse_args()
    rc = 0
    if args.analyze:
        rc |= analyze_dir(args.analyze)
    if args.replay:
        rc |= replay_dir(args.replay, self_test=args.self_test, timeout_s=args.timeout)
    sys.exit(rc)


if __name__ == '__main__':
    main()
