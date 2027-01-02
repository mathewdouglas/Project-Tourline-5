/* OpenXR VR camera and stereo hooks for Gran Turismo 5 (opt-in: GT5P_VR=1).
 *
 * GT5 02.11 has a complete native dual-eye stereoscopic 3D render loop
 * (CELL_VIDEO_OUT_RESOLUTION_720_3D_FRAME_PACKING = 0x81, 1280x1470) driven
 * through PDIScene::CameraParallaxAdapter:
 *   - Slot 2 (getProjectionMatrix): builds off-axis stereo projection.
 *   - Slot 3 (getViewMatrix): shifts M[3][0] by -this->eye_offset_x (+0x0C).
 *     eye_offset_x < 0 is Left Eye (0), eye_offset_x > 0 is Right Eye (1).
 *
 * When GT5P_VR=1:
 *   1. gt5p_vr_configure_env() enables RSX_VR=1 and PS3_VIDEOOUT_3D=1 and
 *      disables incompatible 2D output passes (upscaler/FG/HDR/ultrawide).
 *   2. gt5p_vr_install() verifies the CameraParallaxAdapter vtable/RTTI in
 *      guest memory, forces the runtime stereo BSS byte (never touching save
 *      files), and wraps slots 2 & 3 via self-pointing OPDs.
 *   3. Each stereo eye call replaces projection FOV/asymmetry (preserving
 *      GT5's exact near/far planes) and composes V_eye = T_rel^{-1} * V_base
 *      with full 6DoF head rotation, translation, exact IPD, and canted eyes.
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
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_vr_entry;
extern const gt5p_vr_entry function_table[];
extern const uint64_t function_table_count;
extern uint8_t* vm_base;
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
}

namespace {

constexpr uint32_t kImageLo = 0x00010000u, kImageHi = 0x02000000u;
constexpr char kTypeName[] = "N8PDIScene21CameraParallaxAdapterE";
constexpr int kSlotProj = 2;
constexpr int kSlotView = 3;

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
float s_world_scale = 1.0f;
int s_recenter_vk = 0x75; /* VK_F6 */
bool s_recenter_prev = false;

void (*s_orig_proj)(ppu_context*) = nullptr;
void (*s_orig_view)(ppu_context*) = nullptr;

std::mutex s_origin_lock;
VrOrigin s_origin = {};
std::atomic<bool> s_want_recenter{true}; /* auto-center on first valid pose */

/* Per-frame view snapshot locked on eye 0 so both Left and Right eyes within
 * the same GT5 stereo loop use the exact same OpenXR predicted pose pair. */
std::mutex s_frame_lock;
RsxVrFrameViews s_cur_views = {};
bool s_have_cur_views = false;

uint32_t rd32(uint32_t ea) { uint32_t v; memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }
void wr32(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + ea, &v, 4); }
float rdf(uint32_t ea) { const uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }
void wrf(uint32_t ea, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(ea, u); }
bool in_image(uint32_t ea, uint32_t n = 4) { return ea >= kImageLo && ea <= kImageHi - n; }

int parse_vk(const char* s)
{
    if (!s || !s[0]) return 0x75; /* VK_F6 */
    if ((s[0] == 'F' || s[0] == 'f') && s[1] >= '1' && s[1] <= '9') {
        int n = atoi(s + 1);
        if (n >= 1 && n <= 12) return 0x70 + (n - 1);
    }
    if (!_stricmp(s, "home")) return 0x24;
    if (!_stricmp(s, "space")) return 0x20;
    if (!_stricmp(s, "off") || !_stricmp(s, "none")) return 0;
    return 0x75;
}

/* Sample or reuse the current stereo pair of OpenXR views. Eye 0 refreshes
 * from OpenXR and marks the views for xrEndFrame; eye 1 reuses the exact same
 * pair so Left and Right eyes never tear across a pose update. */
