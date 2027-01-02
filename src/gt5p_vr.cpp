/* OpenXR VR camera, cockpit comfort, and stereo hooks for Gran Turismo 5 (GT5P_VR=1).
 *
 * GT5 02.11 has a complete native dual-eye stereoscopic 3D render loop
 * (CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING = 0x81, 1280x1470) driven
 * through PDIScene::CameraParallaxAdapter:
 *   - Slot 2 (getProjectionMatrix): builds off-axis stereo projection.
 *   - Slot 3 (getViewMatrix): shifts M[3][0] by -this->eye_offset_x (+0x0C).
 *     eye_offset_x < 0 is Left Eye (0), eye_offset_x > 0 is Right Eye (1).
 *
 * Cockpit behaviour:
 *   - Inherits F1 > COCKPIT seat height/forward/side/tilt automatically
 *     because GTCamera::CameraOnboard::update runs before CameraParallaxAdapter.
 *   - Optional Horizon Lock (GT5P_VR_LOCK_HORIZON=0..100%) levels roll against
 *     world up and damps suspension pitch bumps while keeping eye position
 *     locked to the driver's seat.
 *   - Auto-recenters seated origin on race start (GT5P_VR_AUTO_RECENTER=1) and
 *     syncs the seated origin to the OpenXR compositor so floating 2D menus
 *     and the F1 settings page hover straight ahead of the driver.
 *
 * All addresses live in config/targets.json (vr_*). */
#include "gt5p_vr.h"
#include "ppu_context.h"
#include "rsx_vr.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifndef GT5P_VR_STEREO_FLAG
#define GT5P_VR_STEREO_FLAG 0u
#define GT5P_VR_PARALLAX_VTABLE 0u
#define GT5P_VR_PARALLAX_PROJ_OPD 0u
#define GT5P_VR_PARALLAX_PROJ 0u
#define GT5P_VR_PARALLAX_VIEW_OPD 0u
#define GT5P_VR_PARALLAX_VIEW 0u
#define GT5P_VR_DRIVER_VTABLE 0u
#define GT5P_VR_DRIVER_DRAW_OPD 0u
#define GT5P_VR_DRIVER_DRAW 0u
#endif
#ifndef GT5P_VR_DRIVER_SLOT
#define GT5P_VR_DRIVER_SLOT 0u
#endif
#ifndef GT5P_VR_DRIVER_ENABLE_OFF
#define GT5P_VR_DRIVER_ENABLE_OFF 0u
#endif
#ifndef GT5P_VR_CFG_VTABLE
#define GT5P_VR_CFG_VTABLE 0u
#define GT5P_VR_CFG_PROJ_OPD 0u
#define GT5P_VR_CFG_PROJ 0u
#define GT5P_VR_CFG_VIEW_OPD 0u
#define GT5P_VR_CFG_VIEW 0u
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_vr_entry;
extern const gt5p_vr_entry function_table[];
extern const uint64_t function_table_count;
extern uint8_t* vm_base;
extern volatile long g_rsx_in_race;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
}

