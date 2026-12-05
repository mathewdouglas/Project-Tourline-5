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

/* C bridge (ref_glue.c): the whole lifted job, optionally with 0x5158 replaced. */
extern "C" {
struct JobHooks {
    void* user;
    int  (*rd)(void*, uint32_t ea, void* dst, uint32_t size);
    void (*wr)(void*, uint32_t ea, const void* src, uint32_t size);
    void (*tick)(void*);                                        /* before each command with an effect */
    void (*log)(void*, int kind, uint32_t ea, uint32_t tag, uint32_t size, const uint8_t* data, int ok);
    int  (*pass)(void*, uint8_t* ls, uint32_t pass_ea, uint32_t model_ls, uint32_t* tag); /* 0 not taken, 1 done, 2 stop */
    void (*leave)(void*, uint8_t* ls);                          /* at the lifted pass's return, after it was recorded */
};
struct JobResult {
    int done, pass_rc;
    uint32_t gets, lists, int_enable, event_mask, event_status, latch, resv_ea, resv_valid;
    uint32_t tag_status;
    uint8_t exit_ls[262144], exit_gpr[2048], end_ls[262144], end_gpr[2048];
};
void ref_init_images(void);
void ref_run_job(const uint8_t* ls, const uint8_t* gpr, uint32_t image_id, uint32_t int_enable, uint32_t event_mask,
                 const JobHooks* h, JobResult* out);
int  ref_mfc(uint32_t cmd, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t tag);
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
 * One ordered log for both runs, over one evolving memory. Writers scripted by
 * command ordinal stand in for other processors.
 * -------------------------------------------------------------------------- */
static uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}

enum Kind { kGetllar = 'L', kPutllc = 'C', kPut = 'P', kBarrier = 'B' };
struct Event {
    int kind = 0, ok = 1;
    uint32_t ea = 0, tag = 0, size = 0;
    std::vector<uint8_t> data;
};
struct Writer { uint32_t at, ea; std::vector<uint8_t> bytes; };

struct Run {
    std::vector<Event> ev;
    SparseGuestMem mem;
    const std::vector<Writer>* writers = nullptr;
    uint32_t ordinal = 0;
    bool use_native = false, stop_on_decline = false;
    W6Status rc = W6Status::kDeclinedNotMdl3;
    W6CompileStats st{};
    W6PassEntry entry{};
    JobResult res{};
    size_t events_at_pass = 0, events_after_pass = 0;
    uint32_t poison = 0;                       /* a quadword changed at the lifted pass's return */
    std::vector<uint8_t> entry_ls;
};

struct Reader : W6GuestMem {
    SparseGuestMem& m;
    explicit Reader(SparseGuestMem& mm) : m(mm) {}
    bool read(uint32_t ea, void* dst, uint32_t n) override { return m.read(ea, dst, n); }
};
struct Sink : W6EffectSink {
    bool getllar(uint32_t lsa, uint32_t ea, uint32_t tag) override { return ref_mfc(0xD0, lsa, ea, 0, tag) >= 0; }
    int  putllc(uint32_t lsa, uint32_t ea, uint32_t tag) override {
        const int r = ref_mfc(0xB4, lsa, ea, 0, tag);
        return r < 0 ? -1 : r == 0 ? 1 : 0;
    }
    bool put(uint32_t lsa, uint32_t ea, uint32_t n, uint32_t tag) override { return ref_mfc(0x20, lsa, ea, n, tag) >= 0; }
};

static int  h_rd(void* u, uint32_t ea, void* d, uint32_t n) { return ((Run*)u)->mem.read(ea, d, n); }
static void h_wr(void* u, uint32_t ea, const void* d, uint32_t n) { ((Run*)u)->mem.write_region(ea, d, n); }
static void h_tick(void* u) {
    Run* r = (Run*)u;
    if (r->writers)
        for (const auto& w : *r->writers)
            if (w.at == r->ordinal) r->mem.write_region(w.ea, w.bytes.data(), (uint32_t)w.bytes.size());
    r->ordinal++;
}
static void h_log(void* u, int kind, uint32_t ea, uint32_t tag, uint32_t size, const uint8_t* data, int ok) {
    Event e;
    e.kind = kind; e.ea = ea; e.tag = tag; e.size = size; e.ok = ok;
    if (data) e.data.assign(data, data + size);
    ((Run*)u)->ev.push_back(std::move(e));
}
static void h_leave(void* u, uint8_t* ls) {
    Run* r = (Run*)u;
    if (r->poison) for (uint32_t i = 0; i < 16; ++i) ls[r->poison + i] ^= 0x5A;
}
static int h_pass(void* u, uint8_t* ls, uint32_t pass_ea, uint32_t model_ls, uint32_t* tag) {
    Run* r = (Run*)u;
    r->entry = W6PassEntry{pass_ea, model_ls, *tag};
    r->events_at_pass = r->ev.size();
    r->entry_ls.assign(ls, ls + 262144);
    if (!r->use_native) return 0;
    W6PassEntry en{pass_ea, model_ls, *tag};
    Reader rd(r->mem);
    Sink sink;
    static uint8_t before[262144];
    std::memcpy(before, ls, sizeof before);
    r->rc = gt5p_native_w6_pass(ls, en, rd, sink, &r->st);
    r->events_after_pass = r->ev.size();
    *tag = en.mfc_tag;
    if (r->rc == W6Status::kOk) return 1;
    if (r->st.effects_started) return 2;
    /* a decline must have touched nothing */
    if (std::memcmp(before, ls, sizeof before) != 0 || r->ev.size() != r->events_at_pass) { r->rc = W6Status::kErrorEffectSinkFailed; return 2; }
    return r->stop_on_decline ? 2 : 0;
}

struct Job {
    FixtureData fx;
    SparseGuestMem mem;
    std::vector<uint8_t> ls;
    std::vector<Writer> writers;
    /* Every IO-table entry the capture does not hold, as a plain mapping. */
    void fill_io_table() {
        const uint32_t tab = l32(0x39BD4);
        for (uint32_t e = 0; e < 4096; ++e) {
            uint8_t b[2];
            if (!mem.read(tab + e * 2, b, 2)) { b[0] = uint8_t((e & 0xFFF) >> 8); b[1] = uint8_t(e); mem.write_region(tab + e * 2, b, 2); }
        }
        for (uint32_t a = tab & ~127u; a < ((tab + 8192 + 127) & ~127u); ++a) { uint8_t z = 0; if (!mem.read(a, &z, 1)) mem.write_region(a, &z, 1); }
    }
    uint32_t rd32(uint32_t ea) { uint8_t b[4]; if (!mem.read(ea, b, 4)) return 0; return be32(b); }
    void wr32(uint32_t ea, uint32_t v) { uint8_t b[4]; put_be32(b, v); mem.write_region(ea, b, 4); }
    void wrf(uint32_t ea, float f) { uint32_t u; std::memcpy(&u, &f, 4); wr32(ea, u); }
    uint32_t l32(uint32_t a) { return be32(ls.data() + a); }
    void write_at(uint32_t ordinal, uint32_t ea, uint32_t v) { Writer w; w.at = ordinal; w.ea = ea; w.bytes.resize(4); put_be32(w.bytes.data(), v); writers.push_back(w); }
};

static bool load_job(const char* path, Job& j) {
    if (!load_fixture(path, j.fx)) return false;
    j.mem = build_input_mem(j.fx);
    j.ls = j.fx.init_ls;
    return true;
}

static void execute(const Job& j, bool native, Run& r) {
    r.ev.clear();
    r.mem = j.mem;
    r.writers = j.writers.empty() ? nullptr : &j.writers;
    r.ordinal = 0;
    r.use_native = native;
    r.rc = W6Status::kDeclinedNotMdl3;
    r.st = W6CompileStats{};
    JobHooks h{&r, h_rd, h_wr, h_tick, h_log, h_pass, h_leave};
    ref_run_job(j.ls.data(), j.fx.init_gpr.data(), j.fx.hdr.init_image_id, j.fx.hdr.init_int_enable,
                j.fx.hdr.init_event_mask, &h, &r.res);
}

static bool same_event(const Event& a, const Event& b) {
    return a.kind == b.kind && a.ea == b.ea && a.tag == b.tag && a.size == b.size && a.ok == b.ok && a.data == b.data;
}
static std::string describe(const Event& a, const Event& b, size_t i) {
    char t[256];
    size_t k = 0;
    while (k < a.data.size() && k < b.data.size() && a.data[k] == b.data[k]) ++k;
    std::snprintf(t, sizeof t, "event %zu: ref %c %08X[%u] tag %u ok %d, native %c %08X[%u] tag %u ok %d, first byte 0x%zX", i,
                  a.kind, a.ea, a.size, a.tag, a.ok, b.kind, b.ea, b.size, b.tag, b.ok, k);
    return t;
}
static bool same_events(const Run& r, const Run& n, size_t limit, std::string& why) {
    for (size_t i = 0; i < limit && i < r.ev.size() && i < n.ev.size(); ++i)
        if (!same_event(r.ev[i], n.ev[i])) { why = describe(r.ev[i], n.ev[i], i); return false; }
    if (limit > r.ev.size() || limit > n.ev.size()) {
        if (r.ev.size() != n.ev.size()) { why = "event count " + std::to_string(r.ev.size()) + " / " + std::to_string(n.ev.size()); return false; }
    }
    return true;
}

/* Local store live across the pass's return, found by poisoning each word of the
 * lifted run there: context, stream record, tags and masks, IO cache, the stream
 * buffers, and the tag variable. Saved frames are covered by the stack range. */
struct Span { uint32_t lo, hi; };
static const Span kLiveOut[] = {
    {0x27378, 0x27388}, {0x273A0, 0x273B0}, {0x38000, 0x3800C}, {0x39BC0, 0x39C30}, {0x39C80, 0x3A000},
    {0x3AE00, 0x3BE00}, {0x3F8D0, 0x3F9B0},
};
/* What the list pass's matrix update leaves behind (not read again by the job; see the live-out test). */
static const Span kMatrixState[] = { {0x38010, 0x38014}, {0x39400, 0x39440}, {0x39A80, 0x39AC0}, {0x39B00, 0x39B90} };
static bool same_matrix_state(const Run& r, const Run& n, std::string& why) {
    char t[160];
    for (const auto& sp : kMatrixState)
        for (uint32_t a = sp.lo; a < sp.hi; ++a)
            if (r.res.exit_ls[a] != n.res.exit_ls[a]) {
                std::snprintf(t, sizeof t, "exit matrix state %05X: ref %02X native %02X", a, r.res.exit_ls[a], n.res.exit_ls[a]);
                why = t;
                return false;
            }
    return true;
}
static bool same_handoff(const Run& r, const Run& n, std::string& why) {
    char t[160];
    for (const auto& sp : kLiveOut)
        for (uint32_t a = sp.lo; a < sp.hi; ++a)
            if (r.res.exit_ls[a] != n.res.exit_ls[a]) {
                /* bytes of the stream buffers past the write position are never read again unless flushed */
                std::snprintf(t, sizeof t, "exit local store %05X: ref %02X native %02X", a, r.res.exit_ls[a], n.res.exit_ls[a]);
                why = t;
                return false;
            }
    for (int g = 0; g < 128; ++g)
        if ((g == 1 || g >= 80) && std::memcmp(r.res.exit_gpr + g * 16, n.res.exit_gpr + g * 16, 16)) {
            std::snprintf(t, sizeof t, "exit register %d", g); why = t; return false;
        }
    if (r.res.int_enable != n.res.int_enable || r.res.event_mask != n.res.event_mask || r.res.event_status != n.res.event_status ||
        r.res.latch != n.res.latch || r.res.resv_valid != n.res.resv_valid ||
        (r.res.resv_valid && r.res.resv_ea != n.res.resv_ea) || r.res.lists != n.res.lists) {
        std::snprintf(t, sizeof t, "exit control: int %u/%u mask %X/%X status %X/%X tag %u/%u reservation %u:%08X/%u:%08X",
                      r.res.int_enable, n.res.int_enable, r.res.event_mask, n.res.event_mask, r.res.event_status, n.res.event_status,
                      r.res.latch, n.res.latch, r.res.resv_valid, r.res.resv_ea, n.res.resv_valid, n.res.resv_ea);
        why = t;
        return false;
    }
    /* manager hand-off at wwsjob 0x3298 */
    for (uint32_t a = 0; a < 0x4000; ++a)
        if (r.res.end_ls[a] != n.res.end_ls[a] && !(a >= 0x80 && a < 0x100)) {
            std::snprintf(t, sizeof t, "manager local store %05X: ref %02X native %02X", a, r.res.end_ls[a], n.res.end_ls[a]);
            why = t;
            return false;
        }
    for (int g = 0; g < 128; ++g)
        if ((g == 1 || g >= 80) && std::memcmp(r.res.end_gpr + g * 16, n.res.end_gpr + g * 16, 16)) {
            std::snprintf(t, sizeof t, "hand-off register %d", g); why = t; return false;
        }
    return true;
}

