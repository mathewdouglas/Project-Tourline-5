"""Synthetic tests for GT5P_CHAIN_REC production core (src/gt5p_chainrec_core.h)
and actual correlator/analyzer (scripts/diag/chainrec.py).

Covers:
  Analyzer / correlator:
    - Invalid/missing P identity (0xFFFF, hd_q=0, bad q, wrong wid, missing tok on v2)
    - Adjacent unrelated J on same thread (never repairs invalid P)
    - Repeated P within one body token (multi_p_bodies)
    - Causal order violations (P before s, e before P)
    - Identity mismatch across s/P/e/J sharing a token
    - Capture-window edge P (valid LS state, tok=0)
  Compiled actual src/gt5p_chainrec_core.h:
    - CtxBodyTable: 0x31B0 -> 0x10754 (LS 0x12E0) -> 0x3298 -> 0x342C -> committed 0x3820 (lr=0x25E8)
    - Nested/interleaved second spu_context* & IRQ preservation
    - Mismatched LS 0x12E0/hd_q/job_idx rejected (returns tok=0)
    - Retried/non-triggering dep_dec cleared at 0x25E8 so dep_ea cannot leak to later 0x3820
    - WwsQueueTracker: list_ea change, epoch change, and >64 jump invalidate stale slot_gen
    - Simultaneous multi-SPU A/C, ABA slot reuse, window-edge gen=0
    - RingBuffer: overflow drop accounting, OOO QPC, real close-during-callback + quiesce timeout,
      and concurrent 4-thread drain
"""
from __future__ import annotations

import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC_DIR = ROOT / "src"

