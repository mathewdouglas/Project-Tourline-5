#!/usr/bin/env python3
"""
Offline differential, changed-input and byte-mutation test for the native Variant-A W6 scene compiler
(src/gt5p_native_w6.h + src/gt5p_native_w6.cpp) against the isolated lifted
b0173BF00 + wwsjob reference.

Usage:
  .venv\\Scripts\\python scripts\\test\\native_w6.py scratch\\pv\\w6_fixtures [--fuzz 1]
"""
from __future__ import annotations

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import w6_replay

REPO = pathlib.Path(__file__).resolve().parents[2]
RUNTIME = REPO / "scratch" / "runtime"
LIFTED_W6 = REPO / "generated" / "spu_lifted" / "b0173BF00" / "spu_recomp.c"
LIFTED_WWS = REPO / "generated" / "spu_lifted" / "wwsjob" / "spu_recomp.c"
NATIVE_W6_CPP = REPO / "src" / "gt5p_native_w6.cpp"
NATIVE_W6_H = REPO / "src" / "gt5p_native_w6.h"

HARNESS_CPP = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "gt5p_native_w6.h"

/* C ABI bridge to isolated lifted b0173BF00 + wwsjob reference (in ref_glue.c) */
extern "C" {
typedef int (*ref_read_fn)(void* user, uint32_t ea, void* dst, uint32_t size);
typedef void (*ref_put_fn)(void* user, uint32_t ea, uint32_t tag, const void* data, uint32_t size);
typedef void (*ref_atomic_fn)(void* user, uint32_t ea, uint32_t tag, int is_rmw, const uint8_t line[128]);
typedef void (*ref_barrier_fn)(void* user, uint32_t tag);
void ref_init_images(void);
int ref_run_job(const uint8_t* init_ls, const uint8_t* init_gpr,
                uint32_t init_image_id, uint32_t init_int_enable, uint32_t init_event_mask,
                void* user, ref_read_fn on_read, ref_put_fn on_put,
                ref_atomic_fn on_atomic, ref_barrier_fn on_barrier,
                uint32_t* out_gets);
}

/* --------------------------------------------------------------------------
 * Fixture binary format (must match src/gt5p_w6_fixture.cpp)
 * -------------------------------------------------------------------------- */
struct FixtureHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t job_seq;
    uint32_t wws_slot;
    uint32_t hd_q;
    uint32_t job_idx;
    uint32_t desc_ea;
    uint32_t desc_size;
    int32_t  body_img;
    uint32_t body_src_ea;
    uint32_t tok;
    uint32_t init_pc;
    uint32_t init_image_id;
    uint32_t init_int_enable;
    uint32_t init_event_mask;
    uint32_t final_pc;
    uint32_t num_ops;
    uint32_t truncated;
    uint64_t qpc_freq;
    uint64_t qpc_start;
    uint64_t qpc_end;
    uint64_t thread_cpu_ns;
    uint32_t reserved[6];
};

struct MfcOpHeader {
    uint32_t seq;
    uint32_t cmd;
    uint32_t lsa;
    uint32_t ea;
    uint32_t size;
    uint32_t tag;
    uint32_t atomic_stat;
    uint32_t payload_bytes;
};

struct RecordedOp {
    MfcOpHeader h;
    std::vector<uint8_t> pay;
};

struct FixtureData {
    FixtureHeader hdr{};
    std::vector<uint8_t> init_ls;
    std::vector<uint8_t> init_gpr;
    std::vector<RecordedOp> ops;
};

static bool load_fixture(const char* path, FixtureData& fx) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    if (std::fread(&fx.hdr, sizeof(fx.hdr), 1, f) != 1) { std::fclose(f); return false; }
    if (fx.hdr.magic != 0x58463657u || fx.hdr.version != 1u) { std::fclose(f); return false; }
    fx.init_ls.resize(262144);
    fx.init_gpr.resize(2048);
    if (std::fread(fx.init_ls.data(), 1, 262144, f) != 262144 ||
        std::fread(fx.init_gpr.data(), 1, 2048, f) != 2048) {
        std::fclose(f); return false;
    }
    fx.ops.resize(fx.hdr.num_ops);
    for (uint32_t i = 0; i < fx.hdr.num_ops; ++i) {
        if (std::fread(&fx.ops[i].h, sizeof(MfcOpHeader), 1, f) != 1) {
            std::fclose(f); return false;
        }
        fx.ops[i].pay.resize(fx.ops[i].h.payload_bytes);
        if (fx.ops[i].h.payload_bytes > 0 &&
            std::fread(fx.ops[i].pay.data(), 1, fx.ops[i].h.payload_bytes, f) != fx.ops[i].h.payload_bytes) {
            std::fclose(f); return false;
        }
    }
    std::fclose(f);
    return true;
}

/* --------------------------------------------------------------------------
 * Isolated byte-level sparse guest memory (populated ONLY from GET/GETLLAR
 * inputs; NEVER from recorded PUT outputs).
 * -------------------------------------------------------------------------- */
struct SparseGuestMem : public W6GuestMem {
    /* Map of 4096-byte pages + per-byte valid bitmap for strict checked reads */
    struct Page {
        uint8_t data[4096]{};
        uint8_t valid[4096]{};
    };
    std::unordered_map<uint32_t, Page> pages;
    uint32_t fail_ea = 0, fail_size = 0; /* last rejected read */

    void write_region(uint32_t ea, const void* src, uint32_t size) {
        const uint8_t* p = (const uint8_t*)src;
        for (uint32_t i = 0; i < size; ++i) {
            uint32_t a = ea + i;
            Page& pg = pages[a >> 12];
            pg.data[a & 4095u] = p[i];
            pg.valid[a & 4095u] = 1;
        }
    }

