/*
 * gt5p_native_skin_kernel.h -- one arithmetic mode of the car skinning kernel
 * (src/gt5p_native_skin.c includes it twice). Before including, define:
 *   SK_NAME       the function name
 *   SK_TARGET     its target attribute
 *   SK_FMA(a,b,c)  a*b + c     as the lifted copy computes spu_fma
 *   SK_FMS(a,b,c)  a*b - c     spu_fms
 *   SK_FNMS(a,b,c) c - a*b     spu_fnms
 *   SK_VM (optional) use the VM cofactor cache and tangent variant
 * fm is a plain multiply in both modes; frsqest and fi are the runtime's helpers.
 * Layout: a group's matrices are built per vertex as row quads (lanes = components),
 * then transposed so the transform, cofactors and normalisation run with one vertex
 * per lane. Every lane computes exactly the operations, in the order and with the
 * rounding points, of the lifted routine (derived and checked word by word with
 * scripts/diag/spu_symbolic.py --model; bit-exact against the lifted code in
 * scripts/test/native_skin.py).
 */
static SK_TARGET int SK_NAME(uint8_t* ls, const sk_args* A, const sk_plan* pl)
{
    __m128 nan = _mm_setzero_ps();  /* any NaN produced (see gt5p_native_skin.c) */
    __m128 acc[4][3];               /* the current group's matrices: [vertex][row], lanes = columns */
#ifdef SK_VM
    __m128 m[3][4], cofactor[3][3];
#endif
    uint32_t wp = A->r4, sp = A->r5, vp = A->r6;
    for (uint32_t g = 0; g < pl->groups; g++) {
        const unsigned kind = pl->kind[g];
        if (kind == 6u || kind == 4u) {             /* shared bones from the r5 stream */
            uint32_t n = 0;
            for (;;) {
                const uint32_t lo = sk_hw(ls, sp), off = sk_hioff(ls, sp) | lo;
                const uint8_t* b0 = ls + ((A->r3 + off) & 0x3FFF0u);
                const uint8_t* b1 = ls + ((A->r3 + 16u + off) & 0x3FFF0u);
                const uint8_t* b2 = ls + ((A->r3 + 32u + off) & 0x3FFF0u);
                const __m128 B0 = sk_ld(b0), B1 = sk_ld(b1), B2 = sk_ld(b2);
                sp += 2u;
                if (kind == 4u) {
                    for (int j = 0; j < 4; j++) { acc[j][0] = B0; acc[j][1] = B1; acc[j][2] = B2; }
                    break;
                }
                const __m128 W = sk_ld(ls + wp);
                for (int j = 0; j < 4; j++) {
                    const __m128 w = sk_splat(W, j);
                    if (n == 0) { acc[j][0] = _mm_mul_ps(w, B0); acc[j][1] = _mm_mul_ps(w, B1); acc[j][2] = _mm_mul_ps(w, B2); }
                    else { acc[j][0] = SK_FMA(B0, w, acc[j][0]); acc[j][1] = SK_FMA(B1, w, acc[j][1]); acc[j][2] = SK_FMA(B2, w, acc[j][2]); }
                }
                wp += 16u; n++;
                if (!(lo & 4u)) break;
            }
        } else if (kind == 10u || kind == 2u) {     /* a bone per vertex from the r6 stream */
            uint32_t n = 0;
            for (;;) {
                uint32_t h[4];
                for (int i = 0; i < 4; i++) h[i] = sk_hw(ls, vp + 2u * (uint32_t)i);
                /* vertex j takes halfword perm[j]; its partner in the same word is the high half */
                static const int perm[4] = { 1, 0, 3, 2 };
                __m128 W = _mm_setzero_ps();
                if (kind == 10u) W = sk_ld(ls + wp);
                for (int j = 0; j < 4; j++) {
                    const uint32_t off = ((h[perm[j] ^ 1] & 3u) << 16) | h[perm[j]];
                    const __m128 B0 = sk_ld(ls + ((A->r3 + off) & 0x3FFF0u));
                    const __m128 B1 = sk_ld(ls + ((A->r3 + 16u + off) & 0x3FFF0u));
                    const __m128 B2 = sk_ld(ls + ((A->r3 + 32u + off) & 0x3FFF0u));
                    if (kind == 2u) { acc[j][0] = B0; acc[j][1] = B1; acc[j][2] = B2; continue; }
                    const __m128 w = sk_splat(W, j);
                    if (n == 0) { acc[j][0] = _mm_mul_ps(w, B0); acc[j][1] = _mm_mul_ps(w, B1); acc[j][2] = _mm_mul_ps(w, B2); }
                    else { acc[j][0] = SK_FMA(B0, w, acc[j][0]); acc[j][1] = SK_FMA(B1, w, acc[j][1]); acc[j][2] = SK_FMA(B2, w, acc[j][2]); }
                }
                vp += 8u;
                if (kind == 2u) break;
                wp += 16u; n++;
                if (!(h[3] & 4u)) break;
            }
        }   /* kind 0: the previous shared group's matrices again */
        /* m[r][c]: one vertex per lane */
#ifndef SK_VM
        const int rigid = kind == 4u || kind == 0u;
        __m128 m[3][4];
        {
#else
        if (kind) {
#endif
            for (int r = 0; r < 3; r++) {
                m[r][0] = acc[0][r]; m[r][1] = acc[1][r]; m[r][2] = acc[2][r]; m[r][3] = acc[3][r];
                _MM_TRANSPOSE4_PS(m[r][0], m[r][1], m[r][2], m[r][3]);
            }
#ifdef SK_VM
            if (A->variant) cofactors(cofactor, m, kind == 4u, A->variant == 2);
#endif
        }
        uint8_t* pp = ls + A->r8 + 64u * g;
        __m128 px = sk_ld(pp), py = sk_ld(pp + 16), pz = sk_ld(pp + 32), pw = sk_ld(pp + 48);
        _MM_TRANSPOSE4_PS(px, py, pz, pw);
        const __m128 X = SK_FMA(py, m[0][1], SK_FMA(m[0][2], pz, SK_FMA(m[0][0], px, m[0][3])));
        const __m128 Y = SK_FMA(py, m[1][1], SK_FMA(m[1][2], pz, SK_FMA(m[1][0], px, m[1][3])));
        const __m128 Z = SK_FMA(py, m[2][1], SK_FMA(m[2][2], pz, SK_FMA(m[2][0], px, m[2][3])));
        /* the stored w lanes are the pipeline's leftovers: (v3.x, v3.y, v0.y, +0), or in the
         * positions-only variant each vertex's own z except in its last group */
        __m128 Wl;
        if (A->variant == 0 && g + 1u < pl->groups) Wl = Z;
        else Wl = _mm_blend_ps(_mm_shuffle_ps(_mm_unpackhi_ps(X, Y), Y, _MM_SHUFFLE(0, 0, 3, 2)), _mm_setzero_ps(), 8);
        __m128 o0 = X, o1 = Y, o2 = Z, o3 = Wl;
        _MM_TRANSPOSE4_PS(o0, o1, o2, o3);
        nan = _mm_or_ps(nan, _mm_or_ps(_mm_cmpunord_ps(X, Y), _mm_cmpunord_ps(Z, Z)));
        sk_st(pp, o0); sk_st(pp + 16, o1); sk_st(pp + 32, o2); sk_st(pp + 48, o3);
        if (A->variant == 0) continue;

        uint8_t* np = ls + A->r9 + 64u * g;
        __m128 nx = sk_ld(np), ny = sk_ld(np + 16), nz = sk_ld(np + 32), nw = sk_ld(np + 48);
        _MM_TRANSPOSE4_PS(nx, ny, nz, nw);
#ifdef SK_VM
        if (A->variant == 2)
            nan = _mm_or_ps(nan, transform_tangent(ls + A->r10 + 64u*g, m));
        /* CF38 (repeat) always starts on Z, even when CD30 formed
         * the matrix by blending shared bones. */
        int x_first = A->variant == 1 && kind && kind != 4u;
        __m128 NXo = normal_dot(cofactor[0], nx, ny, nz, x_first);
        __m128 NYo = normal_dot(cofactor[1], nx, ny, nz, x_first);
        __m128 NZo = normal_dot(cofactor[2], nx, ny, nz, x_first);
#else
        const __m128 m00 = m[0][0], m01 = m[0][1], m02 = m[0][2];
        const __m128 m10 = m[1][0], m11 = m[1][1], m12 = m[1][2];
        const __m128 m20 = m[2][0], m21 = m[2][1], m22 = m[2][2];
        __m128 NXo, NYo, NZo;
        if (!rigid) {
            /* rows' cross products (r1 x r2, r2 x r0, r0 x r1) dotted with the normal: x, z, then y */
#define SK_DOT(cx, cy, cz) SK_FMA(ny, (cy), SK_FMA((cz), nz, _mm_mul_ps((cx), nx)))
            NXo = SK_DOT(SK_FNMS(m21, m12, _mm_mul_ps(m22, m11)), SK_FNMS(m22, m10, _mm_mul_ps(m12, m20)), SK_FMS(m21, m10, _mm_mul_ps(m20, m11)));
            NYo = SK_DOT(SK_FMS(m21, m02, _mm_mul_ps(m22, m01)), SK_FMS(m22, m00, _mm_mul_ps(m20, m02)), SK_FNMS(m00, m21, _mm_mul_ps(m01, m20)));
            NZo = SK_DOT(SK_FMS(m12, m01, _mm_mul_ps(m11, m02)), SK_FMS(m10, m02, _mm_mul_ps(m00, m12)), SK_FNMS(m10, m01, _mm_mul_ps(m00, m11)));
#undef SK_DOT
        } else {
            /* one bone for the group: the other product rounded, z term first */
#define SK_DOT(cx, cy, cz) SK_FMA((cy), ny, SK_FMA((cx), nx, _mm_mul_ps((cz), nz)))
            NXo = SK_DOT(SK_FNMS(m12, m21, _mm_mul_ps(m11, m22)), SK_FMS(m12, m20, _mm_mul_ps(m10, m22)), SK_FNMS(m11, m20, _mm_mul_ps(m10, m21)));
            NYo = SK_DOT(SK_FMS(m02, m21, _mm_mul_ps(m01, m22)), SK_FNMS(m02, m20, _mm_mul_ps(m00, m22)), SK_FNMS(m00, m21, _mm_mul_ps(m01, m20)));
            NZo = SK_DOT(SK_FNMS(m02, m11, _mm_mul_ps(m01, m12)), SK_FNMS(m00, m12, _mm_mul_ps(m02, m10)), SK_FNMS(m01, m10, _mm_mul_ps(m00, m11)));
#undef SK_DOT
        }
#endif
        const __m128 l2 = SK_FMA(NZo, NZo, SK_FMA(NYo, NYo, _mm_mul_ps(NXo, NXo)));
        u128 l2u, rsu;
        memcpy(&l2u, &l2, 16);
        rsu = spu_fi(l2u, spu_frsqest(l2u));
        __m128 rs; memcpy(&rs, &rsu, 16);
        __m128 q0 = _mm_mul_ps(rs, NXo), q1 = _mm_mul_ps(rs, NYo), q2 = _mm_mul_ps(rs, NZo), q3 = nw;
        nan = _mm_or_ps(nan, _mm_or_ps(_mm_or_ps(_mm_cmpunord_ps(l2, l2), _mm_cmpunord_ps(q0, q1)), _mm_cmpunord_ps(q2, q2)));
        _MM_TRANSPOSE4_PS(q0, q1, q2, q3);
        sk_st(np, q0); sk_st(np + 16, q1); sk_st(np + 32, q2); sk_st(np + 48, q3);
    }
    return _mm_movemask_ps(nan) != 0;
}