namespace {

constexpr uint32_t kImageLo = 0x00010000u, kImageHi = 0x02000000u;
constexpr char kTypeName[] = "N8PDIScene21CameraParallaxAdapterE";
constexpr char kCfgTypeName[] = "N8PDIScene18CameraConfigurableE";
constexpr char kDriverTypeName[] = "N8GTRender18CarDriverRenderObjE";
constexpr int kSlotProj = 2;
constexpr int kSlotView = 3;
constexpr uint32_t kSlotDriverDraw = GT5P_VR_DRIVER_SLOT;
constexpr uint32_t kDriverEnableOff = GT5P_VR_DRIVER_ENABLE_OFF;

/* ---- VR camera math (scripts/test/vr_math.py builds this part on its own) ---- */
/* [vr-math] */
struct VrPose {
    float qx, qy, qz, qw;
    float px, py, pz;
};

struct VrFov {
    float angle_left, angle_right, angle_up, angle_down;
};

struct VrOrigin {
    bool  valid;
    float yaw;
    float px, py, pz;
};

/* Unit quaternion -> right-handed column-major 3x3 rotation matrix R[col*3 + row]. */
inline void vr_quat_to_mat3(float qx, float qy, float qz, float qw, float R[9])
{
    const float n = sqrtf(qx * qx + qy * qy + qz * qz + qw * qw);
    const float inv = n > 1e-6f ? 1.0f / n : 1.0f;
    const float x = qx * inv, y = qy * inv, z = qz * inv, w = qw * inv;
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;
    /* Column 0 */
    R[0] = 1.0f - 2.0f * (yy + zz);
    R[1] = 2.0f * (xy + wz);
    R[2] = 2.0f * (xz - wy);
    /* Column 1 */
    R[3] = 2.0f * (xy - wz);
    R[4] = 1.0f - 2.0f * (xx + zz);
    R[5] = 2.0f * (yz + wx);
    /* Column 2 */
    R[6] = 2.0f * (xz + wy);
    R[7] = 2.0f * (yz - wx);
    R[8] = 1.0f - 2.0f * (xx + yy);
}

inline void vr_quat_mul(const float a[4], const float b[4], float out[4])
{
    const float ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    out[0] = aw * bx + ax * bw + ay * bz - az * by;
    out[1] = aw * by - ax * bz + ay * bw + az * bx;
    out[2] = aw * bz + ax * by - ay * bx + az * bw;
    out[3] = aw * bw - ax * bx - ay * by - az * bz;
}

/* Extract yaw around +Y from orientation (forward is -Z; +yaw = looking left). */
[[maybe_unused]] inline float vr_pose_yaw(const VrPose& p)
{
    float R[9];
    vr_quat_to_mat3(p.qx, p.qy, p.qz, p.qw, R);
    const float fx = -R[6];
    const float fz = -R[8];
    return atan2f(-fx, -fz);
}

/* Capture seated origin from the midpoint of the two eyes (yaw-only so horizon stays level). */
inline VrOrigin vr_make_origin(const VrPose& left, const VrPose& right)
{
    VrOrigin o;
    o.valid = true;
    o.px = 0.5f * (left.px + right.px);
    o.py = 0.5f * (left.py + right.py);
    o.pz = 0.5f * (left.pz + right.pz);
    /* Average left & right forward vectors horizontally to handle canted HMDs symmetrically. */
    float rl[9], rr[9];
    vr_quat_to_mat3(left.qx, left.qy, left.qz, left.qw, rl);
    vr_quat_to_mat3(right.qx, right.qy, right.qz, right.qw, rr);
    const float fx = -0.5f * (rl[6] + rr[6]);
    const float fz = -0.5f * (rl[8] + rr[8]);
    o.yaw = atan2f(-fx, -fz);
    return o;
}

/* Apply seated origin (yaw + translation) and world_scale to an OpenXR eye pose. */
inline VrPose vr_recenter_pose(const VrPose& in, const VrOrigin& origin, float world_scale)
{
    if (!origin.valid) {
        VrPose p = in;
        p.px *= world_scale; p.py *= world_scale; p.pz *= world_scale;
        return p;
    }
    const float hy = -0.5f * origin.yaw;
    const float q_inv[4] = { 0.0f, sinf(hy), 0.0f, cosf(hy) };
    const float q_in[4]  = { in.qx, in.qy, in.qz, in.qw };
    float q_out[4];
    vr_quat_mul(q_inv, q_in, q_out);

    const float dx = in.px - origin.px;
    const float dy = in.py - origin.py;
    const float dz = in.pz - origin.pz;
    const float c = cosf(-origin.yaw), s = sinf(-origin.yaw);
    /* RotY(-origin.yaw) * (dx, dy, dz) */
    VrPose out;
    out.qx = q_out[0]; out.qy = q_out[1]; out.qz = q_out[2]; out.qw = q_out[3];
    out.px = ( c * dx + s * dz) * world_scale;
    out.py = ( dy) * world_scale;
    out.pz = (-s * dx + c * dz) * world_scale;
    return out;
}

/* Level car roll and damp suspension pitch bumps on a column-major GT5 view
 * matrix V_base while keeping the camera's exact world position (driver's seat)
 * and heading unchanged. roll_lock, pitch_lock in [0, 1]. */
inline void vr_apply_horizon_lock(float V[16], float roll_lock, float pitch_lock)
{
    if (roll_lock <= 1e-4f && pitch_lock <= 1e-4f) return;
    if (roll_lock > 1.0f) roll_lock = 1.0f;
    if (pitch_lock > 1.0f) pitch_lock = 1.0f;

    /* Rows of V's 3x3 are the camera's world right, up, back unit vectors. */
    const float r_cam[3] = { V[0], V[4], V[8] };
    const float u_cam[3] = { V[1], V[5], V[9] };
    const float b_cam[3] = { V[2], V[6], V[10] };

    /* Recover exact camera world position: eye = -R^T * t */
    float eye[3];
    for (int k = 0; k < 3; k++) {
        eye[k] = -(V[k * 4 + 0] * V[12] + V[k * 4 + 1] * V[13] + V[k * 4 + 2] * V[14]);
    }

    /* Skip near-vertical singularities. */
    const float b_horiz = hypotf(b_cam[0], b_cam[2]);
    if (b_horiz < 0.05f) return;

    /* Blend back vector's Y component toward horizontal by pitch_lock. */
    float b_new[3] = { b_cam[0], b_cam[1] * (1.0f - pitch_lock), b_cam[2] };
    const float bl = sqrtf(b_new[0] * b_new[0] + b_new[1] * b_new[1] + b_new[2] * b_new[2]);
    if (bl < 1e-5f) return;
    b_new[0] /= bl; b_new[1] /= bl; b_new[2] /= bl;

    /* Fully roll-leveled basis from world up (0, 1, 0) and b_new:
     * r_level = normalize(W_up x b_new) = normalize((b_new.z, 0, -b_new.x)) */
    const float rl_len = hypotf(b_new[2], b_new[0]);
    if (rl_len < 1e-5f) return;
    const float r_lvl[3] = { b_new[2] / rl_len, 0.0f, -b_new[0] / rl_len };
    /* u_lvl = b_new x r_lvl */
    const float u_lvl[3] = {
        b_new[1] * r_lvl[2] - b_new[2] * r_lvl[1],
        b_new[2] * r_lvl[0] - b_new[0] * r_lvl[2],
        b_new[0] * r_lvl[1] - b_new[1] * r_lvl[0]
    };

    /* Blend up vector between car up and horizon-level up. */
    float u_mix[3] = {
        u_cam[0] * (1.0f - roll_lock) + u_lvl[0] * roll_lock,
        u_cam[1] * (1.0f - roll_lock) + u_lvl[1] * roll_lock,
        u_cam[2] * (1.0f - roll_lock) + u_lvl[2] * roll_lock
    };
    /* r_out = normalize(u_mix x b_new) */
    float r_out[3] = {
        u_mix[1] * b_new[2] - u_mix[2] * b_new[1],
        u_mix[2] * b_new[0] - u_mix[0] * b_new[2],
        u_mix[0] * b_new[1] - u_mix[1] * b_new[0]
    };
    const float ro_len = sqrtf(r_out[0] * r_out[0] + r_out[1] * r_out[1] + r_out[2] * r_out[2]);
    if (ro_len < 1e-5f) return;
    r_out[0] /= ro_len; r_out[1] /= ro_len; r_out[2] /= ro_len;
    /* Ensure right didn't flip against r_cam */
    if (r_out[0] * r_cam[0] + r_out[1] * r_cam[1] + r_out[2] * r_cam[2] < 0.0f) {
        r_out[0] = -r_out[0]; r_out[1] = -r_out[1]; r_out[2] = -r_out[2];
    }
    /* u_out = b_new x r_out */
    const float u_out[3] = {
        b_new[1] * r_out[2] - b_new[2] * r_out[1],
        b_new[2] * r_out[0] - b_new[0] * r_out[2],
        b_new[0] * r_out[1] - b_new[1] * r_out[0]
    };

    V[0] = r_out[0]; V[4] = r_out[1]; V[8]  = r_out[2];
    V[1] = u_out[0]; V[5] = u_out[1]; V[9]  = u_out[2];
    V[2] = b_new[0]; V[6] = b_new[1]; V[10] = b_new[2];
    V[12] = -(r_out[0] * eye[0] + r_out[1] * eye[1] + r_out[2] * eye[2]);
    V[13] = -(u_out[0] * eye[0] + u_out[1] * eye[1] + u_out[2] * eye[2]);
    V[14] = -(b_new[0] * eye[0] + b_new[1] * eye[1] + b_new[2] * eye[2]);
}

/* Undo an in-place head yaw rotation applied earlier to CameraOnboard's world
 * matrix (turn_head(eye, +yaw)) on the resulting column-major view matrix V.
 * Left-multiplies V by RotY(+yaw), restoring the exact pre-turn view matrix. */
inline void vr_unrotate_yaw(float V[16], float yaw)
{
    if (fabsf(yaw) <= 1e-6f) return;
    const float c = cosf(yaw), s = sinf(yaw);
    for (int col = 0; col < 4; col++) {
        const float v0 = V[col * 4 + 0];
        const float v2 = V[col * 4 + 2];
        V[col * 4 + 0] =  c * v0 + s * v2;
        V[col * 4 + 2] = -s * v0 + c * v2;
    }
}

/* Inject OpenXR asymmetric FOV tangents into a GT5 column-major perspective
 * projection matrix, preserving GT5's exact near/far depth entries (M[10], M[11], M[14]).
 * Returns false if the matrix is not a standard GT5 perspective projection. */
inline bool vr_apply_projection(float M[16], const VrFov& fov)
{
    /* GT5 makePerspective (0x00B34514) sets M[2][3] (index 11) = -1.0f. */
    if (!(fabsf(M[11] + 1.0f) < 1e-3f)) return false;
    const float tan_l = tanf(fov.angle_left);
    const float tan_r = tanf(fov.angle_right);
    const float tan_u = tanf(fov.angle_up);
    const float tan_d = tanf(fov.angle_down);
    const float dw = tan_r - tan_l;
    const float dh = tan_u - tan_d;
    if (!(dw > 1e-5f) || !(dh > 1e-5f)) return false;
    M[0] = 2.0f / dw;
    M[5] = 2.0f / dh;
    M[8] = (tan_r + tan_l) / dw;
    M[9] = (tan_u + tan_d) / dh;
    return true;
}

/* Compose V_eye = T_eye^{-1} * V_base for column-major 4x4 view matrices.
 * V_base is GT5's un-shifted mono view matrix; rel_eye is the recentered OpenXR eye pose. */
inline void vr_apply_view(const float V_base[16], const VrPose& rel_eye, float V_out[16])
{
    float R[9];
    vr_quat_to_mat3(rel_eye.qx, rel_eye.qy, rel_eye.qz, rel_eye.qw, R);
    /* R^T has element (row r, col k) = R[r*3 + k] (since R is column-major R[col*3 + row]). */
    float t_inv[3];
    for (int r = 0; r < 3; r++) {
        t_inv[r] = -(R[r * 3 + 0] * rel_eye.px +
                     R[r * 3 + 1] * rel_eye.py +
                     R[r * 3 + 2] * rel_eye.pz);
    }
    for (int c = 0; c < 3; c++) {
        for (int r = 0; r < 3; r++) {
            V_out[c * 4 + r] = R[r * 3 + 0] * V_base[c * 4 + 0] +
                               R[r * 3 + 1] * V_base[c * 4 + 1] +
                               R[r * 3 + 2] * V_base[c * 4 + 2];
        }
        V_out[c * 4 + 3] = V_base[c * 4 + 3];
    }
    for (int r = 0; r < 3; r++) {
        V_out[12 + r] = R[r * 3 + 0] * V_base[12 + 0] +
                        R[r * 3 + 1] * V_base[12 + 1] +
                        R[r * 3 + 2] * V_base[12 + 2] + t_inv[r];
    }
    V_out[15] = V_base[15];
}
/* [/vr-math] */

bool s_enabled = false;
bool s_proj_on = true;
bool s_6dof_on = true;
bool s_cfg_cam_on = true;
bool s_auto_recenter = true;
bool s_cull_head_on = false;
bool s_pose_lock_on = true;
bool s_hud_hook_on = true;
bool s_loop_latch_on = true;
std::atomic<int> s_world_scale_pct{100};
std::atomic<int> s_horizon_lock_pct{0};
std::atomic<int> s_cockpit_driver{0}; /* 0=as the game, 1=hide driver, 2=hide helmet */
std::atomic<float> s_cull_yaw_applied{0.0f};
long s_was_in_race = 0;

void (*s_orig_proj)(ppu_context*) = nullptr;
void (*s_orig_view)(ppu_context*) = nullptr;
void (*s_orig_cfg_proj)(ppu_context*) = nullptr;
void (*s_orig_cfg_view)(ppu_context*) = nullptr;
void (*s_orig_driver_draw)(ppu_context*) = nullptr;
uint32_t s_cfg_clean_self = 0;

std::mutex s_origin_lock;
VrOrigin s_origin = {};
std::atomic<bool> s_want_recenter{true}; /* auto-center on first valid pose */

/* Per-frame view snapshot locked across the active stereo eye pair so BOTH
 * Left and Right eyes (and all proj/view sub-calls within each eye) use the
 * exact same OpenXR predicted pose pair, regardless of whether GT5 renders
 * Eye 0->1 or Eye 1->0. GT5P_VR_POSE_LOCK=0 restores the old eye==0 refresh. */
std::mutex s_frame_lock;
RsxVrFrameViews s_cur_views = {};
bool s_have_cur_views = false;
bool s_loop_active = false;
unsigned s_loop_eye_mask = 0;
unsigned s_cur_eye_mask = 0;
int s_last_eye = -1;

uint32_t rd32(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }
void wr32(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + ea, &v, 4); }
float rdf(uint32_t ea) { const uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }
void wrf(uint32_t ea, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(ea, u); }
bool in_image(uint32_t ea, uint32_t n = 4) { return ea >= kImageLo && ea <= kImageHi - n; }