    void unmap_region(uint32_t ea, uint32_t size) {
        for (uint32_t i = 0; i < size; ++i) {
            uint32_t a = ea + i;
            auto it = pages.find(a >> 12);
            if (it != pages.end()) it->second.valid[a & 4095u] = 0;
        }
    }

    bool read(uint32_t ea, void* dst, uint32_t size) override {
        uint8_t* out = (uint8_t*)dst;
        for (uint32_t i = 0; i < size; ++i) {
            uint32_t a = ea + i;
            auto it = pages.find(a >> 12);
            if (it == pages.end() || !it->second.valid[a & 4095u]) {
                fail_ea = ea; fail_size = size; return false;
            }
            out[i] = it->second.data[a & 4095u];
        }
        return true;
    }
};

/* Initial guest memory: the FIRST observed value of each input byte across the
 * fixture's GET (0x40) and GETLLAR (0xD0) ops, except bytes the job had already
 * written itself by then. */
static SparseGuestMem build_input_mem(const FixtureData& fx) {
    SparseGuestMem mem, own;
    for (const auto& op : fx.ops) {
        if (op.h.cmd == 0x20u || (op.h.cmd == 0xB4u && op.h.atomic_stat == 0))
            own.write_region(op.h.ea, op.pay.data(), (uint32_t)op.pay.size());
        if (((op.h.cmd & 0xFFu) == 0x40u || op.h.cmd == 0xD0u) && op.h.payload_bytes == op.h.size && op.h.size > 0) {
            for (uint32_t i = 0; i < op.h.size; ++i) {
                uint32_t a = op.h.ea + i;
                auto own_pg = own.pages.find(a >> 12);
                if (own_pg != own.pages.end() && own_pg->second.valid[a & 4095u]) continue;
                auto& pg = mem.pages[a >> 12];
                if (!pg.valid[a & 4095u]) {
                    pg.data[a & 4095u] = op.pay[i];
                    pg.valid[a & 4095u] = 1;
                }
            }
        }
    }
    return mem;
}

/* --------------------------------------------------------------------------
 * Recorded external effect log (shared schema for BOTH lifted & native runs)
 * -------------------------------------------------------------------------- */
struct PutEvent {
    uint32_t ea = 0;
    uint32_t tag = 0;
    std::vector<uint8_t> data;
};

struct AtomicEvent {
    uint32_t ea = 0;
    uint32_t tag = 0;
    bool     is_rmw = false;
    uint8_t  after[128]{};
};

struct EffectLog {
    std::vector<PutEvent> puts;
    std::vector<AtomicEvent> atomics;
    std::vector<uint32_t> barriers;
    std::vector<uint32_t> order; /* kind << 24 | index, in emission order */
    SparseGuestMem mem;
    static uint32_t seq(char k, size_t i) { return (uint32_t)k << 24 | (uint32_t)i; }
};

/* Strict: same events in the same order, every PUT's address, size, tag and
 * bytes, every lock-line result. The message names the first difference. */
static bool same_effects(const EffectLog& r, const EffectLog& n, std::string& why) {
    char b[256];
    for (size_t i = 0; i < r.order.size() && i < n.order.size(); ++i) {
        if (r.order[i] != n.order[i]) {
            std::snprintf(b, sizeof b, "event %zu: ref %c%u native %c%u", i, r.order[i] >> 24, r.order[i] & 0xFFFFFF,
                          n.order[i] >> 24, n.order[i] & 0xFFFFFF);
            why = b; return false;
        }
        const uint32_t k = r.order[i] >> 24, x = r.order[i] & 0xFFFFFFu;
        if (k == 'P') {
            const PutEvent &a = r.puts[x], &c = n.puts[x];
            if (a.ea != c.ea || a.tag != c.tag || a.data.size() != c.data.size()) {
                std::snprintf(b, sizeof b, "event %zu PUT %u: ref %08X[%zu] tag %u, native %08X[%zu] tag %u", i, x,
                              a.ea, a.data.size(), a.tag, c.ea, c.data.size(), c.tag);
                why = b; return false;
            }
            for (size_t j = 0; j < a.data.size(); ++j)
                if (a.data[j] != c.data[j]) {
                    const size_t w = j & ~(size_t)3;
                    std::snprintf(b, sizeof b, "event %zu PUT %u %08X+0x%zX: ref %02X%02X%02X%02X native %02X%02X%02X%02X", i, x, a.ea, w,
                                  a.data[w], a.data[w+1], a.data[w+2], a.data[w+3], c.data[w], c.data[w+1], c.data[w+2], c.data[w+3]);
                    why = b; return false;
                }
        } else if (k == 'A') {
            const AtomicEvent &a = r.atomics[x], &c = n.atomics[x];
            if (a.ea != c.ea || a.tag != c.tag || a.is_rmw != c.is_rmw || std::memcmp(a.after, c.after, 128)) {
                std::snprintf(b, sizeof b, "event %zu ATOMIC %u: ref %08X tag=%u rmw=%d, native %08X tag=%u rmw=%d%s", i, x, a.ea, a.tag, a.is_rmw,
                              c.ea, c.tag, c.is_rmw, a.ea == c.ea ? " (tag, mode or line differs)" : "");
                why = b; return false;
            }
        } else if (r.barriers[x] != n.barriers[x]) {
            why = "barrier tag"; return false;
        }
    }
    if (r.order.size() != n.order.size()) {
        std::snprintf(b, sizeof b, "event count ref %zu native %zu", r.order.size(), n.order.size());
        why = b; return false;
    }
    return true;
}

struct NativeSink : public W6EffectSink {
    EffectLog& log;
    explicit NativeSink(EffectLog& l) : log(l) {}

