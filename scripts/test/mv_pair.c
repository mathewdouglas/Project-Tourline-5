/* Offline test of rsx_mv_pair.h (scripts/test/mv_pair.py builds and runs it).
 * Without a file: cars made up here, whose true pairs are known. With a file (RSX_MV_DUMP): recorded pictures,
 * judged by whether the parts of a car moved alike. "nearest" is what the renderer did before. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <emmintrin.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#include "rsx_mv_pair.h"
#define MAXO 512
static MvObj buf[2][MAXO], *now = buf[0], *prev = buf[1];
static float pt[3][MAXO + 4];
static u32 nnow, nprev;
static int truth[2][MAXO], *tn = truth[0], *tp = truth[1];

static int nearest(const MvObj* o)
{
    int b = -1; double bs = 1e30;
    for (u32 i = 0; i < nprev; i++) {
        const MvObj* p = &prev[i];
        if (!p->ok || memcmp(p->vp, o->vp, 16)) continue;
        double dt = 0, dr = 0, dc = 0;
        for (int k = 0; k < 12; k++) { const double d = fabs((double)o->M[k] - p->M[k]); if (k % 4 == 3) { if (d > dt) dt = d; } else if (d > dr) dr = d; }
        if (dt > 4.0 || dr > 0.5) continue;
        for (int k = 0; k < 16; k++) dc += fabs((double)o->C[k] - p->C[k]);
        const double s = dt + dr + 0.01 * dc;
        if (s < bs) { bs = s; b = (int)i; }
    }
    return b;
}
static void next(void)
{
    MvObj* t = prev; prev = now; now = t; int* u = tp; tp = tn; tn = u;
    nprev = nnow; nnow = 0;
    for (u32 i = 0; i < nprev; i++) for (int k = 0; k < 3; k++) pt[k][i] = prev[i].M[k * 4 + 3];
}
static float* const PT[3] = { pt[0], pt[1], pt[2] };

/* ---- made up cars ---- */
static float cam[3];
static u32 view[4] = { 0, 0, 1280, 720 };
static void clip(MvObj* o)
{
    float V[12]; memcpy(V, o->M, sizeof V);
    for (int r = 0; r < 3; r++) V[r * 4 + 3] -= cam[r];
    for (int c = 0; c < 4; c++) { o->C[c] = 1.0f * V[c]; o->C[4 + c] = 1.78f * V[4 + c]; o->C[8 + c] = -V[8 + c]; o->C[12 + c] = V[8 + c]; }
}
static void add(int id, float x, float y, float z, float spin, u32 prog, u32 fp)
{
    MvObj* o = &now[nnow]; memset(o, 0, sizeof *o);
    const float c = cosf(spin), s = sinf(spin);
    const float M[12] = { 1, 0, 0, x, 0, c, -s, y, 0, s, c, z };
    memcpy(o->M, M, sizeof M); o->ok = 1; o->prog = prog; o->fp = fp; memcpy(o->vp, view, 16); memcpy(o->pvp, view, 16); o->m_idx = -1; o->how = 5;
    clip(o); tn[nnow++] = id;
}
static int made_up(float speed, int cut, int late, int mirror)      /* mirror: the view moves with the driver's head */
{
    int bad[2] = { 0, 0 }, n = 0; float z = 0, spin = 0; MvPairFrame f = { 0 };
    nnow = nprev = 0;
    for (int k = 0; k < 240; k++) {
        const float dt = cut && k % 40 == 20 ? 2.0f : 1.0f;      /* a picture that lasted twice as long */
        const float v = k < 60 ? speed * k / 60.0f : speed;
        z += v * dt; spin += v * dt / 0.33f;
        cam[0] = 0.4f; cam[1] = 1.5f; cam[2] = z - 6.0f;
        f.scale_ok = 0;
        u32 was_at[4]; memcpy(was_at, view, 16);
        if (mirror) { view[0] = 1070u + (u32)(k * 7 % 9); view[1] = 173u + (u32)(k * 13 % 71); view[2] = 1280u - view[0]; view[3] = 148u + (u32)(k % 11); }
        for (int i = 0; i < 40; i++) add(1000 + i, 5.0f + (i & 1), 0, 4.0f * i, 0, 7, 70);      /* cones */
        for (int c = 0; c < 4; c++) {
            const float cx = c == 3 ? 9.0f : 3.0f * (c & 1), cz = z * (c == 3 ? 0.9f : 1.0f) + 7.0f * c, sp = spin * (c == 3 ? 0.9f : 1.0f);
            if (c != 2) add(c * 100, cx + 0.3f, 0.2f, cz + 0.2f, 0, 1, 10);
            add(c * 100 + 1, cx, 0, cz, 0, 2, 11);
            for (int w = 0; w < 4; w++) {
                add(c * 100 + 10 + w, cx - 0.8f + 1.6f * (w & 1), -0.2f, cz - 1.2f + 2.5f * (w >> 1), sp * (1.0f + 0.01f * w), 3, 12);
                add(c * 100 + 20 + w, cx - 0.8f + 1.6f * (w & 1), -0.2f, cz - 1.2f + 2.5f * (w >> 1), 0, 3, 13);
            }
            if (late && k >= 100 && k % 30 < 15) add(c * 100 + 50, cx, 0.6f, cz - 1.0f, 0, 4, 14);      /* a part that comes and goes */
        }
        for (u32 i = 0; i < nnow; i++) {
            MvObj* o = &now[i];
            float d; if (mirror && nprev && mvp_view_near(o->vp, was_at, &d)) memcpy(o->pvp, was_at, 16);
            const int b = mv_pair_find(o, prev, nprev, PT, now, i, &f), a = nearest(o);
            if (k < 2) continue;
            int was = -1; for (u32 j = 0; j < nprev; j++) if (tp[j] == tn[i]) was = (int)j;
            n++;
            if (was >= 0) { 
                /* a wheel and its brake are at one place: either gives the right step */
                #define PLACE(j) (mvp_max3(prev[j].M[3] - prev[was].M[3], prev[j].M[7] - prev[was].M[7], prev[j].M[11] - prev[was].M[11]) > 0.01f)
                const int w1 = b < 0 || o->how == 3 || PLACE(b); bad[1] += w1; bad[0] += a < 0 || PLACE(a);
                if (w1 && getenv("SAY")) printf("  k %d id %d -> %d how %u step %.2f of %.2f scale %.2f%s\n", k, tn[i], b < 0 ? -1 : tp[b], o->how, o->step[2], v * dt, f.scale, f.scale_ok ? "" : "?"); }
            else { const float cs = (tn[i] / 100 == 3 ? 0.9f : 1.0f) * v * dt; bad[1] += fabsf(o->step[2] - cs) > 0.02f; bad[0]++; }
        }
        next();
    }
    printf("%.2f m a picture%s%s: %d parts, wrong before %d, now %d\n", speed, cut ? ", uneven" : "", late ? ", parts come and go" : "", n, bad[0], bad[1]);
    return bad[1];
}