/* Sample or reuse the current stereo pair of OpenXR views. Refreshes once at
 * the start of a new stereo pair (when switching eyes after both eyes have
 * already rendered with the previous snapshot) and marks the pair for
 * xrEndFrame; all remaining calls for both eyes reuse the exact same pair. */
bool get_eye_view(int eye, VrPose* out_rel_pose, VrFov* out_fov)
{
    RsxVrFrameViews fv = {};
    {
        std::lock_guard<std::mutex> g(s_frame_lock);
        if (s_loop_latch_on && s_loop_active && s_have_cur_views) {
            /* Stereo outer loop (gt5p_vr_on_camera_picture) already latched
             * ONE exact pose pair for both eyes and all sub-passes this frame. */
            fv = s_cur_views;
        } else {
            const unsigned bit = 1u << (unsigned)eye;
            const bool need_fresh = s_pose_lock_on
                ? (!s_have_cur_views || (eye != s_last_eye && s_cur_eye_mask == 3u))
                : (eye == 0 || !s_have_cur_views);
            if (need_fresh) {
                if (rsx_vr_locate_fresh_views(&fv) && fv.valid) {
                    s_cur_views = fv;
                    s_have_cur_views = true;
                    s_cur_eye_mask = bit;
                    s_last_eye = eye;
                    rsx_vr_mark_render_views(&fv);
                } else {
                    return false;
                }
            } else {
                fv = s_cur_views;
                s_cur_eye_mask |= bit;
                s_last_eye = eye;
            }
        }
    }
    if (!fv.valid) return false;

    const VrPose raw_l = { fv.eye[0].pose.qx, fv.eye[0].pose.qy, fv.eye[0].pose.qz, fv.eye[0].pose.qw,
                           fv.eye[0].pose.px, fv.eye[0].pose.py, fv.eye[0].pose.pz };
    const VrPose raw_r = { fv.eye[1].pose.qx, fv.eye[1].pose.qy, fv.eye[1].pose.qz, fv.eye[1].pose.qw,
                           fv.eye[1].pose.px, fv.eye[1].pose.py, fv.eye[1].pose.pz };
    const float wscale = (float)s_world_scale_pct.load(std::memory_order_relaxed) * 0.01f;
    const VrPose& raw = (eye == 0) ? raw_l : raw_r;
    if (rsx_vr_uses_local_origin()) {
        /* Single OpenXR LOCAL reference space already carries the seated origin. */
        if (out_rel_pose) {
            VrPose p = raw;
            p.px *= wscale; p.py *= wscale; p.pz *= wscale;
            *out_rel_pose = p;
        }
    } else {
        VrOrigin orig;
        {
            std::lock_guard<std::mutex> g(s_origin_lock);
            if (s_want_recenter.exchange(false, std::memory_order_acq_rel) || !s_origin.valid) {
                s_origin = vr_make_origin(raw_l, raw_r);
                rsx_vr_set_quad_origin(s_origin.px, s_origin.py, s_origin.pz, s_origin.yaw);
                fprintf(stderr, "[VR] recentered origin: pos=(%.3f, %.3f, %.3f) yaw=%.1f deg\n",
                        s_origin.px, s_origin.py, s_origin.pz, s_origin.yaw * 57.2957795f);
            }
            orig = s_origin;
        }
        if (out_rel_pose) *out_rel_pose = vr_recenter_pose(raw, orig, wscale);
    }
    if (out_fov) {
        out_fov->angle_left  = fv.eye[eye].fov.angle_left;
        out_fov->angle_right = fv.eye[eye].fov.angle_right;
        out_fov->angle_up    = fv.eye[eye].fov.angle_up;
        out_fov->angle_down  = fv.eye[eye].fov.angle_down;
    }
    return true;
}

void drain_trampolines(ppu_context* ctx)
{
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
}

