"""Synthetic tests for GT5P_CHAIN_REC production core (src/gt5p_chainrec_core.h).

Compiles the actual production header in a TemporaryDirectory and verifies:
  1. Slot reuse / ABA (monotonic slot_gen per (wid, q, slot))
  2. Multi-item enqueue & large-jump burst ('B', no fabricated slot gens)
  3. Window-edge / already-running consumer (gen=0, honest unknown)
  4. Simultaneous multi-SPU acquire & complete in one header commit
  5. Bounded ring overflow with explicit drop accounting
  6. Out-of-order multi-thread QPC arrival
  7. Real close-during-callback + quiesce timeout (worker genuinely held inside enter())
  8. Concurrent multi-thread writers + close_and_quiesce clean drain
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

static void init_hd(uint8_t hd[128], uint32_t list_ea, uint16_t head, const uint16_t inf[6]) {
    std::memset(hd, 0, 128);
    put_be32(hd + 0x30, list_ea);
    put_be16(hd + 0x40, head);
    for (int s = 0; s < 6; ++s) put_be16(hd + 0x44 + 2 * s, inf[s]);
}

struct Rec { uint32_t k, a, b, c, d; };

static void test_aba_and_burst_and_window_edge() {
    chainrec::WwsQueueTracker tr;
    tr.reset();
    uint8_t hd[128];
    const uint32_t list_ea = 0x30100000u;
    uint16_t inf[6] = { 7, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF }; /* SPU 0 already running slot 7 */
    std::vector<Rec> evs;
    auto read_u32 = [](uint32_t ea) -> uint32_t { return 0xA0000000u | (ea & 0xFFFFu); };
    auto emit = [&](uint32_t k, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        evs.push_back({k, a, b, c, d});
    };

    /* Seed initial state (window edge: slot 7 already in-flight, gen=0) */
    init_hd(hd, list_ea, 10, inf);
    tr.on_hd_written(4, hd, -1, read_u32, emit);
    CHECK(evs.empty(), "seed emits nothing");

    /* T3: Window-edge completion of slot 7 -> C with gen=0 */
    inf[0] = 0xFFFF;
    init_hd(hd, list_ea, 10, inf);
    tr.on_hd_written(4, hd, 4, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'C' && evs[0].b == 7 && evs[0].d == 0,
          "window-edge complete has gen=0");
    evs.clear();

    /* T1: Enqueue slot 10 (gen=1), acquire & complete */
    init_hd(hd, list_ea, 11, inf);
    tr.on_hd_written(4, hd, -1, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'E' && (evs[0].b & 0xFFFF) == 10 && evs[0].d == 1,
          "enqueue slot 10 gen=1");
    const uint32_t gen1 = evs[0].d;
    evs.clear();

    inf[1] = 10;
    init_hd(hd, list_ea, 11, inf);
    tr.on_hd_written(4, hd, 4, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'A' && evs[0].b == 10 && evs[0].d == gen1,
          "acquire slot 10 gen=1");
    evs.clear();

    /* T4: Simultaneous SPU 1 completes slot 10 while SPU 2 acquires slot 11 (after multi-enqueue) */
    init_hd(hd, list_ea, 14, inf); /* enqueue 11, 12, 13 */
    tr.on_hd_written(4, hd, -1, read_u32, emit);
    CHECK(evs.size() == 3 && evs[0].k == 'E' && evs[2].k == 'E' && evs[0].d == 2 && evs[2].d == 4,
          "multi-enqueue 3 slots sequential gens");
    evs.clear();

    inf[1] = 0xFFFF;
    inf[2] = 11;
    init_hd(hd, list_ea, 14, inf);
    tr.on_hd_written(4, hd, 4, read_u32, emit);
    CHECK(evs.size() == 2 && evs[0].k == 'C' && evs[0].b == 10 && evs[0].d == gen1 &&
          evs[1].k == 'A' && evs[1].b == 11 && evs[1].d == 2,
          "simultaneous C(spu1,slot10,gen1) + A(spu2,slot11,gen2)");
    evs.clear();

    /* T2: Large jump (>64) emits 'B' without fabricating per-slot gens */
    init_hd(hd, list_ea, 1034, inf); /* delta = 1020 */
    tr.on_hd_written(4, hd, -1, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'B' && evs[0].c == 1020 && evs[0].d == 0,
          "large jump emits B with delta=1020, gen=0");
    evs.clear();

    /* T1 continued: ABA reuse of slot index 1034 (1034 & 1023 == 10) gets fresh gen > gen1 */
    init_hd(hd, list_ea, 1035, inf);
    tr.on_hd_written(4, hd, -1, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'E' && (evs[0].b & 0xFFFF) == 1034 && evs[0].d > gen1,
          "ABA slot 1034 (mod 1024 == 10) gets new gen != gen1");
    const uint32_t gen_aba = evs[0].d;
    evs.clear();

    inf[3] = 1034;
    init_hd(hd, list_ea, 1035, inf);
    tr.on_hd_written(4, hd, 4, read_u32, emit);
    CHECK(evs.size() == 1 && evs[0].k == 'A' && evs[0].b == 1034 && evs[0].d == gen_aba,
          "ABA acquire carries new gen");
}

static void test_overflow_and_ooo() {
    chainrec::RingBuffer rb;
    CHECK(rb.init(chainrec::kChunk), "init 1-chunk ring");
    rb.open.store(true, std::memory_order_seq_cst);
    int s0 = rb.register_thread(100);
    int s1 = rb.register_thread(200);
    CHECK(s0 == 0 && s1 == 1, "register 2 slots");

    /* T5: Fill 1 chunk + 6 overflow events */
    for (uint32_t i = 0; i < chainrec::kChunk + 6u; ++i) {
        CHECK(rb.enter(s0), "enter s0");
        rb.emit_locked(s0, 1000u + (chainrec::kChunk - i), 'E', i, 0, 0, 0);
        rb.leave(s0);
    }
    CHECK(rb.slots[s0].dropped == 6u, "6 overflow events explicitly counted");
    CHECK(rb.chunk_n[rb.slots[s0].first_chunk] == chainrec::kChunk, "full chunk recorded");

    /* T6: Out-of-order QPC arrival on 2-chunk ring */
    rb.shutdown();
    CHECK(rb.init(chainrec::kChunk * 2u), "init 2-chunk ring");
    rb.open.store(true, std::memory_order_seq_cst);
    s0 = rb.register_thread(101);
    s1 = rb.register_thread(202);
    rb.enter(s0); rb.emit_locked(s0, 500, 'K', 1, 0, 0, 0); rb.leave(s0);
    rb.enter(s1); rb.emit_locked(s1, 300, 'E', 2, 0, 0, 0); rb.leave(s1);
    CHECK(rb.slots[s0].dropped == 0 && rb.slots[s1].dropped == 0, "0 drops on OOO");
    rb.shutdown();
}

static void test_close_during_callback_and_timeout() {
    /* T7: REAL close-during-callback + quiesce timeout */
    chainrec::RingBuffer rb;
    CHECK(rb.init(chainrec::kChunk * 4u), "init ring for T7");
    rb.open.store(true, std::memory_order_seq_cst);
    const int s0 = rb.register_thread(301);
    const int s1 = rb.register_thread(302);

    std::atomic<bool> in_cb{false};
    std::atomic<bool> release_cb{false};

    std::thread worker([&]() {
        if (rb.enter(s0)) {
            rb.emit_locked(s0, 42, 'P', 1, 2, 3, 4);
            in_cb.store(true, std::memory_order_release);
            while (!release_cb.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            rb.leave(s0);
        }
    });

    while (!in_cb.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    /* Close while worker is genuinely inside enter() -> must time out with still_busy == 1 */
    const int busy1 = rb.close_and_quiesce(5, []() {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    CHECK(busy1 == 1, "close_and_quiesce reports still_busy == 1 during active callback");

    /* New enter() after close must be rejected */
    CHECK(!rb.enter(s1), "enter() rejected after close");

    /* Release worker -> quiesce now succeeds with still_busy == 0 */
    release_cb.store(true, std::memory_order_release);
    worker.join();
    const int busy2 = rb.close_and_quiesce(50, []() {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    CHECK(busy2 == 0, "close_and_quiesce drains to 0 after callback leaves");
    rb.shutdown();
}

static void test_concurrent_drain() {
    /* T8: 4 concurrent writers hammering while close_and_quiesce runs mid-flight */
    chainrec::RingBuffer rb;
    CHECK(rb.init(chainrec::kChunk * 16u), "init ring for T8");
    rb.open.store(true, std::memory_order_seq_cst);
    std::atomic<bool> start{false};
    std::vector<std::thread> ts;
    for (int t = 0; t < 4; ++t) {
        ts.emplace_back([&, t]() {
            const int s = rb.register_thread(400u + (uint32_t)t);
            while (!start.load(std::memory_order_acquire)) {}
            for (uint32_t i = 0; i < 50000u; ++i) {
                if (!rb.enter(s)) break;
                rb.emit_locked(s, i, 'd', (uint32_t)t, i, 0, 0);
                rb.leave(s);
            }
        });
    }
    start.store(true, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const int busy = rb.close_and_quiesce(500, []() {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    CHECK(busy == 0, "concurrent close_and_quiesce drains cleanly to 0");
    for (auto& th : ts) th.join();
    rb.shutdown();
}

int main() {
    test_aba_and_burst_and_window_edge();
    test_overflow_and_ooo();
    test_close_during_callback_and_timeout();
    test_concurrent_drain();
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


def main() -> int:
    # Exercise the actual analyzer gate, including the invalid identity emitted
    # by the m99 live hook. A nearby J must never repair unknown P metadata.
    spec = importlib.util.spec_from_file_location("chainrec_analyzer", ROOT / "scripts/diag/chainrec.py")
    analyzer = importlib.util.module_from_spec(spec)
    previous = sys.dont_write_bytecode
    try:
        sys.dont_write_bytecode = True
        spec.loader.exec_module(analyzer)
    finally:
        sys.dont_write_bytecode = previous
    hd = {0x01AC0C80: 4}
    def pub(active_slot, hd_q, wid=4):
        return (100, 77, "P", (wid << 16) | active_slot, 0x41220000, hd_q, 4, 0)
    assert not analyzer.valid_publication_identity(pub(0xFFFF, 0), hd)
    assert not analyzer.valid_publication_identity(pub(0, 0), hd)
    assert not analyzer.valid_publication_identity(pub(0, 0x01AC0C84), hd)
    assert not analyzer.valid_publication_identity(pub(0, 0x01AC0C80, wid=5), hd)
    assert analyzer.valid_publication_identity(pub(2, 0x01AC0C81), hd)
    print("Analyzer publication-identity gate: 5/5 PASS")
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