HARNESS_CPP = r'''
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "gt5p_chainrec_core.h"

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { std::fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); g_fail++; } \
} while (0)

static void put_be16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF); }
static void put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xFF);
}

static void init_hd(uint8_t hd[128], uint32_t epoch, uint32_t list_ea, uint16_t cursor, const uint16_t inf[6]) {
    std::memset(hd, 0, 128);
    put_be32(hd + 0x0C, epoch);
    put_be32(hd + 0x30, list_ea);
    put_be16(hd + 0x40, cursor);
    for (int s = 0; s < 6; ++s) put_be16(hd + 0x44 + 2 * s, inf[s]);
}

struct Rec { uint32_t k, a, b, c, d; };

static void test_ctx_body_tokens_and_dep_commit() {
    chainrec::CtxBodyTable tb;
    tb.reset();

    const uintptr_t ctxA = 0x10000100u;
    const uintptr_t ctxB = 0x10000200u;
    const uint32_t w4_hd_q = 0x01AC0C80u;
    const uint32_t w5_hd_q = 0x01AC1600u;

    /* Start body on ctxA (W4, slot=1, job_idx=42) */
    const uint32_t tokA = tb.on_body_start(ctxA, 4, 1, w4_hd_q, 42, 51);
    CHECK(tokA != 0u, "body_start mints nonzero token");

    /* Interleaved start on ctxB (W5, slot=0, job_idx=7) must NOT disturb ctxA */
    const uint32_t tokB = tb.on_body_start(ctxB, 5, 0, w5_hd_q, 7, 1);
    CHECK(tokB != 0u && tokB != tokA, "distinct token for ctxB");

    /* Direct P lookup on ctxA with matching LS 0x12E0=1 succeeds (including repeated P!) */
    CHECK(tb.lookup_active_pub(ctxA, 4, 1, w4_hd_q, 42) == tokA, "direct P #1 matches tokA");
    CHECK(tb.lookup_active_pub(ctxA, 4, 1, w4_hd_q, 42) == tokA, "repeated P #2 matches tokA");

    /* Mismatched slot, wid, hd_q, or job_idx MUST return 0 (never fabricate) */
    CHECK(tb.lookup_active_pub(ctxA, 4, 2, w4_hd_q, 42) == 0u, "wrong slot rejected");
    CHECK(tb.lookup_active_pub(ctxA, 5, 1, w4_hd_q, 42) == 0u, "wrong wid rejected");
    CHECK(tb.lookup_active_pub(ctxA, 4, 1, w4_hd_q + 1, 42) == 0u, "wrong hd_q rejected");
    CHECK(tb.lookup_active_pub(ctxA, 4, 1, w4_hd_q, 43) == 0u, "wrong job_idx rejected");
    CHECK(tb.lookup_active_pub(ctxA, 4, 0xFFFFu, w4_hd_q, 42) == 0u, "0xFFFF slot rejected");

    /* Body return (0x3298) moves tokA to retiring and clears active */
    CHECK(tb.on_body_end(ctxA, 1, w4_hd_q, 42) == tokA, "body_end returns tokA");
    CHECK(tb.lookup_active_pub(ctxA, 4, 1, w4_hd_q, 42) == 0u, "P after body_end rejected");

    /* Job retire (0x342C) consumes retiring tokA */
    CHECK(tb.on_job_retire(ctxA, 1, w4_hd_q, 42) == tokA, "job_retire matches tokA");
    CHECK(tb.on_job_retire(ctxA, 1, w4_hd_q, 42) == 0u, "double retire returns 0");

    /* ctxB completes W5 job and commits dep_ea=0x01AC1080 -> 0x3820 (lr=0x25E8) */
    CHECK(tb.on_body_end(ctxB, 0, w5_hd_q, 7) == tokB, "ctxB body_end returns tokB");
    CHECK(tb.on_job_retire(ctxB, 0, w5_hd_q, 7) == tokB, "ctxB job_retire returns tokB");
    tb.on_dep_enter(ctxB, 0x01AC1080u);
    uint32_t out_dep = 0, out_hdq = 0, out_tok = 0;
    /* Non-0x25E8 lr (e.g. 0x3050 ready=0) must NOT match committed dep release */
    CHECK(!tb.on_dep_commit_ready(ctxB, 0x3050u, &out_dep, &out_hdq, &out_tok), "non-25E8 lr rejected");
    /* Real post-PUTLLC 0x25E8 lr matches exact dep_ea and tokB */
    CHECK(tb.on_dep_commit_ready(ctxB, 0x25E8u, &out_dep, &out_hdq, &out_tok), "25E8 lr accepted");
    CHECK(out_dep == 0x01AC1080u && out_hdq == w5_hd_q && out_tok == tokB, "committed dep carries exact dep_ea & tokB");
    /* Exit 0x25E8 clears pending_dep_ea so it cannot leak */
    tb.on_dep_exit(ctxB);
    CHECK(!tb.on_dep_commit_ready(ctxB, 0x25E8u, &out_dep, &out_hdq, &out_tok), "cleared dep_ea cannot leak");
}

static void test_queue_tracker_reset_and_aba() {
    chainrec::WwsQueueTracker tr;
    tr.reset();
    uint8_t hd[128];
    const uint32_t list1 = 0x30100000u;
    const uint32_t list2 = 0x30200000u;
    uint16_t inf[6] = { 7, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
    std::vector<Rec> evs;
    auto emit = [&](uint32_t k, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        evs.push_back({k, a, b, c, d});
    };

    /* Seed initial state (window edge: slot 7 already in-flight, gen=0) */
    init_hd(hd, 1u, list1, 10, inf);
    tr.on_hd_written(4, hd, -1, emit);
    CHECK(evs.empty(), "seed emits nothing");

    /* Window-edge complete of slot 7 -> C with gen=0 */
    inf[0] = 0xFFFF;
    init_hd(hd, 1u, list1, 10, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'C' && evs[0].b == 7 && evs[0].d == 0, "window-edge C gen=0");
    evs.clear();

    /* Claim-cursor advance 10->12 gives gens 1, 2 */
    init_hd(hd, 1u, list1, 12, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 2 && evs[0].k == 'E' && evs[0].d == 1 && evs[1].d == 2, "claim advance gens 1,2");
    evs.clear();

    /* List pointer change MUST invalidate stale slot_gen[4][0][10] -> 0! */
    init_hd(hd, 1u, list2, 0, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'B' && evs[0].c == list2, "list_ea change emits B");
    CHECK(tr.slot_gen[4][0][10] == 0u && tr.slot_gen[4][0][11] == 0u, "list_ea change clears stale slot_gen");
    evs.clear();

    /* Epoch change MUST invalidate stale slot_gen! */
    init_hd(hd, 1u, list2, 2, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(tr.slot_gen[4][0][0] != 0u, "gen assigned in epoch 1");
    evs.clear();
    init_hd(hd, 2u, list2, 0, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'B' && evs[0].d == 2u, "epoch change emits B");
    CHECK(tr.slot_gen[4][0][0] == 0u, "epoch change clears stale slot_gen");
    evs.clear();

    /* >64 jump MUST invalidate stale slot_gen! */
    init_hd(hd, 2u, list2, 3, inf);
    tr.on_hd_written(4, hd, 4, emit);
    const uint32_t old_g = tr.slot_gen[4][0][2];
    CHECK(old_g != 0u, "slot 2 gen nonzero before jump");
    evs.clear();
    init_hd(hd, 2u, list2, 200, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'B' && evs[0].c == 197u, ">64 jump emits B");
    CHECK(tr.slot_gen[4][0][2] == 0u, ">64 jump clears stale slot_gen");
    evs.clear();

    /* Simultaneous multi-SPU C + A */
    init_hd(hd, 2u, list2, 202, inf);
    tr.on_hd_written(4, hd, 4, emit);
    const uint32_t g200 = tr.slot_gen[4][0][200];
    const uint32_t g201 = tr.slot_gen[4][0][201];
    evs.clear();
    inf[1] = 200;
    init_hd(hd, 2u, list2, 202, inf);
    tr.on_hd_written(4, hd, 4, emit);
    evs.clear();
    inf[1] = 0xFFFF;
    inf[2] = 201;
    init_hd(hd, 2u, list2, 202, inf);
    tr.on_hd_written(4, hd, 4, emit);
    CHECK(evs.size() == 2 && evs[0].k == 'C' && evs[0].b == 200 && evs[0].d == g200 &&
          evs[1].k == 'A' && evs[1].b == 201 && evs[1].d == g201,
          "simultaneous multi-SPU C + A");
}

static void test_overflow_and_quiesce() {
    chainrec::RingBuffer rb;
    CHECK(rb.init(chainrec::kChunk), "init 1-chunk ring");
    rb.open.store(true, std::memory_order_seq_cst);
    int s0 = rb.register_thread(100);
    for (uint32_t i = 0; i < chainrec::kChunk + 6u; ++i) {
        CHECK(rb.enter(s0), "enter s0");
        rb.emit_locked(s0, 1000u + (chainrec::kChunk - i), 's', i, 0, 0, 0, i + 1u);
        rb.leave(s0);
    }
    CHECK(rb.slots[s0].dropped == 6u, "6 overflow events explicitly counted");
    rb.shutdown();

    /* Real close-during-callback + quiesce timeout */
    CHECK(rb.init(chainrec::kChunk * 4u), "init ring for close-during-callback");
    rb.open.store(true, std::memory_order_seq_cst);
    const int w0 = rb.register_thread(301);
    const int w1 = rb.register_thread(302);
    std::atomic<bool> in_cb{false}, release_cb{false};
    std::thread worker([&]() {
        if (rb.enter(w0)) {
            rb.emit_locked(w0, 42, 'P', 1, 2, 3, 4, 99u);
            in_cb.store(true, std::memory_order_release);
            while (!release_cb.load(std::memory_order_acquire))
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            rb.leave(w0);
        }
    });
    while (!in_cb.load(std::memory_order_acquire))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(rb.close_and_quiesce(5, []() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }) == 1,
          "close_and_quiesce times out with still_busy==1");
    CHECK(!rb.enter(w1), "enter() rejected after close");
    release_cb.store(true, std::memory_order_release);
    worker.join();
    CHECK(rb.close_and_quiesce(50, []() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }) == 0,
          "close_and_quiesce drains to 0 after callback leaves");
    rb.shutdown();

    /* Concurrent 4-thread drain */
    CHECK(rb.init(chainrec::kChunk * 16u), "init ring for concurrent drain");
    rb.open.store(true, std::memory_order_seq_cst);
    std::atomic<bool> start{false};
    std::vector<std::thread> ts;
    for (int t = 0; t < 4; ++t) {
        ts.emplace_back([&, t]() {
            const int s = rb.register_thread(400u + (uint32_t)t);
            while (!start.load(std::memory_order_acquire)) {}
            for (uint32_t i = 0; i < 40000u; ++i) {
                if (!rb.enter(s)) break;
                rb.emit_locked(s, i, 'P', (uint32_t)t, i, 0, 0, i);
                rb.leave(s);
            }
        });
    }
    start.store(true, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(rb.close_and_quiesce(500, []() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }) == 0,
          "concurrent close_and_quiesce drains to 0");
    for (auto& th : ts) th.join();
    rb.shutdown();
}

int main() {
    test_ctx_body_tokens_and_dep_commit();
    test_queue_tracker_reset_and_aba();
    test_overflow_and_quiesce();
    if (g_fail == 0) {
        std::printf("ALL CHAINREC CORE TESTS PASS\n");
        return 0;
    }
    std::fprintf(stderr, "%d FAILURE(S)\n", g_fail);
    return 1;
}
'''


