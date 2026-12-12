/* W4 (01.04) upload preparation, from the final geometry PUTs. The caller owns
 * the slot and publishes it only after command PUT completion.
 * A Prepared is an immutable candidate, never authority over guest memory.
 * At consumption require matching draw state and exact live source bytes.
 * Vertex rebasing depends on the renderer's ring placement and stays there. */
#pragma once
#include "gt5p_w4_drawrec_core.h"
#include <emmintrin.h>

namespace w4upload {

constexpr uint32_t kMaxIndices = 1024; // rsx_process_draw_index_run

struct Prepared {
    uint32_t first, count, vmin, vmax, idx_ea; // array base, before first * 2
    uint8_t be[2 * kMaxIndices];
    uint32_t indices[kMaxIndices];  // s_ix_tmp, before carry and vertex-base subtraction
};

/* Snapshot and widen in one read of the source. SSE2 is sufficient on x64.
 * Flip the sign bit for unsigned comparisons using signed 16-bit min/max. */
inline bool prepare_span(Prepared& out, uint32_t first, uint32_t count,
                         uint32_t idx_ea, const uint8_t* be) {
    out.count = 0;
    if (!be || !count || count > kMaxIndices || first > 0xffffffu ||
        (idx_ea & 1u) || uint64_t(idx_ea) + 2ull * (first + count) > (1ull << 32)) return false;
    uint32_t i = 0, lo = 0xffffu, hi = 0;
    if (count >= 8) {
        const __m128i sign = _mm_set1_epi16(-32768), zero = _mm_setzero_si128();
        __m128i mn = _mm_set1_epi16(32767), mx = sign;
        for (; i + 8 <= count; i += 8) {
            const __m128i raw = _mm_loadu_si128((const __m128i*)(be + 2*i));
            _mm_storeu_si128((__m128i*)(out.be + 2*i), raw);
            const __m128i ix = _mm_or_si128(_mm_slli_epi16(raw, 8), _mm_srli_epi16(raw, 8));
            _mm_storeu_si128((__m128i*)(out.indices + i), _mm_unpacklo_epi16(ix, zero));
            _mm_storeu_si128((__m128i*)(out.indices + i + 4), _mm_unpackhi_epi16(ix, zero));
            const __m128i ordered = _mm_xor_si128(ix, sign);
            mn = _mm_min_epi16(mn, ordered);
            mx = _mm_max_epi16(mx, ordered);
        }
        mn = _mm_min_epi16(mn, _mm_srli_si128(mn, 8));
        mx = _mm_max_epi16(mx, _mm_srli_si128(mx, 8));
        mn = _mm_min_epi16(mn, _mm_srli_si128(mn, 4));
        mx = _mm_max_epi16(mx, _mm_srli_si128(mx, 4));
        mn = _mm_min_epi16(mn, _mm_srli_si128(mn, 2));
        mx = _mm_max_epi16(mx, _mm_srli_si128(mx, 2));
        lo = _mm_extract_epi16(mn, 0) ^ 0x8000u;
        hi = _mm_extract_epi16(mx, 0) ^ 0x8000u;
    }
    for (; i < count; ++i) {
        const uint8_t a = be[2*i], b = be[2*i + 1];
        out.be[2*i] = a;
        out.be[2*i + 1] = b;
        const uint32_t ix = (uint32_t(a) << 8) | b;
        out.indices[i] = ix;
        if (ix < lo) lo = ix;
        if (ix > hi) hi = ix;
    }
    out.first = first;
    out.idx_ea = idx_ea;
    out.vmin = lo;
    out.vmax = hi;
    out.count = count;
    return true;
}

/* GPU fetch consumes raw BE vertex streams. A view borrows the invocation's
 * scratch only until the next begin. Copy it into owned storage before
 * publishing it to another thread. Split contiguous PUTs have already been
 * coalesced by geom_put. Reject ambiguous or partially overwritten spans. */
inline const uint8_t* geometry_span(const w4drawrec::Inv& v, uint32_t ea, uint32_t bytes) {
    const uint64_t end = uint64_t(ea) + bytes;
    if (!v.open || v.trunc || !v.scratch || !bytes || end > (1ull << 32) ||
        v.used > w4drawrec::kScratchBytes || v.nx > w4drawrec::kMaxExtents) return nullptr;
    const uint8_t* found = nullptr;
    for (uint32_t i = 0; i < v.nx; ++i) {
        const auto& x = v.x[i];
        const uint64_t xe = uint64_t(x.ea) + x.len;
        if (!x.len || xe > (1ull << 32) || uint64_t(x.scratch_off) + x.len > v.used) return nullptr;
        if (x.ea >= end || xe <= ea) continue;
        if (found || ea < x.ea || end > xe) return nullptr;
        found = v.scratch + x.scratch_off + (ea - x.ea);
    }
    return found;
}

/* The renderer resolves the array base once and adds the index offset.
 * Require that linear range to agree with the PUT and both IO endpoints. */
inline const uint8_t* index_source(const w4drawrec::Inv& v, w4drawrec::ResolveFn resolve,
                                   uint32_t io, uint32_t base, uint32_t first, uint32_t count) {
    if (!resolve || base == w4drawrec::kNone || !count || count > kMaxIndices ||
        first > 0xffffffu || (base & 1u)) return nullptr;
    const uint64_t off = uint64_t(io) + 2u * first;
    const uint64_t ea = uint64_t(base) + 2u * first;
    const uint32_t bytes = 2u * count;
    if (off + bytes > (1ull << 32) || ea + bytes > (1ull << 32) ||
        resolve(0, uint32_t(off)) != ea ||
        resolve(0, uint32_t(off + bytes - 1)) != ea + bytes - 1) return nullptr;
    return geometry_span(v, uint32_t(ea), bytes);
}

} // namespace w4upload
