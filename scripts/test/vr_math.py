"""Offline unit tests for the VR camera math in src/gt5p_vr.cpp ([vr-math]).

Extracts the [vr-math] section directly from src/gt5p_vr.cpp, compiles it with
clang-cl/cl/clang++, and verifies:
  1. Asymmetric OpenXR projection matches GT5's makePerspective (0x00B34514)
     column-major convention while preserving near/far depth entries verbatim
     and rejecting orthographic matrices (M[2][3] != -1).
  2. Pure IPD offset (R = I, t = (-ipd/2, 0, 0)) reproduces GT5's exact
     CameraParallaxAdapter::getViewMatrix (0x008A46E4: M[3][0] -= eye_offset_x).
  3. 90-degree left/right yaw, pitch, roll, forward lean, seated recentering
     (yaw-only horizon preservation), canted displays, and world scale all
     transform world points to expected eye-space coordinates.
"""
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src/gt5p_vr.cpp"

HARNESS = r'''
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

__VR_MATH__

static int fails = 0;
static void check(bool cond, const char* msg) {
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); fails++; }
}
static bool near(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }

static void mat4_mul_vec(const float M[16], const float v[4], float out[4]) {
    for (int r = 0; r < 4; r++) {
        out[r] = M[0*4+r]*v[0] + M[1*4+r]*v[1] + M[2*4+r]*v[2] + M[3*4+r]*v[3];
    }
}

int main() {
    /* 1. Projection test: symmetric 90 deg FOV, near=0.1, far=1000 */
    float n = 0.1f, f = 1000.0f;
    float P[16] = {0};
    P[0]  = 1.0f;
    P[5]  = 1.0f;
    P[10] = -(f + n) / (f - n);
    P[11] = -1.0f;
    P[14] = -2.0f * n * f / (f - n);

    VrFov asym = { -0.8f, 0.6f, 0.75f, -0.85f };
    check(vr_apply_projection(P, asym), "perspective accepted");
    check(near(P[10], -(f + n) / (f - n), 1e-6f), "M[2][2] near/far preserved");
    check(near(P[11], -1.0f, 1e-6f), "M[2][3] = -1 preserved");
    check(near(P[14], -2.0f * n * f / (f - n), 1e-6f), "M[3][2] near/far preserved");

    /* Left frustum edge at z = -1 -> x = tan(angle_left) must project to NDC x = -1 */
    float pt_l[4] = { tanf(asym.angle_left), 0.0f, -1.0f, 1.0f }, clip[4];
    mat4_mul_vec(P, pt_l, clip);
    check(near(clip[0] / clip[3], -1.0f), "left edge maps to NDC x=-1");
    float pt_r[4] = { tanf(asym.angle_right), 0.0f, -1.0f, 1.0f };
    mat4_mul_vec(P, pt_r, clip);
    check(near(clip[0] / clip[3], +1.0f), "right edge maps to NDC x=+1");
    float pt_u[4] = { 0.0f, tanf(asym.angle_up), -1.0f, 1.0f };
    mat4_mul_vec(P, pt_u, clip);
    check(near(clip[1] / clip[3], +1.0f), "top edge maps to NDC y=+1");
    float pt_d[4] = { 0.0f, tanf(asym.angle_down), -1.0f, 1.0f };
    mat4_mul_vec(P, pt_d, clip);
    check(near(clip[1] / clip[3], -1.0f), "bottom edge maps to NDC y=-1");

    /* Orthographic matrix must be rejected */
    float O[16] = {0};
    O[0] = 1.0f; O[5] = 1.0f; O[10] = -1.0f; O[15] = 1.0f;
    check(!vr_apply_projection(O, asym), "orthographic rejected");

    /* 2. View test: pure left-eye IPD shift matches GT5 0x8a46e4 (M[3][0] -= eye_off) */
    float I[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 2.0f, -1.5f, -5.0f, 1.0f };
    VrPose left_ipd = { 0, 0, 0, 1, -0.032f, 0.0f, 0.0f };
    float V[16];
    vr_apply_view(I, left_ipd, V);
    check(near(V[12], 2.0f + 0.032f), "left IPD shifts view X by +0.032");
    check(near(V[13], -1.5f) && near(V[14], -5.0f), "left IPD keeps Y/Z");

    /* 3. View test: head turned 90 deg LEFT (+pi/2 around +Y) -> point straight ahead (0,0,-10) is at (+10,0,0) */
    float I0[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    const float h = 0.25f * 3.14159265f; /* 45 deg */
    VrPose yaw_left = { 0.0f, sinf(h), 0.0f, cosf(h), 0.0f, 0.0f, 0.0f };
    vr_apply_view(I0, yaw_left, V);
    float ahead[4] = { 0.0f, 0.0f, -10.0f, 1.0f }, eye_pt[4];
    mat4_mul_vec(V, ahead, eye_pt);
    check(near(eye_pt[0], 10.0f) && near(eye_pt[1], 0.0f) && near(eye_pt[2], 0.0f),
          "90 deg left head turn moves straight-ahead object to right (+X)");

    /* 4. View test: leaning forward 0.2m (-Z) moves dashboard at (0,0,-0.8) to (0,0,-0.6) */
    VrPose lean = { 0, 0, 0, 1, 0.0f, 0.0f, -0.2f };
    vr_apply_view(I0, lean, V);
    float dash[4] = { 0.0f, 0.0f, -0.8f, 1.0f };
    mat4_mul_vec(V, dash, eye_pt);
    check(near(eye_pt[2], -0.6f), "forward lean brings dashboard closer");

    /* 5. Seated recenter test: user facing 60 deg right at (1, 1.2, 0.5) with 64mm IPD */
    const float u_yaw = -1.04719755f; /* -60 deg */
    const float qy = sinf(0.5f * u_yaw), qw = cosf(0.5f * u_yaw);
    /* Right vector for -60 deg yaw: (cos(-60), 0, -sin(-60)) = (0.5, 0, +0.866) */
    float R_u[9]; vr_quat_to_mat3(0, qy, 0, qw, R_u);
    VrPose raw_l = { 0, qy, 0, qw, 1.0f - 0.032f * R_u[0], 1.2f, 0.5f - 0.032f * R_u[2] };
    VrPose raw_r = { 0, qy, 0, qw, 1.0f + 0.032f * R_u[0], 1.2f, 0.5f + 0.032f * R_u[2] };
    VrOrigin orig = vr_make_origin(raw_l, raw_r);
    VrPose rel_l = vr_recenter_pose(raw_l, orig, 1.0f);
    VrPose rel_r = vr_recenter_pose(raw_r, orig, 1.0f);
    check(near(rel_l.px, -0.032f) && near(rel_l.py, 0.0f) && near(rel_l.pz, 0.0f),
          "recentered left eye sits at (-0.032, 0, 0)");
    check(near(rel_r.px, +0.032f) && near(rel_r.py, 0.0f) && near(rel_r.pz, 0.0f),
          "recentered right eye sits at (+0.032, 0, 0)");
    check(near(vr_pose_yaw(rel_l), 0.0f), "recentered left eye yaw is 0");

    /* World scale 1.5x multiplies IPD and translation */
    VrPose rel_l_scaled = vr_recenter_pose(raw_l, orig, 1.5f);
    check(near(rel_l_scaled.px, -0.048f), "world_scale scales eye separation");

    /* 6. Horizon lock test: car at world (10, 2, -5) rolled 30 deg on a banked oval, facing -Z */
    const float roll = 30.0f * 3.14159265f / 180.0f;
    const float cr = cosf(roll), sr = sinf(roll);
    const float car_eye[3] = { 10.0f, 2.0f, -5.0f };
    /* Camera basis: right = (cr, sr, 0), up = (-sr, cr, 0), back = (0, 0, 1) */
    float V_bank[16] = {
        cr, -sr, 0.0f, 0.0f,
        sr,  cr, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        -(cr*car_eye[0] + sr*car_eye[1]),
        -(-sr*car_eye[0] + cr*car_eye[1]),
        -car_eye[2],
        1.0f
    };
    float V_zero[16]; memcpy(V_zero, V_bank, sizeof V_bank);
    vr_apply_horizon_lock(V_zero, 0.0f, 0.0f);
    for (int i = 0; i < 16; i++) check(near(V_zero[i], V_bank[i], 1e-6f), "horizon lock 0% is exact identity");

    float V_lvl[16]; memcpy(V_lvl, V_bank, sizeof V_bank);
    vr_apply_horizon_lock(V_lvl, 1.0f, 0.5f);
    /* Up row (V[1], V[5], V[9]) must be exact world up (0, 1, 0), right row (1, 0, 0) */
    check(near(V_lvl[0], 1.0f) && near(V_lvl[4], 0.0f) && near(V_lvl[8], 0.0f), "100% roll lock levels right axis");
    check(near(V_lvl[1], 0.0f) && near(V_lvl[5], 1.0f) && near(V_lvl[9], 0.0f), "100% roll lock levels up axis");
    /* Exact driver's seat world position (10, 2, -5) must still map to view origin (0, 0, 0) */
    float seat_w[4] = { car_eye[0], car_eye[1], car_eye[2], 1.0f };
    mat4_mul_vec(V_lvl, seat_w, eye_pt);
    check(near(eye_pt[0], 0.0f) && near(eye_pt[1], 0.0f) && near(eye_pt[2], 0.0f),
          "horizon lock preserves exact driver's seat world position");

    /* 7. Horizon lock pitch damping: car pitched 20 deg nose-up facing -Z -> 50% pitch lock halves back.y */
    const float pitch = 20.0f * 3.14159265f / 180.0f;
    const float cp = cosf(pitch), sp = sinf(pitch);
    /* Camera pitched +20 deg nose-up: forward = (0, sp, -cp), back = (0, -sp, cp), up = (0, cp, sp), right = (1, 0, 0) */
    float V_hill[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, cp,  -sp,   0.0f,
        0.0f, sp,   cp,   0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    vr_apply_horizon_lock(V_hill, 1.0f, 0.5f);
    check(fabsf(V_hill[6]) < fabsf(sp) && fabsf(V_hill[6]) > 0.1f, "50% pitch lock damps hill pitch without zeroing it");
    check(near(V_hill[0], 1.0f) && near(V_hill[4], 0.0f) && near(V_hill[8], 0.0f), "pitch damping keeps right axis level");

    /* 8. OpenXR hidden-area mesh view-space unit-Z tan-angle -> D3D12 NDC transform (matches vr.inc vr_hm_update_vb) */
    {
        const float al = -0.82f, ar = 0.71f, ad = -0.78f, au = 0.85f;
        const float tl = tanf(al), tr = tanf(ar), td = tanf(ad), tu = tanf(au);
        const float sx = 2.0f / (tr - tl), ox = -(tr + tl) / (tr - tl);
        const float sy = 2.0f / (tu - td), oy = -(tu + td) / (tu - td);
        check(near(tl * sx + ox, -1.0f), "hidden mesh tanLeft -> NDC -1");
        check(near(tr * sx + ox, +1.0f), "hidden mesh tanRight -> NDC +1");
        check(near(td * sy + oy, -1.0f), "hidden mesh tanDown -> NDC -1");
        check(near(tu * sy + oy, +1.0f), "hidden mesh tanUp -> NDC +1");
        /* Optical axis (0, 0) maps to (-ox/sx == 0 -> ox, oy) which equals -M[2][0], -M[2][1] */
        float P_asym[16] = {};
        P_asym[11] = -1.0f;
        vr_apply_projection(P_asym, VrFov{ al, ar, au, ad });
        check(near(ox, -P_asym[8]) && near(oy, -P_asym[9]), "hidden mesh optical axis matches asymmetric projection");
    }

    /* 9. GT5P_VR_CULL_HEAD: CameraOnboard turn_head(+psi) -> view matrix -> vr_unrotate_yaw(+psi)
     * recovers the EXACT original banked/pitched car view matrix (even at arbitrary world pos). */
    {
        /* Banked + pitched car at (12.5, 3.2, -48.7): construct orthonormal (r, u, b) */
        const float bank2 = 0.25f, pitch2 = -0.15f;
        const float r0[3] = { cosf(bank2), sinf(bank2), 0.0f };
        const float u_tmp[3] = { -sinf(bank2), cosf(bank2), 0.0f };
        const float b_tmp[3] = { 0.0f, 0.0f, 1.0f };
        /* Pitch about r0 */
        const float u0[3] = { u_tmp[0]*cosf(pitch2) + b_tmp[0]*sinf(pitch2),
                              u_tmp[1]*cosf(pitch2) + b_tmp[1]*sinf(pitch2),
                              u_tmp[2]*cosf(pitch2) + b_tmp[2]*sinf(pitch2) };
        const float b0[3] = { -u_tmp[0]*sinf(pitch2) + b_tmp[0]*cosf(pitch2),
                              -u_tmp[1]*sinf(pitch2) + b_tmp[1]*cosf(pitch2),
                              -u_tmp[2]*sinf(pitch2) + b_tmp[2]*cosf(pitch2) };
        const float p0[3] = { 12.5f, 3.2f, -48.7f };

        /* Simulate CameraOnboard::turn_head(eye, +psi) rotating r0 and b0 about u0 by +psi:
         * r1 = cos(psi)*r0 - sin(psi)*b0, b1 = sin(psi)*r0 + cos(psi)*b0, u1 = u0 */
        const float psi = 1.42f; /* ~81 deg head turn left */
        const float cp2 = cosf(psi), sp2 = sinf(psi);
        float r1[3], b1[3];
        for (int k = 0; k < 3; k++) {
            r1[k] = cp2 * r0[k] - sp2 * b0[k];
            b1[k] = sp2 * r0[k] + cp2 * b0[k];
        }
        auto make_view = [](const float r[3], const float u[3], const float b[3], const float p[3], float V[16]) {
            V[0]=r[0]; V[4]=r[1]; V[8]=r[2];  V[12]=-(r[0]*p[0]+r[1]*p[1]+r[2]*p[2]);
            V[1]=u[0]; V[5]=u[1]; V[9]=u[2];  V[13]=-(u[0]*p[0]+u[1]*p[1]+u[2]*p[2]);
            V[2]=b[0]; V[6]=b[1]; V[10]=b[2]; V[14]=-(b[0]*p[0]+b[1]*p[1]+b[2]*p[2]);
            V[3]=0.0f; V[7]=0.0f; V[11]=0.0f; V[15]=1.0f;
        };
        float V_orig[16], V_turned[16];
        make_view(r0, u0, b0, p0, V_orig);
        make_view(r1, u0, b1, p0, V_turned);
        vr_unrotate_yaw(V_turned, psi);
        for (int i = 0; i < 16; i++) {
            check(near(V_turned[i], V_orig[i], 1e-4f), "vr_unrotate_yaw recovers exact pre-turn banked car view");
        }
    }

    /* 10. Floating quad placement & recenter across arbitrary seated yaws
     * (-28.2 deg right, +45 deg left, 180 deg behind, and 0 deg after SteamVR space reset). */
    {
        const float degs[] = { -28.2f, 45.0f, 180.0f, 0.0f };
        for (float deg : degs) {
            const float rad = deg * 3.14159265f / 180.0f;
            const float qy2 = sinf(0.5f * rad), qw2 = cosf(0.5f * rad);
            float R2[9]; vr_quat_to_mat3(0, qy2, 0, qw2, R2);
            const float cx = 0.25f, cy = 1.1f, cz = -0.4f;
            VrPose pl = { 0, qy2, 0, qw2, cx - 0.032f * R2[0], cy, cz - 0.032f * R2[2] };
            VrPose pr = { 0, qy2, 0, qw2, cx + 0.032f * R2[0], cy, cz + 0.032f * R2[2] };
            VrOrigin o = vr_make_origin(pl, pr);
            /* Quad placed 2.0m ahead along (-sin(o.yaw), 0, -cos(o.yaw)) must lie
             * directly on the HMD's forward ray (-R2[6], 0, -R2[8]) at distance 2.0m. */
            const float dist = 2.0f;
            const float qx_pos = o.px - sinf(o.yaw) * dist;
            const float qz_pos = o.pz - cosf(o.yaw) * dist;
            const float dx = qx_pos - cx, dz = qz_pos - cz;
            const float fwd_dot = dx * (-R2[6]) + dz * (-R2[8]);
            const float side_dot = dx * R2[0] + dz * R2[2];
            check(near(fwd_dot, dist, 1e-3f) && near(side_dot, 0.0f, 1e-3f),
                  "floating quad sits straight ahead of recentered gaze");
            /* Recentered eye poses must point straight ahead (0 yaw) at (-/+0.032, 0, 0). */
            VrPose rl = vr_recenter_pose(pl, o, 1.0f);
            VrPose rr = vr_recenter_pose(pr, o, 1.0f);
            check(near(rl.px, -0.032f, 1e-3f) && near(rr.px, +0.032f, 1e-3f) &&
                  near(rl.pz, 0.0f, 1e-3f) && near(vr_pose_yaw(rl), 0.0f, 1e-3f),
                  "recentered stereo eyes face straight ahead with exact IPD");
        }
    }

    /* 11. Single-origin OpenXR LOCAL reference space (RSX_VR_LOCAL_ORIGIN=1):
     * poseInReferenceSpace = (pos=midpoint, ori=RotY(oyaw)) transforms a fixed
     * quad at (0, 0, -dist) in the new space straight ahead of the user and
     * maps raw eyes (even with pitch + roll) to (+/-IPD/2, 0, 0) with yaw=0. */
    {
        const float degs[] = { -135.0f, -28.2f, 0.0f, 22.6f, 90.0f, 180.0f };
        for (float deg : degs) {
            const float yaw = deg * 3.14159265f / 180.0f;
            const float pitch = 0.21f; /* looking slightly up when recentering */
            /* q_raw = RotY(yaw) * RotX(pitch) */
            const float cy = cosf(0.5f * yaw), sy = sinf(0.5f * yaw);
            const float cp = cosf(0.5f * pitch), sp = sinf(0.5f * pitch);
            const float qx = cy * sp, qy = sy * cp, qz = -sy * sp, qw = cy * cp;
            float R_raw[9]; vr_quat_to_mat3(qx, qy, qz, qw, R_raw);
            const float cx = -0.35f, cy_p = 1.05f, cz = 0.42f;
            VrPose pl = { qx, qy, qz, qw, cx - 0.033f * R_raw[0], cy_p - 0.033f * R_raw[1], cz - 0.033f * R_raw[2] };
            VrPose pr = { qx, qy, qz, qw, cx + 0.033f * R_raw[0], cy_p + 0.033f * R_raw[1], cz + 0.033f * R_raw[2] };
            /* Exact formula from vr_maybe_recenter_local_space() */
            const float ox = 0.5f * (pl.px + pr.px);
            const float oy = 0.5f * (pl.py + pr.py);
            const float oz = 0.5f * (pl.pz + pr.pz);
            const float fx = -((pl.qx * pl.qz + pl.qw * pl.qy) + (pr.qx * pr.qz + pr.qw * pr.qy));
            const float fz = -0.5f * ((1.0f - 2.0f * (pl.qx * pl.qx + pl.qy * pl.qy)) +
                                      (1.0f - 2.0f * (pr.qx * pr.qx + pr.qy * pr.qy)));
            const float oyaw = atan2f(-fx, -fz);
            const float qoy = sinf(0.5f * oyaw), qow = cosf(0.5f * oyaw);
            float R_orig[9]; vr_quat_to_mat3(0, qoy, 0, qow, R_orig);
            /* Quad at (0, 0, -2.0) in new LOCAL space -> world pos = orig + R_orig * (0, 0, -2.0) */
            const float qwx = ox + R_orig[6] * (-2.0f), qwz = oz + R_orig[8] * (-2.0f);
            const float dx = qwx - cx, dz = qwz - cz;
            /* Horizontal forward direction of R_raw is (-R_raw[6], -R_raw[8]) normalized */
            const float flen = hypotf(-R_raw[6], -R_raw[8]);
            const float hfx = -R_raw[6] / flen, hfz = -R_raw[8] / flen;
            check(near(dx * hfx + dz * hfz, 2.0f, 1e-3f), "LOCAL-space quad (0,0,-2) sits 2m straight ahead");
            check(near(dx * (-hfz) + dz * hfx, 0.0f, 1e-3f), "LOCAL-space quad has zero lateral offset");
            /* Inverse transform T_orig^{-1} * p_raw must yield yaw=0 while preserving pitch */
            VrOrigin o = { true, oyaw, ox, oy, oz };
            VrPose rl = vr_recenter_pose(pl, o, 1.0f);
            VrPose rr = vr_recenter_pose(pr, o, 1.0f);
            check(near(vr_pose_yaw(rl), 0.0f, 1e-3f) && near(rl.px, -0.033f, 1e-3f) && near(rr.px, +0.033f, 1e-3f),
                  "LOCAL-space recenter zeros yaw and preserves IPD even with head pitched");
        }
    }

    /* 12. Stage 4 outer-loop pose latch state machine + fresh-locate displayTime
     * prediction clamping (GT5P_VR_LOOP_LATCH / RSX_VR_FRESH_LOCATE). */
    {
        auto run_seq = [](const int* seq, int n) {
            bool active = false;
            unsigned mask = 0;
            int latches = 0;
            for (int i = 0; i < n; i++) {
                const unsigned bit = 1u << (unsigned)seq[i];
                const bool need = !active || mask == 3u || (mask & bit) != 0u;
                if (need) { active = true; mask = bit; latches++; }
                else { mask |= bit; }
            }
            return latches;
        };
        const int s_lr[] = { 0, 1, 0, 1, 0, 1 };
        const int s_rl[] = { 1, 0, 1, 0, 1, 0 };
        const int s_mono[] = { 0, 0, 0, 0 };
        check(run_seq(s_lr, 6) == 3, "outer-loop latch takes 1 pose pair per L->R stereo frame");
        check(run_seq(s_rl, 6) == 3, "outer-loop latch takes 1 pose pair per R->L stereo frame");
        check(run_seq(s_mono, 4) == 4, "outer-loop latch refreshes every frame in single-eye mode");

        /* Prediction time clamp: always within [pred_time, pred_time + 5*period]. */
        const long long period = 11111111LL;
        const long long pred = 1000000000000LL;
        auto clamp_lead = [&](long long dt_ns, long long pipe_ns) {
            if (dt_ns < 0) dt_ns = 0;
            if (dt_ns > period * 4) dt_ns = period * 4;
            long long delay = pipe_ns > 0 ? pipe_ns : (period * 3) / 2;
            if (delay < 0) delay = 0;
            if (delay > period * 3) delay = period * 3;
            long long lead = dt_ns + delay;
            if (lead > period * 5) lead = period * 5;
            return pred + lead;
        };
        const long long t_neg = clamp_lead(-5000000LL, 0LL);
        const long long t_huge = clamp_lead(500000000LL, 200000000LL);
        const long long t_norm = clamp_lead(4000000LL, 22000000LL);
        check(t_neg == pred + (period * 3) / 2, "negative QPC delta clamps to 0 + default 1.5 periods");
        check(t_huge == pred + period * 5, "stalled frame lead time clamps strictly to 5 periods");
        check(t_norm == pred + 26000000LL, "normal 4ms dt + 22ms pipe predicts 26ms ahead");
    }

    if (fails) {
        fprintf(stderr, "vr_math: %d failure(s)\n", fails);
        return 1;
    }
    printf("vr_math: all checks passed\n");
    return 0;
}
'''