enum Verdict { kExact, kDeclined, kWrong, kRefFailed, kTerminal, kInputChanged };
static int check(const Job& j, std::string& why, W6CompileStats* out = nullptr, Run* keep_ref = nullptr) {
    static Run ref, nat;
    execute(j, false, ref);
    execute(j, true, nat);
    if (out) *out = nat.st;
    if (keep_ref) *keep_ref = ref;
    if (nat.st.effects_started && nat.rc != W6Status::kOk) {
        why = gt5p_native_w6_status_str(nat.rc);
        /* No way back: not parity. What was done must still be a prefix of the reference. */
        std::string w;
        if (!same_events(ref, nat, std::min(ref.ev.size(), nat.ev.size()), w)) { why += " after a different prefix: " + w; return kWrong; }
        return nat.rc == W6Status::kErrorInputChanged ? kInputChanged : kTerminal;
    }
    if (!ref.res.done) {
        if (nat.rc == W6Status::kOk && nat.res.done) { why = "reference failed, native finished"; return kRefFailed; }
        why = "reference failed";
        return kRefFailed;
    }
    if (!nat.res.done) { why = std::string("native run did not finish: ") + gt5p_native_w6_status_str(nat.rc); return kWrong; }
    if (!same_events(ref, nat, (size_t)-1, why) || !same_handoff(ref, nat, why)) return kWrong;
    if (nat.rc != W6Status::kOk) { why = gt5p_native_w6_status_str(nat.rc); return kDeclined; }
    uint8_t fl[2];
    if (nat.mem.read(nat.entry.pass_ea + 0xA0u, fl, 2) && fl[0] == 0x04 && fl[1] == 0x53 && !same_matrix_state(ref, nat, why)) return kWrong;
    return kExact;
}

struct Tally { uint32_t n[6] = {}; };
static void note(Tally& t, int v, const char* what, const std::string& why) {
    t.n[v]++;
    if (v == kWrong && t.n[kWrong] <= 5) std::printf("    WRONG %s: %s\n", what, why.c_str());
}
static bool report(const char* name, const Tally& t, uint32_t min_exact) {
    const bool ok = t.n[kWrong] == 0 && t.n[kExact] >= min_exact;
    std::printf("[%s] %s: exact %u, declined %u, wrong %u; not parity: terminal %u, input changed %u, reference failed %u\n",
                ok ? "PASS" : "FAIL", name, t.n[kExact], t.n[kDeclined], t.n[kWrong], t.n[kTerminal], t.n[kInputChanged], t.n[kRefFailed]);
    return ok;
}

