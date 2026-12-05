#!/usr/bin/env python3
"""Focused synthetic tests for the actual production GT5P_W4_PUB_SHADOW core
(src/gt5p_w4_pub_shadow_core.h).

Covers:
  1. Basic full-span exact match (index + vertex) + repeated reads (same draw vs later draw)
  2. Split >16 KiB transfers (3-chunk stitched geometry span)
  3. Pre-1036C geometry spill adoption into 1036C invocation
  4. Reused command slot (ABA) disambiguation by command bytes + idx/vtx0 offsets
  5. Overlapping identical generations -> ambiguous_gen (never fabricated)
  6. Post-publish mutation -> exact mismatch detection + sample logging
  7. Partial/incomplete span coverage + cache-hit unobserved + unsupported draw
  8. Abort, nested re-entry, image change, invalid/wrapping extents
  9. Bounded arena exhaustion -> drops counted, earlier snapshots uncorrupted
 10. Concurrent 4-producer + 1-walker threads + disarm quiescence
 11. Pending replacement cannot match an older completed command generation
 12. Exact 4 GiB exclusive extent end is compared without uint32 wrap

Uses TemporaryDirectory so all build/temp outputs self-clean in finally.
"""
import os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC_DIR = ROOT / "src"

HARNESS = r"""
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <vector>

#include "gt5p_w4_pub_shadow_core.h"

using namespace w4pub;

/* Simulated 4 MiB MAIN guest RAM mapped at EA 0x40000000 .. 0x40400000, IO 0x01000000 .. 0x01400000 */
static constexpr uint32_t kGuestBaseEA = 0x40000000u;
static constexpr uint32_t kGuestBaseIO = 0x01000000u;
static constexpr uint32_t kGuestSize   = 4u * 1024u * 1024u;
static std::vector<uint8_t> g_ram;
static std::shared_mutex g_mtx;

static void lk_excl(void* p)   { static_cast<std::shared_mutex*>(p)->lock(); }
static void ulk_excl(void* p)  { static_cast<std::shared_mutex*>(p)->unlock(); }
static void lk_sh(void* p)     { static_cast<std::shared_mutex*>(p)->lock_shared(); }
static void ulk_sh(void* p)    { static_cast<std::shared_mutex*>(p)->unlock_shared(); }

static uint32_t sim_resolve(int local, uint32_t page_off) {
    if (local != 0) return 0xFFFFFFFFu;
    if (page_off >= kGuestBaseIO && page_off < kGuestBaseIO + kGuestSize) {
        return kGuestBaseEA + (page_off - kGuestBaseIO);
    }
    return 0xFFFFFFFFu;
}

static int sim_read(uint32_t ea, uint32_t len, uint8_t* dst) {
    if (ea < kGuestBaseEA || (uint64_t)ea + len > kGuestBaseEA + kGuestSize) return 0;
    std::memcpy(dst, g_ram.data() + (ea - kGuestBaseEA), len);
    return 1;
}

static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v);
}

/* Build a 64-byte RSX command block matching b0196FF40 0x104E4..0x10754 format. */
static void make_cmd_block(uint8_t out[64], uint32_t vtx0_off, uint32_t idx_off, uint32_t draw_arg) {
    std::memset(out, 0, 64);
    put_be32(out +  0, 0x00041680u); put_be32(out +  4, vtx0_off);
    put_be32(out +  8, 0x0004181Cu); put_be32(out + 12, idx_off);
    put_be32(out + 16, 0x00041820u); put_be32(out + 20, 0x00000011u); /* u16, MAIN */
    put_be32(out + 24, 0x00041808u); put_be32(out + 28, 5u);          /* TRIANGLES */
    put_be32(out + 32, 0x40041824u); put_be32(out + 36, draw_arg);    /* DRAW_INDEX_ARRAY */
    put_be32(out + 40, 0x00041808u); put_be32(out + 44, 0u);          /* END */
}

static void write_guest(uint32_t ea, const uint8_t* src, uint32_t len) {
    assert(ea >= kGuestBaseEA && (uint64_t)ea + len <= kGuestBaseEA + kGuestSize);
    std::memcpy(g_ram.data() + (ea - kGuestBaseEA), src, len);
}

static LockOps make_lock() {
    return { &g_mtx, lk_excl, ulk_excl, lk_sh, ulk_sh };
}

/* 1. Basic full-span exact match + repeated reads (same draw vs later draw) */
static void test_basic_and_repeated() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t geom[512];
    for (int i = 0; i < 512; ++i) geom[i] = (uint8_t)(i * 7 + 3);
    const uint32_t geom_io = kGuestBaseIO + 0x10000u;
    const uint32_t geom_ea = kGuestBaseEA + 0x10000u;
    const uint32_t cmd_io  = kGuestBaseIO + 0x20000u;
    const uint32_t cmd_ea  = kGuestBaseEA + 0x20000u;
    uint8_t cmd[64];
    make_cmd_block(cmd, geom_io | 0x80000000u, geom_io + 256u, 0x00000005u);

    eng.on_pub_enter(ts, 0x1000, 51, 1, 0x30000, cmd_ea, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x1000, 51, 1, 0x30000, cmd_ea, 64, 0, 0);
    eng.on_put_before(ts, geom, geom_ea, 512, 0);
    write_guest(geom_ea, geom, 512);
    eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, cmd_ea, 64, 0);
    write_guest(cmd_ea, cmd, 64);
    eng.on_put_done(ts);
    eng.on_pub_exit(ts);

    /* Draw 1: 0x1824 is at cmd_io + 32; reads idx + 2 vertex attributes from same extent */
    eng.on_draw_begin(cmd_io + 32, geom_io + 256u, 0x11u, geom_io | 0x80000000u, 0, 12, 2, geom + 256);
    eng.on_vtx_copy(1, geom_io, 128, geom);
    eng.on_vtx_copy(1, geom_io + 128, 128, geom + 128);
    eng.on_draw_end();

    /* Draw 2: later draw packet in same command block */
    eng.on_draw_begin(cmd_io + 32, geom_io + 256u, 0x11u, geom_io | 0x80000000u, 12, 12, 2, geom + 280);
    eng.on_vtx_copy(1, geom_io, 128, geom);
    eng.on_draw_end();

    assert(eng.stats.invs_published == 1);
    assert(eng.stats.draws_matched_unique == 2);
    assert(eng.stats.idx_eq_spans == 2 && eng.stats.idx_eq_bytes == 48);
    assert(eng.stats.vtx_eq_spans == 3 && eng.stats.vtx_eq_bytes == 384);
    assert(eng.stats.idx_mismatch_spans == 0 && eng.stats.vtx_mismatch_spans == 0);
    assert(eng.stats.repeated_reads_same_draw == 3);  /* 2 vtx reads in Draw 1 + 1 vtx read in Draw 2 */
    assert(eng.stats.repeated_reads_later_draw == 1); /* idx read in Draw 2 */
    eng.shutdown();
    std::printf("  [PASS] 1. basic_and_repeated\n");
}

/* 2. Split >16 KiB transfers stitched across 3 extents */
static void test_split_16k() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    std::vector<uint8_t> geom(36864);
    for (size_t i = 0; i < geom.size(); ++i) geom[i] = (uint8_t)((i * 13 + 5) & 0xFF);
    const uint32_t geom_io = kGuestBaseIO + 0x30000u;
    const uint32_t geom_ea = kGuestBaseEA + 0x30000u;
    const uint32_t cmd_io  = kGuestBaseIO + 0x50000u;
    const uint32_t cmd_ea  = kGuestBaseEA + 0x50000u;
    uint8_t cmd[64];
    make_cmd_block(cmd, geom_io | 0x80000000u, geom_io + 32768u, 0x00000010u);

    eng.on_pub_enter(ts, 0x1000, 51, 2, 0x30000, cmd_ea, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x1000, 51, 2, 0x30000, cmd_ea, 64, 0, 0);
    eng.on_put_before(ts, geom.data(),         geom_ea,         16384, 1);
    eng.on_put_before(ts, geom.data() + 16384, geom_ea + 16384, 16384, 1);
    eng.on_put_before(ts, geom.data() + 32768, geom_ea + 32768,  4096, 0);
    write_guest(geom_ea, geom.data(), 36864);
    eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, cmd_ea, 64, 0);
    write_guest(cmd_ea, cmd, 64);
    eng.on_put_done(ts);
    eng.on_pub_exit(ts);

    /* Consumer reads a single 20 KiB vertex span straddling chunk 0 -> chunk 1 -> chunk 2 */
    eng.on_draw_begin(cmd_io + 32, geom_io + 32768u, 0x11u, geom_io | 0x80000000u, 0, 64, 2, geom.data() + 32768);
    eng.on_vtx_copy(1, geom_io + 14000u, 20000u, geom.data() + 14000u);
    eng.on_draw_end();

    assert(eng.stats.geom_extents == 3 && eng.stats.geom_split_16k == 2);
    assert(eng.stats.vtx_eq_spans == 1 && eng.stats.vtx_eq_bytes == 20000);
    assert(eng.stats.vtx_incomplete_spans == 0 && eng.stats.vtx_mismatch_spans == 0);
    eng.shutdown();
    std::printf("  [PASS] 2. split_16k\n");
}

/* 3. Pre-1036C geometry spill adoption */
static void test_pre_1036c_spill() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t spill[256], tail[256], cmd[64];
    for (int i = 0; i < 256; ++i) { spill[i] = (uint8_t)i; tail[i] = (uint8_t)(255 - i); }
    const uint32_t s_io = kGuestBaseIO + 0x60000u, s_ea = kGuestBaseEA + 0x60000u;
    const uint32_t t_io = kGuestBaseIO + 0x61000u, t_ea = kGuestBaseEA + 0x61000u;
    const uint32_t c_io = kGuestBaseIO + 0x62000u, c_ea = kGuestBaseEA + 0x62000u;
    make_cmd_block(cmd, s_io | 0x80000000u, t_io, 1u);

    /* Spill happens BEFORE on_pub_enter */
    eng.on_geom_flush_begin(ts, 0x2000, 51, 3, 0x31000, c_ea, 64, 0, 0);
    eng.on_put_before(ts, spill, s_ea, 256, 0);
    write_guest(s_ea, spill, 256);
    eng.on_put_done(ts);

    /* Now 0x1036C enters and adopts the spill invocation */
    eng.on_pub_enter(ts, 0x2000, 51, 3, 0x31000, c_ea, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x2000, 51, 3, 0x31000, c_ea, 64, 0, 0);
    eng.on_put_before(ts, tail, t_ea, 256, 0);
    write_guest(t_ea, tail, 256);
    eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, c_ea, 64, 0);
    write_guest(c_ea, cmd, 64);
    eng.on_put_done(ts);
    eng.on_pub_exit(ts);

    eng.on_draw_begin(c_io + 32, t_io, 0x11u, s_io | 0x80000000u, 0, 16, 2, tail);
    eng.on_vtx_copy(1, s_io, 256, spill);
    eng.on_draw_end();

    assert(eng.stats.invs_started == 1 && eng.stats.invs_published == 1);
    assert(eng.stats.idx_eq_spans == 1 && eng.stats.vtx_eq_spans == 1);
    eng.shutdown();
    std::printf("  [PASS] 3. pre_1036c_spill\n");
}

/* 4 & 5. Reused cmd slot (ABA disambiguation) + overlapping identical generations (ambiguous) */
static void test_aba_and_ambiguous() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t g1[128], g2[128], c1[64], c2[64];
    std::memset(g1, 0x11, 128); std::memset(g2, 0x22, 128);
    const uint32_t g1_io = kGuestBaseIO + 0x70000u, g1_ea = kGuestBaseEA + 0x70000u;
    const uint32_t g2_io = kGuestBaseIO + 0x71000u, g2_ea = kGuestBaseEA + 0x71000u;
    const uint32_t c_io  = kGuestBaseIO + 0x72000u, c_ea  = kGuestBaseEA + 0x72000u;
    make_cmd_block(c1, g1_io | 0x80000000u, g1_io + 64, 1u);
    make_cmd_block(c2, g2_io | 0x80000000u, g2_io + 64, 2u);

    auto publish = [&](uint32_t gea, const uint8_t* g, const uint8_t* c) {
        eng.on_pub_enter(ts, 0x3000, 51, 4, 0x32000, c_ea, 64, 0, 0);
        eng.on_geom_flush_begin(ts, 0x3000, 51, 4, 0x32000, c_ea, 64, 0, 0);
        eng.on_put_before(ts, g, gea, 128, 0); write_guest(gea, g, 128); eng.on_put_done(ts);
        eng.on_cmd_prep(ts);
        eng.on_put_before(ts, c, c_ea, 64, 0); write_guest(c_ea, c, 64); eng.on_put_done(ts);
        eng.on_pub_exit(ts);
    };

    /* ABA: Inv 1 writes c1, Inv 2 overwrites SAME c_ea with c2 -> walker matches Inv 2 uniquely */
    publish(g1_ea, g1, c1);
    publish(g2_ea, g2, c2);
    eng.on_draw_begin(c_io + 32, g2_io + 64, 0x11u, g2_io | 0x80000000u, 0, 8, 2, g2 + 64);
    eng.on_vtx_copy(1, g2_io, 64, g2);
    eng.on_draw_end();
    assert(eng.stats.draws_matched_unique == 1 && eng.stats.vtx_eq_spans == 1 && eng.stats.draws_ambiguous_gen == 0);

    /* Ambiguous: Inv 3 writes IDENTICAL c2 to SAME c_ea -> 2 candidates match -> ambiguous! */
    publish(g2_ea, g2, c2);
    eng.on_draw_begin(c_io + 32, g2_io + 64, 0x11u, g2_io | 0x80000000u, 0, 8, 2, g2 + 64);
    eng.on_vtx_copy(1, g2_io, 64, g2); /* ignored because active_inv_idx == kInvalidIdx */
    eng.on_draw_end();
    assert(eng.stats.draws_ambiguous_gen == 1 && eng.stats.draws_matched_unique == 1);
    eng.shutdown();
    std::printf("  [PASS] 4&5. aba_and_ambiguous\n");
}

/* 6 & 7. Mutation mismatch + incomplete span + cache-hit unobserved + unsupported draw */
static void test_mismatch_incomplete_cache() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t geom[128], live[144], cmd[64];
    std::memset(geom, 0x5A, 128);
    std::memcpy(live, geom, 128);
    live[42] = 0xAA; /* simulated post-publish mutation */
    const uint32_t g_io = kGuestBaseIO + 0x80000u, g_ea = kGuestBaseEA + 0x80000u;
    const uint32_t c_io = kGuestBaseIO + 0x81000u, c_ea = kGuestBaseEA + 0x81000u;
    make_cmd_block(cmd, g_io | 0x80000000u, g_io + 64, 1u);

    eng.on_pub_enter(ts, 0x4000, 51, 5, 0x33000, c_ea, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x4000, 51, 5, 0x33000, c_ea, 64, 0, 0);
    eng.on_put_before(ts, geom, g_ea, 128, 0); write_guest(g_ea, geom, 128); eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, c_ea, 64, 0); write_guest(c_ea, cmd, 64); eng.on_put_done(ts);
    eng.on_pub_exit(ts);

    eng.on_draw_begin(c_io + 32, g_io + 64, 0x11u, g_io | 0x80000000u, 0, 8, 2, geom + 64);
    eng.on_vtx_copy(1, g_io, 64, live);      /* mismatch at off=42 */
    eng.on_vtx_copy(1, g_io, 144, live);     /* incomplete (extends 16 B past 128 B extent) */
    eng.on_vtx_cache_hit(1, g_io, 64);       /* cache hit unobserved */
    eng.on_draw_end();
    eng.on_unsupported_draw();

    assert(eng.stats.vtx_mismatch_spans == 1 && eng.mismatch_log_n == 1);
    assert(eng.mismatches[0].diff_off == 42 && eng.mismatches[0].snap_byte == 0x5A && eng.mismatches[0].live_byte == 0xAA);
    assert(eng.stats.vtx_incomplete_spans == 1);
    assert(eng.stats.vtx_cache_hit_unobserved == 1 && eng.stats.vtx_cache_hit_bytes == 64);
    assert(eng.stats.draws_unsupported == 1);
    eng.shutdown();
    std::printf("  [PASS] 6&7. mismatch_incomplete_cache\n");
}

/* 8. Abort, nested re-entry, image change, invalid/wrapping extents */
static void test_abort_nested_invalid() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t buf[64]; std::memset(buf, 0x33, 64);
    const uint32_t c_ea = kGuestBaseEA + 0x90000u;

    /* Abort path */
    eng.on_pub_enter(ts, 0x5000, 51, 6, 0x34000, c_ea, 64, 0, 1);
    eng.on_abort(ts);
    eng.on_pub_exit(ts);
    assert(eng.stats.invs_aborted == 1 && eng.stats.invs_fp_patch == 1 && eng.stats.invs_published == 0);

    /* Nested re-entry + image change + wrapping extent */
    eng.on_pub_enter(ts, 0x5000, 51, 6, 0x34000, c_ea, 64, 0, 0);
    eng.on_put_before(ts, buf, 0xFFFFFFF0u, 32, 0); /* wraps 32-bit EA */
    eng.on_pub_enter(ts, 0x5000, 51, 6, 0x34100, c_ea + 64, 64, 0, 0); /* nested */
    eng.on_pub_enter(ts, 0x5000, 99, 6, 0x34200, c_ea + 128, 64, 0, 0); /* image change */
    eng.on_pub_exit(ts);
    assert(eng.stats.invalid_extents == 1);
    assert(eng.stats.invs_nested_reentry == 1);
    assert(eng.stats.invs_image_change == 1);
    eng.shutdown();
    std::printf("  [PASS] 8. abort_nested_invalid\n");
}

/* 9. Arena exhaustion: drops cleanly, never overwrites live snapshots */
static void test_arena_exhaustion() {
    ShadowEngine eng;
    /* 8 MiB total (~4.7 MiB metadata -> ~3.3 MiB payload) */
    assert(eng.init(8, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    std::vector<uint8_t> big(16384, 0x77);
    uint8_t cmd[64];
    const uint32_t g_io = kGuestBaseIO + 0xA0000u, g_ea = kGuestBaseEA + 0xA0000u;
    const uint32_t c_io = kGuestBaseIO + 0xB0000u, c_ea = kGuestBaseEA + 0xB0000u;
    make_cmd_block(cmd, g_io | 0x80000000u, g_io, 1u);

    /* Publish 1st valid invocation, then flood arena until exhaustion */
    eng.on_pub_enter(ts, 0x6000, 51, 7, 0x35000, c_ea, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x6000, 51, 7, 0x35000, c_ea, 64, 0, 0);
    eng.on_put_before(ts, big.data(), g_ea, 16384, 0); write_guest(g_ea, big.data(), 16384); eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, c_ea, 64, 0); write_guest(c_ea, cmd, 64); eng.on_put_done(ts);
    eng.on_pub_exit(ts);

    for (int i = 0; i < 400; ++i) {
        eng.on_pub_enter(ts, 0x6000, 51, 8 + i, 0x35000, c_ea + 64 + i * 64, 64, 0, 0);
        eng.on_geom_flush_begin(ts, 0x6000, 51, 8 + i, 0x35000, c_ea + 64 + i * 64, 64, 0, 0);
        eng.on_put_before(ts, big.data(), g_ea + 16384, 16384, 0);
        eng.on_put_done(ts);
        eng.on_pub_exit(ts);
    }
    assert(eng.stats.arena_full_drops > 0);
    /* Verify 1st invocation's snapshot was NOT overwritten */
    eng.on_draw_begin(c_io + 32, g_io, 0x11u, g_io | 0x80000000u, 0, 8, 2, big.data());
    eng.on_vtx_copy(1, g_io, 16384, big.data());
    eng.on_draw_end();
    assert(eng.stats.vtx_eq_spans == 1 && eng.stats.vtx_mismatch_spans == 0);
    eng.shutdown();
    std::printf("  [PASS] 9. arena_exhaustion (drops=%llu)\n", (unsigned long long)eng.stats.arena_full_drops.load());
}

/* 10. Concurrent 4-producer + 1-walker threads + disarm quiescence */
static void test_concurrent_quiesce() {
    ShadowEngine eng;
    assert(eng.init(32, sim_resolve, sim_read, make_lock()));
    std::atomic<bool> open{true};
    std::atomic<int> busy[5];
    for (int i = 0; i < 5; ++i) busy[i].store(0);

    std::vector<std::thread> ths;
    for (int p = 0; p < 4; ++p) {
        ths.emplace_back([&, p]() {
            ThreadInvState ts{};
            uint8_t geom[256], cmd[64];
            for (int k = 0; k < 150; ++k) {
                busy[p].store(1, std::memory_order_seq_cst);
                if (!open.load(std::memory_order_seq_cst)) { busy[p].store(0, std::memory_order_release); break; }
                const uint32_t slot = (uint32_t)(p * 200 + k);
                const uint32_t g_io = kGuestBaseIO + 0x100000u + slot * 256u;
                const uint32_t g_ea = kGuestBaseEA + 0x100000u + slot * 256u;
                const uint32_t c_ea = kGuestBaseEA + 0x200000u + slot * 64u;
                std::memset(geom, (uint8_t)(slot & 0xFF), 256);
                make_cmd_block(cmd, g_io | 0x80000000u, g_io + 128u, slot);
                eng.on_pub_enter(ts, 0x7000 + p, 51, k, 0x36000, c_ea, 64, 0, 0);
                eng.on_geom_flush_begin(ts, 0x7000 + p, 51, k, 0x36000, c_ea, 64, 0, 0);
                eng.on_put_before(ts, geom, g_ea, 256, 0); write_guest(g_ea, geom, 256); eng.on_put_done(ts);
                std::atomic_thread_fence(std::memory_order_release);
                eng.on_cmd_prep(ts);
                eng.on_put_before(ts, cmd, c_ea, 64, 0); write_guest(c_ea, cmd, 64); eng.on_put_done(ts);
                eng.on_pub_exit(ts);
                busy[p].store(0, std::memory_order_release);
            }
        });
    }
    /* Walker thread concurrently reading slots */
    std::thread walker([&]() {
        uint8_t tmp[256];
        for (int iter = 0; iter < 600; ++iter) {
            busy[4].store(1, std::memory_order_seq_cst);
            if (!open.load(std::memory_order_seq_cst)) { busy[4].store(0, std::memory_order_release); break; }
            const uint32_t slot = (uint32_t)((iter % 4) * 200 + (iter / 4));
            const uint32_t g_io = kGuestBaseIO + 0x100000u + slot * 256u;
            const uint32_t g_ea = kGuestBaseEA + 0x100000u + slot * 256u;
            const uint32_t c_io = kGuestBaseIO + 0x200000u + slot * 64u;
            const uint32_t c_ea = kGuestBaseEA + 0x200000u + slot * 64u;
            uint8_t c_peek[4];
            if (sim_read(c_ea, 4, c_peek) && c_peek[0] == 0x00 && c_peek[2] == 0x16) {
                std::atomic_thread_fence(std::memory_order_acquire);
                if (sim_read(g_ea, 256, tmp)) {
                    eng.on_draw_begin(c_io + 32, g_io + 128u, 0x11u, g_io | 0x80000000u, 0, 8, 2, tmp + 128);
                    eng.on_vtx_copy(1, g_io, 128, tmp);
                    eng.on_draw_end();
                }
            }
            busy[4].store(0, std::memory_order_release);
        }
    });

    for (auto& t : ths) t.join();
    walker.join();
    open.store(false, std::memory_order_seq_cst);
    for (int i = 0; i < 5; ++i) assert(busy[i].load(std::memory_order_seq_cst) == 0);
    assert(eng.stats.invs_published == 600);
    assert(eng.stats.idx_mismatch_spans == 0 && eng.stats.vtx_mismatch_spans == 0);
    assert(eng.stats.draws_matched_unique + eng.stats.draws_metadata_race + eng.stats.draws_unmatched == eng.stats.draws_seen);
    eng.shutdown();
    std::printf("  [PASS] 10. concurrent_quiesce (published=%llu matched=%llu race=%llu unmatched=%llu)\n",
                (unsigned long long)eng.stats.invs_published.load(),
                (unsigned long long)eng.stats.draws_matched_unique.load(),
                (unsigned long long)eng.stats.draws_metadata_race.load(),
                (unsigned long long)eng.stats.draws_unmatched.load());
}

static void test_pending_replacement() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t geom[128], cmd[64];
    std::memset(geom, 0x43, sizeof(geom));
    const uint32_t gi = kGuestBaseIO + 0xC0000u, ge = kGuestBaseEA + 0xC0000u;
    const uint32_t ci = kGuestBaseIO + 0xD0000u, ce = kGuestBaseEA + 0xD0000u;
    make_cmd_block(cmd, gi | 0x80000000u, gi + 64, 1);
    eng.on_pub_enter(ts, 0x8000, 51, 1, 0x36000, ce, 64, 0, 0);
    eng.on_geom_flush_begin(ts, 0x8000, 51, 1, 0x36000, ce, 64, 0, 0);
    eng.on_put_before(ts, geom, ge, 128, 0); write_guest(ge, geom, 128); eng.on_put_done(ts);
    eng.on_cmd_prep(ts);
    eng.on_put_before(ts, cmd, ce, 64, 0); write_guest(ce, cmd, 64); eng.on_put_done(ts);
    eng.on_pub_exit(ts);
    /* Replacement may have made identical guest bytes visible before metadata completion. */
    eng.on_pub_enter(ts, 0x8000, 51, 2, 0x36000, ce, 64, 0, 0);
    eng.on_draw_begin(ci + 32, gi + 64, 0x11u, gi | 0x80000000u, 0, 8, 2, geom + 64);
    assert(eng.stats.draws_matched_unique == 0 && eng.stats.draws_ambiguous_gen == 1);
    eng.on_draw_end();
    eng.on_pub_exit(ts);
    eng.shutdown();
    std::printf("  [PASS] 11. pending_replacement\n");
}

static void test_exact_address_limit() {
    ShadowEngine eng;
    assert(eng.init(16, sim_resolve, sim_read, make_lock()));
    ThreadInvState ts{};
    uint8_t geom[32]; std::memset(geom, 0x51, sizeof(geom));
    eng.on_pub_enter(ts, 0x9000, 51, 1, 0x36000, 0, 0, 0, 0);
    eng.on_geom_flush_begin(ts, 0x9000, 51, 1, 0x36000, 0, 0, 0, 0);
    eng.on_put_before(ts, geom, 0xFFFFFFE0u, sizeof(geom), 0);
    eng.compare_span(eng.invs[ts.inv_idx], 0xFFFFFFE0u, sizeof(geom), geom, false);
    assert(eng.stats.vtx_eq_spans == 1 && eng.stats.vtx_eq_bytes == sizeof(geom));
    geom[31] ^= 1;
    eng.compare_span(eng.invs[ts.inv_idx], 0xFFFFFFE0u, sizeof(geom), geom, false);
    assert(eng.stats.vtx_mismatch_spans == 1 && eng.mismatches[0].diff_off == 31);
    eng.on_pub_exit(ts);
    eng.shutdown();
    std::printf("  [PASS] 12. exact_address_limit\n");
}

int main() {
    g_ram.assign(kGuestSize, 0);
    test_basic_and_repeated();
    test_split_16k();
    test_pre_1036c_spill();
    test_aba_and_ambiguous();
    test_mismatch_incomplete_cache();
    test_abort_nested_invalid();
    test_arena_exhaustion();
    test_concurrent_quiesce();
    test_pending_replacement();
    test_exact_address_limit();
    std::printf("ALL 12 W4_PUB_SHADOW TESTS PASSED\n");
    return 0;
}
"""

def find_clang_cl():
    for cand in [
        r"C:\Program Files\LLVM\bin\clang-cl.exe",
        r"C:\Program Files (x86)\LLVM\bin\clang-cl.exe",
    ]:
        if os.path.exists(cand):
            return cand
    return "clang-cl"

def main():
    with tempfile.TemporaryDirectory(prefix="w4_pub_shadow_test_") as td:
        src = Path(td) / "test_w4_pub_shadow.cpp"
        exe = Path(td) / "test_w4_pub_shadow.exe"
        src.write_text(HARNESS, encoding="utf-8")
        cmd = [
            find_clang_cl(), "/nologo", "/std:c++17", "/O2", "/W3", "/EHsc",
            f"/I{SRC_DIR}", str(src), f"/Fe:{exe}"
        ]
        print("Compiling:", " ".join(cmd))
        r = subprocess.run(cmd, cwd=td, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr)
            return r.returncode
        print("Running synthetic tests...")
        r2 = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r2.stdout, end="")
        if r2.stderr:
            print(r2.stderr, end="", file=sys.stderr)
        return r2.returncode

if __name__ == "__main__":
    sys.exit(main())