    bool atomic_rmw(uint32_t ea, uint32_t tag,
                    const std::function<bool(uint8_t line[128])>& mutator) override {
        uint8_t line[128];
        if (!log.mem.read(ea, line, 128)) return false;
        uint8_t before[128];
        std::memcpy(before, line, 128);
        AtomicEvent ev{};
        ev.ea = ea; ev.tag = tag; ev.is_rmw = mutator(line);
        if (ev.is_rmw) log.mem.write_region(ea, line, 128);
        else std::memcpy(line, before, 128);
        log.order.push_back(log.seq('A', log.atomics.size()));
        std::memcpy(ev.after, line, 128);
        log.atomics.push_back(ev);
        return true;
    }

    bool atomic_read_line(uint32_t ea, uint32_t tag, uint8_t out_line[128]) override {
        if (!log.mem.read(ea, out_line, 128)) return false;
        AtomicEvent ev{};
        ev.ea = ea; ev.tag = tag; ev.is_rmw = false;
        std::memcpy(ev.after, out_line, 128);
        log.order.push_back(log.seq('A', log.atomics.size()));
        log.atomics.push_back(ev);
        return true;
    }

    bool put_bytes(uint32_t ea, uint32_t tag, const void* data, uint32_t size) override {
        log.mem.write_region(ea, data, size);
        PutEvent ev{};
        ev.ea = ea; ev.tag = tag;
        ev.data.assign((const uint8_t*)data, (const uint8_t*)data + size);
        log.order.push_back(log.seq('P', log.puts.size()));
        log.puts.push_back(std::move(ev));
        return true;
    }

    bool mfc_barrier(uint32_t tag) override {
        log.order.push_back(log.seq('B', log.barriers.size()));
        log.barriers.push_back(tag);
        return true;
    }
};

/* --------------------------------------------------------------------------
 * C++ callback adapter for running the isolated lifted reference (ref_glue.c)
 * -------------------------------------------------------------------------- */
static int ref_cb_read(void* u, uint32_t ea, void* dst, uint32_t sz) {
    return ((EffectLog*)u)->mem.read(ea, dst, sz);
}
static void ref_cb_put(void* u, uint32_t ea, uint32_t tag, const void* data, uint32_t sz) {
    EffectLog* log = (EffectLog*)u;
    log->mem.write_region(ea, data, sz);
    PutEvent ev{};
    ev.ea = ea; ev.tag = tag;
    ev.data.assign((const uint8_t*)data, (const uint8_t*)data + sz);
    log->order.push_back(log->seq('P', log->puts.size()));
    log->puts.push_back(std::move(ev));
}
static void ref_cb_atomic(void* u, uint32_t ea, uint32_t tag, int is_rmw, const uint8_t line[128]) {
    EffectLog* log = (EffectLog*)u;
    if (is_rmw) {
        log->mem.write_region(ea, line, 128);
        if (!log->atomics.empty() && log->atomics.back().ea == ea && !log->atomics.back().is_rmw) {
            log->atomics.back().is_rmw = true;
            std::memcpy(log->atomics.back().after, line, 128);
            return;
        }
    }
    AtomicEvent ev{};
    ev.ea = ea; ev.tag = tag; ev.is_rmw = (is_rmw != 0);
    std::memcpy(ev.after, line, 128);
    log->order.push_back(log->seq('A', log->atomics.size()));
    log->atomics.push_back(ev);
}
static void ref_cb_barrier(void* u, uint32_t tag) {
    EffectLog* log = (EffectLog*)u;
    log->order.push_back(log->seq('B', log->barriers.size()));
    log->barriers.push_back(tag);
}

static bool run_lifted_reference(const std::vector<uint8_t>& init_ls,
                                 const std::vector<uint8_t>& init_gpr,
                                 const FixtureHeader& hdr,
                                 const SparseGuestMem& init_mem,
                                 EffectLog& out_log,
                                 uint32_t* out_gets) {
    out_log = EffectLog{};
    out_log.mem = init_mem;
    return ref_run_job(init_ls.data(), init_gpr.data(),
                       hdr.init_image_id, hdr.init_int_enable, hdr.init_event_mask,
                       &out_log, ref_cb_read, ref_cb_put, ref_cb_atomic, ref_cb_barrier,
                       out_gets) != 0;
}

static uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}

struct Job {
    FixtureData fx;
    SparseGuestMem mem;
    std::vector<uint8_t> ls;
    uint32_t rd32(uint32_t ea) { uint8_t b[4]; if (!mem.read(ea, b, 4)) return 0; return be32(b); }
    void wr32(uint32_t ea, uint32_t v) { uint8_t b[4]; put_be32(b, v); mem.write_region(ea, b, 4); }
    void wrf(uint32_t ea, float f) { uint32_t u; std::memcpy(&u, &f, 4); wr32(ea, u); }
    uint32_t l32(uint32_t a) { return be32(ls.data() + a); }
};

static bool load_job(const char* path, Job& j) {
    if (!load_fixture(path, j.fx)) return false;
    j.mem = build_input_mem(j.fx);
    j.ls = j.fx.init_ls;
    return true;
}

static W6Status run_native(const Job& j, EffectLog& log, W6CompileStats& st) {
    log = EffectLog{};
    log.mem = j.mem;
    NativeSink sink(log);
    SparseGuestMem in = j.mem; /* reads never see this run's own effects */
    return gt5p_native_w6_compile_variant_a(j.ls.data(), in, sink, &st);
}