static uint32_t s_rng = 12345;
static uint32_t rnd() { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }
static float rndf(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

static std::vector<uint32_t> instance_matrices(Job& j, uint32_t ph) {
    const uint32_t ov = j.rd32(ph + 0x9C);
    uint32_t n = 0;
    for (int i = 0; i < 6; ++i) for (uint32_t b = j.rd32(ov + i * 4); b; b &= b - 1) n++;
    std::vector<uint32_t> v{ov + 48 + n * 16};
    for (uint32_t blk = j.rd32(ph + 0xA4); blk; blk = j.rd32(blk + 248))
        for (uint32_t i = 0, c = j.rd32(blk + 252); i < c; ++i) v.push_back(j.rd32(blk + i * 8));
    return v;
}
static std::vector<uint32_t> nodes_of(Job& j) {
    std::vector<uint32_t> v;
    for (const auto& o : j.fx.ops)
        if (o.h.cmd == 0x40u && o.h.lsa == 0x29EA0u && std::find(v.begin(), v.end(), o.h.ea) == v.end()) v.push_back(o.h.ea);
    return v;
}

static bool oracle_self_test(const Job& base) {
    /* The comparison must notice each kind of difference. */
    static Run a, b;
    execute(base, false, a);
    bool ok = true;
    std::string why;
    auto expect = [&](const char* n, bool differs) { if (!differs) { std::printf("[FAIL] oracle misses %s\n", n); ok = false; } };
    auto first = [&](int kind) { for (size_t i = 0; i < b.ev.size(); ++i) if (b.ev[i].kind == kind) return i; return (size_t)0; };
    b = a; b.ev[first(kPutllc)].tag ^= 1; expect("a lock-line tag", !same_events(a, b, (size_t)-1, why));
    b = a; b.ev[first(kPut)].tag ^= 1; expect("a PUT tag", !same_events(a, b, (size_t)-1, why));
    b = a; b.ev[first(kPut)].data[5] ^= 1; expect("a PUT byte", !same_events(a, b, (size_t)-1, why));
    b = a; b.ev[first(kPutllc)].data[99] ^= 1; expect("a lock-line byte", !same_events(a, b, (size_t)-1, why));
    b = a; b.ev[first(kPutllc)].ok ^= 1; expect("a lock-line outcome", !same_events(a, b, (size_t)-1, why));
    b = a; std::swap(b.ev[first(kPut)], b.ev[first(kPut) + 1]); expect("event order", !same_events(a, b, (size_t)-1, why));
    b = a; b.ev.pop_back(); expect("a missing event", !same_events(a, b, (size_t)-1, why));
    b = a; b.res.exit_ls[0x38008] ^= 1; expect("the stream position", !same_handoff(a, b, why));
    b = a; b.res.exit_ls[0x39C20] ^= 1; expect("a resource mask", !same_handoff(a, b, why));
    b = a; b.res.exit_gpr[90 * 16] ^= 1; expect("a saved register", !same_handoff(a, b, why));
    b = a; b.res.latch ^= 1; expect("the tag channel", !same_handoff(a, b, why));
    b = a; b.res.end_ls[0x1290] ^= 1; expect("the manager tag mask", !same_handoff(a, b, why));
    b = a; b.res.resv_valid ^= 1; expect("the reservation", !same_handoff(a, b, why));
    std::printf("[%s] oracle self-test: 13 planted differences\n", ok ? "PASS" : "FAIL");
    return ok;
}

/* ---- node-list pass: what its own inputs can vary ---- */
struct ListPass { uint32_t ph, cam, rec, list, count; };
static ListPass list_pass_of(Job& j, uint32_t ph) {
    const uint32_t rec = j.rd32(ph + 0x9C);
    return {ph, j.rd32(ph + 0x70), rec, j.rd32(rec), j.rd32(rec + 0x50)};
}
static std::vector<uint32_t> reads_at(const Job& j, uint32_t lsa, uint32_t size) {
    std::vector<uint32_t> v;
    for (const auto& o : j.fx.ops)
        if (o.h.cmd == 0x40u && o.h.lsa == lsa && o.h.size == size && std::find(v.begin(), v.end(), o.h.ea) == v.end()) v.push_back(o.h.ea);
    return v;
}
static bool run_matrix_suite(const Job& base) {
    /* The product cache (0x39400, stale bit 0x39A8C.4) and the register binding (0x39A88, 0x39B00..0x39B2C, 0x38010).
     * The cache never equals the product of the sources here, so using either for the other is visible. */
    bool ok = true;
    Job j = base;
    std::string why;
    char tag[96];
    auto pf = [&](uint32_t at, float f) { uint32_t u; std::memcpy(&u, &f, 4); put_be32(j.ls.data() + at, u); };
    auto gf = [&](uint32_t at) { uint32_t u = base.ls.empty() ? 0 : be32(base.ls.data() + at); float f; std::memcpy(&f, &u, 4); return f; };
    float prod[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += gf(0x388C0 + (r * 4 + k) * 4) * gf(0x390C0 + (k * 4 + c) * 4);
            prod[r * 4 + c] = v;
        }
    /* a usable cache that is not the product: scaled, or jittered, so culling still keeps captured nodes */
    auto cache = [&](int mode) {
        for (int i = 0; i < 16; ++i)
            pf(0x39400 + i * 4, mode == 0 ? prod[i] * 1.001f : mode == 1 ? prod[i] * (1.0f + rndf(-0.02f, 0.02f)) : mode == 2 ? rndf(-30, 30) : prod[i] * -1.0f);
    };
    auto put8 = [&](uint32_t at, uint8_t v) { j.ls[at] = v; };
    auto stale = [&](bool on) { put_be32(j.ls.data() + 0x39A8C, (j.l32(0x39A8C) & ~0x10u) | (on ? 0x10u : 0u)); };
    {
        Tally t; uint32_t drawn[2] = {};
        for (int it = 0; it < 400; ++it) {
            j = base;
            cache(it % 4); stale(it & 1);
            if (it & 8) for (int i = 0; i < 16; ++i) pf(0x388C0 + i * 4, gf(0x388C0 + i * 4) * (1.0f + rndf(-0.02f, 0.02f)));  /* each source alone */
            if (it & 16) for (int i = 0; i < 16; ++i) pf(0x390C0 + i * 4, gf(0x390C0 + i * 4) * (1.0f + rndf(-0.02f, 0.02f)));
            W6CompileStats ms{};
            std::snprintf(tag, sizeof tag, "cache mode %d stale %d", it % 4, it & 1);
            note(t, check(j, why, &ms), tag, why);
            drawn[it & 1] += ms.instances_drawn;
        }
        std::printf("    submeshes drawn from the cache %u, from the sources %u\n", drawn[0], drawn[1]);
        ok &= report("product cache: stale and clean, against different sources", t, 150) && drawn[0] > 100 && drawn[1] > 100;
    }
    {   /* Every combination of what decides the register update, and every set of context groups. */
        Tally t;
        for (uint32_t m = 0; m < 1024; ++m) {
            j = base;
            cache(1); stale(m & 1);
            put_be32(j.ls.data() + 0x39A88, (j.l32(0x39A88) & 0x0000FFFFu) | ((m & 2) ? 0x00100000u : 0xA5E20000u & ~0x00100000u));
            put_be32(j.ls.data() + 0x39B04, (m & 4) ? 0xFFFFFFFFu : 0xFFFFFFEFu);
            put_be32(j.ls.data() + 0x39B00, rnd());
            put_be32(j.ls.data() + 0x39B08, (m & 8) ? 1u : 0u);
            put8(0x39B0C, (m & 16) ? 4 : 9);
            put8(0x39B2C, (m & 32) ? 4 : (m & 64) ? 0xFF : 9);
            put_be32(j.ls.data() + 0x38010, (m & 128) ? 0x3Fu : (m & 256) ? 0u : (m & 512) ? 1u : 0x3Eu);
            std::snprintf(tag, sizeof tag, "binding state %03X", m);
            note(t, check(j, why), tag, why);
        }
        for (uint32_t g = 0; g < 64; ++g)
            for (uint32_t clean = 0; clean < 2; ++clean) {
                j = base; put_be32(j.ls.data() + 0x38010, g);
                if (clean) { put_be32(j.ls.data() + 0x39B08, 1); put8(0x39B0C, 4); put8(0x39B2C, 4); put_be32(j.ls.data() + 0x39B04, 0); put_be32(j.ls.data() + 0x39A88, 0x1FB2); }
                std::snprintf(tag, sizeof tag, "groups %02X clean %u", g, clean);
                note(t, check(j, why), tag, why);
            }
        ok &= report("register binding and context groups", t, 800);
    }
    {   /* Bytes the decode says do not matter, and other registers active (must decline). */
        Tally t, u;
        for (int it = 0; it < 300; ++it) {
            j = base; cache(1); stale(it & 1);
            put_be32(j.ls.data() + 0x39A88, (j.l32(0x39A88) & 0xFFFF0000u) | (rnd() & 0xFFFFu));
            put_be32(j.ls.data() + 0x39A8C, (rnd() & ~0x10u) | ((it & 1) ? 0x10u : 0u));
            for (uint32_t a = 0x39A90; a < 0x39AC0; a += 4) put_be32(j.ls.data() + a, rnd());
            for (uint32_t a = 0x39B0D; a < 0x39B2C; ++a) put8(a, uint8_t(rnd()));
            for (uint32_t a = 0x39B2D; a < 0x39B90; ++a) put8(a, uint8_t(rnd()));
            for (uint32_t a = 0x39440; a < 0x39A40; a += 4) put_be32(j.ls.data() + a, rnd()); /* the other cached matrices */
            note(t, check(j, why), "don't-care bytes", why);
            j = base; put_be32(j.ls.data() + 0x39B08, 1u | (2u << (rnd() % 31u)));
            u.n[check(j, why)]++;
        }
        ok &= report("state the pass does not read", t, 200);
        ok &= report("another active register declines", u, 0) && u.n[kDeclined] == 300;
    }
    {   /* Special values, in the sources and in the cache. Everything the comparison covers, NaN payloads included. */
        static const uint32_t sp[] = {0x7FC00000u, 0xFFC00000u, 0x7F812345u, 0x7FFFFFFFu, 0x7F800000u, 0xFF800000u, 0x80000000u, 0x00000000u,
                                      0x00000001u, 0x807FFFFFu, 0x00800000u, 0x7F7FFFFFu, 0xFF7FFFFFu};
        Tally t;
        for (int it = 0; it < 1200; ++it) {
            j = base;
            const bool s = (it & 1) != 0;
            cache(1); stale(s);
            for (int k = 0, n = 1 + it % 4; k < n; ++k) {
                const uint32_t at = s ? ((rnd() & 1) ? 0x388C0u : 0x390C0u) : 0x39400u;
                put_be32(j.ls.data() + at + (rnd() & 15u) * 4u, sp[rnd() % (sizeof sp / 4)]);
            }
            std::snprintf(tag, sizeof tag, "special values %d stale %d", it, s);
            note(t, check(j, why), tag, why);
        }
        ok &= report("NaN, infinity, signed zero, denormal and largest values", t, 300);
    }
    {   /* Live-outs: change each quadword the lifted pass wrote and this comparison does not cover, at its return. */
        static Run a, b;
        a.poison = b.poison = 0;
        execute(base, false, a);
        uint32_t tried = 0, live = 0;
        for (uint32_t q = 0; q < 262144; q += 16) {
            bool covered = q >= 0x80 && q < 0x100;
            for (const auto& s : kLiveOut) covered |= q + 16 > s.lo && q < s.hi;
            if (covered || !std::memcmp(a.entry_ls.data() + q, a.res.exit_ls + q, 16)) continue;
            b.poison = q;
            execute(base, false, b);
            std::string w;
            tried++;
            /* the poisoned words themselves are inside the recorded exit only for later runs */
            if (!b.res.done || !same_events(a, b, (size_t)-1, w) || !same_handoff(a, b, w)) { live++; if (live <= 5) std::printf("    LIVE-OUT %05X: %s\n", q, w.c_str()); }
        }
        b.poison = 0;
        std::printf("[%s] live-outs: %u quadwords the pass wrote outside the compared ranges, %u matter later\n", live ? "FAIL" : "PASS", tried, live);
        ok &= live == 0 && tried > 50;
    }
    return ok;
}

/* ---- when the lifted body reads each kind of record, and what a change after recognition does ---- */
struct ReadClass { const char* name; uint32_t lo, hi, size; };   /* size 0: any; lo/hi: local-store buffer */
static const ReadClass kClasses[] = {
    {"list entry", 0x3F530, 0x3F540, 4}, {"node", 0x29EA0, 0x29ED0, 48}, {"node box", 0x29ED0, 0x2A000, 0}, {"node program", 0x2AC00, 0x2AE00, 0},
    {"submesh", 0x29E70, 0x29EA0, 48}, {"material flags", 0x3F0A0, 0x3F0B0, 2}, {"submesh box", 0x3EFD0, 0x3F0A0, 0}, {"vertex format", 0x3F170, 0x3F200, 0},
    {"material", 0x2B220, 0x2B260, 0}, {"shader pass", 0x2B260, 0x2B2A0, 0}, {"state", 0x2B2A0, 0x2B340, 160}, {"texture", 0x3EF00, 0x3EF30, 64}, {"program pair", 0x2B200, 0x2B220, 32},
    {"pair record", 0x3EF30, 0x3EF40, 16}, {"vertex program desc", 0x3EDC0, 0x3EDC1, 48}, {"uniform list", 0x27960, 0x27970, 16}, {"vertex microcode", 0x3BE00, 0x3C600, 0},
    {"fragment program desc", 0x3EDC0, 0x3EDC1, 80}, {"fragment program header", 0x3C600, 0x3C640, 0}, {"stream table", 0x3F000, 0x3F010, 16}, {"vertex attributes", 0x2AB40, 0x2AC00, 0},
    {"pass header", 0x273D0, 0x273D1, 176}, {"camera and overrides", 0x27D60, 0x28DD0, 0}, {"list record", 0x3F7D0, 0x3F7D1, 96}, {"override mask", 0x3F490, 0x3F491, 48},
};
static void read_schedule(const Job& base, uint32_t ph, uint32_t n_ord) {
    const uint32_t self = be32(base.ls.data() + 0x2C400 + 8);
    Job b2 = base;
    const uint32_t model = b2.rd32(ph + 0x40);
    uint32_t header_reads = 0;
    std::string why;
    std::printf("    read schedule (ordinal = effects issued before the read; %u effects), and one value changed before each effect:\n", n_ord);
    for (const auto& c : kClasses) {
        uint32_t eff = 0, reads = 0, first = 0, last = 0;
        std::vector<uint32_t> eas;
        std::map<uint32_t, std::vector<uint32_t>> again;
        bool pass = false;
        for (const auto& o : base.fx.ops) {
            if (o.h.cmd == 0xD0u || o.h.cmd == 0xB4u || o.h.cmd == 0x20u) { eff++; continue; }
            if (o.h.cmd != 0x40u) continue;
            if (o.h.lsa == 0x273D0u) pass = true;
            if (!pass || o.h.lsa < c.lo || o.h.lsa >= c.hi || (c.size && o.h.size != c.size)) continue;
            if (!reads++) first = eff;
            last = eff;
            again[o.h.ea].push_back(eff);
            if (std::find(eas.begin(), eas.end(), o.h.ea) == eas.end()) eas.push_back(o.h.ea);
        }
        uint32_t repeats = 0;
        for (const auto& kv : again) repeats = std::max(repeats, (uint32_t)kv.second.size());
        /* a change that stays inside the supported shape, where there is one */
        struct { const char* cls; uint32_t off, x; } ch[] = {
            {"node", 0x10, 0x02000000}, {"node box", 0, 0x00800000}, {"submesh", 0x14, 0x10}, {"submesh box", 0, 0x00800000}, {"vertex format", 0x10, 0x40},
            {"state", 0x0C, 1}, {"texture", 0x0C, 1}, {"vertex microcode", 0, 1}, {"fragment program header", 8, 1}, {"vertex attributes", 4, 0x04000000},
            {"node program", 0, 0}, {"list entry", 0, 0x12345000}, {"pass header", 0x84, 1}, {"camera and overrides", 0x40, 1}, {"list record", 0x58, 1}, {"override mask", 0, 1}, {"material", 0x10, 0},
        };
        int which = -1;
        for (int q = 0; q < (int)(sizeof ch / sizeof ch[0]); ++q) if (!std::strcmp(ch[q].cls, c.name)) which = q;
        Tally t;
        if (which >= 0)
            for (uint32_t ea : eas) {
                if (eas.size() > 100 && (ea / 16) % 4) continue;
                for (uint32_t at = 1; at < n_ord; ++at) {
                    Job j = base;
                    uint32_t off = ch[which].off, v;
                    if (!std::strcmp(c.name, "vertex microcode")) { if (ea & 0x1F) continue; off = 0x20; }
                    if (!std::strcmp(c.name, "texture")) { off = 0; for (uint32_t k = 0; k < 16; k += 4) if (b2.rd32(ea + k) == 0x00201A00u) off = k + 0xC; if (!off) continue; }
                    v = b2.rd32(ea + off) ^ ch[which].x;
                    if (!std::strcmp(c.name, "node program")) v = 0;                     /* ends at once */
                    if (!std::strcmp(c.name, "material")) {                              /* another captured texture */
                        off = 0x10 + ((4u - (ea & 3u)) & 3u);
                        uint32_t base_ea = 0;
                        const uint32_t tab = be32(base.ls.data() + 0x2C400 + 0xEC);
                        base_ea = ea + ((52u - ((ea - tab) % 52u)) % 52u);
                        off = base_ea - ea + 0x10;
                        const uint32_t other = eas[(at + 1) % eas.size()];
                        const uint32_t oe = other + ((52u - ((other - tab) % 52u)) % 52u) + 0x10;
                        v = (b2.rd32(oe) & 0xFFFF0000u) | (b2.rd32(ea + off) & 0xFFFFu);
                    }
                    j.write_at(at, ea + off, v);
                    t.n[check(j, why)]++;
                }
            }
        for (uint32_t ea : eas) header_reads += (ea >= model && ea < model + 0x200u && std::strcmp(c.name, "pass header") != 0);
        std::printf("    [%-13s] %-24s reads %3u of %3zu records, ordinals %2u..%2u, same record up to %u times; changed: ",
                    which < 0 ? "not probed" : t.n[kWrong] ? "DIFFERS" : "no difference", c.name, reads, eas.size(), first, last, repeats);
        if (which >= 0) std::printf("same %u, different %u, terminal %u, input changed %u, reference failed %u, declined %u\n", t.n[kExact], t.n[kWrong], t.n[kTerminal], t.n[kInputChanged], t.n[kRefFailed], t.n[kDeclined]);
        else std::printf("pointers and checked constants only\n");
    }
    std::printf("    model header: delivered to local store %05X before the pass (self %08X, model %08X); reads of its first 512 guest bytes during the pass: %u\n", 0x2C400u, self, model, header_reads);
}

/* The submesh record, read again where the body reads it. */
static bool run_submesh_schedule(const Job& base, uint32_t n_ord, const std::vector<uint32_t>& subs, const std::vector<uint32_t>& lp_list, uint32_t list_ea, uint32_t count_ea) {
    bool ok = true;
    Job j = base, b2 = base;
    std::string why;
    char tag[96];
    auto put16 = [&](uint32_t ea, uint16_t v) { uint8_t b[2] = {uint8_t(v >> 8), uint8_t(v)}; Writer w; w.at = 0; w.ea = ea; w.bytes.assign(b, b + 2); return w; };
    auto late = [&](uint32_t at, Writer w) { w.at = at; j.writers.push_back(w); };
    {   /* Values only: every submesh, before every effect; also there and back again. */
        Tally t;
        static const uint32_t counts[] = {1, 0, 255, 256, 257, 4096, 128000};
        for (uint32_t s : subs)
            for (uint32_t at = 0; at < n_ord; ++at) {
                j = base;
                const uint32_t c = counts[(at + s / 48u) % 7u];
                j.write_at(at, s + 0x14, c); j.write_at(at, s + 0x10, rnd()); j.write_at(at, s + 0x1C, rnd()); if (at & 1) j.write_at(at, s + 8, 1u + rnd() % 5000u);
                std::snprintf(tag, sizeof tag, "submesh %08X values at %u, count %u", s, at, c);
                note(t, check(j, why), tag, why);
                j = base;
                j.write_at(at, s + 0x14, c); if (at + 2 < n_ord) j.write_at(at + 2, s + 0x14, b2.rd32(s + 0x14));
                note(t, check(j, why), "submesh value there and back", why);
                j = base;
                j.write_at(at, s + 0x14, b2.rd32(s + 0x14)); /* the same value */
                note(t, check(j, why), "submesh value rewritten", why);
            }
        ok &= report("submesh values changed under the job", t, 300);
    }
    {   /* The same nodes again later in the list, the record changed between the two uses. */
        Tally t;
        for (int it = 0; it < 400; ++it) {
            j = base;
            const uint32_t half = (uint32_t)lp_list.size();
            for (uint32_t i = 0; i < half; ++i) j.wr32(list_ea + i * 4, lp_list[i]);
            for (uint32_t i = 0; i < half; ++i) j.wr32(list_ea + (half + i) * 4, lp_list[i]);
            j.wr32(count_ea, half * 2);
            for (int k = 0; k < 4; ++k) j.write_at(1 + rnd() % (n_ord * 2u), subs[rnd() % subs.size()] + 0x14, 1u + rnd() % 3000u);
            note(t, check(j, why), "record changed between two uses", why);
        }
        ok &= report("submesh changed between repeated uses", t, 300);
    }
    {   /* Structure: level of detail, box, vertex format, material, flags the pass ignores. Supported ones must be exact. */
        Tally t;
        for (int it = 0; it < 1500; ++it) {
            j = base;
            const uint32_t s = subs[rnd() % subs.size()], o = subs[rnd() % subs.size()], at = rnd() % n_ord;
            switch (it % 6) {
                case 0: { Writer w = put16(s + 6, uint16_t(((rnd() % 3u) << 8) | (b2.rd32(s + 4) & 0xFFu))); late(at, w); break; }
                case 1: j.write_at(at, s + 0x28, b2.rd32(o + 0x28)); break;
                case 2: late(at, put16(s + 2, uint16_t(b2.rd32(o)))); break;
                case 3: late(at, put16(s + 4, uint16_t(b2.rd32(o + 4) >> 16))); break;
                case 4: late(at, put16(s, uint16_t(((b2.rd32(s) >> 16) & ~0x5000u) | ((rnd() & 5u) << 12)))); break;
                case 5: { Writer w; w.ea = s; w.bytes.resize(48); for (uint32_t k = 0; k < 48; ++k) b2.mem.read(o + k, &w.bytes[k], 1); late(at, w); break; } /* the whole record */
            }
            std::snprintf(tag, sizeof tag, "submesh structure %d at %u", it % 6, at);
            note(t, check(j, why), tag, why);
        }
        ok &= report("submesh structure changed under the job", t, 700);
    }
    {   /* Values the shape does not support: declined when already there, otherwise reported; never a wrong run to the end. */
        Tally t; uint32_t unsupported = 0;
        for (uint32_t s : subs)
            for (uint32_t at = 0; at < n_ord; ++at)
                for (int k = 0; k < 4; ++k) {
                    j = base;
                    if (k == 0) j.write_at(at, s + 0x2C, 0x47000000u);
                    if (k == 1) late(at, put16(s, 0x0045));
                    if (k == 2) j.write_at(at, s + 0x14, 128001u);
                    if (k == 3) j.write_at(at, s + 0x20, 0);
                    static Run only;
                    only.stop_on_decline = true;
                    execute(j, true, only);
                    if (only.rc != W6Status::kOk && !only.st.effects_started) { t.n[kDeclined]++; continue; }
                    if (only.rc == W6Status::kErrorLateInputUnsupported) { unsupported++; t.n[kTerminal]++; continue; } /* the lifted run on it is not bounded */
                    std::snprintf(tag, sizeof tag, "unsupported %d at %u", k, at);
                    note(t, check(j, why), tag, why);
                }
        std::printf("    late unsupported values reported after effects (no continuation): %u\n", unsupported);
        ok &= report("unsupported submesh values", t, 20);
    }
    return ok;
}

static bool run_list_suite(const Job& base, uint32_t ph, uint32_t n_ord, uint32_t alloc) {
    bool ok = run_matrix_suite(base);
    Job j = base, b2 = base;
    std::string why;
    char tag[96];
    const ListPass lp = list_pass_of(b2, ph);
    const auto nodes = nodes_of(b2);
    const auto subs = reads_at(b2, 0x29E70u, 48), mats = reads_at(b2, 0x2B220u, 64), texs = reads_at(b2, 0x3EF00u, 64);
    const auto states = reads_at(b2, 0x2B2A0u, 160), passes = reads_at(b2, 0x2B260u, 48);
    const uint32_t mat_tab = be32(base.ls.data() + 0x2C400 + 0xEC);
    auto mat_of = [&](uint32_t sub) { return mat_tab + (b2.rd32(sub + 4) >> 16) * 52u; };
    std::vector<uint32_t> drawing; /* list entries whose node draws */
    std::printf("    list of %u nodes, %zu submeshes read, %zu state records\n", lp.count, subs.size(), states.size());
    {
        Tally t;
        for (uint32_t n = 0; n <= lp.count; ++n) { j = base; j.wr32(lp.rec + 0x50, n); note(t, check(j, why), "list length", why); }
        for (int it = 0; it < 120; ++it) {
            j = base;
            for (uint32_t i = 0; i < lp.count; ++i) {
                const uint32_t r = rnd() % 16u, k = rnd() % lp.count;
                j.wr32(lp.list + i * 4, r == 0 ? 0xE6u + rnd() % 64u : r == 1 ? 0xFFFFFFFFu : b2.rd32(lp.list + k * 4));
            }
            note(t, check(j, why), "list order, repeats and out-of-range", why);
        }
        /* one node, then an entry that only reads its index: the last flush may be the node's */
        for (uint32_t i = 0; i < lp.count; ++i)
            for (int k = 0; k < 48; ++k) {
                j = base;
                const uint32_t times = 1u + rnd() % 8u;
                for (uint32_t r = 0; r < times; ++r) j.wr32(lp.list + r * 4, b2.rd32(lp.list + i * 4));
                j.wr32(lp.list + times * 4, 0xFFFFFFFFu); j.wr32(lp.rec + 0x50, times + (k & 1));
                for (uint32_t s : subs) j.wr32(s + 0x14, 1u + rnd() % ((k & 2) ? 30000u : 3000u));
                if (k & 4) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x100u + (rnd() % 0x100u) * 16u); }
                note(t, check(j, why), "node then out-of-range entry", why);
            }
        /* the same, over every slab size: a flush or chain at each point of the last draw */
        for (uint32_t i = 0; i < lp.count; ++i) {
            Job one = base;
            one.wr32(lp.list, b2.rd32(lp.list + i * 4)); one.wr32(lp.list + 4, 0xFFFFFFFFu); one.wr32(lp.rec + 0x50, 2);
            W6CompileStats ms{};
            note(t, check(one, why, &ms), "node then out-of-range entry", why);
            const uint32_t cnt = one.rd32(alloc + 0x48);
            if (!ms.instances_drawn || !cnt) continue;
            drawing.push_back(i);
            for (uint32_t sz = 48; sz <= 0x900; sz += 16) {
                j = one; j.wr32(alloc + 0x54 + (cnt - 1) * 8, sz);
                note(t, check(j, why), "node then out-of-range entry, slab", why);
            }
        }
        ok &= report("node list", t, 3000);
    }
    {
        Tally t; uint32_t drawn = 0, culled = 0;
        for (int it = 0; it < 400; ++it) {
            j = base;
            for (uint32_t at : {0x388C0u, 0x390C0u})
                for (int k = 0; k < 16; ++k) {
                    uint32_t u = j.l32(at + k * 4); float v; std::memcpy(&v, &u, 4);
                    const float amt = (it % 4 == 0) ? 0.002f : (it % 4 == 1) ? 0.05f : (it % 4 == 2) ? 0.5f : 0.0f;
                    if (it % 4 == 3) v = rndf(-30, 30); else v *= 1.0f + rndf(-amt, amt);
                    std::memcpy(&u, &v, 4); put_be32(j.ls.data() + at + k * 4, u);
                }
            W6CompileStats ms{};
            note(t, check(j, why, &ms), "matrices", why);
            drawn += ms.instances_drawn; culled += ms.instances_culled;
        }
        std::printf("    submeshes drawn %u, list entries culled %u\n", drawn, culled);
        ok &= report("model and projection matrices, culling", t, 80);
    }
    {
        Tally t;
        for (int it = 0; it < 200; ++it) {
            j = base;
            for (uint32_t nd : nodes) { const uint32_t w = (nd + 0x2E) & ~3u; j.wr32(w, (j.rd32(w) & ~0xE01Cu) | (rnd() & 0xE01Cu)); }
            if (it & 1) j.wr32(ph + 0x30, j.rd32(ph + 0x30) ^ 0x00020000u);
            note(t, check(j, why), "node flags", why);
        }
        ok &= report("node flags: visibility and ignored bits", t, 150);
    }
    {
        Tally t;
        for (uint32_t ref = 0; ref <= 255; ++ref)
            for (uint32_t en = 0; en < 2; ++en) {
                j = base;
                for (uint32_t st : states) { j.wr32(st + 4, en); j.wr32(st + 8, 0x200u + ref % 8u); j.wr32(st + 0xC, ref); j.wr32(st + 0x90, ref & 1u); j.wr32(st + 0x98, 0xFFFF0000u | ((ref * 37u) & 0xFFu)); }
                std::snprintf(tag, sizeof tag, "alpha reference %u enable %u", ref, en);
                note(t, check(j, why), tag, why);
            }
        ok &= report("alpha state", t, 500);
    }
    {
        Tally t;
        for (uint32_t it = 0; it < 700; ++it) {
            j = base;
            for (uint32_t s : subs) {
                const uint32_t n = it < 520 ? it + 1 : it < 600 ? (it - 519) * 256u : 1u + rnd() % 33000u;
                j.wr32(s + 0x14, n);
                if (it & 1) { j.wr32(s + 0x1C, rnd() | 1u); j.wr32(s + 0x10, rnd() | 1u); }
            }
            std::snprintf(tag, sizeof tag, "index counts %u", it);
            note(t, check(j, why), tag, why);
        }
        ok &= report("index counts, batches and buffer offsets", t, 500);
    }
    {
        Tally t;
        for (int it = 0; it < 200; ++it) {
            j = base;
            for (uint32_t x : texs) /* the 52-byte record inside this read */
                for (uint32_t o = x; o < x + 64; o += 4) {
                    const uint32_t v = b2.rd32(o);
                    if (v != 0x00201A00u && v != 0x00041840u && (rnd() & 3u) == 0) j.wr32(o, rnd());
                }
            for (uint32_t s : subs) {
                const uint32_t m = mat_of(s), o = mat_of(subs[rnd() % subs.size()]);
                uint8_t probe[4];
                if (!b2.mem.read(m + 0x10, probe, 4) || !b2.mem.read(o + 0x10, probe, 4)) continue; /* culled: not captured */
                if (it & 1) { const uint32_t v = b2.rd32(o + 0x10); uint8_t b[2] = {uint8_t(v >> 24), uint8_t(v >> 16)}; j.mem.write_region(m + 0x10, b, 2); } /* share textures */
                if (it & 2) { const uint32_t v = b2.rd32(subs[rnd() % subs.size()]); uint8_t b[2] = {uint8_t(v >> 8), uint8_t(v)}; j.mem.write_region(s + 2, b, 2); } /* swap formats */
            }
            note(t, check(j, why), "textures and vertex formats", why);
        }
        for (uint32_t q : subs) { /* byte 9 of each drawn texture record */
            const uint32_t m = mat_of(q), rec = be32(base.ls.data() + 0x2C400 + 0xF8) + (b2.rd32(m + 0x10) >> 16) * 68u;
            uint8_t probe, z = 0;
            if (!b2.mem.read(m + 0x10, &probe, 1) || !b2.mem.read(rec + 9, &probe, 1) || b2.rd32(rec) != 0x00201A00u) continue;
            j = base; j.mem.write_region(rec + 9, &z, 1);
            note(t, check(j, why), "default texture", why);
        }
        ok &= report("texture records, sharing, vertex formats", t, 100);
    }
    {
        Tally t;
        for (int it = 0; it < 300; ++it) {
            j = base;
            uint8_t* l = j.ls.data();
            const uint32_t w = 64u << (rnd() % 6u), h = 64u << (rnd() % 6u), vw = 1 + rnd() % w, vh = 1 + rnd() % h, vx = rnd() % (w - vw + 1), vy = rnd() % (h - vh + 1);
            if (it & 1) { put_be32(l + 0x38488, w); put_be32(l + 0x3848C, h); put_be32(l + 0x38518, (vx << 16) | vy); put_be32(l + 0x3851C, (vw << 16) | vh); }
            if (it & 2) { put_be32(l + 0x384C8, rnd() & 15u); put_be32(l + 0x384D0, 0xFFFF0000u | (rnd() & 1u)); }
            if (it & 4) for (uint32_t o : {0x38510u, 0x38514u, 0x384E0u, 0x384E4u, 0x384E8u, 0x384ECu, 0x384F0u, 0x384F4u, 0x384F8u, 0x384FCu}) { float v = rndf(-600, 600); uint32_t u; std::memcpy(&u, &v, 4); put_be32(l + o, u); }
            if (it & 8) for (uint32_t o = 0x38498; o < 0x384C8; o += 4) put_be32(l + o, rnd() & 0x7FFFFFFFu);
            note(t, check(j, why), "surface and viewport", why);
        }
        ok &= report("surface, viewport and scissor", t, 100);
    }
    {   /* Submesh flags the pass does not consult, and the level of detail. */
        Tally t;
        for (int it = 0; it < 200; ++it) {
            j = base;
            for (uint32_t q : subs) {
                const uint16_t f = uint16_t((b2.rd32(q) >> 16) & ~0x5000u) | uint16_t((rnd() & 5u) << 12);
                uint8_t b[2] = {uint8_t(f >> 8), uint8_t(f)}, l = uint8_t(rnd() % 3u);
                j.mem.write_region(q, b, 2);
                if (it & 1) j.mem.write_region(q + 6, &l, 1);
            }
            note(t, check(j, why), "submesh flags", why);
        }
        ok &= report("submesh flags and level of detail", t, 150);
    }
    {   /* Vertex format bytes the decode says are not read: +4, +0x14, +0x19..0x1B. */
        Tally t;
        for (int it = 0; it < 100; ++it) {
            j = base;
            for (uint32_t q : subs) {
                const uint32_t vf = be32(base.ls.data() + 0x2C400 + 0x40) + (b2.rd32(q) & 0xFFFFu) * 0x78u;
                uint8_t probe;
                if (!b2.mem.read(vf, &probe, 1)) continue;
                for (uint32_t o : {4u, 5u, 6u, 7u, 0x14u, 0x15u, 0x16u, 0x17u, 0x19u, 0x1Au, 0x1Bu})
                    if (rnd() & 1u) { const uint8_t v = uint8_t(rnd()); j.mem.write_region(vf + o, &v, 1); }
            }
            note(t, check(j, why), "vertex format", why);
        }
        ok &= report("vertex format bytes not read", t, 90);
    }
    {   /* What the context says the command stream and the local store already hold. */
        Tally t;
        const uint32_t vps = reads_at(b2, 0x3BE00u, 32).empty() ? 0 : reads_at(b2, 0x3BE00u, 32)[0], fps = reads_at(b2, 0x3C600u, 32).empty() ? 0 : reads_at(b2, 0x3C600u, 32)[0];
        for (uint32_t m = 0; m < 128; ++m) {
            j = base;
            uint8_t* l = j.ls.data();
            if (m & 1) put_be32(l + 0x3885C, vps);
            if (m & 2) put_be32(l + 0x38860, b2.rd32(fps + 12));
            l[0x38868] = (m & 4) ? uint8_t(1 + rnd() % 255u) : 0;
            put_be32(l + 0x38864, (m & 8) ? rnd() : 0);
            if (m & 16) put_be32(l + 0x39C14, vps);
            if (m & 32) put_be32(l + 0x39C18, fps);
            if (m & 64) { put_be32(l + 0x39B08, 1); l[0x39B0C] = 4; }
            note(t, check(j, why), "held programs", why);
        }
        ok &= report("programs the context holds", t, 8);
    }
    {   /* Alpha-tested and opaque draws in any order (only where the opaque pair was captured). */
        const uint32_t tab = base.ls.empty() ? 0 : be32(base.ls.data() + 0x39BE0);
        uint8_t probe[8], rec[32];
        const bool have = b2.mem.read(tab, probe, 8) && b2.mem.read(be32(probe), rec, 32);
        if (have) {
            Tally t; uint32_t drawn = 0;
            for (int it = 0; it < 600; ++it) {
                j = base;
                for (uint32_t q : subs) {
                    const uint32_t m = mat_of(q);
                    uint8_t b, all;
                    if (!b2.mem.read(m + 8, &b, 1)) continue;
                    const bool alpha_ok = b2.mem.read(m + 0x2F, &all, 1) && b2.rd32(m + 8) == 0x40010001u; /* its records were captured */
                    const uint32_t pick = rnd() % 4u;
                    b = uint8_t((alpha_ok && pick < 2 ? 0x40u : 0x80u | ((rnd() & 1u) << 6)) | (b & 0x3Fu));
                    if (it % 3) j.mem.write_region(m + 8, &b, 1);
                    if (it & 1) j.wr32(q + 0x14, 1u + rnd() % 3000u);
                }
                if (it & 4) for (uint32_t i = 0; i < lp.count; ++i) j.wr32(lp.list + i * 4, b2.rd32(lp.list + (rnd() % lp.count) * 4));
                if (it & 8) { put_be32(j.ls.data() + 0x39B08, rnd() & 1u); j.ls[0x39B0C] = (rnd() & 1u) ? 4 : 9; }
                if (it % 2) { /* the table anywhere, also across two lines */
                    uint8_t z[256] = {};
                    const uint32_t at = 0x61000000u + (rnd() % 64u) * 0x100u, o = (it & 2) ? 0x7Cu : (rnd() % 62u) * 4u;
                    std::memcpy(z + o, probe, 8);
                    j.mem.write_region(at, z, sizeof z);
                    put_be32(j.ls.data() + 0x39BE0, at + o);
                }
                W6CompileStats ms{};
                note(t, check(j, why, &ms), "draw kinds", why);
                drawn += ms.instances_drawn;
            }
            std::printf("    submeshes drawn %u\n", drawn);
            ok &= report("alpha-tested and opaque draws mixed", t, 400);
            Tally u;
            for (uint32_t at = 1; at < n_ord; ++at)
                for (uint32_t o : {0u, 4u}) { j = base; j.write_at(at, tab + o, b2.rd32(tab + o) + 0x10u); note(u, check(j, why), "program table changed", why); }
            ok &= report("opaque program table changed under the job", u, 4) && u.n[kInputChanged] >= 2;
        } else std::printf("    opaque program pair not captured here\n");
    }
    {
        Tally t;
        for (uint32_t at = 0; at < n_ord; ++at)
            for (int k = 0; k < 8; ++k) {
                j = base;
                const uint32_t w = (nodes[rnd() % nodes.size()] + 0x2E) & ~3u;
                if (k == 0) j.write_at(at, w, b2.rd32(w) | (rnd() & 0xE000u));
                if (k == 1) for (uint32_t q = at; q < at + 3; ++q) j.write_at(q, w, b2.rd32(w) ^ ((q & 1) ? 0x4000u : 0x8000u));
                if (k == 2) j.write_at(at, alloc + 4, b2.rd32(alloc + 4) - 0x20000u + (rnd() & 0x70u));
                if (k == 3 && at) j.write_at(at, lp.cam + (rnd() % 600u) * 4u, rnd());
                if (k == 4 && at) j.write_at(at, ph + (rnd() % 44u) * 4u, rnd());
                if (k == 5 && at) j.write_at(at, lp.rec + (rnd() % 24u) * 4u, rnd());
                if (k == 6 && at) { const uint32_t i = rnd() % lp.count; j.write_at(at, lp.list + i * 4u, b2.rd32(lp.list + (rnd() % lp.count) * 4u)); }
                if (k == 7 && at) j.write_at(at, lp.list + (rnd() % lp.count) * 4u, 0x12345678u);
                std::snprintf(tag, sizeof tag, "writer %d at %u", k, at);
                note(t, check(j, why), tag, why);
            }
        ok &= report("writers between commands (bits, allocator, list, read-once blocks)", t, 40);
    }
    {
        Tally t;
        for (uint32_t at = 1; at < n_ord; ++at)
            for (uint32_t i = 0; i < lp.count; ++i) {
                j = base; j.write_at(at, lp.list + i * 4u, 0x12345678u);
                std::snprintf(tag, sizeof tag, "list entry %u changed at %u", i, at);
                note(t, check(j, why), tag, why);
            }
        ok &= report("list entry changed under the job", t, 100) && t.n[kInputChanged] > 100;
    }
    {
        Tally t;
        for (int it = 0; it < 300; ++it) {
            j = base;
            for (uint32_t nd : nodes) { uint8_t b[2]; j.mem.read(nd + 0x10, b, 2); if (b[0] > 1 || b[1] < 1) continue; /* its box was not captured */ b[0] = uint8_t(rnd() % 4u); b[1] = uint8_t(rnd() % 4u); j.mem.write_region(nd + 0x10, b, 2); }
            note(t, check(j, why), "level of detail", why);
        }
        ok &= report("node level-of-detail ranges", t, 250);
    }
    {
        /* Node programs written from scratch: selects on each key with every table size,
         * forward jumps, draws of the captured submeshes, up to the fetch buffer's size. */
        Tally t; uint32_t drawn = 0;
        const uint32_t at = 0x60000000u;
        for (int it = 0; it < 1200; ++it) {
            j = base;
            uint32_t ea = at;
            for (uint32_t nd : nodes) {
                if (b2.rd32(nd + 0x18) == 0) continue;
                std::vector<uint8_t> c;
                const uint32_t want = it % 3 == 0 ? 40u + rnd() % 120u : it % 3 == 1 ? 380u + rnd() % 130u : 600u + rnd() % 900u;
                auto draw = [&] { const uint32_t k = (subs[rnd() % subs.size()] - be32(base.ls.data() + 0x2C400 + 0x38)) / 48u; c.insert(c.end(), {0x3C, uint8_t(k >> 8), uint8_t(k), 0, 0}); };
                while (c.size() + 60u < want) {
                    switch (rnd() % 5u) {
                        case 0: { /* 0x09: over some bytes no path decodes */
                            const uint32_t skip = rnd() % 9u; c.push_back(0x09); c.push_back(uint8_t(skip)); for (uint32_t k = 0; k < skip; ++k) c.push_back(0xEE); break; }
                        case 1: { const uint32_t skip = (rnd() & 3u) ? rnd() % 9u : rnd() % 400u; c.insert(c.end(), {0x0A, uint8_t(skip >> 8), uint8_t(skip)}); for (uint32_t k = 0; k < skip; ++k) c.push_back(0xEE); break; }
                        case 2: { /* select: each entry lands on its own number of draws, the fall-through on all */
                            const uint32_t n = rnd() % 5u, key = 10000u + rnd() % 3u;
                            c.insert(c.end(), {0x05, uint8_t(key >> 8), uint8_t(key), uint8_t(n)});
                            const size_t tab = c.size();
                            c.resize(tab + n * 2u);
                            const size_t body = c.size();
                            for (int d = 0; d < 4; ++d) draw();
                            for (uint32_t e = 0; e < n; ++e) {
                                const uint32_t to = (uint32_t)body + (rnd() % 4u) * 5u, rel = to - ((uint32_t)tab + e * 2u + 2u);
                                c[tab + e * 2] = uint8_t(rel >> 8); c[tab + e * 2 + 1] = uint8_t(rel);
                            }
                            break; }
                        default: draw(); break;
                    }
                }
                c.push_back(0);
                const uint32_t size = (uint32_t)c.size();
                c.resize(0x1000u); /* what the body's own refills may read */
                j.mem.write_region(ea, c.data(), (uint32_t)c.size());
                j.wr32(nd + 0x18, ea); j.wr32(nd + 0x1C, size);
                ea += 0x1000;
            }
            /* every flush and slab boundary: the tag channel depends on what is read between them */
            if (it & 1) { const uint32_t cnt = j.rd32(alloc + 0x48); if (cnt) j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x200u + (rnd() % 0x180u) * 16u); for (uint32_t q : subs) j.wr32(q + 0x14, 1u + rnd() % 2000u); }
            if ((it & 2) && !drawing.empty()) { /* a drawing node, then an entry that only reads its index */
                j.wr32(lp.list + lp.count * 4 - 8, b2.rd32(lp.list + drawing[rnd() % drawing.size()] * 4)); j.wr32(lp.list + lp.count * 4 - 4, 0xFFFFFFFFu);
            }
            W6CompileStats ms{};
            note(t, check(j, why, &ms), "program", why);
            drawn += ms.instances_drawn;
        }
        std::printf("    submeshes drawn by written programs %u\n", drawn);
        ok &= report("node programs", t, 300);
    }
    {
        Tally t;
        for (uint32_t at = 1; at < n_ord; ++at)
            for (uint32_t s : {subs[0], subs[subs.size() / 2], subs.back()}) { j = base; j.write_at(at, s + 0x14, b2.rd32(s + 0x14) ^ 0x10u); note(t, check(j, why), "submesh count", why); }
        ok &= report("submesh index count changed under the job", t, 20);
        std::vector<uint32_t> lst;
        for (uint32_t d : drawing) if (lst.size() < 6) lst.push_back(b2.rd32(lp.list + d * 4));
        ok &= run_submesh_schedule(base, n_ord, subs, lst, lp.list, lp.rec + 0x50);
        if (!std::getenv("W6_SUITE_ANYWAY")) read_schedule(base, ph, n_ord);
    }
    return ok;
}