def find_compiler():
    for name in ("clang++", "clang-cl", "g++", "cl"):
        p = shutil.which(name)
        if p:
            return name, p
    for cand in (
        r"C:\Program Files\LLVM\bin\clang++.exe",
        r"C:\Program Files\LLVM\bin\clang-cl.exe",
    ):
        if Path(cand).is_file():
            return Path(cand).stem, cand
    raise SystemExit("No C++ compiler found for vr_math test")


def main():
    text = SRC.read_text(encoding="utf-8")
    a = text.index("/* [vr-math] */")
    b = text.index("/* [/vr-math] */")
    math_block = text[a:b]

    kind, cc = find_compiler()
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        cpp = td_p / "vr_math_test.cpp"
        exe = td_p / ("vr_math_test.exe" if os.name == "nt" else "vr_math_test")
        cpp.write_text(HARNESS.replace("__VR_MATH__", math_block), encoding="utf-8")
        if kind in ("clang-cl", "cl"):
            cmd = [cc, "/nologo", "/EHsc", "/O2", str(cpp), f"/Fe:{exe}"]
        else:
            cmd = [cc, "-std=c++20", "-O2", str(cpp), "-o", str(exe)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr, file=sys.stderr)
            return r.returncode
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        print(run.stdout, end="")
        if run.stderr:
            print(run.stderr, end="", file=sys.stderr)
        return run.returncode


if __name__ == "__main__":
    sys.exit(main())