void proj_hook(ppu_context* ctx)
{
    const uint32_t out_ea  = (uint32_t)ctx->gpr[3];
    const uint32_t self_ea = (uint32_t)ctx->gpr[4];
    s_orig_proj(ctx);
    drain_trampolines(ctx);
    if (!s_proj_on || !rsx_vr_active()) return;
    if (out_ea < kImageLo || out_ea >= 0xF0000000u - 64u) return;
    if (self_ea < kImageLo || self_ea >= 0xF0000000u - 32u) return;

    const float eye_off = rdf(self_ea + 0x0Cu);
    static int proj_dbg = 0;
    if (proj_dbg < 6) {
        proj_dbg++;
        fprintf(stderr, "[VR-DBG] proj_hook #%d: self=0x%08X eye_off=%.5f quad=%d active=%d\n",
                proj_dbg, self_ea, eye_off, rsx_vr_in_quad_mode(), rsx_vr_active());
    }
    const int eye = (eye_off < -1e-6f) ? 0 : (eye_off > 1e-6f) ? 1 : -1;
    if (eye < 0) return;

    rsx_vr_note_stereo_frame();
    /* On floating 16:9 cinema quad frames (menus / F1), keep GT5's 16:9 projection. */
    if (rsx_vr_in_quad_mode()) return;

    VrFov fov;
    if (!get_eye_view(eye, nullptr, &fov)) return;

    float M[16];
    for (int i = 0; i < 16; i++) M[i] = rdf(out_ea + (uint32_t)(i * 4));
    if (!vr_apply_projection(M, fov)) return;
    wrf(out_ea + 0x00u, M[0]);
    wrf(out_ea + 0x14u, M[5]);
    wrf(out_ea + 0x20u, M[8]);
    wrf(out_ea + 0x24u, M[9]);

    static bool logged = false;
    if (!logged) {
        logged = true;
        fprintf(stderr, "[VR] asymmetric projection active (eye %d: L=%.1f R=%.1f U=%.1f D=%.1f deg)\n",
                eye, fov.angle_left * 57.2958f, fov.angle_right * 57.2958f,
                fov.angle_up * 57.2958f, fov.angle_down * 57.2958f);
    }
}

void view_hook(ppu_context* ctx)
{
    const uint32_t out_ea  = (uint32_t)ctx->gpr[3];
    const uint32_t self_ea = (uint32_t)ctx->gpr[4];
    s_orig_view(ctx);
    drain_trampolines(ctx);
    if (!s_6dof_on || !rsx_vr_active()) return;
    if (out_ea < kImageLo || out_ea >= 0xF0000000u - 64u) return;
    if (self_ea < kImageLo || self_ea >= 0xF0000000u - 32u) return;

    const float eye_off = rdf(self_ea + 0x0Cu);
    static int view_dbg = 0;
    if (view_dbg < 6) {
        view_dbg++;
        fprintf(stderr, "[VR-DBG] view_hook #%d: self=0x%08X eye_off=%.5f quad=%d active=%d\n",
                view_dbg, self_ea, eye_off, rsx_vr_in_quad_mode(), rsx_vr_active());
    }
    const int eye = (eye_off < -1e-6f) ? 0 : (eye_off > 1e-6f) ? 1 : -1;
    if (eye < 0) return;

    rsx_vr_note_stereo_frame();
    if (rsx_vr_in_quad_mode()) return;

    VrPose rel_eye;
    if (!get_eye_view(eye, &rel_eye, nullptr)) return;

    float V_base[16], V_out[16];
    for (int i = 0; i < 16; i++) V_base[i] = rdf(out_ea + (uint32_t)(i * 4));
    /* Undo GT5's scalar 3DTV eye shift (0x008A46E4: M[3][0] -= eye_offset_x)
     * to recover the clean mono view matrix V_base. */
    V_base[12] += eye_off;

    /* If GT5P_VR_CULL_HEAD=1 pre-rotated CameraOnboard for SPU frustum culling,
     * undo that exact yaw before horizon lock and 6DoF view composition. */
    if (s_cull_head_on && g_rsx_in_race) {
        const float cyaw = s_cull_yaw_applied.load(std::memory_order_relaxed);
        if (fabsf(cyaw) > 1e-6f) vr_unrotate_yaw(V_base, cyaw);
    }

    /* Optional cockpit horizon lock (levels roll and damps pitch bumps). */
    const int hlock = s_horizon_lock_pct.load(std::memory_order_relaxed);
    if (hlock > 0 && g_rsx_in_race) {
        const float r = (float)hlock * 0.01f;
        vr_apply_horizon_lock(V_base, r, 0.5f * r);
    }

    vr_apply_view(V_base, rel_eye, V_out);
    for (int i = 0; i < 16; i++) wrf(out_ea + (uint32_t)(i * 4), V_out[i]);

    static bool logged = false;
    if (!logged) {
        logged = true;
        fprintf(stderr, "[VR] 6DoF view hook active (eye %d: rel_pos=(%.3f, %.3f, %.3f))\n",
                eye, rel_eye.px, rel_eye.py, rel_eye.pz);
    }
}

/* PDIScene::CameraConfigurable (used by GT5's race stereo render loop):
 *   +0x30/+0x34/+0x38: stereo eye offset (x < 0 Left Eye, x > 0 Right Eye)
 *   +0x50: cached 4x4 view matrix
 *   +0x90: cached 4x4 projection matrix
 *   +0xD0: cache-valid byte (cleared by setEyeOffset between eyes)
 * Temporarily zeroing +0x30..+0x38 while func_008A4BAC rebuilds the cache
 * produces the exact clean mono V_base and near/far projection with zero
 * 3DTV toe-in or scalar eye shift, while keeping +0x30 intact for callers. */
void cfg_proj_hook(ppu_context* ctx)
{
    const uint32_t out_ea  = (uint32_t)ctx->gpr[3];
    const uint32_t self_ea = (uint32_t)ctx->gpr[4];
    const bool valid_ptrs = (out_ea >= kImageLo && out_ea < 0xF0000000u - 64u &&
                             self_ea >= kImageLo && self_ea < 0xF0000000u - 0xE0u);
    if (!s_cfg_cam_on || !s_proj_on || !rsx_vr_active() || !valid_ptrs) {
        s_cfg_clean_self = 0;
        s_orig_cfg_proj(ctx);
        drain_trampolines(ctx);
        return;
    }

    const float eye_x = rdf(self_ea + 0x30u);
    const int eye = (eye_x < -1e-6f) ? 0 : (eye_x > 1e-6f) ? 1 : -1;
    if (eye < 0) {
        s_cfg_clean_self = 0;
        s_orig_cfg_proj(ctx);
        drain_trampolines(ctx);
        return;
    }

    rsx_vr_note_stereo_frame();
    if (rsx_vr_in_quad_mode()) {
        s_cfg_clean_self = 0;
        s_orig_cfg_proj(ctx);
        drain_trampolines(ctx);
        return;
    }

    const float eye_y = rdf(self_ea + 0x34u);
    const float eye_z = rdf(self_ea + 0x38u);
    const bool need_clean = (vm_base[self_ea + 0xD0u] == 0) || (s_cfg_clean_self != self_ea);
    if (need_clean) {
        wrf(self_ea + 0x30u, 0.0f);
        wrf(self_ea + 0x34u, 0.0f);
        wrf(self_ea + 0x38u, 0.0f);
        vm_base[self_ea + 0xD0u] = 0;
    }
    s_orig_cfg_proj(ctx);
    drain_trampolines(ctx);
    if (need_clean) {
        wrf(self_ea + 0x30u, eye_x);
        wrf(self_ea + 0x34u, eye_y);
        wrf(self_ea + 0x38u, eye_z);
        s_cfg_clean_self = self_ea;
    }

    VrFov fov;
    if (!get_eye_view(eye, nullptr, &fov)) return;

    float M[16];
    for (int i = 0; i < 16; i++) M[i] = rdf(out_ea + (uint32_t)(i * 4));
    if (!vr_apply_projection(M, fov)) return;
    wrf(out_ea + 0x00u, M[0]);
    wrf(out_ea + 0x14u, M[5]);
    wrf(out_ea + 0x20u, M[8]);
    wrf(out_ea + 0x24u, M[9]);

    static bool logged[2] = { false, false };
    if (!logged[eye]) {
        logged[eye] = true;
        fprintf(stderr, "[VR] CameraConfigurable asymmetric projection active (eye %d: L=%.1f R=%.1f U=%.1f D=%.1f deg)\n",
                eye, fov.angle_left * 57.2958f, fov.angle_right * 57.2958f,
                fov.angle_up * 57.2958f, fov.angle_down * 57.2958f);
    }
}

