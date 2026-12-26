/* Lock-free guest page readability checks and SSE2 32-bit guest memory scans.
 *
 * Calling Win32 VirtualQuery on GT5's 4 GB guest reservation acquires the
 * process-wide Windows VAD lock and walks every contiguous 4 KB page entry,
 * stalling replay's GetWriteWatch and first-touch fault handlers by 3-8 ms
 * (documented in gt5p_controls.cpp and runtime/memory/vm_pages.h).
 *
 * When the runtime's exact 64 KB committed-page bitmap (PS3_VM_PAGES=1, the
 * default) is active, gt5p_vm_readable() and gt5p_vm_scan_be32_cb() read
 * g_vm_page_bitmap lock-free (~1 ns/page, zero syscalls, zero VAD lock) and
 * scan committed pages with SSE2 (4 words per step). Uncommitted lazy pages
 * are skipped without touching them.
 *
 * Rollback: GT5P_VM_PAGES_HOST=0 falls back to VirtualQuery everywhere.
 */
#ifndef GT5P_VM_CHECK_H
#define GT5P_VM_CHECK_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#  include <emmintrin.h>
#  include <intrin.h>
#  define GT5P_VM_HAS_SSE2 1
#else
#  define GT5P_VM_HAS_SSE2 0
#endif

#if defined(__has_include)
#  if __has_include("vm_pages.h")
#    include "vm_pages.h"
#    define GT5P_VM_HAS_BITMAP 1
#  else
#    define GT5P_VM_HAS_BITMAP 0
#  endif
#else
#  define GT5P_VM_HAS_BITMAP 0
#endif

namespace gt5p_vm {

inline bool fast_pages_on()
{
    static int on = -1;
    if (on < 0) {
        const char* e = std::getenv("GT5P_VM_PAGES_HOST");
        on = !(e && e[0] == '0');
    }
    return on != 0;
}

inline bool bitmap_exact()
{
#if GT5P_VM_HAS_BITMAP
    return fast_pages_on() && g_vm_pages_exact == 1;
#else
    return false;
#endif
}

/* True if every byte of [ea, ea + bytes) in guest memory is committed and readable.
 * Bounds default to the valid guest user address space [0x10000, 0xF0000000). */
inline bool readable(const uint8_t* base, uint32_t ea, uint32_t bytes,
                     bool require_writable = false,
                     uint32_t min_ea = 0x10000u, uint32_t max_ea = 0xF0000000u)
{
    if (!base || !bytes || ea < min_ea || ea >= max_ea || bytes > max_ea - ea) return false;
#if GT5P_VM_HAS_BITMAP
    if (bitmap_exact() && !require_writable) {   /* the list knows what is there, not how it is protected */
        const uint32_t first = ea >> 16;
        const uint32_t last = (uint32_t)(((uint64_t)ea + bytes - 1u) >> 16);
        for (uint32_t p = first; p <= last; p++) {
            if (!vm_page_there(p)) return false;
        }
        return true;
    }
#endif
#ifdef _WIN32
    uintptr_t p = (uintptr_t)base + ea;
    const uintptr_t end = p + bytes;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery((void*)p, &mi, sizeof mi)) return false;
        if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        if (require_writable &&
            !(mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)))
            return false;
        const uintptr_t next = (uintptr_t)mi.BaseAddress + mi.RegionSize;
        if (next <= p) return false;
        p = next;
    }
    return true;
#else
    (void)require_writable;
    return true;
#endif
}

/* Scan a committed, 4-byte-aligned buffer [a, end) for big-endian word `be_val`.
 * Calls on_hit(uint32_t guest_addr); stops early when on_hit returns false. */
template <class Fn>
inline bool scan_committed_be32(const uint8_t* base, uint64_t a, uint64_t end,
                                uint32_t be_val, Fn&& on_hit)
{
    a = (a + 3ull) & ~3ull;
    if (a >= end) return true;
    const uint8_t* p = base + a;
    const uint8_t* pe = base + (end & ~3ull);

#if GT5P_VM_HAS_SSE2
    /* Scalar prefix to 16-byte alignment (or until pe). */
    while (p < pe && ((uintptr_t)p & 15u)) {
        uint32_t w;
        std::memcpy(&w, p, 4);
        if (w == be_val) {
            if (!on_hit((uint32_t)(p - base))) return false;
        }
        p += 4;
    }
    const __m128i needle = _mm_set1_epi32((int)be_val);
    while (p + 16 <= pe) {
        const __m128i v = _mm_load_si128((const __m128i*)p);
        const int m = _mm_movemask_epi8(_mm_cmpeq_epi32(v, needle));
        if (m) {
            if ((m & 0x000F) && !on_hit((uint32_t)(p - base + 0))) return false;
            if ((m & 0x00F0) && !on_hit((uint32_t)(p - base + 4))) return false;
            if ((m & 0x0F00) && !on_hit((uint32_t)(p - base + 8))) return false;
            if ((m & 0xF000) && !on_hit((uint32_t)(p - base + 12))) return false;
        }
        p += 16;
    }
#endif
    while (p + 4 <= pe) {
        uint32_t w;
        std::memcpy(&w, p, 4);
        if (w == be_val) {
            if (!on_hit((uint32_t)(p - base))) return false;
        }
        p += 4;
    }
    return true;
}

/* Scan all committed guest pages in [lo, hi) for 4-byte-aligned `be_val`.
 * Skips uncommitted pages without touching them or acquiring the VAD lock. */
template <class Fn>
inline void scan_range_be32(const uint8_t* base, uint64_t lo, uint64_t hi,
                            uint32_t be_val, Fn&& on_hit)
{
    if (!base || lo >= hi) return;
    if (hi > 0x100000000ull) hi = 0x100000000ull;

#if GT5P_VM_HAS_BITMAP
    if (bitmap_exact()) {
        uint64_t a = lo;
        while (a < hi) {
            const uint32_t pg = (uint32_t)(a >> 16);
            uint64_t end = ((uint64_t)(pg + 1u)) << 16;
            if (end > hi) end = hi;
            if (vm_page_there(pg)) {
                /* Coalesce adjacent committed pages into one tight SSE2 scan. */
                while (end < hi && vm_page_there((uint32_t)(end >> 16))) {
                    end += 0x10000ull;
                    if (end > hi) end = hi;
                }
                if (!scan_committed_be32(base, a, end, be_val, on_hit)) return;
            }
            a = end;
        }
        return;
    }
#endif
#ifdef _WIN32
    uint64_t a = lo;
    while (a < hi) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(base + a, &mi, sizeof mi)) break;
        uint64_t end = (uint64_t)((const uint8_t*)mi.BaseAddress + mi.RegionSize - base);
        if (end <= a) break;
        if (end > hi) end = hi;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            if (!scan_committed_be32(base, a, end, be_val, on_hit)) return;
        }
        a = end;
    }
#else
    (void)scan_committed_be32(base, lo, hi, be_val, on_hit);
#endif
}

} // namespace gt5p_vm

#endif /* GT5P_VM_CHECK_H */