/* ---- recorded ---- */
static int alike(int pair)      /* parts of one car whose step is not that of most parts within 3 m */
{
    int bad = 0;
    for (u32 i = 0; i < nnow; i++) {
        const MvObj* o = &now[i]; if (!o->ok || o->m_idx < 0) continue;
        if (mvp_max3(o->M[3], o->M[7], o->M[11]) < 1.0f) continue;
        u32 like = 0, not = 0;
        for (u32 j = 0; j < nnow; j++) {
            const MvObj* q = &now[j];
            if (j == i || !q->ok || q->m_idx < 0 || memcmp(q->vp, o->vp, 16) || mvp_max3(o->M[3] - q->M[3], o->M[7] - q->M[7], o->M[11] - q->M[11]) > 3.0f) continue;
            const float d = mvp_max3(o->step[0] - q->step[0], o->step[1] - q->step[1], o->step[2] - q->step[2]);
            if (d > 0.15f) not++; else like++;
        }
        if (not > like) bad++;
    }
    (void)pair; return bad;
}
static int recorded(const char* path, int say)
{
    FILE* f = fopen(path, "rb"); u32 h[4], last = 0; if (!f) return 1;
    long frames = 0, parts = 0, bad[2] = { 0, 0 }, badf[2] = { 0, 0 }, none[2] = { 0, 0 }; MvPairFrame fr = { 0 };
    while (fread(h, 16, 1, f) == 1 && h[0] == 0x5250564Du && h[2] <= MAXO) {
        nnow = h[2];
        for (u32 i = 0; i < nnow; i++) {
            MvObj* o = &now[i]; u32 m[4]; memset(o, 0, sizeof *o);
            if (fread(m, 16, 1, f) != 1 || fread(o->vp, 16, 1, f) != 1 || fread(o->vz, 8, 1, f) != 1 || fread(o->C, 64, 1, f) != 1 || fread(o->M, 48, 1, f) != 1) goto end;
            memcpy(o->pvp, o->vp, 16); o->prog = m[0]; o->fp = m[1]; o->draws = m[2]; o->ok = (int)m[3]; o->m_idx = -1; o->how = 5;
        }
        if (h[1] != last + 1) nprev = 0;
        last = h[1]; frames++; parts += nnow; fr.scale_ok = 0;
        for (u32 i = 0; i < nnow; i++) {
            MvObj* o = &now[i]; if (!o->ok || !nprev) continue;
            const int b = nearest(o); o->m_idx = b; none[0] += b < 0;
            for (int k = 0; k < 3 && b >= 0; k++) o->step[k] = o->M[k * 4 + 3] - prev[b].M[k * 4 + 3];
        }
        int b0 = alike(0); bad[0] += b0; badf[0] += b0 > 0;
        for (u32 i = 0; i < nnow; i++) { now[i].m_idx = -1; now[i].trust = now[i].known = 0; }
        for (u32 i = 0; i < nnow; i++) if (now[i].ok && nprev) { const int b = mv_pair_find(&now[i], prev, nprev, PT, now, i, &fr); fr.how[now[i].how]++; none[1] += b < 0; }
        b0 = alike(1); bad[1] += b0; badf[1] += b0 > 0;
        if (b0 && say > 0) {
            say--; printf(" frame %u, scale %.2f%s\n", h[1], fr.scale, fr.scale_ok ? "" : " (none)");
            for (u32 i = 0; i < nnow; i++) { const MvObj* o = &now[i]; if (!o->ok || o->how == 0) continue;
                printf("   %3u: %3u draws %08X %08X at %8.2f %7.2f %8.2f how %u step %6.2f %6.2f %6.2f turn %.2f clip %.2f\n", i, o->draws, o->prog, o->fp, o->M[3], o->M[7], o->M[11], o->how, o->step[0], o->step[1], o->step[2], o->m_dr, o->m_dc); }
        }
        next();
    }
end:
    fclose(f);
    printf("recorded: %ld pictures, %ld parts | not like their car: before %ld in %ld pictures, now %ld in %ld | unpaired before %ld, now %ld\n",
           frames, parts, bad[0], badf[0], bad[1], badf[1], none[0], none[1]);
    printf("  still %u, own motion %u, part beside %u, new beside one %u, nearest %u, none %u\n", fr.how[0], fr.how[1], fr.how[2], fr.how[3], fr.how[4], fr.how[5]);
    return bad[1] * 20 > bad[0];
}
int main(int c, char** v)
{
    int bad = 0;
    if (c > 1) return recorded(v[1], c > 2 ? atoi(v[2]) : 0);
    const float s[] = { 0.0f, 0.2f, 0.5f, 0.8f, 1.0f, 1.25f, 1.4f };
    for (int i = 0; i < 7; i++) { bad += made_up(s[i], 0, 0, 0); bad += made_up(s[i], 1, 1, 0); }
    puts("in a cockpit's mirror:");
    int mb = 0;
    for (int i = 0; i < 7; i++) { mb += made_up(s[i], 0, 0, 1); mb += made_up(s[i], 1, 1, 1); }
    {   /* one mirror is not another, and none is the road ahead */
        const u32 ahead[4] = { 0, 0, 1280, 720 }, left[4] = { 10, 300, 200, 150 }, mid[4] = { 416, 63, 448, 129 }, right[4] = { 1076, 215, 203, 152 }, moved[4] = { 1070, 244, 209, 148 };
        float d;
        mb += 100 * (mvp_view_near(left, right, &d) + mvp_view_near(mid, right, &d) + mvp_view_near(right, ahead, &d) + mvp_view_near(ahead, right, &d) + mvp_view_near(mid, ahead, &d) + !mvp_view_near(moved, right, &d));
    }
    /* a part that was not there before can only be guessed */
    bad = bad > 3 || mb > 3;
    puts(bad ? "FAIL" : "PASS");
    return bad != 0;
}