void cfg_view_hook(ppu_context* ctx)
{
    const uint32_t out_ea  = (uint32_t)ctx->gpr[3];
    const uint32_t self_ea = (uint32_t)ctx->gpr[4];
    const bool valid_ptrs = (out_ea >= kImageLo && out_ea < 0xF0000000u - 64u &&
                             self_ea >= kImageLo && self_ea < 0xF0000000u - 0xE0u);
    if (!s_cfg_cam_on || !s_6dof_on || !rsx_vr_active() || !valid_ptrs) {
        s_cfg_clean_self = 0;
        s_orig_cfg_view(ctx);
        drain_trampolines(ctx);
        return;
    }

    const float eye_x = rdf(self_ea + 0x30u);
    const int eye = (eye_x < -1e-6f) ? 0 : (eye_x > 1e-6f) ? 1 : -1;
    if (eye < 0) {
        s_cfg_clean_self = 0;
        s_orig_cfg_view(ctx);
        drain_trampolines(ctx);
        return;
    }

    rsx_vr_note_stereo_frame();
    if (rsx_vr_in_quad_mode()) {
        s_cfg_clean_self = 0;
        s_orig_cfg_view(ctx);
        drain_trampolines(ctx);
        return;
    }

    const float eye_y = rdf(self_ea + 0x34u);
    const float eye_z = rdf(self_ea + 0x38u);
    const bool need_clean = (vm_base[self_ea + 0xD0u] == 0) || (s_cfg_clean_self != self_ea);
    if (need_clean) {
        wrf(self_ea + 0x30u, 0.0f);
        wrf(self_ea + 0x34u, 0.0f);
        wrf(self_ea + 0x38u, 0.0f);
        vm_base[self_ea + 0xD0u] = 0;
    }
    s_orig_cfg_view(ctx);
    drain_trampolines(ctx);
    if (need_clean) {
        wrf(self_ea + 0x30u, eye_x);
        wrf(self_ea + 0x34u, eye_y);
        wrf(self_ea + 0x38u, eye_z);
        s_cfg_clean_self = self_ea;
    }

    VrPose rel_eye;
    if (!get_eye_view(eye, &rel_eye, nullptr)) return;

    float V_base[16], V_out[16];
    for (int i = 0; i < 16; i++) V_base[i] = rdf(out_ea + (uint32_t)(i * 4));

    if (s_cull_head_on && g_rsx_in_race) {
        const float cyaw = s_cull_yaw_applied.load(std::memory_order_relaxed);
        if (fabsf(cyaw) > 1e-6f) vr_unrotate_yaw(V_base, cyaw);
    }

    const int hlock = s_horizon_lock_pct.load(std::memory_order_relaxed);
    if (hlock > 0 && g_rsx_in_race) {
        const float r = (float)hlock * 0.01f;
        vr_apply_horizon_lock(V_base, r, 0.5f * r);
    }

    vr_apply_view(V_base, rel_eye, V_out);
    for (int i = 0; i < 16; i++) wrf(out_ea + (uint32_t)(i * 4), V_out[i]);

    static bool logged[2] = { false, false };
    if (!logged[eye]) {
        logged[eye] = true;
        fprintf(stderr, "[VR] CameraConfigurable 6DoF view hook active (eye %d: rel_pos=(%.3f, %.3f, %.3f))\n",
                eye, rel_eye.px, rel_eye.py, rel_eye.pz);
    }
}

const char* verify_cfg_target()
{
    const uint32_t vt = GT5P_VR_CFG_VTABLE;
    const uint32_t proj_opd = GT5P_VR_CFG_PROJ_OPD, proj_fn = GT5P_VR_CFG_PROJ;
    const uint32_t view_opd = GT5P_VR_CFG_VIEW_OPD, view_fn = GT5P_VR_CFG_VIEW;
    if (!vt || !proj_opd || !proj_fn || !view_opd || !view_fn)
        return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt, 8 + (kSlotView + 1) * 4) || !in_image(proj_opd, 8) || !in_image(view_opd, 8))
        return "an address is outside the executable";
    if (rd32(vt) != 0) return "vtable header";
    const uint32_t ti = rd32(vt + 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kCfgTypeName) || memcmp(vm_base + name, kCfgTypeName, sizeof kCfgTypeName) != 0)
        return "vtable is not PDIScene::CameraConfigurable's";
    if (rd32(vt + 8 + kSlotProj * 4) != proj_opd || rd32(proj_opd) != proj_fn) return "getProjectionMatrix slot";
    if (rd32(vt + 8 + kSlotView * 4) != view_opd || rd32(view_opd) != view_fn) return "getViewMatrix slot";
    for (uint64_t i = 0; i < function_table_count; i++) {
        if (function_table[i].addr == proj_fn) s_orig_cfg_proj = function_table[i].func;
        if (function_table[i].addr == view_fn) s_orig_cfg_view = function_table[i].func;
    }
    if (!s_orig_cfg_proj || !s_orig_cfg_view) return "lifted CameraConfigurable functions not found";
    return nullptr;
}

/* CarDriverRenderObj::slot7 (0x00277350): mode word at +0x08 == 1 identifies
 * the player's own cockpit car (AI cars, chase cam, replays, and mirrors use
 * mode 0). Mode 1 hides the whole cockpit driver; mode 2 hides sub-model 1
 * (helmet/head) while preserving the animated steering hands & arms. */
void driver_draw_hook(ppu_context* ctx)
{
    const int mode = s_cockpit_driver.load(std::memory_order_relaxed);
    const uint32_t obj = (uint32_t)ctx->gpr[3];
    if (mode > 0 && obj >= kImageLo && obj < 0xF0000000u - 0x6000u && rd32(obj + 0x08u) == 1u) {
        if (mode == 1) {
            return; /* skip drawing player cockpit driver completely */
        }
        if (mode == 2 && kDriverEnableOff) {
            const uint32_t sub = rd32(obj + kDriverEnableOff + 8u);
            if (sub < 2u) {
                const uint32_t flag_ea = obj + kDriverEnableOff + sub;
                const uint8_t prev = vm_base[flag_ea];
                vm_base[flag_ea] = 0;
                s_orig_driver_draw(ctx);
                drain_trampolines(ctx);
                vm_base[flag_ea] = prev;
                return;
            }
        }
    }
    s_orig_driver_draw(ctx);
    drain_trampolines(ctx);
}

const char* verify_driver_target()
{
    const uint32_t vt = GT5P_VR_DRIVER_VTABLE;
    const uint32_t opd = GT5P_VR_DRIVER_DRAW_OPD, fn = GT5P_VR_DRIVER_DRAW;
    if (!vt || !opd || !fn || !kSlotDriverDraw) return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt, 8 + (kSlotDriverDraw + 1) * 4) || !in_image(opd, 8))
        return "an address is outside the executable";
    if (rd32(vt) != 0) return "vtable header";
    const uint32_t ti = rd32(vt + 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kDriverTypeName) || memcmp(vm_base + name, kDriverTypeName, sizeof kDriverTypeName) != 0)
        return "vtable is not GTRender::CarDriverRenderObj's";
    if (rd32(vt + 8 + kSlotDriverDraw * 4) != opd || rd32(opd) != fn) return "draw slot";
    for (uint64_t i = 0; i < function_table_count; i++) {
        if (function_table[i].addr == fn) { s_orig_driver_draw = function_table[i].func; break; }
    }
    return s_orig_driver_draw ? nullptr : "lifted driver draw function not found";
}