/* 0 exact, 1 declined without effects, 2 wrong, 3 the reference itself failed */
static int check(const Job& j, std::string& why, W6CompileStats* out = nullptr) {
    EffectLog nat, ref;
    W6CompileStats st{};
    const W6Status rc = run_native(j, nat, st);
    if (out) *out = st;
    if ((rc == W6Status::kErrorAllocatorFailed || rc == W6Status::kErrorEffectSinkFailed) && !nat.order.empty() && /* both stop the job there */
        !run_lifted_reference(j.ls, j.fx.init_gpr, j.fx.hdr, j.mem, ref, nullptr)) { why = "both halt"; return 3; }
    if (rc != W6Status::kOk) {
        why = gt5p_native_w6_status_str(rc);
        if (nat.order.empty()) return 1;
        for (uint32_t e : nat.order) /* a lock-line read that commits nothing is not an effect */
            if ((e >> 24) != 'A' || nat.atomics[e & 0xFFFFFFu].is_rmw) { why += " AFTER EFFECTS"; return 2; }
        return 1;
    }
    if (!run_lifted_reference(j.ls, j.fx.init_gpr, j.fx.hdr, j.mem, ref, nullptr)) { why = "reference failed"; return 3; }
    return same_effects(ref, nat, why) ? 0 : 2;
}

struct Tally { uint32_t exact = 0, declined = 0, wrong = 0, ref = 0; };
static void note(Tally& t, int r, const char* what, const std::string& why) {
    (r == 0 ? t.exact : r == 1 ? t.declined : r == 2 ? t.wrong : t.ref)++;
    if (r == 2 && t.wrong <= 5) std::printf("    WRONG %s: %s\n", what, why.c_str());
}
static bool report(const char* name, const Tally& t, uint32_t min_exact) {
    const bool ok = t.wrong == 0 && t.exact >= min_exact;
    std::printf("[%s] %s: exact=%u declined=%u wrong=%u ref_failed=%u\n", ok ? "PASS" : "FAIL", name,
                t.exact, t.declined, t.wrong, t.ref);
    return ok;
}