static int run_suite(int n, char** f) {
    bool ok = true;
    int eligible = 0;
    for (int i = 0; i < n; ++i) {
        Job j;
        if (!load_job(f[i], j)) { std::printf("cannot load %s\n", f[i]); return 2; }
        std::string why;
        W6CompileStats st{};
        static Run ref;
        const int r = check(j, why, &st, &ref);
        if (r == kDeclined) { std::printf("[DECLINED] %s: %s (lifted run unchanged)\n", f[i], why.c_str()); if (std::getenv("W6_SUITE_ANYWAY")) ok &= run_matrix_suite(j); continue; }
        if (r != kExact) { std::printf("[FAIL] %s: %s\n", f[i], why.c_str()); ok = false; continue; }
        eligible++;
        uint32_t c[256] = {};
        for (const auto& e : ref.ev) c[e.kind]++;
        std::printf("[EXACT] %s: %zu ordered events (%u PUT, %u get-lock-line, %u put-lock-line, %u barrier); instances %u drawn %u culled %u; "
                    "guest reads lifted %u native %u%s\n", f[i], ref.ev.size(), c[kPut], c[kGetllar], c[kPutllc], c[kBarrier],
                    st.instances_total, st.instances_drawn, st.instances_culled, ref.res.gets, st.guest_reads,
                    (Job(j).rd32(ref.entry.pass_ea + 0xA0) >> 16) == 0x0453u ? " (list pass)" : "");
        ok &= oracle_self_test(j);

        const Job base = j;
        Job b2 = j;
        /* The body re-GETs its descriptor at C00. The fixture's initial C40
         * belongs to the previous job, not this pass. Use the actual argument
         * observed at 5158, and prove it before targeting any mutations. */
        const uint32_t alloc = be32(ref.res.exit_ls + 0x39BCC), ph = ref.entry.pass_ea;
        const bool list_pass = (b2.rd32(ph + 0xA0) >> 16) == 0x0453u;
        const auto mats = list_pass ? std::vector<uint32_t>{} : instance_matrices(b2, ph);
        const auto nodes = nodes_of(b2);
        const uint32_t n_ord = (uint32_t)ref.ev.size();
        char tag[96];
        {   /* One bit of the pass header, the camera's switches or the list record. */
            Tally t;
            for (uint32_t o = 0x20; o < 0xB0; ++o)
                for (uint32_t b = 0; b < 8; ++b) {
                    j = base;
                    uint8_t v; j.mem.read(ph + o, &v, 1); v ^= uint8_t(1u << b); j.mem.write_region(ph + o, &v, 1);
                    static Run only;
                    only.stop_on_decline = true;
                    execute(j, true, only);
                    if (only.rc != W6Status::kOk && !only.st.effects_started) { t.n[kDeclined]++; continue; }
                    std::snprintf(tag, sizeof tag, "header +%02X bit %u", o, b);
                    note(t, check(j, why), tag, why);
                }
            ok &= report("pass header bits", t, 50);
        }
        if (!list_pass) {   /* Complete passes using typed material expressions, not leaf-only
             * comparisons. The source's packed stack leaves a fourth word in
             * the fragment PUT, so compare that padding too. */
            Tally t;
            const uint32_t saved_rng = s_rng;
            /* The manager delivered the model header before capture started;
             * it is an LS input, not a GET found later in the transcript. */
            constexpr uint32_t model = 0x2C400u;
            for (uint8_t bin : {0x91, 0x92, 0x93})
                for (uint32_t neg = 0; neg < 4; ++neg)
                    for (uint32_t sample = 0; sample < 12; ++sample) {
                        j = base;
                        std::vector<uint8_t> code{0x85, 0x2C};
                        if (neg & 1u) code.push_back(0x90);
                        code.push_back(0x86); code.push_back(0);
                        if (neg & 2u) code.push_back(0x90);
                        code.push_back(bin); code.push_back(0);
                        put_be32(j.ls.data() + model + 0x170, 0x00030000u | (uint32_t)code.size());
                        std::memcpy(j.ls.data() + model + 0x180, code.data(), code.size());
                        const uint32_t camera = j.rd32(ph + 0x70);
                        for (uint32_t v = 0; v < 3; ++v) {
                            const float x = sample == 0 ? 0.0f : sample == 1 ? -0.0f :
                                (float)((int)(rnd() % 20001u) - 10000) / 64.0f;
                            j.wrf(camera + 0x30 + v * 4u, x);
                        }
                        std::snprintf(tag, sizeof tag, "expression %02X neg %u sample %u", bin, neg, sample);
                        note(t, check(j, why), tag, why);
                    }
            ok &= report("material-expression complete passes", t, 144);
            s_rng = saved_rng;
        }
        {   /* First slab size: moves every flush and slab-chain boundary. */
            Tally t;
            for (uint32_t sz = 32; sz <= 0x4000; sz += 16) {
                j = base;
                const uint32_t cnt = j.rd32(alloc + 0x48);
                if (!cnt) break;
                j.wr32(alloc + 0x54 + (cnt - 1) * 8, sz);
                std::snprintf(tag, sizeof tag, "slab %u", sz);
                note(t, check(j, why), tag, why);
            }
            ok &= report("first-slab size", t, list_pass ? 500 : 900);
        }
        {   /* List depth, second arena, room left. */
            Tally t;
            for (uint32_t cnt = 0; cnt <= 6; ++cnt)
                for (uint32_t arena2 = 0; arena2 < 3; ++arena2)
                    for (uint32_t room = 0; room <= 0x20000; room += 0x2000) {
                        j = base;
                        j.wr32(alloc + 0x48, cnt);
                        for (uint32_t k = 0; k < cnt; ++k) {
                            j.wr32(alloc + 0x50 + k * 8, 0x41A00000u + k * 0x8000u);
                            j.wr32(alloc + 0x54 + k * 8, 0x1000u + k * 0x700u);
                        }
                        j.wr32(alloc, j.rd32(alloc + 4) - room);
                        if (arena2) {
                            j.wr32(alloc + 0x1C, 0x41C00000u);
                            j.wr32(alloc + 0x18, 0x41C00000u - (arena2 == 1 ? 0x5000u : 0x40000u));
                        } else { j.wr32(alloc + 0x18, 0); j.wr32(alloc + 0x1C, 0); }
                        std::snprintf(tag, sizeof tag, "list %u arena2 %u room %X", cnt, arena2, room);
                        note(t, check(j, why), tag, why);
                    }
            ok &= report("allocator state", t, 150);
        }
        {   /* Manager tag masks: every tag the body uses moves. */
            Tally t;
            for (uint32_t m = 0; m < 256; ++m) {
                j = base;
                uint32_t mask = j.l32(0x1290);
                for (int b = 0; b < 8; ++b) if ((m >> b) & 1) mask |= 1u << (31 - b);
                if (m & 0x55) mask |= (rnd() & 0x00FFFE00u);
                put_be32(j.ls.data() + 0x1290, mask);
                std::snprintf(tag, sizeof tag, "tag mask %08X", mask);
                note(t, check(j, why), tag, why);
            }
            ok &= report("manager tag allocation", t, 200);
        }
        {   /* Relocation of command memory and jump. */
            Tally t;
            for (uint32_t d = 0x10000; d <= 0x200000; d += 0x10000) {
                j = base;
                put_be32(j.ls.data() + 0x39BDC, j.l32(0x39BDC) + d);
                j.wr32(alloc, j.rd32(alloc) - d); j.wr32(alloc + 4, j.rd32(alloc + 4) - d);
                for (uint32_t k = 0; k < j.rd32(alloc + 0x48); ++k)
                    j.wr32(alloc + 0x50 + k * 8, j.rd32(alloc + 0x50 + k * 8) - d);
                note(t, check(j, why), "rebase", why);
            }
            ok &= report("allocator/jump relocation", t, 30);
        }
        {   /* Outputs placed over inputs: every eligible slab address near what the job reads. */
            Tally t;
            uint32_t alias = 0;
            Job filled = base;
            filled.fill_io_table();
            std::vector<uint32_t> in{ph, b2.rd32(ph + 0x70), b2.rd32(ph + 0x9C), b2.rd32(ph + 0xA4)};
            for (uint32_t m : mats) in.push_back(m);
            if (list_pass) { in.pop_back(); in.push_back(b2.rd32(b2.rd32(ph + 0x9C))); for (const auto& o : base.fx.ops) if (o.h.cmd == 0x40u && o.h.ea >= 0x46F70000u && o.h.ea < 0x47000000u) in.push_back(o.h.ea); }
            for (uint32_t nd : nodes) in.push_back(nd);
            for (const auto& o : base.fx.ops) if (o.h.cmd == 0x40u && o.h.ea >= 0x47000000u) in.push_back(o.h.ea);
            for (size_t k = 0; k < in.size(); ++k)
                for (int where = 0; where < 2; ++where) {
                    j = filled;
                    const uint32_t at = (in[k] & ~15u) - (rnd() & 0xFF0u);
                    const uint32_t cnt = j.rd32(alloc + 0x48);
                    if (where == 0) { j.wr32(alloc + 0x50 + (cnt - 1) * 8, at); j.wr32(alloc + 0x54 + (cnt - 1) * 8, 0x2000); }
                    else { j.wr32(alloc + 4, at + 0x2000); j.wr32(alloc, at - 0x40000u); j.wr32(alloc + 0x1C, 0); }
                    std::snprintf(tag, sizeof tag, "alias %08X %d", at, where);
                    /* the lifted body overwriting its own inputs may never end: run it only when native accepts */
                    static Run only;
                    only.stop_on_decline = true;
                    execute(j, true, only);
                    if (only.rc == W6Status::kDeclinedAlias) alias++;
                    if (only.rc != W6Status::kOk && !only.st.effects_started) { note(t, kDeclined, tag, why); continue; }
                    note(t, check(j, why), tag, why);
                }
            std::printf("    declined for the overlap itself: %u\n", alias);
            ok &= report("outputs over inputs", t, 0) && alias > (list_pass ? 100u : 500u);
        }
        {   /* Surface formats: 11 and 12 turn the alpha reference into a half float. */
            Tally t;
            for (uint32_t fmt = 0; fmt < 32; ++fmt) { j = base; put_be32(j.ls.data() + 0x384C0, fmt); std::snprintf(tag, sizeof tag, "surface format %u", fmt); note(t, check(j, why), tag, why); }
            ok &= report("surface formats", t, 30) && t.n[kDeclined] == 2;
        }
        if (list_pass) { ok &= run_list_suite(base, ph, n_ord, alloc); continue; }
        {   /* Instance chain length. */
            Tally t;
            const uint32_t b0 = b2.rd32(ph + 0xA4), b1 = b2.rd32(b0 + 248);
            for (uint32_t k = 1; k <= 31; ++k) {
                j = base; j.wr32(b0 + 252, k); j.wr32(b0 + 248, 0); note(t, check(j, why), "block 0 only", why);
                if (b1 && k <= 13) { j = base; j.wr32(b1 + 252, k); note(t, check(j, why), "block 1 count", why); }
            }
            j = base; j.wr32(ph + 0xA4, 0); note(t, check(j, why), "header instance only", why);
            ok &= report("instance chain", t, 40);
        }
        auto rand_mat = [&](Job& jj, bool ls, uint32_t at, int mode) {
            float ax = rndf(-3.2f, 3.2f), ay = rndf(-3.2f, 3.2f), sc = mode == 1 ? rndf(0.01f, 40.f) : 1.f;
            float m[16] = { std::cos(ay) * sc, std::sin(ax) * std::sin(ay), -std::cos(ax) * std::sin(ay), 0,
                            0, std::cos(ax) * sc, std::sin(ax), 0,
                            std::sin(ay), -std::sin(ax) * std::cos(ay), std::cos(ax) * std::cos(ay) * sc, 0,
                            rndf(-60, 60), rndf(-30, 30), rndf(-400, 60), 1 };
            if (mode == 2) for (auto& v : m) v = rndf(-50, 50);
            for (int k = 0; k < 16; ++k) {
                if (ls) { uint32_t u; std::memcpy(&u, &m[k], 4); put_be32(jj.ls.data() + at + k * 4, u); }
                else jj.wrf(at + k * 4, m[k]);
            }
        };
        {   /* Rigid, scaled, degenerate instance matrices, view and projection. */
            Tally t; uint32_t drawn = 0, culled = 0;
            for (int it = 0; it < 400; ++it) {
                j = base;
                const int mode = it % 5;
                for (uint32_t ea : mats) if (mode != 3) rand_mat(j, false, ea, mode);
                if (mode >= 3) { rand_mat(j, true, 0x39480, mode); if (it & 1) rand_mat(j, true, 0x390C0, mode); }
                /* the node box is not tested when header +5D bit 0 is set; +11 bit 0 means nothing */
                if (it % 7 == 1) { uint8_t v; j.mem.read(ph + 0x5D, &v, 1); v |= 1; j.mem.write_region(ph + 0x5D, &v, 1); }
                if (it % 7 == 2) { uint8_t v; j.mem.read(ph + 0x11, &v, 1); v |= 1; j.mem.write_region(ph + 0x11, &v, 1); }
                W6CompileStats ms{};
                note(t, check(j, why, &ms), "matrices", why);
                drawn += ms.instances_drawn; culled += ms.instances_culled;
            }
            std::printf("    instances drawn %u culled %u\n", drawn, culled);
            ok &= report("random matrices and culling", t, 300) && drawn > 500 && culled > 500;
        }
        {   /* Camera/pass values the output is built from. */
            Tally t;
            const uint32_t cam = b2.rd32(ph + 0x70), ov = b2.rd32(ph + 0x9C);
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
        {   /* Texture records: the instanced shape's own and the two scene samplers. */
            Tally t;
            std::vector<uint32_t> recs{b2.rd32(ph + 0x70) + 0x854u, b2.rd32(ph + 0x70) + 2784u + 0x80u};
            for (const auto& o : base.fx.ops)
                if (o.h.cmd == 0x40u && o.h.lsa == 0x3EF00u && o.h.size == 64) recs.push_back(o.h.ea);
            for (int it = 0; it < 160; ++it) {
                j = base;
                for (uint32_t r : recs)
                    for (uint32_t q = 0; q < 8; ++q) {
                        const uint32_t b = r + rnd() % 64u;
                        uint8_t v;
                        if ((it & 1) || !j.mem.read(b, &v, 1) || (b2.rd32(b & ~3u) == 0x00201A00u || b2.rd32(b & ~3u) == 0x00041840u)) continue;
                        v = uint8_t(rnd()); j.mem.write_region(b, &v, 1);
                    }
                if (it & 1) { /* byte 9 alone, byte 8 kept */
                    const uint32_t r = recs[(uint32_t)(it >> 1) % recs.size()];
                    for (uint32_t o = r & ~3u; o < r + 12; o += 4)
                        if (b2.rd32(o) == 0x00201A00u) { uint8_t v = uint8_t(it & 2 ? 0 : 1 + (rnd() & 0xFEu)); j.mem.write_region(o + 9, &v, 1); }
                }
                note(t, check(j, why), "texture record", why);
            }
            ok &= report("texture records", t, 40);
        }
        {   /* Seen-this-view bits already set. */
            Tally t;
            for (int it = 0; it < 200; ++it) {
                j = base;
                for (uint32_t nd : nodes) { const uint32_t w = (nd + 0x2E) & ~3u; j.wr32(w, (j.rd32(w) & ~0xE000u) | (rnd() & 0xE000u)); }
                note(t, check(j, why), "node bits", why);
            }
            ok &= report("node visibility bits", t, 150);
        }
        {   /* Another processor writes between any two commands: numbers. */
            Tally t;
            uint32_t lost = 0;
            static Run seen;
            for (uint32_t at = 0; at < n_ord; ++at)
                for (int k = 0; k < 6; ++k) {
                    j = base;
                    const uint32_t m = mats[rnd() % mats.size()];
                    if (k == 0) for (int q = 0; q < 12; ++q) { uint32_t u; float v = rndf(-4, 4); std::memcpy(&u, &v, 4); j.write_at(at, m + q * 4, u); }
                    if (k == 1) { const uint32_t w = (nodes[rnd() % nodes.size()] + 0x2E) & ~3u; j.write_at(at, w, b2.rd32(w) | (rnd() & 0xE000u)); }
                    if (k == 2) j.write_at(at, alloc + 4, b2.rd32(alloc + 4) - 0x20000u + (rnd() & 0x70u)); /* allocated elsewhere */
                    if (k == 3) j.write_at(at, b2.rd32(ph + 0x70) + (rnd() % 600u) * 4u, rnd());            /* camera, already read */
                    if (k == 4) j.write_at(at, ph + (rnd() % 44u) * 4u, rnd());                              /* header, already read */
                    if (k == 5) { const uint32_t w = (nodes[rnd() % nodes.size()] + 0x2E) & ~3u; for (uint32_t q = at; q < at + 3; ++q) j.write_at(q, w, b2.rd32(w) ^ ((q & 1) ? 0x4000u : 0x8000u)); }
                    if (at == 0 && (k == 3 || k == 4)) continue; /* before they are read: an input change, covered elsewhere */
                    std::snprintf(tag, sizeof tag, "writer %d at %u", k, at);
                    note(t, check(j, why, nullptr, &seen), tag, why);
                    for (const auto& e : seen.ev) lost += !e.ok;
                }
            std::printf("    lock-line stores lost and retried in these runs: %u\n", lost);
            ok &= report("writers between commands (numbers, bits, allocator)", t, 300) && lost > 20;
        }
        {   /* Structure changed under the job: must be reported, never silently wrong. */
            Tally t;
            const uint32_t b0 = b2.rd32(ph + 0xA4), b1 = b2.rd32(b0 + 248);
            for (uint32_t at = 1; at < n_ord; ++at)
                for (int k = 0; k < 3; ++k) {
                    j = base;
                    const uint32_t blk = (k == 2 && b1) ? b1 : b0;
                    if (k == 0) j.write_at(at, blk + 4, b2.rd32(blk + 4) ^ 1u);
                    if (k == 1) j.write_at(at, blk + 252, 5);
                    if (k == 2) j.write_at(at, blk, mats[0]);
                    std::snprintf(tag, sizeof tag, "structure %d at %u", k, at);
                    note(t, check(j, why), tag, why);
                }
            ok &= report("instance chain changed under the job", t, 50);
        }
        {   /* Model assets changed under the job: the one known difference. */
            Tally t;
            std::vector<uint32_t> as;
            for (const auto& o : base.fx.ops) if (o.h.cmd == 0x40u && o.h.lsa == 0x3F0F0u) as.push_back(o.h.ea + 0x14u);
            for (uint32_t at = 1; at < n_ord; at += 3) {
                j = base;
                const uint32_t ea = as[rnd() % as.size()];
                j.write_at(at, ea, b2.rd32(ea) ^ 0x100u);
                const int v = check(j, why);
                t.n[v]++;
            }
            std::printf("[INFO] model asset changed under the job (assets are read once, before the first effect): same %u, different %u\n",
                        t.n[kExact], t.n[kWrong]);
        }
    }
    if (!eligible) { std::printf("no eligible fixture\n"); ok = false; }
    std::printf("=== SUITE %s: %d eligible of %d ===\n", ok ? "PASS" : "FAIL", eligible, n);
    return ok ? 0 : 1;
}

/* fuzz <fixture> <start> <step> <count>: one input byte changed at a time, three edits each:
 * every byte the lifted job reads from memory and its entry local store (not code). */
static int run_fuzz(char** a) {
    Job base;
    if (!load_job(a[0], base)) return 2;
    std::vector<std::pair<int, uint32_t>> pos;
    std::vector<uint32_t> pg;
    for (auto& kv : base.mem.pages) pg.push_back(kv.first);
    std::sort(pg.begin(), pg.end());
    for (uint32_t k : pg) for (uint32_t i = 0; i < 4096; ++i) if (base.mem.pages[k].valid[i]) pos.push_back({0, (k << 12) + i});
    for (uint32_t i = 0; i < 262144; ++i)
        if ((i >= 0xC00 && i < 0xC80) || (i >= 0x273C0 && i < 0x29000) || (i >= 0x2C400 && i < 0x2C700) || (i >= 0x38000 && i < 0x39CC0))
            pos.push_back({1, i});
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
        std::printf("@ %u %d %08X\n", at, p.first, p.second);
        std::fflush(stdout);
        /* A decline has already been shown to touch nothing, so what follows is the lifted
         * job on a corrupt input, which need not end. */
        static Run only;
        only.stop_on_decline = true;
        execute(j, true, only);
        if (only.rc != W6Status::kOk && !only.st.effects_started && only.rc != W6Status::kErrorEffectSinkFailed) {
            t.n[kDeclined]++;
            continue;
        }
        const int v = check(j, why);
        t.n[v]++;
        if (v == kWrong) std::printf("W %u %s %08X ^%02X %s\n", at, p.first ? "LS" : "EA", p.second, x, why.c_str());
        else if (v >= kRefFailed) std::printf("R %u %s %08X ^%02X %s\n", at, p.first ? "LS" : "EA", p.second, x, why.c_str());
    }
    std::printf("T %u %u %u %u %u %u %u\n", total, t.n[0], t.n[1], t.n[2], t.n[3], t.n[4], t.n[5]);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    ref_init_images();
    int rc;
    if (!std::strcmp(argv[1], "fuzz") && argc >= 6) rc = run_fuzz(argv + 2);
    else rc = run_suite(argc - 1, argv + 1);
    std::fflush(stdout);
    return rc;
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
typedef struct {
    void* user;
    int  (*rd)(void*, uint32_t, void*, uint32_t);
    void (*wr)(void*, uint32_t, const void*, uint32_t);
    void (*tick)(void*);
    void (*log)(void*, int, uint32_t, uint32_t, uint32_t, const uint8_t*, int);
    int  (*pass)(void*, uint8_t*, uint32_t, uint32_t, uint32_t*);
    void (*leave)(void*, uint8_t*);
} JobHooks;
typedef struct {
    int done, pass_rc;
    uint32_t gets, lists, int_enable, event_mask, event_status, latch, resv_ea, resv_valid;
    uint32_t tag_status;
    uint8_t exit_ls[262144], exit_gpr[2048], end_ls[262144], end_gpr[2048];
} JobResult;

static const JobHooks* s_h;
static JobResult* s_r;
static spu_context* s_ctx;
static uint32_t s_cmds, s_dec_val;

static void fail(void) { longjmp(s_out, 1); }
static uint32_t ls_be32(const uint8_t* ls, uint32_t addr) {
    uint32_t a = addr & 0x3FFFCu;
    return ((uint32_t)ls[a] << 24) | ((uint32_t)ls[a+1] << 16) | ((uint32_t)ls[a+2] << 8) | ls[a+3];
}
static void put(spu_context* ctx, uint32_t lsa, uint32_t ea, uint32_t sz, uint32_t tag) {
    if (lsa + sz > 262144u) fail();
    s_h->tick(s_h->user);
    s_h->wr(s_h->user, ea, ctx->ls + lsa, sz);
    s_h->log(s_h->user, 'P', ea, tag, sz, ctx->ls + lsa, 1);
}
/* One command, from the lifted code or the native sink: the same path. Returns the
 * lock-line status (0 stored, 1 lost, 4 got) or -1. */
static int command(spu_context* ctx, uint32_t v, uint32_t lsa, uint32_t ea, uint32_t sz, uint32_t tag) {
    if (++s_cmds > 400000u) fail();
    lsa &= 0x3FFFFu;
    switch (v) {
    case 0x20: case 0x21: case 0x22: put(ctx, lsa, ea, sz, tag); return 0;
    case 0x40: case 0x41: case 0x42:
        if (lsa + sz > 262144u || !s_h->rd(s_h->user, ea, ctx->ls + lsa, sz)) fail();
        s_r->gets++;
        return 0;
    case 0xD0:
        s_h->tick(s_h->user);
        lsa &= 0x3FF80u; ea &= ~127u;
        if (!s_h->rd(s_h->user, ea, ctx->ls + lsa, 128)) return -1;
        memcpy(ctx->resv_line, ctx->ls + lsa, 128);
        ctx->resv_ea = ea; ctx->resv_valid = 1; ctx->atomic_stat = 4;
        s_h->log(s_h->user, 'L', ea, tag, 128, ctx->ls + lsa, 1);
        return 4;
    case 0xB4: {
        uint8_t cur[128];
        s_h->tick(s_h->user);
        lsa &= 0x3FF80u; ea &= ~127u;
        if (!s_h->rd(s_h->user, ea, cur, 128)) return -1;
        ctx->atomic_stat = !(ctx->resv_valid && ctx->resv_ea == ea && memcmp(cur, ctx->resv_line, 128) == 0);
        ctx->resv_valid = 0;
        if (!ctx->atomic_stat) s_h->wr(s_h->user, ea, ctx->ls + lsa, 128);
        s_h->log(s_h->user, 'C', ea, tag, 128, ctx->ls + lsa, ctx->atomic_stat == 0);
        return (int)ctx->atomic_stat; }
    case 0x24: case 0x25: case 0x26: case 0x44: case 0x45: case 0x46: {
        uint32_t cur = lsa;
        s_r->lists++;
        for (uint32_t i = 0; i < sz / 8u; ++i) {
            uint32_t sf = ls_be32(ctx->ls, (ea & 0x3FFFFu) + i * 8u);
            uint32_t el = ls_be32(ctx->ls, (ea & 0x3FFFFu) + i * 8u + 4u);
            uint32_t n = sf & 0x7FFFu, at = ((cur & ~15u) | (el & 15u)) & 0x3FFFFu;
            if (n) {
                if (v < 0x40u) put(ctx, at, el, n, tag);
                else { if (at + n > 262144u || !s_h->rd(s_h->user, el, ctx->ls + at, n)) fail(); s_r->gets++; }
                cur = ((cur & ~15u) + ((n + 15u) & ~15u)) & 0x3FFFFu;
            }
            if (sf >> 31) break;
        }
        return 0; }
    case 0xC0: case 0xC8: case 0xCC:
        s_h->tick(s_h->user);
        s_h->log(s_h->user, 'B', v, tag, 0, NULL, 1);
        return 0;
    default: fprintf(stderr, "REF FATAL: MFC_Cmd 0x%X\n", v); exit(4);
    }
}
int ref_mfc(uint32_t cmd, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t tag) { return command(s_ctx, cmd, lsa, ea, size, tag); }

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
    case MFC_Cmd: if (command(ctx, v, ctx->mfc_lsa, ctx->mfc_eal, ctx->mfc_size, ctx->mfc_tag & 31u) < 0) fail(); return;
    default: fprintf(stderr, "REF FATAL: wrch %u\n", channel); exit(4);
    }
}
u128 spu_rdch(spu_context* ctx, uint32_t channel) {
    u128 r; memset(&r, 0, sizeof(r));
    switch (channel) {
    case MFC_RdTagStat: r._u32[0] = ctx->mfc_tag_status; break;
    case MFC_RdAtomicStat: r._u32[0] = ctx->atomic_stat; break;
    case MFC_RdTagMask: r._u32[0] = ctx->mfc_tag_mask; break;
    case SPU_RdDec: r._u32[0] = s_dec_val; break; /* held: timing is not part of the comparison */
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

int w6_entry_hook(spu_context* ctx) {
    uint32_t tag = ctx->mfc_tag;
    int rc = s_h->pass(s_h->user, ctx->ls, ctx->gpr[3]._u32[0], ctx->gpr[4]._u32[0], &tag);
    s_r->pass_rc = rc;
    if (rc == 2) fail();
    if (rc == 1) ctx->mfc_tag = tag;
    return rc;
}
void w6_exit_hook(spu_context* ctx) {
    memcpy(s_r->exit_ls, ctx->ls, 262144);
    memcpy(s_r->exit_gpr, ctx->gpr, 2048);
    s_r->int_enable = ctx->int_enable; s_r->event_mask = ctx->event_mask; s_r->event_status = ctx->event_status;
    s_r->latch = ctx->mfc_tag; s_r->resv_ea = ctx->resv_ea; s_r->resv_valid = ctx->resv_valid;
    s_h->leave(s_h->user, ctx->ls);
}

void ref_init_images(void) {
    s_reg_phase = 0; gt5p_wwsjob_spu_recomp_register();
    s_reg_phase = 1; gt5p_b0173BF00_spu_recomp_register();
}

void ref_run_job(const uint8_t* ls, const uint8_t* gpr, uint32_t image_id, uint32_t int_enable, uint32_t event_mask,
                 const JobHooks* h, JobResult* out) {
    static spu_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    memset(out, 0, sizeof(*out));
    ctx.ls = ctx.ls_store;
    memcpy(ctx.ls_store, ls, 262144);
    memcpy(ctx.gpr, gpr, 2048);
    ctx.pc = 0x31B0u;
    ctx.image_id = (int32_t)image_id;
    ctx.int_enable = int_enable;
    ctx.event_mask = event_mask;
    ctx.status = SPU_STATUS_RUNNING;
    s_h = h; s_r = out; s_ctx = &ctx;
    s_cmds = 0; s_replay_done = 0; s_dec_val = 0x7FFFFFFFu;
    g_spu_trampoline_fn = lookup_fn(ctx.pc);
    if (setjmp(s_out)) { g_spu_trampoline_fn = NULL; return; }
    while (!s_replay_done && ctx.status == SPU_STATUS_RUNNING) {
        spu_fn fn = g_spu_trampoline_fn ? g_spu_trampoline_fn : lookup_fn(ctx.pc);
        g_spu_trampoline_fn = NULL;
        if (!fn) fail();
        fn(&ctx);
    }
    memcpy(out->end_ls, s_end_ls, 262144);
    memcpy(out->end_gpr, s_end_gpr, 2048);
    out->done = s_replay_done;
}
'''


def patched_body() -> str:
    # The lifted body with the two observation points of the pass call: its entry
    # (0x5158, where a native pass may take it) and its return (0x42FC).
    src = LIFTED_W6.read_text()
    entry = "void gt5p_b0173BF00_spu_func_00005158(spu_context* ctx) {\n"
    inc = '#include "../../runtime/spu/spu_helpers.h"'
    ret = "ctx->gpr[0] = spu_link(0x42FC); {"
    if src.count(entry) != 1 or src.count(ret) != 1 or inc not in src:
        raise SystemExit("lifted b0173BF00 does not have the expected pass call")
    src = src.replace(entry, entry + "        if (w6_entry_hook(ctx)) { SPU_RET(ctx); }\n")
    end = src.index("\n", src.index(ret))
    src = src[:end] + "\n        w6_exit_hook(ctx);" + src[end:]
    return src.replace(inc, inc + "\nint w6_entry_hook(spu_context*); void w6_exit_hook(spu_context*);", 1)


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
    ap.add_argument("--planted", action="store_true", help="also: the suite must reject each deliberately wrong list-pass build")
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
        body_c = tdir / "body.c"
        body_c.write_text(patched_body(), encoding="utf-8")
        out_exe = tdir / "native_w6_test.exe"

        # Same include layout as the replay oracle's build.
        inc = " ".join(f'-I"{d}"' for d in (
            RUNTIME / "runtime" / "spu", RUNTIME / "include",
            RUNTIME / "runtime" / "ppu", REPO / "src", LIFTED_W6.parent))
        build_bat = tdir / "build.cmd"
        lines = ["@echo off", f'call "{vcvars}" >nul 2>&1']
        ref = "-O2 -msse4.1 -w -std=c17 -DNDEBUG -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES"
        for src, obj, fl in (
                (NATIVE_W6_CPP, "native_w6.obj", "-std=c++17 -O2 -msse4.1 -mfma -ffp-contract=off -Wall -Wextra"),
                (harness_cpp, "harness.obj", "-std=c++17 -O2 -w"),
                (ref_glue_c, "ref_glue.obj", ref),
                (body_c, "w6_ref.obj", ref),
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
        suite = subprocess.run([str(out_exe)] + files, timeout=args.timeout, capture_output=True, text=True)
        print(suite.stdout, suite.stderr, sep="", flush=True)
        rc = suite.returncode
        if rc not in (0, 1):
            print(f"harness exit {rc & 0xFFFFFFFF:#x}")
        ELIGIBLE.update(x.split("[EXACT] ")[1].split(": ")[0] for x in suite.stdout.splitlines() if x.startswith("[EXACT] "))
        ELIGIBLE_LIST.update(x.split("[EXACT] ")[1].split(": ")[0] for x in suite.stdout.splitlines() if x.startswith("[EXACT] ") and "list pass" in x)
        if args.planted and rc == 0:
            rc = planted(clang, vcvars, inc, tdir, objs, files, args.timeout)
        if args.fuzz and (rc == 0 or args.fuzz_anyway):
            rc = fuzz(out_exe, files, args.fuzz)
        return rc


# (what is wrong, text in the native source, replacement): each must be caught by a check of its own kind.
PLANTED = [
    ("a changed submesh record is ignored", "const bool changed = std::memcmp(sub, v.rec, 48) != 0;", "const bool changed = false;"),
    ("only the values of a changed record are taken", "const ListDraw& d = *cur;", "ListDraw d = v.draw; if (changed) { d.idx_count = fresh.idx_count; d.vtx_rsx_off = fresh.vtx_rsx_off; d.idx_rsx_off = fresh.idx_rsx_off; d.vtx_count = fresh.vtx_count; }"),
    ("a record that became visible stays hidden", "if (!drawn) { ++visit_no; continue; }", "if (!drawn || !v.drawn) { ++visit_no; continue; }"),
    ("an unindexed draw is dropped", "else emit_arrays(rsx, d.vtx_count);", ""),
    ("an unsupported late record is skipped", "hand_off_inside(i, node, v, sub);\n                return done(W6Status::kErrorLateInputUnsupported);", "hand_off_inside(i, node, v, sub);\n                continue;"),
    ("a jump that is not taken forgets the shader pass", "if (sel < n) select = true;", "select = true;"),
    ("a select keeps the shader pass", "if (v.select) have_spass = false;", ""),
    ("reads after the last draw are ignored", "if (node.tail_read) mfc.touch(kAsset);", ""),
    ("the context's held vertex program is ignored", "if (L.r(0x3885C) == v.hdr_ea) return;", ""),
    ("the program window keeps 112 bytes", "std::memmove(win, win + 384, 128);", "std::memmove(win, win + 384, 112);"),
    ("a half-float surface is accepted", "return rd_be32(ls + 0x384C0) - 11u <= 1u;", "(void)ls; return false;"),
    ("the cached product is used although stale", "list_matrix(ls).stale ? mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0)) :", "false ? mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0)) :"),
    ("a clean product is computed again", "list_matrix(ls).stale ? mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0)) :", "true ? mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0)) :"),
    ("the wrong dirty half decides", "rd_be32(ls + 0x39A8C) & (1u << ListMatrix::kProduct)", "rd_be16(ls + 0x39A8A) & (1u << ListMatrix::kProduct)"),
    ("the product takes the view matrix", "mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0))", "mat4_mul_spu(rd_mat4_be(ls + 0x39480), rd_mat4_be(ls + 0x390C0))"),
    ("the stale bit is not cleared", "L.w(0x39A8C, L.r(0x39A8C) & ~(1u << ListMatrix::kProduct));", ""),
    ("the whole stale word is cleared", "L.w(0x39A8C, L.r(0x39A8C) & ~(1u << ListMatrix::kProduct));", "L.w(0x39A8C, 0);"),
    ("pending changes are dropped", "const uint32_t both = (mx.pending << 16) | mx.pending,", "const uint32_t both = 0,"),
    ("a clean register is sent again", "if ((mx.dirty & bit) || mx.sent != ListMatrix::kProduct) {", "if (true) {"),
    ("a new binding does not force a send", "mx.sent = 0xFFu;\n        mx.groups |= 1u;", "mx.groups |= 1u;"),
    ("a program select takes another entry", "key == 10000u ? 1u : key == 10002u ? 2u : 0u", "key == 10000u ? 1u : key == 10002u ? 1u : 0u"),
    ("a level-of-detail test is off by one", "n[0x11] < 1u || n[0x10] > 1u", "n[0x11] < 1u || n[0x10] > 2u"),
    ("the matrix product is the other way round", "mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0))", "mat4_mul_spu(rd_mat4_be(ls + 0x390C0), rd_mat4_be(ls + 0x388C0))"),
    ("a visibility store is skipped for a bit already set", "if (old_flags & 0x2000u) {\n            stats.instances_culled++;\n            continue;\n        }\n        have_spass = false;\n        for (const ListVisit&", "if (old_flags & 0x6000u) {\n            stats.instances_culled++;\n            continue;\n        }\n        have_spass = false;\n        for (const ListVisit&"),
    ("the texture cache ignores a change", "if (d.tex_ea != cur_tex_ea) {", "if (cur_tex_ea == 0) {"),
    ("the vertex format is called every draw", "if (d.vfmt_ea != cur_vfmt_ea) {", "if (true) {"),
    ("a draw reserves one word less", "if (!rsx.reserve((n + 8u) * 4u)) return;", "if (!rsx.reserve((n + 7u) * 4u)) return;"),
    ("a batch boundary is at 255 indices", "const uint32_t n = (idx_count + 255u) >> 8;", "const uint32_t n = (idx_count + 254u) >> 8;"),
    ("the default-texture rule is not declined", "&& r[9] != 0;", "&& true;"),
    ("the alpha reference test is not repeated", "(pl.state[0x9B] & 0xF0u)", "(pl.state[0x9B] & 0xE0u)"),
    ("the viewport is taken as the surface", "{ (wh & 0xFFFF0000u) | (xy >> 16), (wh << 16) | (xy & 0xFFFFu) }", "{ wh_x, wh_y }"),
    ("an index read leaves the tag channel alone", "if (!mfc.read(pl.list_ea + i * 4u, w, 4, kAsset))", "if (!mem.read(pl.list_ea + i * 4u, w, 4))"),
    ("a changed list entry goes unnoticed", "if (rd_be32(w) != pl.list[i]) {", "if (false) {"),
]


TAG_FAULTS = {"a jump that is not taken forgets the shader pass", "a select keeps the shader pass", "reads after the last draw are ignored"}
# Only where the opaque program pair was captured.
PLANTED_OPAQUE = [
    ("a refilled cache way loses its number", "(a & 0xFFFFFC00u) | (t[0] & 0x1FEu)", "a & 0xFFFFFC00u"),
    ("an opaque draw keeps the state record", "have_state = have_spass = false;", "have_spass = false;"),
    ("an opaque draw keeps the register binding", "mx.active = 0; /* every", "/* every"),
    ("a change of coverage is not sent", "} else if (d.coverage != depth_coverage) {", "} else if (false) {"),
    ("an alpha draw does not end the opaque mode", "depth_mode = false;\n            }", "}"),
    ("the second table word is not looked up", "if (!io.word(pl.depth_tab_ea + 4u, &fp_ea))", "fp_ea = pl.depth_fp.hdr_ea; if (false)"),
]


def planted(clang: str, vcvars: str, inc: str, tdir: pathlib.Path, objs: str, files: list[str], timeout: int) -> int:
    source = NATIVE_W6_CPP.read_text(encoding="utf-8")
    lists = [f for f in files if f in ELIGIBLE_LIST]
    missed = 0
    deep = [f for f in lists if f.replace("\\", "/").endswith("w6_fixtures/w6_job_04.bin")]  # most flush boundaries near reads
    opaque = [f for f in lists if f.replace("\\", "/").endswith("w6_fixtures/w6_job_03.bin")]
    plan = [(x, (deep or lists)[0] if x[0] in TAG_FAULTS else (deep or lists)[0] if "index read" in x[0] else lists[0]) for x in PLANTED] + [(x, opaque[0]) for x in PLANTED_OPAQUE if opaque]
    for (what, old, new), target in plan:
        assert source.count(old) == 1, (what, source.count(old))
        (tdir / "planted.cpp").write_text(source.replace(old, new), encoding="utf-8")
        (tdir / "planted.cmd").write_text("\r\n".join([
            "@echo off", f'call "{vcvars}" >nul 2>&1',
            f'"{clang}" -std=c++17 -O2 -msse4.1 -mfma -ffp-contract=off -w -D_CRT_SECURE_NO_WARNINGS {inc} -c "{tdir / 'planted.cpp'}" -o "{tdir / 'planted.obj'}" || exit /b 1',
            f'"{clang}" -o "{tdir / 'planted.exe'}" {objs.replace("native_w6.obj", "planted.obj")} || exit /b 1']) + "\r\n", encoding="utf-8")
        b = subprocess.run(["cmd", "/c", str(tdir / "planted.cmd")], capture_output=True, text=True)
        if b.returncode:
            print("PLANTED BUILD FAILED:", what, b.stderr[-400:])
            return 2
        r = subprocess.run([str(tdir / "planted.exe"), target], timeout=timeout, capture_output=True, text=True, env={**os.environ, "W6_SUITE_ANYWAY": "1"})
        hit = [x.split("] ")[1].split(":")[0] for x in r.stdout.splitlines() if x.startswith("[FAIL]")]
        missed += not hit
        print(f"    {'caught' if hit else 'MISSED'}: {what}" + (f"  ({', '.join(hit[:3])})" if hit else ""))
    print(f"[{'PASS' if not missed else 'FAIL'}] planted native faults: {len(plan) - missed} of {len(plan)} caught")
    return 1 if missed else 0


def fuzz(exe: pathlib.Path, files: list[str], stride: int) -> int:
    """Byte mutations over every input, `stride` apart (1 = all), in worker processes: a
    crash or hang is recorded against its input and skipped past."""
    import concurrent.futures as cf
    workers = max(2, (os.cpu_count() or 4) - 4)
    bad, totals = 0, [0] * 6
    for f in files:
        probe = subprocess.run([str(exe), "fuzz", f, "0", "1", "1"], capture_output=True, text=True, timeout=300)
        last = probe.stdout.splitlines()[-1].split() if probe.stdout else []
        if not last or last[0] != "T" or f not in ELIGIBLE:
            continue

        def worker(w: int):
            at, out, crashes, tot = w * stride, [], [], [0] * 6
            while True:
                try:
                    r = subprocess.run([str(exe), "fuzz", f, str(at), str(stride * workers), "300"],
                                       capture_output=True, text=True, timeout=90)
                    text, done = r.stdout, r.returncode == 0
                except subprocess.TimeoutExpired as e:
                    text, done = (e.stdout or b"").decode() if isinstance(e.stdout, bytes) else (e.stdout or ""), False
                lines = text.splitlines()
                out += [x for x in lines if x[:2] in ("W ", "R ")]
                if done:
                    t = lines[-1].split()
                    tot = [a + int(b) for a, b in zip(tot, t[2:8])]
                    at += stride * workers * 300
                    if at >= int(t[1]):
                        return out, crashes, tot
                else:
                    last = [x for x in lines if x.startswith("@")]
                    if not last:
                        return out + ["W worker failed to start"], crashes, tot
                    crashes.append(last[-1])
                    at = int(last[-1].split()[1]) + stride * workers

        with cf.ThreadPoolExecutor(workers) as ex:
            for out, crashes, tot in ex.map(worker, range(workers)):
                for line in out + [f"crash or hang (either side) {c}" for c in crashes]:
                    print("   ", line)
                totals = [x + y for x, y in zip(totals, tot)]
                bad += sum(1 for x in out if x.startswith("W"))
                totals[3] += len(crashes)
    ok = bad == 0 and totals[0] > 0
    print(f"[{'PASS' if ok else 'FAIL'}] byte mutations: exact {totals[0]}, declined {totals[1]}, wrong {bad}; not parity: "
          f"terminal {totals[4]}, input changed {totals[5]}, reference failed or crashed {totals[3]}")
    return 0 if ok else 1


ELIGIBLE: set[str] = set()
ELIGIBLE_LIST: set[str] = set()


if __name__ == "__main__":
    raise SystemExit(main())