const char* verify_target()
{
    const uint32_t vt = GT5P_VR_PARALLAX_VTABLE;
    const uint32_t proj_opd = GT5P_VR_PARALLAX_PROJ_OPD, proj_fn = GT5P_VR_PARALLAX_PROJ;
    const uint32_t view_opd = GT5P_VR_PARALLAX_VIEW_OPD, view_fn = GT5P_VR_PARALLAX_VIEW;
    if (!vt || !proj_opd || !proj_fn || !view_opd || !view_fn)
        return "not measured for this executable";
    if (!vm_base) return "guest memory not mapped";
    if (!in_image(vt, 8 + (kSlotView + 1) * 4) || !in_image(proj_opd, 8) || !in_image(view_opd, 8))
        return "an address is outside the executable";
    if (rd32(vt) != 0) return "vtable header";
    const uint32_t ti = rd32(vt + 4);
    if (!in_image(ti, 8)) return "type information";
    const uint32_t name = rd32(ti + 4);
    if (!in_image(name, sizeof kTypeName) || memcmp(vm_base + name, kTypeName, sizeof kTypeName) != 0)
        return "vtable is not PDIScene::CameraParallaxAdapter's";
    if (rd32(vt + 8 + kSlotProj * 4) != proj_opd || rd32(proj_opd) != proj_fn) return "getProjectionMatrix slot";
    if (rd32(vt + 8 + kSlotView * 4) != view_opd || rd32(view_opd) != view_fn) return "getViewMatrix slot";
    for (uint64_t i = 0; i < function_table_count; i++) {
        if (function_table[i].addr == proj_fn) s_orig_proj = function_table[i].func;
        if (function_table[i].addr == view_fn) s_orig_view = function_table[i].func;
    }
    if (!s_orig_proj || !s_orig_view) return "lifted parallax functions not found";
    return nullptr;
}

}  // namespace

bool gt5p_vr_enabled() { return s_enabled; }

void gt5p_vr_configure_env()
{
    const char* e = getenv("GT5P_VR");
    s_enabled = (e && e[0] && e[0] != '0');
    if (!s_enabled) return;

    /* Probe OpenXR HMD before altering cellVideoOut (0x81) or disabling 2D
     * upscalers/FG/HDR so launching with the headset unplugged falls back
     * cleanly to normal 2D mode instead of a squished 1280x1470 3DTV window.
     * GT5P_VR_FORCE_3D=1 bypasses the probe for headless 3DTV debugging. */
    const char* f3d = getenv("GT5P_VR_FORCE_3D");
    const bool force_3d = (f3d && f3d[0] && f3d[0] != '0');
    if (!force_3d && !rsx_vr_early_init()) {
        fprintf(stderr, "[VR] No OpenXR headset detected — falling back cleanly to 2D mode\n");
        s_enabled = false;
        return;
    }

    if (!getenv("RSX_VR"))           _putenv_s("RSX_VR", "1");
    if (!getenv("PS3_VIDEOOUT_3D"))  _putenv_s("PS3_VIDEOOUT_3D", "1");
    /* Keep VR on the clean stereo path even when gt5p_settings.toml has 2D
     * upscalers/FG/HDR/ultrawide/vsync enabled (those run before us in main). */
    _putenv_s("RSX_UPSCALER", "off");
    _putenv_s("RSX_FG", "off");
    _putenv_s("RSX_HDR", "0");
    _putenv_s("RSX_ULTRAWIDE", "0");
    _putenv_s("GT5P_ULTRAWIDE", "0");
    _putenv_s("RSX_PRESENT_SYNC", "0");
    _putenv_s("RSX_FRAMES_IN_FLIGHT", "1");
    _putenv_s("GT5P_SHOW_EARLY", "0");
    /* Mono car-geometry accelerators (car-gate, early-geometry, car-keep) assume
     * one car pass per frame and race/overflow across dual-eye stereo passes
     * (GT5P_VR_CAR_OPTS=1 re-enables them for testing). */
    const char* car_opts = getenv("GT5P_VR_CAR_OPTS");
    if (!(car_opts && car_opts[0] && car_opts[0] != '0')) {
        _putenv_s("GT5P_CAR_GATE", "0");
        _putenv_s("GT5P_EARLY_GEOMETRY", "0");
        _putenv_s("GT5P_CAR_KEEP", "0");
    }
    /* Dual-eye stereo renders ~2x the draws, vertices, and indices per frame
     * compared to mono 2D (mono defaults of 6144 draws / 16 MB VB / 8M IB
     * overflow in races and drop cars/Right Eye). Keep RSX_DRAW_CAP <= 10240
     * so it stays disjoint from SRV_POOL_BASE (MAX_DRAWS - 2048). */
    if (!getenv("RSX_DRAW_CAP"))     _putenv_s("RSX_DRAW_CAP", "10240");
    if (!getenv("RSX_VPVB_MB"))      _putenv_s("RSX_VPVB_MB", "48");
    if (!getenv("RSX_VPIB_MB"))      _putenv_s("RSX_VPIB_MB", "64");
    if (!getenv("RSX_VTXGPU_MB"))    _putenv_s("RSX_VTXGPU_MB", "96");
    /* Sensible VR GPU defaults (still overridable via env or F1): cap MSAA at 2x
     * in VR unless GT5P_VR_ALLOW_MSAA4=1 so a 2D settings file with 4x MSAA
     * does not starve dual-eye VR resolution and frame rate on 8 GB GPUs. */
    {
        const char* cur_msaa = getenv("RSX_MSAA");
        const char* allow4 = getenv("GT5P_VR_ALLOW_MSAA4");
        const bool ok4 = (allow4 && allow4[0] && allow4[0] != '0');
        if (!cur_msaa || !cur_msaa[0] || (!ok4 && atoi(cur_msaa) > 2))
            _putenv_s("RSX_MSAA", "2");
    }
    if (!getenv("RSX_SMOKE_SCALE"))      _putenv_s("RSX_SMOKE_SCALE", "1");
    if (!getenv("RSX_SHADOW_SCALE"))     _putenv_s("RSX_SHADOW_SCALE", "1");
    if (!getenv("RSX_REFLECTION_SCALE")) _putenv_s("RSX_REFLECTION_SCALE", "1");
    /* Motion blur and DoF cause stereo mismatch/nausea in VR and burn per-eye fillrate;
     * default them off in VR unless the user explicitly overrides via env. */
    if (!getenv("GT5P_MOTION_BLUR"))    _putenv_s("GT5P_MOTION_BLUR", "0");
    if (!getenv("GT5P_DEPTH_OF_FIELD")) _putenv_s("GT5P_DEPTH_OF_FIELD", "0");

    if (const char* p = getenv("GT5P_VR_PROJ")) s_proj_on = (p[0] != '0');
    if (const char* d = getenv("GT5P_VR_6DOF")) s_6dof_on = (d[0] != '0');
    if (const char* cc = getenv("GT5P_VR_CFG_CAM")) s_cfg_cam_on = (cc[0] != '0');
    if (const char* pl = getenv("GT5P_VR_POSE_LOCK")) s_pose_lock_on = (pl[0] != '0');
    if (const char* hh = getenv("GT5P_VR_HUD_HOOK")) s_hud_hook_on = (hh[0] != '0');
    if (const char* ll = getenv("GT5P_VR_LOOP_LATCH")) s_loop_latch_on = (ll[0] != '0');
    if (const char* a = getenv("GT5P_VR_AUTO_RECENTER")) s_auto_recenter = (a[0] != '0');
    if (const char* ch = getenv("GT5P_VR_CULL_HEAD")) s_cull_head_on = (ch[0] && ch[0] != '0');
    if (const char* w = getenv("GT5P_VR_WORLD_SCALE")) {
        float v = (float)atof(w);
        /* Accept either multiplier (0.7..1.3) or percentage (70..130). */
        int pct = (v > 5.0f) ? (int)(v + 0.5f) : (int)(v * 100.0f + 0.5f);
        gt5p_vr_set_world_scale(pct);
    }
    if (const char* h = getenv("GT5P_VR_LOCK_HORIZON")) gt5p_vr_set_horizon_lock(atoi(h));
    if (const char* cd = getenv("GT5P_VR_COCKPIT_DRIVER")) gt5p_vr_set_cockpit_driver(atoi(cd));
    if (const char* sh = getenv("GT5P_VR_SHARPEN")) gt5p_vr_set_sharpen(atoi(sh));
    printf("[VR] GT5P_VR=1 enabled (proj=%d 6dof=%d world_scale=%d%% horizon_lock=%d%% cockpit_driver=%d cull_head=%d auto_recenter=%d)\n",
           (int)s_proj_on, (int)s_6dof_on, s_world_scale_pct.load(), s_horizon_lock_pct.load(),
           s_cockpit_driver.load(), (int)s_cull_head_on, (int)s_auto_recenter);
}

