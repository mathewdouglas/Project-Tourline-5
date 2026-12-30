/* Unpacks a deflate stream (RFC 1951) from memory to memory, for gt5p_unpack.cpp and scripts/test/unpack.py.
 * From gt5-recomp (MIT, MormonFTP-hub; third_party_notices/gt5-recomp-LICENSE.txt), GT5/src/gt5_inflate.h of v1.5.0; only the
 * name is ours. Never reads outside of [src, src + n) nor writes outside of [dst, dst + room); what is not a sound stream is
 * refused. */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct gt5p_inflate {
    // An entry: bits 0-7 how many bits the code takes (in a second table: those after the first table's), 8-15 what it is, 16-31 its
    // value: the byte, a length's or distance's number, or where the second table starts (its bits are in bits 8-15 then).
    enum { kLitBits = 11, kDistBits = 9, kByte = 0x10, kEnd = 0x20, kValue = 0x30, kBad = 0x40, kMore = 0x80 };
    uint32_t lit[2048 + 143 * 16], dist[512 + 15 * 64];                 // the most a sound code can need: a second table for every two codes
    uint32_t first[128];                                                // the code lengths' own code: 7 bits

    static uint32_t turned(uint32_t code, int bits)
    {
        uint32_t r = 0;
        for (; bits; bits--, code >>= 1) r = r << 1 | (code & 1);
        return r;
    }
    // size: entries in t. one: a single code, or none, may stand alone. what: the entry's kind and value for a symbol.
    template <class W>
    static bool table(uint32_t* t, size_t size, int bits, const uint8_t* lens, int n, bool one, W what)
    {
        int count[16] = {}, used = 0, most = 0;
        for (int i = 0; i < n; i++) { count[lens[i]]++; if (lens[i]) used++; if (lens[i] > most) most = lens[i]; }
        count[0] = 0;
        int left = 1;
        for (int l = 1; l <= 15; l++) { left = left * 2 - count[l]; if (left < 0) return false; }
        if (left > 0 && !(one && used <= 1)) return false;
        for (int i = 0; i < 1 << bits; i++) t[i] = kBad << 8 | 1;
        uint32_t next[16], code = 0;
        for (int l = 1; l <= 15; l++) { code = (code + (uint32_t)count[l - 1]) << 1; next[l] = code; }
        size_t top = (size_t)1 << bits;
        const int second = most > bits ? most - bits : 0;                // every second table has room for the longest code
        for (int i = 0; i < n; i++) {
            const int l = lens[i];
            if (!l) continue;
            const uint32_t r = turned(next[l]++, l);
            if (l <= bits) {
                for (uint32_t k = r; k < 1u << bits; k += 1u << l) t[k] = what(i) | (uint32_t)l;
                continue;
            }
            uint32_t& at = t[r & ((1u << bits) - 1)];
            if (!(at >> 8 & kMore)) {
                if (top + ((size_t)1 << second) > size) return false;
                for (int k = 0; k < 1 << second; k++) t[top + (size_t)k] = kBad << 8 | 1;
                at = (uint32_t)top << 16 | (uint32_t)(kMore | second) << 8 | (uint32_t)bits;
                top += (size_t)1 << second;
            }
            uint32_t* const more = t + (at >> 16);
            for (uint32_t k = r >> bits; k < 1u << second; k += 1u << (l - bits)) more[k] = what(i) | (uint32_t)(l - bits);
        }
        return true;
    }

    // The bytes made, or -1. used: how many of src's bytes the stream took.
    long long run(const uint8_t* src, size_t n, uint8_t* dst, size_t room, size_t* used = nullptr)
    {
        static const uint16_t len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const uint8_t len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const uint16_t dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const uint8_t* p = src;
        const uint8_t* const end = src + n;
        uint8_t* out = dst;
        uint8_t* const out_end = dst + room;
        uint64_t b = 0;                                                  // bits not used yet, the next one lowest
        int k = 0;                                                       // how many of them are real
        const auto fill = [&] {                                          // 56 at least, or all there are
            if (end - p >= 8) {
                uint64_t w;
                memcpy(&w, p, 8);                                        // (a little-endian computer)
                b |= w << k;
                p += (63 - k) >> 3;
                k |= 56;
            } else
                while (k <= 56 && p < end) { b |= (uint64_t)*p++ << k; k += 8; }
        };
        const auto take = [&](int bits) { const uint32_t v = (uint32_t)(b & ((1ull << bits) - 1)); b >>= bits; k -= bits; return v; };
        for (bool last = false; !last;) {
            fill();
            if (k < 3) return -1;
            last = take(1) != 0;
            const uint32_t kind = take(2);
            if (kind == 0) {                                             // as it is
                take(k & 7);
                p -= k >> 3;                                             // whole bytes go back
                b = 0;
                k = 0;
                if (end - p < 4) return -1;
                const size_t l = (size_t)p[0] | (size_t)p[1] << 8;
                if ((l ^ 0xFFFF) != ((size_t)p[2] | (size_t)p[3] << 8)) return -1;
                p += 4;
                if ((size_t)(end - p) < l || (size_t)(out_end - out) < l) return -1;
                memcpy(out, p, l);
                out += l;
                p += l;
                continue;
            }
            uint8_t lens[320] = {};
            int lits, dists;
            if (kind == 1) {
                lits = 288; dists = 32;
                memset(lens, 8, 144); memset(lens + 144, 9, 112); memset(lens + 256, 7, 24); memset(lens + 280, 8, 8); memset(lens + 288, 5, 32);
            } else if (kind == 2) {
                if (k < 14) return -1;
                lits = (int)take(5) + 257; dists = (int)take(5) + 1;
                const int codes = (int)take(4) + 4;
                if (lits > 286 || dists > 30) return -1;
                uint8_t cl[19] = {};
                for (int i = 0; i < codes; i++) {
                    if (k < 3) { fill(); if (k < 3) return -1; }
                    cl[order[i]] = (uint8_t)take(3);
                }
                if (!table(first, 128, 7, cl, 19, false, [](int i) { return (uint32_t)i << 16 | (uint32_t)kValue << 8; })) return -1;
                for (int i = 0; i < lits + dists;) {
                    fill();
                    const uint32_t e = first[b & 127];
                    if ((e >> 8 & 0xFF) != kValue || (int)(e & 0xFF) > k) return -1;
                    take((int)(e & 0xFF));
                    const int s = (int)(e >> 16);
                    if (s < 16) { lens[i++] = (uint8_t)s; continue; }
                    const int bits = s == 16 ? 2 : s == 17 ? 3 : 7;
                    if (k < bits || (s == 16 && !i)) return -1;
                    int times = (int)take(bits) + (s == 18 ? 11 : 3);
                    const uint8_t v = s == 16 ? lens[i - 1] : 0;
                    if (i + times > lits + dists) return -1;
                    while (times--) lens[i++] = v;
                }
                if (!lens[256]) return -1;
            } else return -1;
            if (!table(lit, sizeof lit / sizeof lit[0], kLitBits, lens, lits, true, [&](int i) {
                    return i < 256 ? (uint32_t)i << 16 | (uint32_t)kByte << 8 : i == 256 ? (uint32_t)kEnd << 8 : i < 286 ? (uint32_t)(i - 257) << 16 | (uint32_t)kValue << 8 : (uint32_t)kBad << 8;
                }) ||
                !table(dist, sizeof dist / sizeof dist[0], kDistBits, lens + lits, dists, true,
                       [](int i) { return i < 30 ? (uint32_t)i << 16 | (uint32_t)kValue << 8 : (uint32_t)kBad << 8; })) return -1;
            for (;;) {
                fill();
                uint32_t e = lit[b & ((1u << kLitBits) - 1)];
                // up to three bytes with one filling: 3 x 15 bits, then a length's code finds 11 or fewer and fills again
                for (int more = 0; (e >> 8 & 0xFF) == kByte && more < 3; more++) {
                    if ((int)(e & 0xFF) > k || out == out_end) return -1;
                    b >>= e & 0xFF; k -= (int)(e & 0xFF);
                    *out++ = (uint8_t)(e >> 16);
                    e = lit[b & ((1u << kLitBits) - 1)];
                }
                if (k < 48) { fill(); e = lit[b & ((1u << kLitBits) - 1)]; }
                if (e >> 8 & kMore) {
                    if ((int)(e & 0xFF) > k) return -1;
                    b >>= e & 0xFF; k -= (int)(e & 0xFF);
                    e = lit[(e >> 16) + (b & ((1u << (e >> 8 & 15)) - 1))];
                }
                if ((int)(e & 0xFF) > k) return -1;
                b >>= e & 0xFF; k -= (int)(e & 0xFF);
                const uint32_t what = e >> 8 & 0xFF;
                if (what == kByte) {
                    if (out == out_end) return -1;
                    *out++ = (uint8_t)(e >> 16);
                    continue;
                }
                if (what == kEnd) break;
                if (what != kValue) return -1;
                const int li = (int)(e >> 16);
                if (k < len_more[li]) return -1;
                size_t l = len_base[li] + take(len_more[li]);
                uint32_t d = dist[b & ((1u << kDistBits) - 1)];
                if (d >> 8 & kMore) {
                    if ((int)(d & 0xFF) > k) return -1;
                    b >>= d & 0xFF; k -= (int)(d & 0xFF);
                    d = dist[(d >> 16) + (b & ((1u << (d >> 8 & 15)) - 1))];
                }
                if ((d >> 8 & 0xFF) != kValue || (int)(d & 0xFF) > k) return -1;
                b >>= d & 0xFF; k -= (int)(d & 0xFF);
                const int di = (int)(d >> 16), bits = di < 4 ? 0 : di / 2 - 1;
                if (k < bits) { fill(); if (k < bits) return -1; }
                const size_t back = dist_base[di] + take(bits);
                if (back > (size_t)(out - dst) || l > (size_t)(out_end - out)) return -1;
                const uint8_t* from = out - back;
                uint8_t* const stop = out + l;
                if (back >= 8 && (size_t)(out_end - stop) >= 8) {
                    do { memcpy(out, from, 8); out += 8; from += 8; } while (out < stop);
                } else if (back == 1) memset(out, *from, l);
                else do *out++ = *from++; while (out < stop);
                out = stop;
            }
        }
        if (used) *used = (size_t)(p - src) - (size_t)(k >> 3);
        return out - dst;
    }
};