static uint32_t s_rng = 12345;
static uint32_t rnd() { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }
static float rndf(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

/* Every instance matrix address: the header's own, then the chained blocks. */
static std::vector<uint32_t> instance_matrices(Job& j) {
    const uint32_t ph = j.l32(0xC40), ov = j.rd32(ph + 0x9C);
    uint32_t n = 0;
    for (int i = 0; i < 6; ++i) for (uint32_t b = j.rd32(ov + i * 4); b; b &= b - 1) n++;
    std::vector<uint32_t> v{ov + 48 + n * 16};
    for (uint32_t blk = j.rd32(ph + 0xA4); blk; blk = j.rd32(blk + 248))
        for (uint32_t i = 0, c = j.rd32(blk + 252); i < c; ++i) v.push_back(j.rd32(blk + i * 8));
    return v;
}

static int run_suite(int n, char** f) {
    {   /* A wrong atomic tag must not pass an otherwise identical effect log. */
        EffectLog ref, changed;
        AtomicEvent event{};
        event.ea = 0x1000u; event.tag = 8u;
        ref.atomics.push_back(event);
        ref.order.push_back(ref.seq('A', 0));
        changed = ref;
        changed.atomics[0].tag = 9u;
        std::string why;
        if (same_effects(ref, changed, why)) {
            std::printf("[FAIL] effect oracle accepted an atomic-tag mismatch\n");
            return 2;
        }
        std::printf("[PASS] effect oracle rejects an atomic-tag mismatch\n");
    }
    bool ok = true;
    int eligible = 0;
    for (int i = 0; i < n; ++i) {
        Job j;
        if (!load_job(f[i], j)) { std::printf("cannot load %s\n", f[i]); return 2; }
        std::string why;
        W6CompileStats st{};
        const int r = check(j, why, &st);
        if (r == 1) { std::printf("[DECLINED] %s: %s (no effects)\n", f[i], why.c_str()); continue; }
        if (r != 0) { std::printf("[FAIL] %s: %s\n", f[i], why.c_str()); ok = false; continue; }
        eligible++;
        EffectLog ref; uint32_t gets = 0;
        run_lifted_reference(j.ls, j.fx.init_gpr, j.fx.hdr, j.mem, ref, &gets);
        std::printf("[EXACT] %s: %zu ordered effects (%zu PUTs, %zu lock lines, %zu barriers); instances %u drawn %u culled %u; "
                    "guest reads lifted %u native %u\n", f[i], ref.order.size(), ref.puts.size(),
                    ref.atomics.size(), ref.barriers.size(), st.instances_total, st.instances_drawn,
                    st.instances_culled, gets, st.guest_reads);

        Job base = j;
        const uint32_t alloc = j.l32(0x39BCC);
        char tag[96];
        {   /* First slab size: moves every flush and slab-chain boundary. */
            Tally t;
            for (uint32_t sz = 64; sz <= 0x4000; sz += 16) {
                j = base;
                const uint32_t c = j.rd32(alloc + 0x48);
                if (!c) break;
                j.wr32(alloc + 0x54 + (c - 1) * 8, sz);
                std::snprintf(tag, sizeof tag, "slab %u", sz);
                note(t, check(j, why), tag, why);
            }
            ok &= report("first-slab size sweep", t, 900);
        }
        {   /* Allocator shapes: list depth, second arena, exhaustion at each slab. */
            Tally t;
            for (uint32_t c = 0; c <= 6; ++c)
                for (uint32_t arena2 = 0; arena2 < 3; ++arena2)
                    for (uint32_t room = 0; room <= 0x14000; room += 0x1000) {
                        j = base;
                        j.wr32(alloc + 0x48, c);
                        for (uint32_t k = 0; k < c; ++k) {
                            j.wr32(alloc + 0x50 + k * 8, 0x41A00000u + k * 0x8000u);
                            j.wr32(alloc + 0x54 + k * 8, 0x1000u + k * 0x700u);
                        }
                        const uint32_t hi = j.rd32(alloc + 4);
                        j.wr32(alloc, room > 0x13000 ? j.rd32(alloc) : hi - room);
                        if (arena2) {
                            j.wr32(alloc + 0x1C, 0x41B00000u);
                            j.wr32(alloc + 0x18, 0x41B00000u - (arena2 == 1 ? 0x5000u : 0x20000u));
                        } else { j.wr32(alloc + 0x18, 0); j.wr32(alloc + 0x1C, 0); }
                        std::snprintf(tag, sizeof tag, "list %u arena2 %u room %X", c, arena2, room);
                        note(t, check(j, why), tag, why);
                    }
            ok &= report("allocator state sweep", t, 200);
        }
        {   /* Relocation: command memory, jump patch, pass data untouched. */
            Tally t;
            for (uint32_t d = 0x10000; d <= 0x200000; d += 0x10000) {
                j = base;
                put_be32(j.ls.data() + 0x39BDC, j.l32(0x39BDC) + d);
                j.wr32(alloc, j.rd32(alloc) - d); j.wr32(alloc + 4, j.rd32(alloc + 4) - d);
                for (uint32_t k = 0; k < j.rd32(alloc + 0x48); ++k)
                    j.wr32(alloc + 0x50 + k * 8, j.rd32(alloc + 0x50 + k * 8) + d);
                note(t, check(j, why), "rebase", why);
            }
            ok &= report("allocator/jump relocation", t, 30);
        }
        {   /* Instance chain length. */
            Tally t;
            const uint32_t ph = base.l32(0xC40), b0 = base.rd32(ph + 0xA4), b1 = base.rd32(b0 + 248);
            for (uint32_t c = 1; c <= 31; ++c) {
                j = base; j.wr32(b0 + 252, c); j.wr32(b0 + 248, 0); note(t, check(j, why), "block 0 only", why);
                if (b1 && c <= 13) { j = base; j.wr32(b1 + 252, c); note(t, check(j, why), "block 1 count", why); }
            }
            j = base; j.wr32(ph + 0xA4, 0); note(t, check(j, why), "header instance only", why);
            ok &= report("instance chain", t, 40);
        }
        {   /* Random rigid/scaled/degenerate instance matrices, view and projection: culling + math. */
            Tally t; uint32_t drawn = 0, culled = 0;
            auto mats = instance_matrices(base);
            for (int it = 0; it < 400; ++it) {
                j = base;
                const int mode = it % 5;
                auto rand_mat = [&](bool ls, uint32_t at) {
                    float ax = rndf(-3.2f, 3.2f), ay = rndf(-3.2f, 3.2f), sc = mode == 1 ? rndf(0.01f, 40.f) : 1.f;
                    float m[16] = { std::cos(ay) * sc, std::sin(ax) * std::sin(ay), -std::cos(ax) * std::sin(ay), 0,
                                    0, std::cos(ax) * sc, std::sin(ax), 0,
                                    std::sin(ay), -std::sin(ax) * std::cos(ay), std::cos(ax) * std::cos(ay) * sc, 0,
                                    rndf(-60, 60), rndf(-30, 30), rndf(-400, 60), 1 };
                    if (mode == 2) for (auto& v : m) v = rndf(-50, 50);
                    for (int k = 0; k < 16; ++k) {
                        if (ls) { uint32_t u; std::memcpy(&u, &m[k], 4); put_be32(j.ls.data() + at + k * 4, u); }
                        else j.wrf(at + k * 4, m[k]);
                    }
                };
                for (uint32_t ea : mats) if (mode != 3) rand_mat(false, ea);
                if (mode >= 3) { rand_mat(true, 0x39480); if (it & 1) rand_mat(true, 0x390C0); }
                W6CompileStats ms{};
                note(t, check(j, why, &ms), "matrices", why);
                drawn += ms.instances_drawn; culled += ms.instances_culled;
            }
            std::printf("    instances drawn %u culled %u\n", drawn, culled);
            ok &= report("random matrices and culling", t, 300) && drawn > 500 && culled > 500;
        }
        {   /* Camera/pass record values the output is built from. */
            Tally t;
            const uint32_t ph = base.l32(0xC40), cam = base.rd32(ph + 0x70), ov = base.rd32(ph + 0x9C);
            for (int it = 0; it < 300; ++it) {
                j = base;
                for (uint32_t o : {0x010u, 0x020u, 0x030u, 0x140u, 0x230u, 0x240u, 0x270u, 0x280u, 0x290u, 0x7A0u})
                    for (int k = 0; k < 4; ++k) j.wrf(cam + o + k * 4, rndf(-20, 20));
                for (int k = 0; k < 28; ++k) j.wrf(ov + 48 + 16 + k * 4, rndf(-3, 3));
                if (it & 1) j.wr32(ph + 0x30, j.rd32(ph + 0x30) ^ 0x00020000u);
                note(t, check(j, why), "camera", why);
            }
            ok &= report("camera and override values", t, 250);
        }
        {   /* The seen-this-view bits another SPU may have set. */
            Tally t;
            for (int it = 0; it < 200; ++it) {
                j = base;
                for (uint32_t k = 0; k < j.fx.ops.size(); ++k) {
                    const auto& o = j.fx.ops[k];
                    if (o.h.cmd == 0x40u && o.h.lsa == 0x29EA0u) {
                        const uint32_t w = (o.h.ea + 0x2E) & ~3u;
                        j.wr32(w, (j.rd32(w) & ~0xE000u) | (rnd() & 0xE000u));
                    }
                }
                note(t, check(j, why), "node bits", why);
            }
            ok &= report("node visibility bits", t, 150);
        }
    }
    if (!eligible) { std::printf("no eligible fixture\n"); ok = false; }
    std::printf("=== SUITE %s: %d eligible of %d ===\n", ok ? "PASS" : "FAIL", eligible, n);
    return ok ? 0 : 1;
}

/* fuzz <fixture> <start> <step> <count>: one input byte changed at a time. Positions cover
 * every byte the lifted job reads from memory and the entry local store; each has three edits.
 * One line per wrong result; a progress line first, so a reference crash is attributable. */
static int run_fuzz(char** a) {
    Job base;
    if (!load_job(a[0], base)) return 2;
    std::vector<std::pair<int, uint32_t>> pos;
    std::vector<uint32_t> pg;
    for (auto& kv : base.mem.pages) pg.push_back(kv.first);
    std::sort(pg.begin(), pg.end());
    for (uint32_t k : pg) for (uint32_t i = 0; i < 4096; ++i) if (base.mem.pages[k].valid[i]) pos.push_back({0, (k << 12) + i});
    for (uint32_t i = 0; i < 262144; ++i) {
        /* local store: the job's live quadwords and their surroundings, not the code */
        if ((i >= 0xC00 && i < 0xC80) || (i >= 0x273A0 && i < 0x29000) || (i >= 0x2C400 && i < 0x2C700) ||
            (i >= 0x38000 && i < 0x39CC0))
            pos.push_back({1, i});
    }
    const uint32_t total = (uint32_t)pos.size() * 3u;
    uint32_t at = (uint32_t)std::strtoul(a[1], nullptr, 10), step = (uint32_t)std::strtoul(a[2], nullptr, 10);
    uint32_t count = (uint32_t)std::strtoul(a[3], nullptr, 10);
    Tally t;
    std::string why;
    for (uint32_t done = 0; at < total && done < count; at += step, ++done) {
        Job j = base;
        const auto& p = pos[at / 3];
        const uint8_t x = at % 3 == 0 ? 0x01 : at % 3 == 1 ? 0x80 : (uint8_t)(0x5A ^ (at * 37u) | 2u);
        if (p.first == 0) j.mem.pages[p.second >> 12].data[p.second & 4095] ^= x;
        else j.ls[p.second] ^= x;
        EffectLog nat; W6CompileStats st{};
        std::printf("# %u\n", at); /* still the last line if native itself crashes */
        std::fflush(stdout);
        const W6Status rc = run_native(j, nat, st);
        if (rc != W6Status::kOk && rc != W6Status::kErrorAllocatorFailed && rc != W6Status::kErrorEffectSinkFailed) {
            t.declined++;
            bool clean = true;
            for (uint32_t e : nat.order) clean &= (e >> 24) == 'A' && !nat.atomics[e & 0xFFFFFFu].is_rmw;
            if (!clean) { t.wrong++; std::printf("W %u %s %05X declined after effects\n", at, p.first ? "LS" : "EA", p.second); }
            continue;
        }
        std::printf("@ %u %d %08X\n", at, p.first, p.second);
        std::fflush(stdout);
        const int r = check(j, why);
        (r == 0 ? t.exact : r == 2 ? t.wrong : t.ref)++;
        if (r >= 2) std::printf("%c %u %s %08X ^%02X %s\n", r == 2 ? 'W' : 'R', at, p.first ? "LS" : "EA", p.second, x, why.c_str());
    }
    std::printf("T %u %u %u %u %u\n", total, t.exact, t.declined, t.wrong, t.ref);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ref_init_images();
    if (!std::strcmp(argv[1], "fuzz") && argc >= 6) return run_fuzz(argv + 2);
    return run_suite(argc - 1, argv + 1);
}
'''


# The lifted-image glue (dispatch, register tables, hooks) is the replay oracle's own;
# only the MFC back end differs: sparse guest memory instead of a recorded transcript.
_GLUE_HEAD = w6_replay.HARNESS_C.split('/* Replay MFC state */')[0].replace(
    'void spu_stop(spu_context* ctx) { ctx->status = SPU_STATUS_STOPPED_BY_STOP; }',
    '#include <setjmp.h>' + chr(10) + 'static jmp_buf s_out;' + chr(10) + 
    'void spu_stop(spu_context* ctx) { (void)ctx; longjmp(s_out, 2); } /* the body halts itself */')
assert 's_out' in _GLUE_HEAD
REF_GLUE_C = _GLUE_HEAD + r'''
typedef int (*ref_read_fn)(void* user, uint32_t ea, void* dst, uint32_t size);
typedef void (*ref_put_fn)(void* user, uint32_t ea, uint32_t tag, const void* data, uint32_t size);
typedef void (*ref_atomic_fn)(void* user, uint32_t ea, uint32_t tag, int is_put, const uint8_t line[128]);
typedef void (*ref_barrier_fn)(void* user, uint32_t tag);

static void* s_user; static ref_read_fn s_rd; static ref_put_fn s_put;
static ref_atomic_fn s_atom; static ref_barrier_fn s_bar;
static uint32_t s_gets, s_err, s_cmds, s_dec_val = 0x7FFFFFFFu;

static void fail(spu_context* ctx, const char* what, uint32_t a, uint32_t b) {
    fprintf(stderr, "REF ERR: %s 0x%X 0x%X\n", what, a, b);
    (void)ctx; s_err = 1; longjmp(s_out, 1);
}
static uint32_t ls_be32(const uint8_t* ls, uint32_t addr) {
    uint32_t a = addr & 0x3FFFCu;
    return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a+1] << 16) | ((uint32_t)ls[a+2] << 8) | ls[a+3];
}
static void xfer(spu_context* ctx, int put, uint32_t lsa, uint32_t ea, uint32_t sz, uint32_t tag) {
    if (s_err) return;
    if (lsa + sz > 262144u) { fail(ctx, "LS wrap", lsa, sz); return; }
    if (put) { s_put(s_user, ea, tag, ctx->ls + lsa, sz); return; }
    s_gets++;
    if (!s_rd(s_user, ea, ctx->ls + lsa, sz)) fail(ctx, "GET outside captured input", ea, sz);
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
    default: fprintf(stderr, "REF FATAL: wrch %u\n", channel); exit(4);
    }
    if (++s_cmds > 400000u) fail(ctx, "runaway job", s_cmds, 0);
    uint32_t lsa = ctx->mfc_lsa & 0x3FFFFu, ea = ctx->mfc_eal, sz = ctx->mfc_size, tag = ctx->mfc_tag & 31u;
    switch (v) {
    case 0x20: case 0x21: case 0x22: xfer(ctx, 1, lsa, ea, sz, tag); return;
    case 0x40: case 0x41: case 0x42: xfer(ctx, 0, lsa, ea, sz, tag); return;
    case 0xD0: {
        uint32_t l = lsa & 0x3FF80u; ea &= ~127u;
        if (!s_rd(s_user, ea, ctx->ls + l, 128)) { fail(ctx, "GETLLAR outside captured input", ea, 128); return; }
        ctx->atomic_stat = 4u; s_atom(s_user, ea, tag, 0, ctx->ls + l); return; }
    case 0xB4:
        ctx->atomic_stat = 0u; s_atom(s_user, ea & ~127u, tag, 1, ctx->ls + (lsa & 0x3FF80u)); return;
    case 0x24: case 0x25: case 0x26: case 0x44: case 0x45: case 0x46: {
        uint32_t cur = lsa;
        for (uint32_t i = 0; i < sz / 8u && !s_err; ++i) {
            uint32_t sf = ls_be32(ctx->ls, (ea & 0x3FFFFu) + i * 8u);
            uint32_t el = ls_be32(ctx->ls, (ea & 0x3FFFFu) + i * 8u + 4u);
            uint32_t n = sf & 0x7FFFu;
            if (n) {
                xfer(ctx, v < 0x40u, ((cur & ~15u) | (el & 15u)) & 0x3FFFFu, el, n, tag);
                cur = ((cur & ~15u) + ((n + 15u) & ~15u)) & 0x3FFFFu;
            }
            if (sf >> 31) break;
        }
        return; }
    case 0xC0: case 0xC8: case 0xCC: s_bar(s_user, tag); return;
    default: fprintf(stderr, "REF FATAL: MFC_Cmd 0x%X\n", v); exit(4);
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
    default: fprintf(stderr, "REF FATAL: rdch %u\n", channel); exit(4);
    }
    return r;
}
uint32_t spu_rchcnt(spu_context* ctx, uint32_t channel) {
    (void)ctx;
    if (channel == MFC_WrTagUpdate || channel == MFC_RdTagStat || channel == MFC_RdAtomicStat) return 1u;
    fprintf(stderr, "REF FATAL: rchcnt %u\n", channel); exit(4);
}

