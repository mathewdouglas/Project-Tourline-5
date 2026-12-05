/* FIFO subchannel histogram (diagnostic; default off; private builds only, never in CMakeLists).
 * Plain counters, no clock reads. Every hook runs on the walker thread under the FIFO lock (the patched
 * libs/video/cellGcmSys.c copy from scripts/diag/subhist_rt_patch.py), so the counters are plain increments; a dump
 * thread reads them racily (cumulative, monotonic; at most the walk in progress is split). Kinds kept apart:
 *   hdr        true method headers decoded in the walker's main loop (types 0 and 2), by subchannel, type and first
 *              method; hdr_words their declared data-word counts; hdr_zero the data-less ones (count 0)
 *   word       data words entered in the general per-word body (attempted: before the IO translation), by
 *              subchannel and resolved method (incrementing headers advance by 4 per word)
 *   x2d        words actually handed to gcm_2d_method (after the user-command and driver-method branches)
 *   peek       multi-header burst iterations; peek_sub those whose word is a method header with data on a nonzero
 *              subchannel (the burst then stops and the main loop decodes it as a true header)
 *   copy       NV0039 (subchannel 1) copies that reach the memmove, with their bytes (len x line count) */
#ifndef GT5P_SUBHIST_CORE_H
#define GT5P_SUBHIST_CORE_H
#include <stdint.h>

#define SH_NM 2048u
typedef struct ShHist {
    uint64_t hdr[8][2][SH_NM];
    uint64_t hdr_words[8][2][SH_NM];
    uint64_t hdr_zero[8];
    uint64_t word[8][SH_NM];
    uint64_t word_wrap;        /* resolved incrementing method beyond 0x1FFC (index wrapped; counted here too) */
    uint64_t x2d[8][SH_NM];
    uint64_t peek, peek_sub[8];
    uint64_t copies, copy_bytes;
} ShHist;

static inline void sh_hdr(ShHist* h, uint32_t type, uint32_t subch, uint32_t method, uint32_t count)
{
    const uint32_t t = type ? 1u : 0u, s = subch & 7u, m = (method >> 2) & (SH_NM - 1u);
    h->hdr[s][t][m]++;
    h->hdr_words[s][t][m] += count;
    if (!count) h->hdr_zero[s]++;
}
static inline void sh_word(ShHist* h, uint32_t type, uint32_t subch, uint32_t method, uint32_t i)
{
    const uint32_t m = type ? method : method + i * 4u;
    if (m > 0x1FFCu) h->word_wrap++;
    h->word[subch & 7u][(m >> 2) & (SH_NM - 1u)]++;
}
static inline void sh_x2d(ShHist* h, uint32_t subch, uint32_t m)
{
    h->x2d[subch & 7u][(m >> 2) & (SH_NM - 1u)]++;
}
/* w: the host-order word a burst iteration is about to examine. */
static inline void sh_peek(ShHist* h, uint32_t w)
{
    h->peek++;
    const uint32_t type = w >> 29;
    if ((w & 3u) || w == 0x00020000u || (w & 0xFFFF0000u) == 0xFEAD0000u || w == 0xFFFFFFFFu ||
        (type != 0u && type != 2u) || !((w >> 18) & 0x7FFu))
        return;
    const uint32_t s = (w >> 13) & 7u;
    if (s) h->peek_sub[s]++;
}
static inline void sh_copy(ShHist* h, uint32_t len, uint32_t count)
{
    h->copies++;
    h->copy_bytes += (uint64_t)len * count;
}
#endif
