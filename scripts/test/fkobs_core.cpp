/* Exact checks of src/gt5p_fkobs_core.h (scripts/test/fkobs.py builds and runs it). Synthetic guest memory and a
 * synthetic fragment program (half-word swapped words as the RSX stores them): two constant-using instructions, so
 * two constant slots, at program offsets 0x10 and 0x30; the END bit on the last instruction. Prints PASS/FAIL. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "gt5p_fkobs_core.h"

static uint8_t mem[0x10000];
static FkObs* O;
static int fails;
#define CHECK(name, got, want) do { unsigned long long g_ = (got), w_ = (want); \
    if (g_ != w_) { printf("FAIL %s: %llu, want %llu\n", name, g_, w_); fails++; } else printf("PASS %s = %llu\n", name, g_); } while (0)

static void put_ucode_word(uint32_t ea, uint32_t w)   /* stored so that fk_rd (BE, then half swap) returns w */
{
    const uint32_t be = (w << 16) | (w >> 16);
    mem[ea] = (uint8_t)(be >> 24); mem[ea + 1] = (uint8_t)(be >> 16); mem[ea + 2] = (uint8_t)(be >> 8); mem[ea + 3] = (uint8_t)be;
}
static uint32_t rd(uint32_t ea) { uint32_t v; memcpy(&v, mem + ea, 4); return __builtin_bswap32(v); }
static void wr(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(mem + ea, &v, 4); }
/* A transfer of n words through the observer, then the store, as the walker does. */
static void xfer(uint32_t base, uint32_t at, const uint32_t* d, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        fk_inline(O, base, at + 4 * i, d[i], rd(at + 4 * i), i, 1);
        wr(at + 4 * i, d[i]);
    }
}
static void draw(uint32_t ea, uint32_t max) { fk_draw(O, ea, mem + ea, max); }

int main()
{
    O = (FkObs*)calloc(1, sizeof(FkObs));
    O->epoch = 1;
    const uint32_t P = 0x1000;                  /* program: instr(const) slot instr instr(const,END) slot */
    put_ucode_word(P + 0x00, 0); put_ucode_word(P + 0x04, 2); put_ucode_word(P + 0x08, 0); put_ucode_word(P + 0x0C, 0);
    put_ucode_word(P + 0x20, 0); put_ucode_word(P + 0x24, 0); put_ucode_word(P + 0x28, 0); put_ucode_word(P + 0x2C, 0);
    put_ucode_word(P + 0x30, 1); put_ucode_word(P + 0x34, 0); put_ucode_word(P + 0x38, 2); put_ucode_word(P + 0x3C, 0);
    const uint32_t S1 = P + 0x10, S2 = P + 0x40;
    const uint32_t a[4] = {1, 2, 3, 4}, b[4] = {1, 2, 3, 5};

    draw(P, 0x8000);                            /* 1: slots known; nothing pending */
    CHECK("d_total", O->d_total, 1); CHECK("d_slots", O->d_slots, 2); CHECK("d_slot_w", O->d_slot_w, 0);
    CHECK("d_fail", O->d_fail, 0); CHECK("p_ivl", O->p_ivl, 1);

    xfer(P, S1, a, 4);                          /* 2: first write of slot 1 (base = program: t_base_prog) */
    CHECK("w_total", O->w_total, 4); CHECK("w_first", O->w_first, 4); CHECK("w_slot", O->w_slot, 4);
    CHECK("t_total", O->t_total, 1); CHECK("t_base_prog", O->t_base_prog, 1); CHECK("spans_w_slot", O->spans_w_slot, 1);
    CHECK("w_noop", O->w_noop, 0);

    xfer(P, S1, b, 4);                          /* 3: rewritten before any draw: 4 unread, 3 same, 1 diff, 3 noop */
    CHECK("w_unread", O->w_unread, 4); CHECK("w_same", O->w_same, 3); CHECK("w_diff", O->w_diff, 1);
    CHECK("w_noop", O->w_noop, 3); CHECK("w_noop_read", O->w_noop_read, 0); CHECK("w_foreign", O->w_foreign, 0);

    draw(P, 0x8000);                            /* 4: consumes 4 pending words of slot 1 */
    CHECK("d_pend_words", O->d_pend_words, 4); CHECK("d_draws_pend", O->d_draws_pend, 1); CHECK("d_slot_w", O->d_slot_w, 1);

    xfer(P, S1, b, 4);                          /* 5: same values after a draw read them: 4 noop_read */
    CHECK("w_noop_read", O->w_noop_read, 4); CHECK("w_unread", O->w_unread, 4);

    draw(P, 0x8000);
    wr(S1 + 8, 0xDEAD);                         /* 6: another writer changes word 2, then the same inline value again */
    xfer(P, S1, b, 4);
    CHECK("w_foreign", O->w_foreign, 1); CHECK("w_noop", O->w_noop, 3 + 4 + 3); CHECK("w_noop_read", O->w_noop_read, 4 + 3);

    const uint32_t c[8] = {9, 9, 9, 9, 8, 8, 8, 8};
    xfer(0x3000, 0x3004, c, 8);                 /* 7: not a slot, misaligned, wide, base not a program */
    CHECK("t_misalign", O->t_misalign, 1); CHECK("t_wide", O->t_wide, 4); CHECK("w_noslot", O->w_noslot, 8);
    CHECK("t_base_prog", O->t_base_prog, 4); CHECK("spans_w", O->spans_w, 1 + 3);

    draw(P, 0x40);                              /* 8: bound too small for the second slot: a failed parse */
    CHECK("d_fail", O->d_fail, 1);
    draw(P + 4, 0x8000);                        /* 9: misaligned program (parses garbage until the bound) */
    CHECK("d_misalign", O->d_misalign, 1);

    O->epoch++;                                 /* 10: next interval: the touches count again */
    const uint64_t s0 = O->s_ivl, b0 = O->b_ivl, p0 = O->p_ivl;
    xfer(P, S1, a, 4); draw(P, 0x8000);
    CHECK("s_ivl +1", O->s_ivl - s0, 1); CHECK("b_ivl +1", O->b_ivl - b0, 1); CHECK("p_ivl +1", O->p_ivl - p0, 1);
    CHECK("ovf", O->ovf_span + O->ovf_prog + O->ovf_base, 0);
    printf(fails ? "fkobs_core: %d FAIL\n" : "fkobs_core: all PASS\n", fails);
    return fails ? 1 : 0;
}