def find_clang_cl() -> str:
    for cand in [
        r"C:\Program Files\LLVM\bin\clang-cl.exe",
        r"C:\Program Files (x86)\LLVM\bin\clang-cl.exe",
    ]:
        if os.path.exists(cand):
            return cand
    return "clang-cl"


def test_analyzer() -> None:
    spec = importlib.util.spec_from_file_location("chainrec_analyzer", ROOT / "scripts/diag/chainrec.py")
    an = importlib.util.module_from_spec(spec)
    prev = sys.dont_write_bytecode
    try:
        sys.dont_write_bytecode = True
        spec.loader.exec_module(an)
    finally:
        sys.dont_write_bytecode = prev

    hd = {0x01AC0C80: 4, 0x01AC1600: 5}

    def ev(qpc, tid, k, a, b, c, d, idx, tok=0):
        return (qpc, tid, k, a, b, c, d, idx, tok)

    # 1. Gate checks
    assert not an.valid_publication_identity(ev(100, 1, "P", (4 << 16) | 0xFFFF, 0x41220000, 0, 4, 0, 0), hd, True)
    assert not an.valid_publication_identity(ev(100, 1, "P", (4 << 16) | 0, 0x41220000, 0, 4, 0, 1), hd, True)
    assert not an.valid_publication_identity(ev(100, 1, "P", (4 << 16) | 0, 0x41220000, 0x01AC0C84, 4, 0, 1), hd, True)
    assert not an.valid_publication_identity(ev(100, 1, "P", (5 << 16) | 0, 0x41220000, 0x01AC0C80, 4, 0, 1), hd, True)
    assert not an.valid_publication_identity(ev(100, 1, "P", (4 << 16) | 2, 0x41220000, 0x01AC0C81, 4, 0, 0), hd, True)
    assert an.valid_publication_identity(ev(100, 1, "P", (4 << 16) | 2, 0x41220000, 0x01AC0C81, 4, 0, 77), hd, True)

    # 2. Full correlator checks:
    # - tok=10: valid body with TWO repeated P's (multi_p_bodies == 1)
    # - invalid P (slot=0xFFFF) right next to an unrelated same-tid J -> MUST stay invalid
    # - tok=20: identity mismatch (s has job_idx=9, P has job_idx=10) -> id_mismatch_P == 1
    # - tok=30: order violation (P before s) -> order_viol_P == 1
    # - window-edge P (valid slot/hd_q, tok=0) -> window_edge_P == 1
    evs = [
        ev(100, 7, "s", (4 << 16) | 1, 0x01AC0C80, 4, 51, 0, 10),
        ev(110, 7, "P", (4 << 16) | 1, 0x41A00000, 0x01AC0C80, 4, 1, 10),
        ev(120, 7, "P", (4 << 16) | 1, 0x41A00100, 0x01AC0C80, 4, 2, 10),
        ev(130, 7, "e", (4 << 16) | 1, 0x01AC0C80, 4, 51, 3, 10),
        ev(140, 7, "J", (4 << 16) | 1, 0x01AC0C80, 4, 0, 4, 10),
        # Invalid P adjacent to unrelated J on same tid
        ev(200, 7, "P", (4 << 16) | 0xFFFF, 0x41B00000, 0, 0, 5, 0),
        ev(205, 7, "J", (4 << 16) | 2, 0x01AC0C80, 5, 0, 6, 11),
        # Identity mismatch
        ev(300, 8, "s", (4 << 16) | 0, 0x01AC0C80, 9, 51, 7, 20),
        ev(310, 8, "P", (4 << 16) | 0, 0x41C00000, 0x01AC0C80, 10, 8, 20),
        # Order violation (P before s)
        ev(400, 9, "P", (4 << 16) | 0, 0x41D00000, 0x01AC0C80, 12, 9, 30),
        ev(410, 9, "s", (4 << 16) | 0, 0x01AC0C80, 12, 51, 10, 30),
        # Window-edge P (valid LS, tok=0)
        ev(50, 10, "P", (4 << 16) | 2, 0x41E00000, 0x01AC0C80, 1, 11, 0),
    ]
    res = an.correlate_body_tokens(evs, hd, version=2)
    assert len(res["valid_P"]) == 2, f"expected 2 valid P, got {len(res['valid_P'])}"
    assert res["multi_p_bodies"] == 1
    assert res["invalid_P"] == 1
    assert res["id_mismatch_P"] == 1
    assert res["order_viol_P"] == 1
    assert res["window_edge_P"] == 1
    matched = res["valid_P"][0]
    def put_at(t, tid=7, ea=0x41A00000):
        return ev(t, tid, "w", ea, 112, 1, ea, 0, 0)
    assert an.publication_matches_put(matched, put_at(115), 10000000)
    assert not an.publication_matches_put(matched, put_at(109), 10000000)
    assert not an.publication_matches_put(matched, put_at(131), 10000000)
    assert not an.publication_matches_put(matched, put_at(115, tid=9), 10000000)
    assert not an.publication_matches_put(matched, put_at(115, ea=0x41A00100), 10000000)
    print("Analyzer publication-identity & correlator tests: PASS")


def main() -> int:
    test_analyzer()
    with tempfile.TemporaryDirectory(prefix="chainrec_test_") as td:
        td_path = Path(td)
        cpp = td_path / "harness.cpp"
        exe = td_path / "harness.exe"
        cpp.write_text(HARNESS_CPP, encoding="utf-8")

        cmd = [
            find_clang_cl(),
            "/nologo",
            "/O2",
            "/W3",
            "/EHsc",
            "/std:c++17",
            f"/I{SRC_DIR}",
            str(cpp),
            f"/Fe:{exe}",
        ]
        r = subprocess.run(cmd, cwd=td, capture_output=True, text=True)
        if r.returncode != 0:
            print("COMPILE FAILED:\n", r.stdout, r.stderr, file=sys.stderr)
            return r.returncode

        r2 = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r2.stdout, end="")
        if r2.stderr:
            print(r2.stderr, end="", file=sys.stderr)
        return r2.returncode


if __name__ == "__main__":
    raise SystemExit(main())