void ref_init_images(void) {
    s_reg_phase = 0; gt5p_wwsjob_spu_recomp_register();
    s_reg_phase = 1; gt5p_b0173BF00_spu_recomp_register();
}

int ref_run_job(const uint8_t* init_ls, const uint8_t* init_gpr,
                uint32_t image_id, uint32_t int_enable, uint32_t event_mask,
                void* user, ref_read_fn rd, ref_put_fn put, ref_atomic_fn atom,
                ref_barrier_fn bar, uint32_t* out_gets) {
    static spu_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ls = ctx.ls_store;
    memcpy(ctx.ls_store, init_ls, 262144);
    memcpy(ctx.gpr, init_gpr, 2048);
    ctx.pc = 0x31B0u;
    ctx.image_id = (int32_t)image_id;
    ctx.int_enable = int_enable;
    ctx.event_mask = event_mask;
    ctx.status = SPU_STATUS_RUNNING;
    s_user = user; s_rd = rd; s_put = put; s_atom = atom; s_bar = bar;
    s_gets = s_err = s_cmds = 0; s_replay_done = 0; s_dec_val = 0x7FFFFFFFu;
    g_spu_trampoline_fn = lookup_fn(ctx.pc);
    if (setjmp(s_out)) { g_spu_trampoline_fn = NULL; return 0; }
    while (!s_replay_done && ctx.status == SPU_STATUS_RUNNING) {
        spu_fn fn = g_spu_trampoline_fn ? g_spu_trampoline_fn : lookup_fn(ctx.pc);
        g_spu_trampoline_fn = NULL;
        if (!fn) { fail(&ctx, "missing fn", ctx.pc, 0); break; }
        fn(&ctx);
    }
    if (out_gets) *out_gets = s_gets;
    return s_replay_done && !s_err;
}
'''


def find_clang() -> str:
    for p in [
        r"C:\Program Files\LLVM\bin\clang.exe",
        r"C:\Program Files (x86)\LLVM\bin\clang.exe",
    ]:
        if os.path.exists(p):
            return p
    return "clang"


def find_vs_vcvars() -> str:
    for base in [
        r"C:\Program Files\Microsoft Visual Studio\2022\Community",
        r"C:\Program Files\Microsoft Visual Studio\2022\BuildTools",
        r"C:\Program Files\Microsoft Visual Studio\2022\Professional",
        r"C:\Program Files\Microsoft Visual Studio\2022\Enterprise",
        r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools",
    ]:
        vc = os.path.join(base, r"VC\Auxiliary\Build\vcvars64.bat")
        if os.path.exists(vc):
            return vc
    return ""


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("fixtures", nargs="+", help="Fixture files or directories")
    ap.add_argument("--timeout", type=int, default=600)
    ap.add_argument("--fuzz", type=int, default=0, metavar="N", help="also mutate every Nth input byte edit (1 = all)")
    ap.add_argument("--fuzz-anyway", action="store_true", help="fuzz even when the suite fails")
    args = ap.parse_args()

    files: list[str] = []
    for p in args.fixtures:
        pp = pathlib.Path(p)
        if pp.is_dir():
            files.extend(str(x) for x in sorted(pp.glob("w6_job_*.bin")))
        else:
            files.append(str(pp))
    if not files:
        print("No fixture files found.", file=sys.stderr)
        return 2

    clang = find_clang()
    vcvars = find_vs_vcvars()

    with tempfile.TemporaryDirectory(prefix="native_w6_") as td:
        tdir = pathlib.Path(td)
        harness_cpp = tdir / "harness.cpp"
        harness_cpp.write_text(HARNESS_CPP, encoding="utf-8")
        ref_glue_c = tdir / "ref_glue.c"
        ref_glue_c.write_text(REF_GLUE_C, encoding="utf-8")
        out_exe = tdir / "native_w6_test.exe"

        # Same include layout as the replay oracle's build.
        inc = " ".join(f'-I"{d}"' for d in (
            RUNTIME / "runtime" / "spu", RUNTIME / "include",
            RUNTIME / "runtime" / "ppu", REPO / "src"))
        build_bat = tdir / "build.cmd"
        lines = ["@echo off", f'call "{vcvars}" >nul 2>&1']
        ref = "-O2 -msse4.1 -w -std=c17 -DNDEBUG -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES"
        for src, obj, fl in (
                (NATIVE_W6_CPP, "native_w6.obj", "-std=c++17 -O2 -msse4.1 -mfma -ffp-contract=off -Wall -Wextra"),
                (harness_cpp, "harness.obj", "-std=c++17 -O2 -w"),
                (ref_glue_c, "ref_glue.obj", ref),
                (LIFTED_W6, "w6_ref.obj", ref),
                (LIFTED_WWS, "wws_ref.obj", ref)):
            lines.append(f'"{clang}" {fl} -D_CRT_SECURE_NO_WARNINGS {inc} -c "{src}" -o "{tdir / obj}" || exit /b 1')
        objs = " ".join(f'"{tdir / o}"' for o in (
            "native_w6.obj", "harness.obj", "ref_glue.obj", "w6_ref.obj", "wws_ref.obj"))
        lines.append(f'"{clang}" -o "{out_exe}" {objs} || exit /b 1')
        build_bat.write_text("\r\n".join(lines) + "\r\n", encoding="utf-8")

        print("Compiling native_w6 + lifted b0173BF00/wwsjob differential harness...")
        r = subprocess.run(["cmd", "/c", str(build_bat)], capture_output=True, text=True)
        if r.returncode != 0:
            print("BUILD FAILED:\n", r.stdout, r.stderr, file=sys.stderr)
            return 2

        print(f"Running differential suite on {len(files)} fixture(s)...", flush=True)
        rc = subprocess.run([str(out_exe)] + files, timeout=args.timeout).returncode
        if args.fuzz and (rc == 0 or args.fuzz_anyway):
            rc = fuzz(out_exe, files, args.fuzz)
        return rc


def fuzz(exe: pathlib.Path, files: list[str], stride: int) -> int:
    """Byte mutations over every input, `stride` apart (1 = all), in worker processes: a
    reference crash or hang on an accepted input is counted and skipped past."""
    import concurrent.futures as cf
    workers = max(2, (os.cpu_count() or 4) - 4)
    bad, totals = 0, [0, 0, 0, 0]
    for f in files:
        probe = subprocess.run([str(exe), f], capture_output=True, text=True, timeout=300)
        if "[EXACT]" not in probe.stdout:
            continue

        def worker(w: int):
            at, out, crashes = w * stride, [], []
            tot = [0, 0, 0, 0]
            while True:
                try:
                    r = subprocess.run([str(exe), "fuzz", f, str(at), str(stride * workers), "400"],
                                       capture_output=True, text=True, timeout=60)
                    text, done = r.stdout, r.returncode == 0
                except subprocess.TimeoutExpired as e:
                    text, done = (e.stdout or b"").decode() if isinstance(e.stdout, bytes) else (e.stdout or ""), False
                lines = text.splitlines()
                out += [x for x in lines if x[:2] in ("W ", "R ")]
                if done:
                    t = lines[-1].split()
                    for k in range(4):
                        tot[k] += int(t[2 + k])
                    at += stride * workers * 400
                    if at >= int(t[1]):
                        return out, crashes, tot
                else:
                    last = [x for x in lines if x[:1] in "@#"]
                    if not last:
                        return out + ["W worker failed to start"], crashes, tot
                    if last[-1].startswith("#"):
                        out.append(f"W {last[-1][2:]} native crash or hang")
                    else:
                        crashes.append(last[-1])
                    at = int(last[-1].split()[1]) + stride * workers

        with cf.ThreadPoolExecutor(workers) as ex:
            for out, crashes, tot in ex.map(worker, range(workers)):
                for line in out:
                    print("   ", line)
                for c in crashes:
                    print("    reference crash/hang:", c)
                totals = [x + y for x, y in zip(totals, tot)]
                bad += sum(1 for x in out if x.startswith("W"))
                totals[3] += len(crashes)
    ok = bad == 0 and totals[0] > 0
    print(f"[{'PASS' if ok else 'FAIL'}] byte mutations: exact={totals[0]} declined={totals[1]} "
          f"wrong={bad} reference_failed={totals[3]}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