void ensure_stereo_bss_active()
{
    if (!GT5P_VR_STEREO_FLAG || !vm_base) return;
    /* Keep GT5's runtime StereoViewState BSS struct in native 720p 3D Frame
     * Packing mode (mode 7 -> count = 1, +0x14 = 1, +0x15 = 0; outer loop
     * 0x00186738 calls func_0041EBAC(0) for Left Eye / (1) for Right Eye,
     * flipping +0x01 between 1 [-parallax] and 0 [+parallax] cleanly).
     * Note: mode 6 is red/cyan anaglyph (count = 2 inside each outer eye = 4x
     * renders where Eye 1 overwrote Eye 0 in both halves). GT5P_VR_STEREO_MODE=6
     * restores the old mode for comparison. */
    static uint32_t want_mode = 0u;
    if (!want_mode) {
        const char* e = getenv("GT5P_VR_STEREO_MODE");
        want_mode = (e && atoi(e) == 6) ? 6u : 7u;
    }
    const uint32_t want_count = (want_mode == 6u) ? 2u : 1u;
    static bool dumped = false;
    if (!dumped && g_rsx_in_race) {
        dumped = true;
        fprintf(stderr, "[VR-DBG] StereoViewState at race start: en=%u eye=%u count=%u par=%.4f mode=%u f14=%u f15=%u f40=%.4f\n",
                (unsigned)vm_base[GT5P_VR_STEREO_FLAG], (unsigned)vm_base[GT5P_VR_STEREO_FLAG + 1u],
                rd32(GT5P_VR_STEREO_FLAG + 0x04u), rdf(GT5P_VR_STEREO_FLAG + 0x08u),
                rd32(GT5P_VR_STEREO_FLAG + 0x0Cu), (unsigned)vm_base[GT5P_VR_STEREO_FLAG + 0x14u],
                (unsigned)vm_base[GT5P_VR_STEREO_FLAG + 0x15u], rdf(GT5P_VR_STEREO_FLAG + 0x40u));
    }
    if (vm_base[GT5P_VR_STEREO_FLAG] == 0) vm_base[GT5P_VR_STEREO_FLAG] = 1;
    if (rd32(GT5P_VR_STEREO_FLAG + 0x0Cu) != want_mode) wr32(GT5P_VR_STEREO_FLAG + 0x0Cu, want_mode);
    if (rd32(GT5P_VR_STEREO_FLAG + 0x04u) != want_count) wr32(GT5P_VR_STEREO_FLAG + 0x04u, want_count);
    if (vm_base[GT5P_VR_STEREO_FLAG + 0x14u] != 1) vm_base[GT5P_VR_STEREO_FLAG + 0x14u] = 1;
    if (vm_base[GT5P_VR_STEREO_FLAG + 0x15u] != 0) vm_base[GT5P_VR_STEREO_FLAG + 0x15u] = 0;
    if (fabsf(rdf(GT5P_VR_STEREO_FLAG + 0x08u)) < 1e-4f) wrf(GT5P_VR_STEREO_FLAG + 0x08u, 0.0325f);
    if (fabsf(rdf(GT5P_VR_STEREO_FLAG + 0x40u)) < 1e-4f) wrf(GT5P_VR_STEREO_FLAG + 0x40u, 0.015f);
}

void gt5p_vr_install()
{
    if (!s_enabled) return;

    if (GT5P_VR_STEREO_FLAG && vm_base) {
        ensure_stereo_bss_active();
        printf("[VR] enabled runtime 3DTV stereo struct at 0x%08X (save file untouched)\n", GT5P_VR_STEREO_FLAG);
    }

    if (const char* why = verify_target()) {
        fprintf(stderr, "[VR] camera hooks unavailable: %s\n", why);
        return;
    }
    ppu_register_function(GT5P_VR_PARALLAX_PROJ_OPD, proj_hook);
    ppu_register_function(GT5P_VR_PARALLAX_VIEW_OPD, view_hook);
    wr32(GT5P_VR_PARALLAX_PROJ_OPD, GT5P_VR_PARALLAX_PROJ_OPD);
    wr32(GT5P_VR_PARALLAX_VIEW_OPD, GT5P_VR_PARALLAX_VIEW_OPD);
    printf("[VR] hooked PDIScene::CameraParallaxAdapter (proj=0x%08X, view=0x%08X)\n",
           GT5P_VR_PARALLAX_PROJ, GT5P_VR_PARALLAX_VIEW);

    if (const char* why = verify_cfg_target()) {
        fprintf(stderr, "[VR] CameraConfigurable hooks unavailable: %s\n", why);
    } else {
        ppu_register_function(GT5P_VR_CFG_PROJ_OPD, cfg_proj_hook);
        ppu_register_function(GT5P_VR_CFG_VIEW_OPD, cfg_view_hook);
        wr32(GT5P_VR_CFG_PROJ_OPD, GT5P_VR_CFG_PROJ_OPD);
        wr32(GT5P_VR_CFG_VIEW_OPD, GT5P_VR_CFG_VIEW_OPD);
        printf("[VR] hooked PDIScene::CameraConfigurable (proj=0x%08X, view=0x%08X)\n",
               GT5P_VR_CFG_PROJ, GT5P_VR_CFG_VIEW);
    }

    if (const char* why = verify_driver_target()) {
        fprintf(stderr, "[VR] cockpit driver hook unavailable: %s\n", why);
    } else {
        ppu_register_function(GT5P_VR_DRIVER_DRAW_OPD, driver_draw_hook);
        wr32(GT5P_VR_DRIVER_DRAW_OPD, GT5P_VR_DRIVER_DRAW_OPD);
        printf("[VR] hooked GTRender::CarDriverRenderObj::slot%u (0x%08X, enable=+0x%X)\n",
               kSlotDriverDraw, GT5P_VR_DRIVER_DRAW, kDriverEnableOff);
    }
}