bool get_eye_view(int eye, VrPose* out_rel_pose, VrFov* out_fov)
{
    RsxVrFrameViews fv = {};
    {
        std::lock_guard<std::mutex> g(s_frame_lock);
        if (eye == 0 || !s_have_cur_views) {
            if (rsx_vr_get_views(&fv) && fv.valid) {
                s_cur_views = fv;
                s_have_cur_views = true;
                rsx_vr_mark_render_views(&fv);
            } else {
                return false;
            }
        } else {
            fv = s_cur_views;
        }
    }
    if (!fv.valid) return false;

    const VrPose raw_l = { fv.eye[0].pose.qx, fv.eye[0].pose.qy, fv.eye[0].pose.qz, fv.eye[0].pose.qw,
                           fv.eye[0].pose.px, fv.eye[0].pose.py, fv.eye[0].pose.pz };
    const VrPose raw_r = { fv.eye[1].pose.qx, fv.eye[1].pose.qy, fv.eye[1].pose.qz, fv.eye[1].pose.qw,
                           fv.eye[1].pose.px, fv.eye[1].pose.py, fv.eye[1].pose.pz };
    VrOrigin orig;
    {
        std::lock_guard<std::mutex> g(s_origin_lock);
        if (s_want_recenter.exchange(false, std::memory_order_acq_rel) || !s_origin.valid) {
            s_origin = vr_make_origin(raw_l, raw_r);
            fprintf(stderr, "[VR] recentered origin: pos=(%.3f, %.3f, %.3f) yaw=%.1f deg\n",
                    s_origin.px, s_origin.py, s_origin.pz, s_origin.yaw * 57.2957795f);
        }
        orig = s_origin;
    }
    const VrPose& raw = (eye == 0) ? raw_l : raw_r;
    if (out_rel_pose) *out_rel_pose = vr_recenter_pose(raw, orig, s_world_scale);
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
    const int eye = (eye_off < -1e-6f) ? 0 : (eye_off > 1e-6f) ? 1 : -1;
    if (eye < 0) return;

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
    const int eye = (eye_off < -1e-6f) ? 0 : (eye_off > 1e-6f) ? 1 : -1;
    if (eye < 0) return;

    VrPose rel_eye;
    if (!get_eye_view(eye, &rel_eye, nullptr)) return;

    float V_base[16], V_out[16];
    for (int i = 0; i < 16; i++) V_base[i] = rdf(out_ea + (uint32_t)(i * 4));
    /* Undo GT5's scalar 3DTV eye shift (0x008A46E4: M[3][0] -= eye_offset_x)
     * to recover the clean mono view matrix V_base. */
    V_base[12] += eye_off;

    vr_apply_view(V_base, rel_eye, V_out);
    for (int i = 0; i < 16; i++) wrf(out_ea + (uint32_t)(i * 4), V_out[i]);

    static bool logged = false;
    if (!logged) {
        logged = true;
        fprintf(stderr, "[VR] 6DoF view hook active (eye %d: rel_pos=(%.3f, %.3f, %.3f))\n",
                eye, rel_eye.px, rel_eye.py, rel_eye.pz);
    }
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

    if (!getenv("RSX_VR"))           _putenv_s("RSX_VR", "1");
    if (!getenv("PS3_VIDEOOUT_3D"))  _putenv_s("PS3_VIDEOOUT_3D", "1");
    /* Keep VR on the clean stereo path until upscalers/FG/HDR are ported to dual-eye VR. */
    if (!getenv("RSX_UPSCALER"))     _putenv_s("RSX_UPSCALER", "off");
    if (!getenv("RSX_FG"))           _putenv_s("RSX_FG", "off");
    if (!getenv("RSX_HDR"))          _putenv_s("RSX_HDR", "0");
    if (!getenv("RSX_ULTRAWIDE"))    _putenv_s("RSX_ULTRAWIDE", "0");
    if (!getenv("GT5P_ULTRAWIDE"))   _putenv_s("GT5P_ULTRAWIDE", "0");
    if (!getenv("RSX_PRESENT_SYNC")) _putenv_s("RSX_PRESENT_SYNC", "0");

    if (const char* p = getenv("GT5P_VR_PROJ")) s_proj_on = (p[0] != '0');
    if (const char* d = getenv("GT5P_VR_6DOF")) s_6dof_on = (d[0] != '0');
    if (const char* w = getenv("GT5P_VR_WORLD_SCALE")) {
        float v = (float)atof(w);
        if (v >= 0.25f && v <= 4.0f) s_world_scale = v;
    }
    s_recenter_vk = parse_vk(getenv("GT5P_VR_RECENTER_KEY"));
    printf("[VR] GT5P_VR=1 enabled (proj=%d 6dof=%d world_scale=%.2f recenter_vk=0x%X)\n",
           (int)s_proj_on, (int)s_6dof_on, s_world_scale, s_recenter_vk);
}

void gt5p_vr_install()
{
    if (!s_enabled) return;

    if (GT5P_VR_STEREO_FLAG && vm_base) {
        vm_base[GT5P_VR_STEREO_FLAG] = 1;
        printf("[VR] enabled runtime 3DTV stereo flag at 0x%08X (save file untouched)\n", GT5P_VR_STEREO_FLAG);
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
}

void gt5p_vr_recenter()
{
    s_want_recenter.store(true, std::memory_order_release);
}

void gt5p_vr_tick()
{
    if (!s_enabled) return;
    /* Keep GT5's runtime BSS stereo byte on even after a save file loads
     * (GT5's save-data copy is separate, so user saves are never altered). */
    if (GT5P_VR_STEREO_FLAG && vm_base && vm_base[GT5P_VR_STEREO_FLAG] == 0) {
        vm_base[GT5P_VR_STEREO_FLAG] = 1;
    }
    if (rsx_vr_take_recenter_request()) {
        gt5p_vr_recenter();
    }
#ifdef _WIN32
    if (s_recenter_vk) {
        const bool down = (GetAsyncKeyState(s_recenter_vk) & 0x8000) != 0;
        if (down && !s_recenter_prev) gt5p_vr_recenter();
        s_recenter_prev = down;
    }
#endif
}