void gt5p_vr_recenter()
{
    if (rsx_vr_uses_local_origin()) {
        rsx_vr_recenter_now();
        return;
    }
    s_want_recenter.store(true, std::memory_order_release);
    /* Also recenter immediately when in a floating 2D menu (where CameraParallaxAdapter
     * isn't running) so pressing F6 in the menus snaps the floating cinema quad straight ahead. */
    RsxVrFrameViews fv = {};
    if (rsx_vr_get_views(&fv) && fv.valid) {
        const VrPose raw_l = { fv.eye[0].pose.qx, fv.eye[0].pose.qy, fv.eye[0].pose.qz, fv.eye[0].pose.qw,
                               fv.eye[0].pose.px, fv.eye[0].pose.py, fv.eye[0].pose.pz };
        const VrPose raw_r = { fv.eye[1].pose.qx, fv.eye[1].pose.qy, fv.eye[1].pose.qz, fv.eye[1].pose.qw,
                               fv.eye[1].pose.px, fv.eye[1].pose.py, fv.eye[1].pose.pz };
        VrOrigin o = vr_make_origin(raw_l, raw_r);
        {
            std::lock_guard<std::mutex> g(s_origin_lock);
            s_origin = o;
            s_want_recenter.store(false, std::memory_order_release);
        }
        rsx_vr_set_quad_origin(o.px, o.py, o.pz, o.yaw);
        fprintf(stderr, "[VR] recentered origin: pos=(%.3f, %.3f, %.3f) yaw=%.1f deg\n",
                o.px, o.py, o.pz, o.yaw * 57.2957795f);
    }
}

void gt5p_vr_set_menu_mode(int mode) { rsx_vr_set_menu_quad_mode(mode); }
void gt5p_vr_set_mirror_mode(int mode) { rsx_vr_set_mirror_mode(mode); }

void gt5p_vr_set_horizon_lock(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    s_horizon_lock_pct.store(pct, std::memory_order_relaxed);
}

void gt5p_vr_set_world_scale(int pct)
{
    if (pct < 70) pct = 70;
    if (pct > 130) pct = 130;
    s_world_scale_pct.store(pct, std::memory_order_relaxed);
}

void gt5p_vr_set_cockpit_driver(int mode)
{
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    s_cockpit_driver.store(mode, std::memory_order_relaxed);
}

void gt5p_vr_set_sharpen(int pct) { rsx_vr_set_sharpen(pct); }

bool gt5p_vr_cull_head_enabled() { return s_enabled && s_cull_head_on; }

float gt5p_vr_cull_yaw()
{
    if (!s_enabled || !s_cull_head_on || !rsx_vr_active() || rsx_vr_in_quad_mode() || !g_rsx_in_race) return 0.0f;
    RsxVrFrameViews fv = {};
    if (!rsx_vr_get_views(&fv) || !fv.valid) return 0.0f;
    const VrPose raw_l = { fv.eye[0].pose.qx, fv.eye[0].pose.qy, fv.eye[0].pose.qz, fv.eye[0].pose.qw,
                           fv.eye[0].pose.px, fv.eye[0].pose.py, fv.eye[0].pose.pz };
    const VrPose raw_r = { fv.eye[1].pose.qx, fv.eye[1].pose.qy, fv.eye[1].pose.qz, fv.eye[1].pose.qw,
                           fv.eye[1].pose.px, fv.eye[1].pose.py, fv.eye[1].pose.pz };
    VrPose rel_l = raw_l, rel_r = raw_r;
    if (!rsx_vr_uses_local_origin()) {
        VrOrigin orig;
        {
            std::lock_guard<std::mutex> g(s_origin_lock);
            if (!s_origin.valid) return 0.0f;
            orig = s_origin;
        }
        rel_l = vr_recenter_pose(raw_l, orig, 1.0f);
        rel_r = vr_recenter_pose(raw_r, orig, 1.0f);
    }
    float rl[9], rr[9];
    vr_quat_to_mat3(rel_l.qx, rel_l.qy, rel_l.qz, rel_l.qw, rl);
    vr_quat_to_mat3(rel_r.qx, rel_r.qy, rel_r.qz, rel_r.qw, rr);
    const float fx = -0.5f * (rl[6] + rr[6]);
    const float fz = -0.5f * (rl[8] + rr[8]);
    return atan2f(-fx, -fz);
}

void gt5p_vr_note_cull_yaw(float yaw)
{
    s_cull_yaw_applied.store(yaw, std::memory_order_relaxed);
}

int gt5p_vr_hud_begin()
{
    if (!s_enabled || !s_hud_hook_on || !g_rsx_in_race || !rsx_vr_active() || rsx_vr_in_quad_mode())
        return 0;
    return rsx_vr_emit_hud_marker(1);
}

void gt5p_vr_hud_end()
{
    rsx_vr_emit_hud_marker(0);
}

void gt5p_vr_on_camera_picture(int eye_index)
{
    if (!s_enabled || !s_loop_latch_on || !rsx_vr_active() || rsx_vr_in_quad_mode()) {
        std::lock_guard<std::mutex> g(s_frame_lock);
        s_loop_active = false;
        s_loop_eye_mask = 0;
        return;
    }
    if (eye_index < 0 || eye_index > 1) return;
    const unsigned bit = 1u << (unsigned)eye_index;
    bool need_latch = false;
    {
        std::lock_guard<std::mutex> g(s_frame_lock);
        need_latch = !s_loop_active || s_loop_eye_mask == 3u || (s_loop_eye_mask & bit) != 0u;
    }
    static int saw_mask = 0;
    if (need_latch) {
        RsxVrFrameViews fv = {};
        if (rsx_vr_locate_fresh_views(&fv) && fv.valid) {
            {
                std::lock_guard<std::mutex> g(s_frame_lock);
                s_cur_views = fv;
                s_have_cur_views = true;
                s_loop_active = true;
                s_loop_eye_mask = bit;
                s_cur_eye_mask = 0;
                s_last_eye = -1;
            }
            rsx_vr_mark_render_views(&fv);
            if (!(saw_mask & 1)) {
                saw_mask |= 1;
                fprintf(stderr, "[VR] stereo outer-loop pose latch active (first eye=%d, t=%lld, gen=%u)\n",
                        eye_index, (long long)fv.predicted_time, fv.space_gen);
            }
        }
    } else {
        {
            std::lock_guard<std::mutex> g(s_frame_lock);
            s_loop_eye_mask |= bit;
        }
        if (!(saw_mask & 2)) {
            saw_mask |= 2;
            fprintf(stderr, "[VR] stereo outer-loop reusing latched pose pair (second eye=%d)\n", eye_index);
        }
    }
}

void gt5p_vr_tick()
{
    if (!s_enabled) return;
    ensure_stereo_bss_active();
    /* Auto-recenter seated origin whenever entering a race so the player starts
     * squarely in the driver's seat. */
    const long in_race = g_rsx_in_race;
    if (!in_race) {
        s_cull_yaw_applied.store(0.0f, std::memory_order_relaxed);
        std::lock_guard<std::mutex> g(s_frame_lock);
        s_have_cur_views = false;
        s_loop_active = false;
        s_loop_eye_mask = 0;
        s_cur_eye_mask = 0;
        s_last_eye = -1;
    }
    if (s_auto_recenter && in_race && !s_was_in_race) {
        gt5p_vr_recenter();
    }
    s_was_in_race = in_race;
    if (rsx_vr_take_recenter_request()) {
        gt5p_vr_recenter();
    }
}
