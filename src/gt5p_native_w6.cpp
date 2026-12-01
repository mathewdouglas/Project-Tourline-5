#include "gt5p_native_w6.h"

#include "spu_context.h"
#include "spu_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

const char* gt5p_native_w6_status_str(W6Status st) {
    switch (st) {
        case W6Status::kOk:                        return "OK";
        case W6Status::kDeclinedNotMdl3:           return "DECLINED_NOT_MDL3";
        case W6Status::kDeclinedNotInstancedPass:  return "DECLINED_NOT_INSTANCED_PASS";
        case W6Status::kDeclinedUnsupportedState:  return "DECLINED_UNSUPPORTED_STATE";
        case W6Status::kDeclinedUnsupportedUniform:return "DECLINED_UNSUPPORTED_UNIFORM";
        case W6Status::kDeclinedUnsupportedDraw:   return "DECLINED_UNSUPPORTED_DRAW";
        case W6Status::kDeclinedGuestReadFailed:   return "DECLINED_GUEST_READ_FAILED";
        case W6Status::kErrorAllocatorFailed:      return "ERROR_ALLOCATOR_FAILED";
        case W6Status::kErrorEffectSinkFailed:     return "ERROR_EFFECT_SINK_FAILED";
    }
    return "UNKNOWN";
}

namespace {

/* --------------------------------------------------------------------------
 * Big-endian host helpers (PS3 guest data is big-endian)
 * -------------------------------------------------------------------------- */
inline uint16_t rd_be16(const uint8_t* p) {
    return (uint16_t)((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

inline uint32_t rd_be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

inline float rd_bef32(const uint8_t* p) {
    uint32_t u = rd_be32(p);
    float f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

inline void wr_be32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}

inline uint32_t f32_bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

inline uint32_t hw_swap32(uint32_t v) {
    return ((v & 0xFFFFu) << 16) | (v >> 16);
}

/* --------------------------------------------------------------------------
 * SPU-parity float32 / 4x4 matrix math. fma() is the runtime's portable
 * SPU__FMAF (product and sum in double, rounded once), which is what the
 * portable lifted b0173BF00 executes; an FMA build of the body fuses instead.
 * -------------------------------------------------------------------------- */
struct Vec4 {
    float v[4];
};

struct Mat4 {
    float m[4][4]; /* row-major: row r, col c */
};

inline float fma1(float a, float b, float c) {
#if defined(GT5P_NATIVE_W6_FUSED)
    return std::fmaf(a, b, c);
#else
    return (float)((double)a * (double)b + (double)c);
#endif
}
inline float fms1(float a, float b, float c) { return fma1(a, b, -c); }   /* a*b - c */
inline float fnms1(float a, float b, float c) { return fma1(a, -b, c); }  /* c - a*b */

inline Mat4 rd_mat4_be(const uint8_t* p) {
    Mat4 M{};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            M.m[r][c] = rd_bef32(p + (r * 4 + c) * 4);
    return M;
}

inline Vec4 rd_vec4_be(const uint8_t* p) {
    Vec4 v{};
    for (int i = 0; i < 4; ++i) v.v[i] = rd_bef32(p + i * 4);
    return v;
}

inline Mat4 mat4_transpose(const Mat4& A) {
    Mat4 T{};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            T.m[r][c] = A.m[c][r];
    return T;
}

/* Row r = A[r][0]*B[0] + A[r][1]*B[1] + A[r][2]*B[2] + A[r][3]*B[3], in that
 * order: one multiply, then three multiply-adds. */
inline Mat4 mat4_mul_spu(const Mat4& A, const Mat4& B) {
    Mat4 C{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            float acc = B.m[0][c] * A.m[r][0];
            acc = fma1(B.m[1][c], A.m[r][1], acc);
            acc = fma1(B.m[2][c], A.m[r][2], acc);
            acc = fma1(B.m[3][c], A.m[r][3], acc);
            C.m[r][c] = acc;
        }
    }
    return C;
}

/* General 4x4 inverse by 2x2 cofactors with one reciprocal (estimate plus one
 * Newton step), matching the body's operation order so results are bit-exact. */
struct Q {
    float v[4];
};
inline Q qmul(const Q& a, const Q& b) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] * b.v[i]; return r; }
inline Q qadd(const Q& a, const Q& b) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] + b.v[i]; return r; }
inline Q qfma(const Q& a, const Q& b, const Q& c) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = fma1(a.v[i], b.v[i], c.v[i]); return r; }
inline Q qfms(const Q& a, const Q& b, const Q& c) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = fms1(a.v[i], b.v[i], c.v[i]); return r; }
inline Q qfnms(const Q& a, const Q& b, const Q& c) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = fnms1(a.v[i], b.v[i], c.v[i]); return r; }
inline Q qrot(const Q& a, int n) { Q r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[(i + n) & 3]; return r; }
inline Q qswp(const Q& a) { return Q{{a.v[1], a.v[0], a.v[3], a.v[2]}}; }
inline Q q02(const Q& a, const Q& b) { return Q{{a.v[0], b.v[0], a.v[2], b.v[2]}}; }
inline Q q13(const Q& a, const Q& b) { return Q{{a.v[1], b.v[1], a.v[3], b.v[3]}}; }
inline Q qlo(const Q& a, const Q& b) { return Q{{a.v[0], a.v[1], b.v[0], b.v[1]}}; }
inline Q qhi(const Q& a, const Q& b) { return Q{{a.v[2], a.v[3], b.v[2], b.v[3]}}; }

/* frest + fi as the SPU computes them (runtime spu_helpers.h). */
inline float recip_est(float x) {
    u128 in;
    for (int i = 0; i < 4; ++i) in._f32[i] = x;
    u128 e = spu_fi(in, spu_frest(in));
    return e._f32[0];
}

inline Mat4 mat4_inv_spu(const Mat4& M) {
    Q r0, r1, r2, r3;
    std::memcpy(&r0, M.m[0], 16); std::memcpy(&r1, M.m[1], 16);
    std::memcpy(&r2, M.m[2], 16); std::memcpy(&r3, M.m[3], 16);
    const Q s22 = q13(r0, r1), s6 = q13(r2, r3);
    const Q s7 = q02(r0, r1),  s5 = q02(r2, r3);
    const Q a37 = qhi(s6, s22), a32 = qlo(s6, s22);
    const Q a79 = qhi(s7, s5),  a39 = qlo(s7, s5);
    const Q a78 = qrot(a32, 2), a45 = qrot(a79, 2);
    const Q a73 = qswp(qmul(a79, a37));
    const Q a64 = qswp(qmul(a32, a79));
    const Q a54 = qswp(qmul(a39, a32));
    const Q a52 = qswp(qmul(a37, a78));
    const Q a40 = qswp(qmul(a39, a37));
    const Q a42 = qswp(qmul(a39, a45));
    const Q a67 = qrot(a73, 2), a59 = qrot(a64, 2), a46 = qrot(a52, 2);
    const Q a48 = qrot(a54, 2), a33 = qrot(a40, 2), a35 = qrot(a42, 2);
    const Q a65 = qfms(a32, a67, qmul(a32, a73));
    const Q a62 = qfms(a39, a67, qmul(a39, a73));
    const Q a61 = qfms(a39, a59, qmul(a39, a64));
    const Q a57 = qfms(a39, a46, qmul(a39, a52));
    const Q a60 = qfma(a37, a64, a65);
    const Q a58 = qrot(a62, 2), a56 = qrot(a61, 2), a55 = qrot(a57, 2);
    const Q a51 = qfnms(a45, a40, a58);
    const Q a53 = qfnms(a37, a59, a60);
    const Q a50 = qfms(a45, a54, a56);
    const Q a49 = qfma(a37, a54, a55);
    const Q a44 = qfma(a45, a33, a51);
    const Q a47 = qfma(a45, a52, a53);
    const Q a43 = qfnms(a45, a48, a50);
    const Q a41 = qfms(a37, a48, a49);
    const Q a38 = qfma(a37, a42, a44);
    const Q a19 = qfnms(a45, a46, a47);
    const Q a36 = qfnms(a32, a42, a43);
    const Q a34 = qfma(a32, a40, a41);
    const Q a16 = qfnms(a37, a35, a38);
    const Q a30 = qmul(a39, a19);
    const Q a17 = qfma(a32, a35, a36);
    const Q a15 = qfnms(a32, a33, a34);
    const Q a26 = qadd(a30, qrot(a30, 1));
    const Q a27 = qadd(qrot(a30, 3), qrot(a30, 2));
    const Q a24 = qadd(a26, a27);
    const float one_ulp = [] { float f; uint32_t u = 0x3F800001u; std::memcpy(&f, &u, 4); return f; }();
    Q rec;
    for (int i = 0; i < 4; ++i) {
        const float d = a24.v[i];
        const float e = recip_est(d);
        rec.v[i] = fma1(fnms1(d, e, one_ulp), e, e);
    }
    Mat4 out{};
    const Q o0 = qmul(a19, rec), o1 = qmul(a16, rec), o2 = qmul(a15, rec), o3 = qmul(a17, rec);
    std::memcpy(out.m[0], &o0, 16); std::memcpy(out.m[1], &o1, 16);
    std::memcpy(out.m[2], &o2, 16); std::memcpy(out.m[3], &o3, 16);
    return out;
}

/* (row k of M).xyz . v for k = 0..3: direction into the space M maps from. */
inline Vec4 rows_dot(const Mat4& M, const Vec4& v) {
    Vec4 o{};
    for (int k = 0; k < 4; ++k) {
        float t = M.m[k][0] * v.v[0];
        t = fma1(M.m[k][1], v.v[1], t);
        o.v[k] = fma1(M.m[k][2], v.v[2], t);
    }
    return o;
}

/* Clip-code test of `count` packed float3 points against clip = p * M:
 * invisible when all points are outside one common plane. */
bool obb_visible(const uint8_t* pts, uint32_t count, const Mat4& M) {
    if (count == 0) return false;
    uint32_t all = 63;
    for (uint32_t i = 0; i < count; ++i) {
        const float x = rd_bef32(pts + i * 12), y = rd_bef32(pts + i * 12 + 4), z = rd_bef32(pts + i * 12 + 8);
        float c[4];
        for (int k = 0; k < 4; ++k) {
            float t = fma1(M.m[0][k], x, M.m[3][k]);
            t = fma1(M.m[1][k], y, t);
            c[k] = fma1(M.m[2][k], z, t);
        }
        uint32_t code = 0;
        for (int k = 0; k < 3; ++k) {
            if (c[k] > c[3])  code |= 1u << (2 * k);
            if (-c[3] > c[k]) code |= 2u << (2 * k);
        }
        all &= code;
        if (!all) return true;
    }
    return false;
}

/* --------------------------------------------------------------------------
 * Checked guest reads. No deduplication: equal repeated reads in fixtures do
 * not prove the records are immutable.
 * -------------------------------------------------------------------------- */
class CheckedGuestMem {
public:
    CheckedGuestMem(W6GuestMem& mem, W6CompileStats& stats) : mem_(mem), stats_(stats) {}

    bool read(uint32_t ea, void* dst, uint32_t size) {
        if (!mem_.read(ea, dst, size)) return false;
        stats_.guest_reads++;
        stats_.guest_read_bytes += size;
        return true;
    }

private:
    W6GuestMem& mem_;
    W6CompileStats& stats_;
};

/* --------------------------------------------------------------------------
 * Typed MDL3 / Variant-A descriptors
 * -------------------------------------------------------------------------- */
struct Mdl3Tables {
    uint32_t self_ea = 0;
    uint32_t node_table_ea = 0;
    uint32_t submesh_table_ea = 0;
    uint32_t vfmt_table_ea = 0;
    uint32_t mat_table_ea = 0;
    uint32_t spass_table_ea = 0;
    uint32_t tex_table_ea = 0;
};

struct InstanceEntry {
    uint32_t matrix_ea = 0;
    uint32_t flags_node = 0;
    uint16_t node_idx = 0;
    Mat4     mv{};
};

struct NodeDesc {
    uint32_t ea = 0;
    uint32_t obb_ea = 0;
    uint32_t draw_list_ea = 0;
    uint16_t submesh_idx = 0;
    uint16_t flags = 0;
    uint8_t  obb_count = 0;
    uint8_t  obb[96]{};
};

struct SubmeshDesc {
    uint16_t fvf_idx = 0;
    uint16_t mat_idx = 0;
    uint32_t vtx_count = 0;
    uint32_t vtx_rsx_off = 0;
    uint32_t idx_count = 0;
    uint32_t idx_rsx_off = 0;
    uint8_t  box_count = 0;
    uint8_t  box[96]{};
};

struct VAttrSlot {
    uint8_t rsx_slot = 0;
    uint8_t byte_off = 0;
};

struct VFmtDesc {
    uint32_t call_rsx_off = 0;
    std::vector<VAttrSlot> attrs; /* in RSX slot order */
};

struct UniformEntry {
    uint16_t reg = 0;
    uint16_t type_rows = 0;
    uint32_t semantic = 0;
};

struct VpDesc {
    uint32_t vp_ea = 0;
    uint16_t ucode_insns = 0;
    uint32_t start = 0; /* first microcode slot */
    uint32_t reg_1ff0_a = 0;
    uint32_t reg_1ff0_b = 0;
    uint32_t reg_1ef8 = 0;
    uint32_t const_count = 0;
    uint32_t const_reg = 0;
    std::vector<uint32_t> static_consts; /* 4 words per const */
    std::vector<uint32_t> ucode_words;   /* 4 words per insn */
    std::vector<UniformEntry> uniforms;
};

struct FpSamplerEntry {
    uint8_t  unit = 0;
    uint32_t semantic = 0;
};

struct FpDesc {
    uint32_t fp_ea = 0;
    uint32_t reg_1d60 = 0;
    uint16_t tex_2d = 0, tex_centroid = 0; /* TEXCOORD_CONTROL bits per set */
    uint32_t reg_08e4 = 0;
    uint32_t vram_fc_base = 0;
    std::vector<uint32_t> patches; /* per constant: ucode slot of its one use */
    std::vector<UniformEntry> uniforms;
    std::vector<FpSamplerEntry> samplers;
    uint32_t gen_ea = 0; /* record whose second word is the last-upload generation */
};

struct PreparedInstance {
    InstanceEntry inst;
    NodeDesc      node;
    SubmeshDesc   sub;
    uint32_t      mat_ea = 0;
    uint32_t      spass_ea = 0;
    uint32_t      rgb_ea = 0;
    uint32_t      param_ea = 0;
    uint32_t      tex0_ea = 0;
    uint32_t      rsx_state_ea = 0;
    uint32_t      vp_ea = 0;
    uint32_t      fp_ea = 0;
    uint32_t      vfmt_ea = 0;
    uint32_t      tex0_words[13]{};
};

/* --------------------------------------------------------------------------
 * EA -> RSX IO translation through the guest's table (one halfword per MiB).
 * Lines are fetched once per job with a read-only lock-line get, as the body's
 * software cache does; the cache starts empty on every job.
 * -------------------------------------------------------------------------- */
class IoTable {
public:
    IoTable(uint32_t table_ea, W6EffectSink& sink) : table_ea_(table_ea), sink_(sink) {}

    bool jump_word(uint32_t ea, uint32_t* out) {
        const uint32_t a = table_ea_ + (ea >> 20) * 2u;
        const uint32_t line_ea = a & ~127u;
        auto it = lines_.find(line_ea);
        if (it == lines_.end()) {
            std::vector<uint8_t> line(128);
            if (!sink_.atomic_read_line(line_ea, 8u, line.data())) return false;
            it = lines_.emplace(line_ea, std::move(line)).first;
        }
        const uint32_t e = rd_be16(it->second.data() + (a & 127u));
        const uint32_t io = (e & 0xF000u) ? 0xFFFFFFFFu : ((e << 20) | (ea & 0xFFFFFu));
        *out = (io & 0x7FFFFFFFu) | 0x20000000u;
        return true;
    }

private:
    uint32_t table_ea_;
    W6EffectSink& sink_;
    std::unordered_map<uint32_t, std::vector<uint8_t>> lines_;
};

/* --------------------------------------------------------------------------
 * RSX stream builder matching the body's GCM context: two 2048-byte local
 * buffers used in turn, 16 KiB slabs from the shared allocator line, and the
 * overflow callback's exact flush and slab-chain rules. Local buffers start
 * with the entry local-store bytes, so DMA padding is reproduced too.
 *
 * Allocator line: {lo, hi, .., .., .., .., lo2, hi2} top-down arenas (the
 * second is preferred when hi2 != 0), free list at +0x48: count, then up to
 * six {ea, size} pairs at +0x50 used as a stack.
 * -------------------------------------------------------------------------- */
class RsxPrimaryStream {
public:
    static constexpr uint32_t kBuf = 2048;
    static constexpr uint32_t kSlab = 0x4000;

    RsxPrimaryStream(uint32_t alloc_ea, uint32_t prim_tag, const uint8_t* init_ls,
                     IoTable& io, W6EffectSink& sink, W6CompileStats& stats)
        : alloc_ea_(alloc_ea), prim_tag_(prim_tag), io_(io), sink_(sink), stats_(stats) {
        std::memcpy(buf_, init_ls + 0x3AE00, sizeof(buf_));
    }

    /* Nothing has been published when this fails: the line is not committed. */
    bool init_first_slab() {
        uint32_t ea = 0, sz = kSlab;
        bool ok = sink_.atomic_rmw(alloc_ea_, 0u, [&](uint8_t* line) -> bool {
            ea = 0; sz = kSlab;
            const uint32_t n = rd_be32(line + 0x48);
            if (n != 0) {
                if (n > 6) return false;
                ea = rd_be32(line + 0x50 + (n - 1) * 8);
                sz = rd_be32(line + 0x54 + (n - 1) * 8);
                /* tails are returned only above 31 bytes, 16-aligned, from 16 KiB slabs */
                if (ea == 0 || ((ea | sz) & 15u) || sz < 32u || sz > kSlab) { ea = 0; return false; }
                wr_be32(line + 0x48, n - 1);
                return true;
            }
            ea = bump(line, kSlab);
            return ea != 0;
        });
        if (!ok || ea == 0) return false;
        stats_.allocator_atomics++;
        first_slab_ea_ = cur_ea_ = ea;
        rem_ = sz;
        begin_ = used_ = 0;
        limit_ = (std::min<uint32_t>(sz, kBuf) & ~3u) - 4u;
        return true;
    }

    uint32_t first_slab_ea() const { return first_slab_ea_; }
    uint32_t current_write_ea() const { return cur_ea_ + used_; }
    bool failed() const { return failed_; }

    /* GCM reserve: false when the command must be dropped (no slab). */
    bool reserve(uint32_t bytes) {
        if (failed_) return false;
        if (used_ + bytes <= limit_) return true;
        if (rem_ - used_ > bytes) {
            const uint32_t tail = used_ & 15u, off = used_ - tail;
            uint8_t carry[16];
            std::memcpy(carry, cur() + off, 16);
            put(off);
            begin_ ^= 1;
            cur_ea_ += off;
            rem_ -= off;
            std::memcpy(cur(), carry, 16);
            used_ = tail & 12u;
            const uint32_t room = (int32_t)rem_ > 2047 ? kBuf : rem_;
            limit_ = (room & ~3u) - 4u;
            return !failed_;
        }
        uint32_t next = 0;
        if (!alloc_bump(kSlab, &next)) return false;
        uint32_t jmp = 0;
        if (!io_.jump_word(next, &jmp)) { failed_ = true; return false; }
        wr_be32(cur() + used_, jmp);
        put((used_ + 19u) & ~15u);
        begin_ ^= 1;
        cur_ea_ = next;
        rem_ = kSlab;
        used_ = 0;
        limit_ = kBuf - 4u;
        return !failed_;
    }

    /* Raw word; only inside a reservation. */
    void w(uint32_t v) {
        wr_be32(cur() + used_, v);
        used_ += 4;
        stats_.rsx_primary_words++;
    }
    void hdr(uint32_t method, uint32_t count) { w((count << 18) | method); }

    void cmd(uint32_t method, const uint32_t* args, uint32_t count) {
        if (!reserve(4u + count * 4u)) return;
        hdr(method, count);
        for (uint32_t i = 0; i < count; ++i) w(args[i]);
    }
    void cmd1(uint32_t method, uint32_t arg) { cmd(method, &arg, 1); }

    /* Vertex constants: 8 + 16n bytes, plus 8 per full group of eight. */
    void vp_consts(uint32_t reg, const uint32_t* words, uint32_t n) {
        if (n == 0 || n > 7) { failed_ = true; return; }
        if (!reserve((n & ~7u) + n * 16u + 8u)) return;
        hdr(0x1EFC, 1 + n * 4);
        w(reg);
        for (uint32_t i = 0; i < n * 4; ++i) w(words[i]);
    }
    void vp_vec4(uint32_t reg, const Vec4& v) {
        uint32_t t[4];
        for (int i = 0; i < 4; ++i) t[i] = f32_bits(v.v[i]);
        vp_consts(reg, t, 1);
    }
    void vp_mat4(uint32_t reg, const Mat4& M) {
        uint32_t t[16];
        for (int i = 0; i < 16; ++i) t[i] = f32_bits(M.m[i >> 2][i & 3]);
        vp_consts(reg, t, 4);
    }

    bool alloc_secondary(uint32_t size, uint32_t* out_ea) { return alloc_bump(size, out_ea); }

    bool finish(uint32_t jump_patch_ea) {
        uint32_t ret = 0, first = 0;
        if (!io_.jump_word(jump_patch_ea + 4u, &ret)) return false;
        wr_be32(cur() + used_, ret);
        stats_.rsx_primary_words++;
        const uint32_t n = (used_ + 19u) & ~15u;
        put(n);
        cur_ea_ += n;
        rem_ -= n;
        if (rem_ > 31u) {
            const uint32_t ret_ea = cur_ea_, ret_sz = rem_;
            if (!sink_.atomic_rmw(alloc_ea_, prim_tag_, [=](uint8_t* line) -> bool {
                    const uint32_t c = rd_be32(line + 0x48);
                    if ((int32_t)c > 5) return false; /* full: read only, tail is dropped */
                    wr_be32(line + 0x50 + c * 8, ret_ea);
                    wr_be32(line + 0x54 + c * 8, ret_sz);
                    wr_be32(line + 0x48, c + 1);
                    return true;
                }))
                return false;
            stats_.allocator_atomics++;
        }
        if (!io_.jump_word(first_slab_ea_, &first)) return false;
        if (!sink_.mfc_barrier(prim_tag_)) return false;
        uint8_t be[4];
        wr_be32(be, first);
        if (!sink_.put_bytes(jump_patch_ea, 8u, be, 4u)) return false;
        stats_.first_slab_ea = first_slab_ea_;
        stats_.jump_patch_ea = jump_patch_ea;
        stats_.jump_word = first;
        return !failed_;
    }

private:
    uint8_t* cur() { return buf_ + begin_ * kBuf; }

    void put(uint32_t n) {
        if (!sink_.put_bytes(cur_ea_, prim_tag_, cur(), n)) failed_ = true;
        stats_.primary_puts++;
    }

    static uint32_t bump(uint8_t* line, uint32_t size) {
        const uint32_t hi2 = rd_be32(line + 0x1C), lo2 = rd_be32(line + 0x18);
        const uint32_t n2 = (hi2 - size) & ~15u;
        if (hi2 != 0 && lo2 <= n2) {
            wr_be32(line + 0x1C, n2);
            if (n2 != 0) return n2;
        }
        const uint32_t n1 = (rd_be32(line + 4) - size) & ~15u;
        if (rd_be32(line) > n1) return 0;
        wr_be32(line + 4, n1);
        return n1;
    }

    /* No free list here; an exhausted arena leaves the line uncommitted. */
    bool alloc_bump(uint32_t size, uint32_t* out_ea) {
        uint32_t ea = 0;
        if (!sink_.atomic_rmw(alloc_ea_, prim_tag_, [&](uint8_t* line) -> bool {
                ea = bump(line, size);
                return ea != 0;
            }))
            failed_ = true;
        stats_.allocator_atomics++;
        *out_ea = ea;
        return ea != 0 && !failed_;
    }

    uint32_t alloc_ea_, prim_tag_;
    uint32_t first_slab_ea_ = 0, cur_ea_ = 0, rem_ = 0;
    uint32_t begin_ = 0, used_ = 0, limit_ = 0; /* buffer index, bytes used, GCM end */
    bool failed_ = false;
    uint8_t buf_[2 * kBuf + 64];
    IoTable& io_;
    W6EffectSink& sink_;
    W6CompileStats& stats_;
};

/* --------------------------------------------------------------------------
 * Descriptor loaders (all checked; zero side effects)
 * -------------------------------------------------------------------------- */
bool parse_mdl3(const uint8_t init_ls[262144], Mdl3Tables& out) {
    if (rd_be32(init_ls + 0x2C400) != 0x4D444C33u) return false; /* "MDL3" */
    if (rd_be32(init_ls + 0x2C4FC) != 0x73484453u) return false; /* "sHDS" */
    out.self_ea           = rd_be32(init_ls + 0x2C408);
    out.node_table_ea     = rd_be32(init_ls + 0x2C430);
    out.submesh_table_ea  = rd_be32(init_ls + 0x2C438);
    out.vfmt_table_ea     = rd_be32(init_ls + 0x2C440);
    out.mat_table_ea      = rd_be32(init_ls + 0x2C4EC);
    out.spass_table_ea    = rd_be32(init_ls + 0x2C4F0);
    out.tex_table_ea      = rd_be32(init_ls + 0x2C4F8);
    /* Material parameter expression: one program, "constant.xyz * scale.xyz".
     * Its tables sit in the cached header, so they are checked by position. */
    auto h = [init_ls](uint32_t o) { return rd_be32(init_ls + 0x2C400 + o); };
    static const uint8_t kExpr[12] = { 0x85, 0x2C, 0x86, 0x00, 0x93, 0, 0, 0, 0x00, 0x01, 0x00, 0x2C };
    if (h(0x20) != 0 || h(0x24) != 0 || h(0x44) != out.self_ea + 0xE4u || h(0x4C) != out.self_ea + 0xFCu ||
        h(0x104) != out.self_ea + 0xFCu || h(0x78) != 0 || h(0x7C) != 0 || h(0x12C) != 0x00010003u || h(0x130) != 0x00030000u ||
        h(0x134) != out.self_ea + 0x160u || h(0x13C) != out.self_ea + 0x18Cu ||
        h(0x160) != 0x00010001u || h(0x168) != out.self_ea + 0x170u || h(0x170) != 0x00030006u ||
        h(0x174) != out.self_ea + 0x180u || h(0x178) != out.self_ea + 0x188u ||
        std::memcmp(init_ls + 0x2C580, kExpr, sizeof(kExpr)) != 0)
        return false;
    return out.self_ea != 0 && (out.self_ea & 15u) == 0 && out.node_table_ea != 0 && out.submesh_table_ea != 0 &&
           out.vfmt_table_ea != 0 && out.mat_table_ea != 0 && out.spass_table_ea != 0 &&
           out.tex_table_ea != 0;
}

bool load_vp_desc(CheckedGuestMem& cmem, uint32_t vp_ea, VpDesc& out) {
    uint8_t vp_raw[48];
    if (!cmem.read(vp_ea, vp_raw, 48)) return false;
    out.vp_ea = vp_ea;
    uint32_t hdr_ea = rd_be32(vp_raw + 0x00);
    uint16_t ucount = rd_be16(vp_raw + 0x0C);
    uint32_t u_ea   = rd_be32(vp_raw + 0x18);
    if (hdr_ea == 0 || ucount == 0 || ucount > 32 || u_ea == 0) return false;

    uint8_t hdr_raw[32];
    if (!cmem.read(hdr_ea, hdr_raw, 32)) return false;
    out.ucode_insns = rd_be16(hdr_raw + 0x00);
    out.reg_1ff0_a  = rd_be32(hdr_raw + 0x04);
    out.reg_1ff0_b  = rd_be32(hdr_raw + 0x08);
    out.reg_1ef8    = rd_be32(hdr_raw + 0x0C);
    out.start       = rd_be16(hdr_raw + 0x02);
    out.const_count = rd_be16(hdr_raw + 0x16);
    out.const_reg   = rd_be32(hdr_raw + 0x18);
    if (rd_be16(hdr_raw + 0x10) != 0 || rd_be16(hdr_raw + 0x14) != 0) return false;
    const uint32_t ucode_at = rd_be16(hdr_raw + 0x12);
    /* At most one static constant, so the record is header, constant, code. */
    if (out.ucode_insns == 0 || out.ucode_insns > 512 || out.const_count > 1 ||
        ucode_at != 32u + out.const_count * 16u)
        return false;

    uint32_t blob_sz = (out.const_count + out.ucode_insns) * 16u;
    std::vector<uint8_t> blob(blob_sz);
    if (!cmem.read(hdr_ea + 32u, blob.data(), blob_sz)) return false;

    out.static_consts.resize(out.const_count * 4u);
    for (uint32_t i = 0; i < out.const_count * 4u; ++i)
        out.static_consts[i] = rd_be32(blob.data() + i * 4u);

    out.ucode_words.resize(out.ucode_insns * 4u);
    uint32_t ucode_off = out.const_count * 16u;
    for (uint32_t i = 0; i < out.ucode_insns * 4u; ++i)
        out.ucode_words[i] = rd_be32(blob.data() + ucode_off + i * 4u);

    std::vector<uint8_t> u_raw(ucount * 16u);
    if (!cmem.read(u_ea, u_raw.data(), ucount * 16u)) return false;
    out.uniforms.resize(ucount);
    for (uint16_t i = 0; i < ucount; ++i) {
        uint32_t ri = rd_be32(u_raw.data() + i * 16u + 4);
        out.uniforms[i].reg       = uint16_t(ri & 0xFFFFu);
        out.uniforms[i].type_rows = uint16_t(ri >> 16);
        out.uniforms[i].semantic  = rd_be32(u_raw.data() + i * 16u + 12);
        if (rd_be32(u_raw.data() + i * 16u + 8) != 0x00010000u) return false; /* one element */
    }
    return true;
}

bool load_fp_desc(CheckedGuestMem& cmem, uint32_t fp_ea, FpDesc& out) {
    uint8_t fp_raw[80];
    if (!cmem.read(fp_ea, fp_raw, 80)) return false;
    out.fp_ea = fp_ea;
    uint32_t hdr_ea  = rd_be32(fp_raw + 0x08);
    uint16_t ucount  = rd_be16(fp_raw + 0x14);
    uint32_t u_ea    = rd_be32(fp_raw + 0x20);
    uint32_t samp_ea = rd_be32(fp_raw + 0x40);
    /* 13 constants fill the 512-byte patch buffer */
    if (hdr_ea == 0 || ucount == 0 || ucount > 13 || u_ea == 0) return false;

    uint8_t hdr_raw[32];
    if (!cmem.read(hdr_ea, hdr_raw, 32)) return false;
    out.tex_centroid = rd_be16(hdr_raw + 0x04);
    out.tex_2d       = rd_be16(hdr_raw + 0x06);
    out.reg_1d60     = rd_be32(hdr_raw + 0x08);
    out.reg_08e4     = rd_be32(hdr_raw + 0x0C);
    out.vram_fc_base = out.reg_08e4 & ~3u;
    if ((out.reg_08e4 & 3u) != 1u) return false; /* code in video memory */
    const uint32_t rec_sz = rd_be32(hdr_raw + 0x10);
    const uint32_t patch_cnt = rd_be32(hdr_raw + 0x14);
    if (rec_sz <= 32 || rec_sz > 512 || patch_cnt == 0 || patch_cnt > 32 ||
        32u + patch_cnt * 8u > ((rec_sz + 15u) & ~15u))
        return false;

    /* Record: header, one offset per constant, then {count, slots...} lists. */
    std::vector<uint8_t> rec((rec_sz + 15u) & ~15u);
    std::memcpy(rec.data(), hdr_raw, 32);
    if (!cmem.read(hdr_ea + 32u, rec.data() + 32, (uint32_t)rec.size() - 32u)) return false;
    for (uint32_t i = 0; i < patch_cnt; ++i) {
        const uint32_t off = rd_be32(rec.data() + 24 + i * 4);
        if (off + 4u > rec.size() || (off & 1u) || rd_be16(rec.data() + off) != 1u)
            return false; /* only constants with exactly one use */
        out.patches.push_back(rd_be16(rec.data() + off + 2));
    }

    std::vector<uint8_t> u_raw(ucount * 16u);
    if (!cmem.read(u_ea, u_raw.data(), ucount * 16u)) return false;
    out.uniforms.resize(ucount);
    for (uint16_t i = 0; i < ucount; ++i) {
        uint32_t ri = rd_be32(u_raw.data() + i * 16u + 4);
        out.uniforms[i].reg       = uint16_t(ri & 0xFFFFu);
        out.uniforms[i].type_rows = uint16_t(ri >> 16);
        out.uniforms[i].semantic  = rd_be32(u_raw.data() + i * 16u + 12);
        if (rd_be32(u_raw.data() + i * 16u + 8) != 0x00010000u ||
            (out.uniforms[i].type_rows != 3u && out.uniforms[i].type_rows != 4u))
            return false;
    }

    for (int k = 0x28; k < 0x40; ++k)
        if (fp_raw[k]) return false;
    if (rd_be32(fp_raw + 0x44) != 0 || rd_be32(fp_raw + 0x48) != 0) return false;
    const uint32_t samp_n = fp_raw[0x12];
    if (samp_n > 2u || (samp_n && samp_ea == 0)) return false;
    out.gen_ea = rd_be32(fp_raw + 0x24);
    if (samp_n) {
        uint8_t s_raw[32];
        if (!cmem.read(samp_ea, s_raw, samp_n * 16u)) return false;
        for (uint32_t i = 0; i < samp_n; ++i) {
            const uint32_t ri = rd_be32(s_raw + i * 16 + 4), sem = rd_be32(s_raw + i * 16 + 12);
            if ((ri & 0xFFFFu) > 15u || rd_be32(s_raw + i * 16 + 8) != 0u ||
                !((sem == 0x67u && (ri >> 16) == 0x0801u) || (sem == 0x57u && (ri >> 16) == 0x0601u)))
                return false;
            out.samplers.push_back({uint8_t(ri & 15u), sem});
        }
    }
    return true;
}

bool load_vfmt_desc(CheckedGuestMem& cmem, uint32_t vfmt_ea, VFmtDesc& out) {
    uint8_t vf[0x78], ext[16];
    if (!cmem.read(vfmt_ea, vf, sizeof(vf))) return false;
    const uint32_t vattr_ea = rd_be32(vf + 0x08);
    out.call_rsx_off = rd_be32(vf + 0x10);
    /* One LOD, three attributes of one interleaved stream; +0x1C maps each RSX
     * slot to an attribute (0xFF = unused). */
    if (vattr_ea == 0 || out.call_rsx_off == 0 || rd_be32(vf + 0x04) != 1u || rd_be32(vf + 0x0C) != 1u ||
        rd_be32(vf + 0x14) != 0u || !cmem.read(rd_be32(vf + 0x74), ext, 16) || rd_be32(ext + 4) != 1u || rd_be32(vf + 0x18) != 0x03180105u)
        return false;
    uint8_t va[24];
    if (!cmem.read(vattr_ea, va, sizeof(va))) return false;
    uint32_t used = 0;
    out.attrs.clear();
    for (uint8_t slot = 0; slot < 16; ++slot) {
        const uint8_t k = vf[0x1C + slot];
        if (k == 0xFFu) continue;
        if (k >= 3u || va[k * 8 + 7] != 0) return false; /* stream 0 only */
        used |= 1u << k;
        out.attrs.push_back({slot, va[k * 8 + 4]});
    }
    return used == 7u && out.attrs.size() == 3;
}

/* Check whether all VP and FP uniform semantics are supported BEFORE emitting any side effects */
/* Exactly the instanced static-mesh set, in this order. The first four are
 * written directly; the rest are GL-style matrix slots (register < 128). */
bool vp_uniforms_supported(const VpDesc& vp) {
    static const uint32_t kSem[7]  = { 0x41u, 0x92u, 0x75u, 0x0F000013u, 0x0F000000u, 0x0F00000Cu, 0x0F000005u };
    static const uint16_t kType[7] = { 3, 4, 3, 0x44, 0x44, 0x44, 0x44 };
    if (vp.uniforms.size() != 7) return false;
    for (int i = 0; i < 7; ++i) {
        const auto& u = vp.uniforms[i];
        if (u.semantic != kSem[i] || u.type_rows != kType[i]) return false;
        if (u.reg > 508 || (i == 3 && u.reg < 128)) return false;
    }
    /* Matrix slots share their registers with the persistent projection and
     * modelview bindings; only the one measured assignment is supported. */
    return vp.uniforms[4].reg == 4 && vp.uniforms[5].reg == 8 && vp.uniforms[6].reg == 0;
}

bool fp_uniforms_supported(const FpDesc& fp) {
    for (const auto& u : fp.uniforms) {
        switch (u.semantic) {
            case 0xFFFFu:
            case 0x0055u:
            case 0x0042u:
            case 0x0024u:
            case 0x0029u:
            case 0x007Au:
            case 0x0079u:
            case 0x0074u:
                break;
            default:
                return false;
        }
    }
    return true;
}

bool resolve_fp_uniform(uint32_t sem, const uint8_t cam[2784],
                        const uint8_t mat_rgb[16], const Mat4& Vinv, uint32_t out_w[4]) {
    switch (sem) {
        case 0xFFFFu: /* material colour times the camera's scale (see kExpr) */
            for (int i = 0; i < 3; ++i)
                out_w[i] = f32_bits(rd_bef32(mat_rgb + i * 4) * rd_bef32(cam + 0x30 + i * 4));
            out_w[3] = rd_be32(mat_rgb); /* the expression stack's leftover: the constant's x */
            return true;
        case 0x0055u:
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x7A0 + i * 4);
            return true;
        case 0x0042u: /* camera world pos */
            for (int i = 0; i < 4; ++i) out_w[i] = f32_bits(Vinv.m[3][i]);
            return true;
        case 0x0024u: /* sun dir (w=0) */
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x010 + i * 4);
            return true;
        case 0x0029u: /* ambient */
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x140 + i * 4);
            return true;
        case 0x007Au:
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x290 + i * 4);
            return true;
        case 0x0079u:
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x280 + i * 4);
            return true;
        case 0x0074u:
            for (int i = 0; i < 4; ++i) out_w[i] = rd_be32(cam + 0x230 + i * 4);
            return true;
        default:
            return false;
    }
}

/* RSX state block (blend/alpha/depth/cull) from the shader pass's state record */
void emit_rsx_state_block(RsxPrimaryStream& rsx, const uint8_t st[160]) {
    auto f = [st](uint32_t o) { return rd_be32(st + o); };
    rsx.cmd1(0x0304u, f(0x04));
    uint32_t a308[2] = { f(0x08), f(0x0C) };
    rsx.cmd(0x0308u, a308, 2);
    rsx.cmd1(0x0310u, f(0x10));
    rsx.cmd1(0x036Cu, f(0x1C));
    uint32_t a314[2] = { f(0x14), f(0x18) };
    rsx.cmd(0x0314u, a314, 2);
    rsx.cmd1(0x031Cu, f(0x28));
    rsx.cmd1(0x0A6Cu, f(0x80));
    rsx.cmd1(0x0A70u, f(0x84));
    rsx.cmd1(0x0A74u, f(0x88));
    rsx.cmd1(0x183Cu, f(0x90));
}

/* Render target + viewport + scissor, from the pass context */
void emit_rt_viewport_block(RsxPrimaryStream& rsx, const uint8_t init_ls[262144]) {
    auto f = [init_ls](uint32_t o) { return rd_be32(init_ls + o); };
    const uint32_t wh_x = f(0x38508) << 16, wh_y = f(0x3850C) << 16;
    const uint32_t surf = (f(0x384C8) << 12) | 0x0100u | f(0x384C4) | f(0x384C0);
    if (rsx.reserve(120)) {
        auto h1 = [&rsx](uint32_t m, uint32_t v) { rsx.hdr(m, 1); rsx.w(v); };
        rsx.hdr(0x0200u, 8);
        for (uint32_t v : { wh_x, wh_y, surf, f(0x384A8), f(0x38498), f(0x384B8), f(0x3849C), f(0x384AC) }) rsx.w(v);
        h1(0x022Cu, f(0x384BC));
        rsx.hdr(0x0280u, 4);
        for (uint32_t v : { f(0x384B0), f(0x384B4), f(0x384A0), f(0x384A4) }) rsx.w(v);
        h1(0x02B8u, 0u);
        h1(0x1D88u, 0x00001000u | f(0x3850C));
        rsx.hdr(0x0194u, 2); rsx.w(0xFEED0000u); rsx.w(0xFEED0000u);
        h1(0x018Cu, 0xFEED0000u);
        rsx.hdr(0x01B4u, 2); rsx.w(0xFEED0000u); rsx.w(0xFEED0000u);
        h1(0x0220u, 1u);
    }
    rsx.cmd1(0x1D7Cu, f(0x384D0));
    if (rsx.reserve(60)) {
        rsx.hdr(0x0A00u, 2); rsx.w(wh_x); rsx.w(wh_y);
        rsx.hdr(0x0394u, 2); rsx.w(f(0x38510)); rsx.w(f(0x38514));
        rsx.hdr(0x0A20u, 8);
        for (uint32_t v : { f(0x384F0), f(0x384F4), f(0x384F8), f(0x384FC),
                            f(0x384E0), f(0x384E4), f(0x384E8), f(0x384EC) }) rsx.w(v);
    }
    uint32_t a08c0[2] = { wh_x, wh_y };
    rsx.cmd(0x08C0u, a08c0, 2);
}

/* Texture bind from a 52-byte record {hdr, 8 words, hdr, control3, 2 words}. */
void emit_tex_record(RsxPrimaryStream& rsx, uint8_t unit, const uint32_t w[13]) {
    if (!rsx.reserve(13 * 4)) return;
    rsx.hdr(0x1A00u + uint32_t(unit) * 0x20u, 8);
    for (int i = 1; i < 9; ++i) rsx.w(w[i]);
    rsx.hdr(0x1840u + uint32_t(unit) * 4u, 1);
    for (int i = 10; i < 13; ++i) rsx.w(w[i]);
}

/* Scene samplers: standard headers and at least one mip level. */
bool tex_record_ok(const uint8_t* r) {
    return rd_be32(r) == 0x00201A00u && rd_be32(r + 36) == 0x00041840u && rd_be16(r + 8) != 0;
}

/* Opaque-pass state this compiler reproduces; the body normalises others. */
bool rsx_state_supported(const uint8_t st[160]) {
    auto f = [st](uint32_t o) { return rd_be32(st + o); };
    return f(0x04) == 0 && f(0x0C) == 0 && f(0x10) == 0 && f(0x18) == 0 && f(0x1C) == 0 && f(0x28) == 0 &&
           f(0x84) == 1 && f(0x88) == 1 && f(0x90) == 1 && f(0x98) == 0xFFFF0000u;
}

/* The pass context (GL-style state, 0x1C00 bytes at 0x38000, pointers still in EA
 * form) arrives with the job's first input DMA; it is not left by a previous job.
 * Supported: surface 7 bound as the whole target, every dirty group set, and the
 * one matrix binding set measured for this pass. */
bool entry_state_supported(const uint8_t* ls) {
    auto f = [ls](uint32_t o) { return rd_be32(ls + o); };
    const uint32_t w = f(0x38488), h = f(0x3848C), base = f(0x39BC8);
    if (w == 0 || w > 4096 || h == 0 || h > 4096 || f(0x38480) || f(0x38484) || f(0x38490) || f(0x38494) ||
        f(0x38508) != w || f(0x3850C) != h || f(0x38518) || f(0x3851C) != ((w << 16) | h) ||
        f(0x38550) || f(0x38554) != w || f(0x38558) != (h << 16) || f(0x3855C) ||
        f(0x38520) != 7u || f(0x384CC) || f(0x384D0) != 0xFFFF0001u || f(0x384C8) > 15u || f(0x38010) != 0x1Fu)
        return false;
    for (uint32_t o = 0x38498; o < 0x384C0; o += 4)
        if (f(o) & 0x80000000u) return false;
    /* Matrix stacks: modelview at +0x8C0, projection at +0x10C0 of this state. */
    return f(0x39A40) == 0 && f(0x39A44) == base + 0x1A48u && f(0x39A48) == base + 0x8C0u &&
           f(0x39A4C) == f(0x39A48) && f(0x39A5C) == f(0x39A58) && f(0x39BE8) == 0 && f(0x39BEC) == 0 &&
           f(0x39A58) == base + 0x10C0u && f(0x39A88) == 0x1FF31FF3u && f(0x39A8C) == 0x1FFE1FB0u &&
           f(0x39A90) == 0x0CB10CB1u && f(0x39A94) == 0x0CB10CB0u &&
           f(0x39B00) == 0x1F7B1FFBu && f(0x39B04) == 0x1FFB1F68u && f(0x39B08) == 0x00000209u &&
           f(0x39B0C) == 0x04073700u && f(0x39B10) == 0x06000000u && f(0x39B14) == 0x00010000u;
}

} /* namespace */

W6Status gt5p_native_w6_compile_variant_a(const uint8_t init_ls[262144],
                                          W6GuestMem& mem,
                                          W6EffectSink& sink,
                                          W6CompileStats* out_stats) {
    W6CompileStats stats{};
    auto finish_with = [&](W6Status st) -> W6Status {
        stats.status = st;
        if (out_stats) *out_stats = stats;
        return st;
    };

    /* ======================================================================
     * PHASE 1: PREFLIGHT ELIGIBILITY & INPUT LOAD (ZERO SIDE EFFECTS)
     * ====================================================================== */
    Mdl3Tables mdl{};
    if (rd_be32(init_ls + 0x2C400) != 0x4D444C33u)
        return finish_with(W6Status::kDeclinedNotMdl3);
    if (!parse_mdl3(init_ls, mdl))
        return finish_with(W6Status::kDeclinedUnsupportedState);

    const uint32_t pass_hdr_ea   = rd_be32(init_ls + 0x00C40);
    const uint32_t io_table_ea   = rd_be32(init_ls + 0x39BD4);
    const uint32_t alloc_ea      = rd_be32(init_ls + 0x39BCC);
    const uint32_t jump_patch_ea = rd_be32(init_ls + 0x39BDC);
    /* Tags the manager hands to the body's init in this order (not entry state). */
    const uint32_t prim_tag = 29u, sec_tag = 26u;
    if (pass_hdr_ea == 0 || (pass_hdr_ea & 15u) || alloc_ea == 0 || (alloc_ea & 127u) ||
        io_table_ea == 0 || jump_patch_ea == 0 || (jump_patch_ea & 3u))
        return finish_with(W6Status::kDeclinedNotInstancedPass);

    if (!entry_state_supported(init_ls))
        return finish_with(W6Status::kDeclinedUnsupportedState);

    CheckedGuestMem cmem(mem, stats);

    uint8_t ph[176];
    if (!cmem.read(pass_hdr_ea, ph, 176))
        return finish_with(W6Status::kDeclinedGuestReadFailed);

    /* Pass header: the model must be the one already cached in local store. */
    const uint32_t cam_ea  = rd_be32(ph + 0x70);
    const uint32_t ovr_ea  = rd_be32(ph + 0x9C);
    const uint32_t inst0   = rd_be32(ph + 0xA0);
    const uint32_t blk0_ea = rd_be32(ph + 0xA4);
    if (rd_be32(ph + 0x40) != mdl.self_ea || cam_ea == 0 || (cam_ea & 15u) ||
        ovr_ea == 0 || (ovr_ea & 15u) || rd_be32(ph + 0xA8) == 0 ||
        rd_be32(ph + 0x20) != 0 || rd_be32(ph + 0x24) != 0x80007FFFu || rd_be32(ph + 0x74) != 0 || ph[0xAC] != 0 ||
        rd_be32(ph + 0x28) != 0x80007FFFu || rd_be32(ph + 0x2C) != 0x1701FFFFu ||
        ph[0x30] != 0xEFu || (ph[0x31] & 0xFDu) != 0 || ph[0x32] != 0)
        return finish_with(W6Status::kDeclinedNotInstancedPass);

    /* Instance flag halfword: bits 4..15 select what precedes the matrix, low
     * nibble is the node pass. First: override block + matrix; rest: matrix. */
    if ((inst0 >> 16) != 0x1051u)
        return finish_with(W6Status::kDeclinedNotInstancedPass);

    uint8_t cam_raw[2784];
    uint8_t st_raw[1280];
    uint8_t ov[48];
    if (!cmem.read(cam_ea, cam_raw, 2784) ||
        !cmem.read(cam_ea + 2784u, st_raw, 1280) ||
        !cmem.read(ovr_ea, ov, 48))
        return finish_with(W6Status::kDeclinedGuestReadFailed);

    /* Override block: a 174-bit mask of 16-byte camera slots, then the slots. */
    for (uint32_t o = 24; o < 48; ++o)
        if (ov[o]) return finish_with(W6Status::kDeclinedNotInstancedPass);
    if (rd_be32(ov + 20) & 0xFFFFC000u)
        return finish_with(W6Status::kDeclinedNotInstancedPass);
    uint32_t ov_ea = ovr_ea + 48u;
    for (uint32_t wi = 0; wi < 6; ++wi) {
        const uint32_t bits = rd_be32(ov + wi * 4);
        for (int bit = 31; bit >= 0; --bit) {
            if (!((bits >> bit) & 1u)) continue;
            const uint32_t slot = wi * 32u + (uint32_t)bit;
            if (slot >= 174u || !cmem.read(ov_ea, cam_raw + slot * 16u, 16))
                return finish_with(W6Status::kDeclinedGuestReadFailed);
            ov_ea += 16u;
        }
    }

    if (rd_be32(cam_raw + 0x840) != 0x01010000u) /* fog and shadow enabled */
        return finish_with(W6Status::kDeclinedUnsupportedState);

    Mat4 S_lo = rd_mat4_be(cam_raw + 0x490);
    Mat4 S_lo_T = mat4_transpose(S_lo);

    /* Pass context: projection and view */
    const Mat4 P    = rd_mat4_be(init_ls + 0x390C0);
    const Mat4 P_T  = mat4_transpose(P);
    const Mat4 Vinv = mat4_inv_spu(rd_mat4_be(init_ls + 0x39480));
    const Vec4 light_view = rd_vec4_be(cam_raw + 0x240); /* view space */
    const Vec4 fog_vec = rd_vec4_be(cam_raw + 0x270);
    const bool cull_off = (cam_raw[0x853] & 1u) != 0;

    /* Instances: the header's own, then 256-byte blocks of up to 31 entries
     * {matrix EA, flags|node}, next block EA at +248, count at +252. */
    std::vector<PreparedInstance> items(1);
    items[0].inst.matrix_ea  = ov_ea;
    items[0].inst.flags_node = inst0;
    for (uint32_t blk = blk0_ea; blk != 0;) {
        uint8_t b[256];
        if ((blk & 15u) || !cmem.read(blk, b, 256))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        const uint32_t n = rd_be32(b + 252);
        if (n == 0 || n > 31 || items.size() + n > 256)
            return finish_with(W6Status::kDeclinedNotInstancedPass);
        for (uint32_t i = 0; i < n; ++i) {
            PreparedInstance pi;
            pi.inst.matrix_ea  = rd_be32(b + i * 8);
            pi.inst.flags_node = rd_be32(b + i * 8 + 4);
            if ((pi.inst.flags_node >> 16) != 0x1001u)
                return finish_with(W6Status::kDeclinedNotInstancedPass);
            items.push_back(pi);
        }
        blk = rd_be32(b + 248);
    }
    const uint32_t inst_count = (uint32_t)items.size();

    std::unordered_map<uint32_t, VpDesc>   vp_cache;
    std::unordered_map<uint32_t, FpDesc>   fp_cache;
    std::unordered_map<uint32_t, VFmtDesc> vfmt_cache;
    std::unordered_map<uint32_t, std::vector<uint8_t>> rsx_state_cache;

    for (uint32_t i = 0; i < inst_count; ++i) {
        PreparedInstance& pi = items[i];
        if (pi.inst.matrix_ea == 0 || (pi.inst.matrix_ea & 15u))
            return finish_with(W6Status::kDeclinedUnsupportedDraw);
        pi.inst.node_idx = uint16_t(pi.inst.flags_node & 0xFFFFu);
        if (pi.inst.node_idx >= rd_be16(init_ls + 0x2C410)) /* model node count */
            return finish_with(W6Status::kDeclinedUnsupportedDraw);

        uint8_t mv_raw[64];
        if (!cmem.read(pi.inst.matrix_ea, mv_raw, 64))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        pi.inst.mv = rd_mat4_be(mv_raw);

        /* Node (48 B) */
        pi.node.ea = mdl.node_table_ea + uint32_t(pi.inst.node_idx) * 48u;
        uint8_t node_raw[48];
        if (!cmem.read(pi.node.ea, node_raw, 48))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        pi.node.obb_ea       = rd_be32(node_raw + 0x14);
        pi.node.draw_list_ea = rd_be32(node_raw + 0x18);
        /* Node flags: 8 and 16 skip it, 0x1000 changes the pre-draw state path;
         * 0xF000 of the low nibble's neighbours reach the draw (bit 12). */
        pi.node.obb_count = node_raw[0x13];
        pi.node.flags = rd_be16(node_raw + 0x2E);
        if (pi.node.draw_list_ea == 0 || (pi.node.flags & 0x1018u) ||
            rd_be32(node_raw + 0x1C) > 16u || pi.node.obb_count > 8u)
            return finish_with(W6Status::kDeclinedUnsupportedDraw);
        if (pi.node.obb_count) {
            if (!cmem.read(pi.node.obb_ea, pi.node.obb, pi.node.obb_count * 12u))
                return finish_with(W6Status::kDeclinedGuestReadFailed);
        }

        uint8_t dl_raw[16];
        if (!cmem.read(pi.node.draw_list_ea, dl_raw, 16))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        /* Byte-coded node program: 0x3B <submesh u8> <technique u8>, then 0x00 = end.
         * Any other program (other techniques, state, several submeshes) is declined. */
        if (dl_raw[0] != 0x3Bu || dl_raw[2] != 0x00u || dl_raw[3] != 0x00u)
            return finish_with(W6Status::kDeclinedUnsupportedDraw);
        pi.node.submesh_idx = dl_raw[1];

        /* Submesh (48 B) */
        uint32_t sub_ea = mdl.submesh_table_ea + uint32_t(pi.node.submesh_idx) * 48u;
        uint8_t sub_raw[48];
        if (!cmem.read(sub_ea, sub_raw, 48))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        if (rd_be16(sub_raw) != 0x1045u || rd_be32(sub_raw + 0x0C) == 0 || rd_be32(sub_raw + 0x2C) != 0 ||
             rd_be16(sub_raw + 0x22) != 0xFFFFu)
            return finish_with(W6Status::kDeclinedUnsupportedDraw);
        pi.sub.fvf_idx     = rd_be16(sub_raw + 0x02);
        pi.sub.mat_idx     = rd_be16(sub_raw + 0x04);
        pi.sub.vtx_count   = rd_be32(sub_raw + 0x08);
        pi.sub.vtx_rsx_off = rd_be32(sub_raw + 0x10);
        pi.sub.idx_count   = rd_be32(sub_raw + 0x14);
        pi.sub.idx_rsx_off = rd_be32(sub_raw + 0x1C);
        pi.sub.box_count   = sub_raw[0x07];
        if (pi.sub.box_count > 8u)
            return finish_with(W6Status::kDeclinedUnsupportedDraw);
        if (pi.sub.box_count &&
            !cmem.read(rd_be32(sub_raw + 0x28), pi.sub.box, pi.sub.box_count * 12u))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        if (pi.sub.idx_count == 0 || pi.sub.idx_count > 256 ||
            pi.sub.vtx_rsx_off == 0 || pi.sub.idx_rsx_off == 0)
            return finish_with(W6Status::kDeclinedUnsupportedDraw);

        /* VertexFormat */
        pi.vfmt_ea = mdl.vfmt_table_ea + uint32_t(pi.sub.fvf_idx) * 0x78u;
        if (vfmt_cache.find(pi.vfmt_ea) == vfmt_cache.end()) {
            VFmtDesc vf{};
            if (!load_vfmt_desc(cmem, pi.vfmt_ea, vf))
                return finish_with(W6Status::kDeclinedUnsupportedDraw);
            vfmt_cache.emplace(pi.vfmt_ea, std::move(vf));
        }

        /* Material (52 B) -> shader pass (40 B) -> state record, VP/FP pair */
        pi.mat_ea = mdl.mat_table_ea + uint32_t(pi.sub.mat_idx) * 52u;
        uint8_t mat_raw[52];
        if (!cmem.read(pi.mat_ea, mat_raw, 52))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        /* One texture, no parameter animation */
        bool one_tex = rd_be16(mat_raw + 6) == 0 && rd_be32(mat_raw + 8) == 0xC0010001u;
        for (int k = 0x12; k < 0x30; ++k) one_tex &= mat_raw[k] == 0xFF;
        if (!one_tex) return finish_with(W6Status::kDeclinedUnsupportedState);
        const uint16_t spass_idx = rd_be16(mat_raw + 0x04);
        const uint16_t tex0_idx  = rd_be16(mat_raw + 0x10);

        pi.spass_ea = mdl.spass_table_ea + uint32_t(spass_idx) * 40u;
        uint8_t sp_raw[40];
        if (!cmem.read(pi.spass_ea, sp_raw, 40))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        if (rd_be32(sp_raw + 0x04) != 1u || rd_be32(sp_raw + 0x08) != 0x01020001u ||
            rd_be32(sp_raw + 0x1C) != 0u || rd_be32(sp_raw + 0x20) != 1u)
            return finish_with(W6Status::kDeclinedUnsupportedState);
        pi.rgb_ea = rd_be32(sp_raw + 0x0C);
        pi.param_ea = rd_be32(sp_raw + 0x14);
        pi.rsx_state_ea = rd_be32(init_ls + 0x2C4F4); /* record 0, selected by the fields above */
        const uint32_t vpfp_ea = rd_be32(sp_raw + 0x24);
        if (vpfp_ea == 0 || pi.rsx_state_ea == 0x10u)
            return finish_with(W6Status::kDeclinedUnsupportedState);

        if (rsx_state_cache.find(pi.rsx_state_ea) == rsx_state_cache.end()) {
            std::vector<uint8_t> rsb(160);
            if (!cmem.read(pi.rsx_state_ea, rsb.data(), 160))
                return finish_with(W6Status::kDeclinedGuestReadFailed);
            if (!rsx_state_supported(rsb.data()))
                return finish_with(W6Status::kDeclinedUnsupportedState);
            rsx_state_cache.emplace(pi.rsx_state_ea, std::move(rsb));
        }

        uint8_t vpfp_raw[32];
        if (!cmem.read(vpfp_ea, vpfp_raw, 32))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        for (int k = 0; k < 12; ++k)
            if (vpfp_raw[k]) return finish_with(W6Status::kDeclinedUnsupportedState);
        if (rd_be32(vpfp_raw + 0x14) != 0xFFFF0000u || rd_be32(vpfp_raw + 0x18) != 0xFFFF0000u)
            return finish_with(W6Status::kDeclinedUnsupportedState);
        pi.vp_ea = rd_be32(vpfp_raw + 0x0C);
        const uint32_t fp_ptr = rd_be32(vpfp_raw + 0x10);
        if (pi.vp_ea == 0 || fp_ptr < 8u)
            return finish_with(W6Status::kDeclinedUnsupportedState);
        pi.fp_ea = fp_ptr - 8u;

        if (vp_cache.find(pi.vp_ea) == vp_cache.end()) {
            VpDesc vp{};
            if (!load_vp_desc(cmem, pi.vp_ea, vp))
                return finish_with(W6Status::kDeclinedUnsupportedState);
            if (!vp_uniforms_supported(vp))
                return finish_with(W6Status::kDeclinedUnsupportedUniform);
            vp_cache.emplace(pi.vp_ea, std::move(vp));
        }
        if (fp_cache.find(pi.fp_ea) == fp_cache.end()) {
            FpDesc fp{};
            if (!load_fp_desc(cmem, pi.fp_ea, fp))
                return finish_with(W6Status::kDeclinedUnsupportedState);
            if (!fp_uniforms_supported(fp))
                return finish_with(W6Status::kDeclinedUnsupportedUniform);
            fp_cache.emplace(pi.fp_ea, std::move(fp));
        }

        pi.tex0_ea = mdl.tex_table_ea + uint32_t(tex0_idx) * 68u;
        uint8_t tex_raw[52];
        if (!cmem.read(pi.tex0_ea, tex_raw, 52))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
        if (rd_be32(tex_raw) != 0x00201A00u || rd_be32(tex_raw + 36) != 0x00041840u)
            return finish_with(W6Status::kDeclinedUnsupportedState);
        for (int k = 0; k < 13; ++k)
            pi.tex0_words[k] = rd_be32(tex_raw + k * 4);
    }

    /* Require single VP/FP/VFmt/RSXState across the instanced batch in Milestone 2 */
    for (uint32_t i = 1; i < inst_count; ++i) {
        if (items[i].vp_ea != items[0].vp_ea ||
            items[i].fp_ea != items[0].fp_ea ||
            items[i].vfmt_ea != items[0].vfmt_ea ||
            items[i].spass_ea != items[0].spass_ea ||
            items[i].rsx_state_ea != items[0].rsx_state_ea)
            return finish_with(W6Status::kDeclinedUnsupportedState);
    }

    /* Material colour and the parameter record the expression reads */
    uint8_t mat_rgb[16], pr[20], rec[8];
    const uint32_t rgb_ea = items[0].rgb_ea, param_ea = items[0].param_ea;
    if (!cmem.read(rgb_ea, mat_rgb, 16) || !cmem.read(param_ea + 0x14u, pr, 4))
        return finish_with(W6Status::kDeclinedGuestReadFailed);
    const uint32_t rec_ea = rd_be32(pr);
    if (!cmem.read(rec_ea, rec, 8) || rd_be32(rec) != rec_ea + 4u || rd_be32(rec + 4) != 0x00010000u)
        return finish_with(W6Status::kDeclinedUnsupportedUniform);

    /* Generations: every fragment constant is newer than the last upload, and none
     * is newer than the pass, so the set is uploaded once, at the first draw. */
    {
        const FpDesc& f0 = fp_cache.at(items[0].fp_ea);
        const uint32_t off = f0.gen_ea - mdl.self_ea;
        /* inside the 0x200 header bytes every model DMA delivers */
        if (f0.gen_ea < mdl.self_ea || off > 0x1F8u || (off & 3u))
            return finish_with(W6Status::kDeclinedUnsupportedState);
        const uint32_t last = rd_be32(init_ls + 0x2C404 + off);
        const uint32_t cur = rd_be32(cam_raw + 0x9C0);
        const int32_t age_last = (int32_t)(last - cur);
        for (uint32_t o = 0x9C0; o < 0xAD0; o += 4) {
            const int32_t age = (int32_t)(rd_be32(cam_raw + o) - cur);
            if (age > 0 || age <= age_last)
                return finish_with(W6Status::kDeclinedUnsupportedState);
        }
        for (const auto& smp : f0.samplers)
            if (!tex_record_ok(smp.semantic == 0x67u ? cam_raw + 0x854 : st_raw + 0x80))
                return finish_with(W6Status::kDeclinedUnsupportedState);
    }

    stats.instances_total = inst_count;

    /* ======================================================================
     * PHASE 2: COMMIT EXTERNAL EFFECTS (EXACT ORIGINAL ORDER)
     * ====================================================================== */
    const VpDesc& vp0     = vp_cache.at(items[0].vp_ea);
    const FpDesc& fp0     = fp_cache.at(items[0].fp_ea);
    const VFmtDesc& vfmt0 = vfmt_cache.at(items[0].vfmt_ea);
    const auto& rsx_st0   = rsx_state_cache.at(items[0].rsx_state_ea);
    for (const auto& u : fp0.uniforms) {
        uint32_t vals[4];
        if (!resolve_fp_uniform(u.semantic, cam_raw, mat_rgb, Vinv, vals) || u.reg >= fp0.patches.size())
            return finish_with(W6Status::kDeclinedUnsupportedUniform);
    }
    for (const auto& smp : fp0.samplers)
        if (smp.semantic != 0x67u && smp.semantic != 0x57u)
            return finish_with(W6Status::kDeclinedUnsupportedState);

    {   /* the translation line of the command area must be readable */
        uint8_t probe[2];
        if (!mem.read(io_table_ea + (jump_patch_ea >> 20) * 2u, probe, 2))
            return finish_with(W6Status::kDeclinedGuestReadFailed);
    }
    IoTable io(io_table_ea, sink);
    RsxPrimaryStream rsx(alloc_ea, prim_tag, init_ls, io, sink, stats);
    if (!rsx.init_first_slab())
        return finish_with(W6Status::kDeclinedUnsupportedState); /* line untouched */

    uint32_t cur_tex0_ea = 0;
    uint8_t  sec_buf[512];
    std::memcpy(sec_buf, init_ls + 0x3CE00, sizeof(sec_buf));
    uint32_t sec_used = 0;
    uint32_t sec_slab_ea = 0;
    bool first_draw = true;

    for (uint32_t i = 0; i < inst_count; ++i) {
        const PreparedInstance& pi = items[i];
        const Mat4& MV = pi.inst.mv;
        const Mat4 MVP = mat4_mul_spu(MV, P);

        /* Node cull, then the seen-this-view bit in the node's flag word. */
        if (pi.node.obb_count && !(ph[0x11] & 1u) && !cull_off &&
            !obb_visible(pi.node.obb, pi.node.obb_count, MVP)) {
            stats.instances_culled++;
            continue;
        }
        const uint32_t vis_word = (pi.node.ea + 0x2Eu) & ~3u;
        const uint32_t vis_or = (ph[0x31] & 2u) ? 0x8000u : 0x4000u;
        uint32_t old_flags = 0;
        if (!sink.atomic_rmw(vis_word & ~127u, /*tag=*/8u, [&](uint8_t* line) -> bool {
                old_flags = rd_be32(line + (vis_word & 127u));
                wr_be32(line + (vis_word & 127u), old_flags | vis_or);
                return true;
            }))
            return finish_with(W6Status::kErrorEffectSinkFailed);
        stats.visibility_atomics++;
        if (old_flags & 0x2000u) {
            stats.instances_culled++;
            continue;
        }
        if (pi.sub.box_count && !cull_off &&
            !obb_visible(pi.sub.box, pi.sub.box_count, MVP)) {
            stats.instances_culled++;
            continue;
        }

        const Mat4 MV_T      = mat4_transpose(MV);
        const Mat4 MVinv     = mat4_inv_spu(MV);
        const Mat4 World     = mat4_mul_spu(MV, Vinv);
        const Mat4 World_T   = mat4_transpose(World);
        const Mat4 World_inv = mat4_inv_spu(World);
        const Mat4 MVP_T     = mat4_transpose(MVP);
        const Mat4 Shadow_T  = mat4_transpose(mat4_mul_spu(MV, S_lo_T));

        Vec4 eye_obj; /* camera origin in object space: (0,0,0,1) * MV^-1 */
        for (int k = 0; k < 4; ++k) {
            float t = MVinv.m[0][k] * 0.0f;
            t = fma1(MVinv.m[1][k], 0.0f, t);
            t = fma1(MVinv.m[2][k], 0.0f, t);
            eye_obj.v[k] = fma1(MVinv.m[3][k], 1.0f, t);
        }
        const Vec4 ldir_obj = rows_dot(MV, light_view);

        if (first_draw) {
            first_draw = false;
            /* First draw: prologue: RSX state + tex0 + VP pre-uniforms + VP ucode +
             * secondary VRAM FC upload + FP samplers + FP bind + VFmt CALL +
             * vertex stream + Proj + MV/World/MVP + RT/viewport + draw */
            emit_rsx_state_block(rsx, rsx_st0.data());

            /* Tex0 bind */
            emit_tex_record(rsx, 0, pi.tex0_words);
            cur_tex0_ea = pi.tex0_ea;

            /* VP uniforms emitted before VP ucode: 0x1D3, 0x1D1, 0x1D2, 0x100 */
            rsx.vp_vec4(vp0.uniforms[0].reg, eye_obj);
            rsx.vp_vec4(vp0.uniforms[1].reg, fog_vec);
            rsx.vp_vec4(vp0.uniforms[2].reg, ldir_obj);
            rsx.vp_mat4(vp0.uniforms[3].reg, Shadow_T);

            /* VP microcode: one reservation, eight instructions per 0x0B80 */
            if (rsx.reserve(((vp0.ucode_insns >> 1) & ~3u) + vp0.ucode_insns * 16u + 12u)) {
                rsx.hdr(0x1E9Cu, 1);
                rsx.w(vp0.start);
                for (size_t off = 0; off < vp0.ucode_words.size(); off += 32) {
                    uint32_t chunk = (uint32_t)std::min<size_t>(32, vp0.ucode_words.size() - off);
                    rsx.hdr(0x0B80u, chunk);
                    for (uint32_t k = 0; k < chunk; ++k) rsx.w(vp0.ucode_words[off + k]);
                }
            }
            if (rsx.reserve(28u + vp0.const_count * 24u)) {
                rsx.hdr(0x1EA0u, 1); rsx.w(vp0.start);
                rsx.hdr(0x1FF0u, 2); rsx.w(vp0.reg_1ff0_a); rsx.w(vp0.reg_1ff0_b);
                rsx.hdr(0x1EF8u, 1); rsx.w(vp0.reg_1ef8);
                if (vp0.const_count) {
                    rsx.hdr(0x1EFCu, 5); rsx.w(vp0.const_reg);
                    for (int k = 0; k < 4; ++k) rsx.w(vp0.static_consts[k]);
                }
            }

            /* Allocate secondary 0x1000-byte slab for VRAM FC patchup (tag 8) */
            if (!rsx.alloc_secondary(0x1000u, &sec_slab_ea))
                return finish_with(W6Status::kErrorAllocatorFailed);

            uint32_t sec_jmp = 0, ret_jmp = 0;
            if (!io.jump_word(sec_slab_ea, &sec_jmp)) return finish_with(W6Status::kErrorEffectSinkFailed);
            if (!rsx.reserve(4)) return finish_with(W6Status::kErrorAllocatorFailed);
            rsx.w(sec_jmp);
            if (!io.jump_word(rsx.current_write_ea(), &ret_jmp)) return finish_with(W6Status::kErrorEffectSinkFailed);

            /* Fragment-constant patches, published just before the last primary PUT */
            auto push_sec = [&](uint32_t w) {
                wr_be32(sec_buf + sec_used, w);
                sec_used += 4;
                stats.rsx_secondary_words++;
            };
            auto emit_sec_cmd = [&](uint32_t m, const uint32_t* args, uint32_t cnt) {
                push_sec((cnt << 18) | (m & 0xFFFCu));
                for (uint32_t k = 0; k < cnt; ++k) push_sec(args[k]);
            };
            uint32_t feed2[2] = { 0xFEED0000u, 0xFEED0000u };
            emit_sec_cmd(0x6184u, feed2, 2);
            emit_sec_cmd(0x630Cu, &fp0.vram_fc_base, 1);
            uint32_t a6300[2] = { 0x0000000Bu, 0x10001000u };
            emit_sec_cmd(0x6300u, a6300, 2);
            for (const auto& u : fp0.uniforms) {
                uint32_t a304[3] = { ((fp0.patches[u.reg] >> 8) << 16) | (fp0.patches[u.reg] & 0xFFu) * 4u, 0x00010004u, 0x00010004u };
                emit_sec_cmd(0xA304u, a304, 3);
                uint32_t vals[4];
                resolve_fp_uniform(u.semantic, cam_raw, mat_rgb, Vinv, vals);
                for (auto& v : vals) v = hw_swap32(v);
                emit_sec_cmd(0xA400u, vals, 4);
            }
            push_sec(ret_jmp);

            /* Scene samplers: shadow map (camera record), environment (second record) */
            for (const auto& smp : fp0.samplers) {
                const uint8_t* r = smp.semantic == 0x67u ? cam_raw + 0x854 : st_raw + 0x80;
                uint32_t t[13];
                for (int k = 0; k < 13; ++k) t[k] = rd_be32(r + k * 4);
                emit_tex_record(rsx, smp.unit, t);
            }

            /* FP bind + attrib mask */
            if (rsx.reserve(60)) {
                rsx.hdr(0x08E4u, 1); rsx.w(fp0.reg_08e4);
                rsx.hdr(0x1D60u, 1); rsx.w(fp0.reg_1d60);
                rsx.hdr(0x0B40u, 10);
                for (uint32_t k = 0; k < 10; ++k) rsx.w(((fp0.tex_2d >> k) & 1u) | (((fp0.tex_centroid >> k) & 1u) << 4));
            }
            rsx.cmd1(0x1FF8u, rd_be32(cam_raw + 0x850));
            rsx.cmd1(0x1DACu, 0u);

            /* VertexFormat CALL + vertex stream offsets */
            if (rsx.reserve(4)) rsx.w((vfmt0.call_rsx_off & 0x7FFFFFFFu) | 2u);
            for (const auto& a : vfmt0.attrs) {
                uint32_t off = pi.sub.vtx_rsx_off + a.byte_off;
                rsx.cmd1(0x1680u + uint32_t(a.rsx_slot) * 4u, off);
            }

            /* Instance 0 matrices: 0x024 (Proj), 0x00C (MV), 0x008 (World^-1), 0x004 (World), 0x000 (MVP) */
            rsx.vp_mat4(0x024u, P_T);
            rsx.vp_mat4(0x00Cu, MV_T);
            rsx.vp_mat4(0x008u, World_inv);
            rsx.vp_mat4(0x004u, World_T);
            rsx.vp_mat4(0x000u, MVP_T);

            /* RT + Viewport + Scissor */
            emit_rt_viewport_block(rsx, init_ls);
        } else {
            /* Subsequent instances: optional tex0 bind + 496-byte per-instance draw */
            if (pi.tex0_ea != cur_tex0_ea) {
                emit_tex_record(rsx, 0, pi.tex0_words);
                cur_tex0_ea = pi.tex0_ea;
            }

            rsx.vp_vec4(vp0.uniforms[0].reg, eye_obj);
            rsx.vp_vec4(vp0.uniforms[1].reg, fog_vec);
            rsx.vp_vec4(vp0.uniforms[2].reg, ldir_obj);
            rsx.vp_mat4(vp0.uniforms[3].reg, Shadow_T);

            rsx.cmd1(0x1DACu, 0u);
            for (const auto& a : vfmt0.attrs) {
                uint32_t off = pi.sub.vtx_rsx_off + a.byte_off;
                rsx.cmd1(0x1680u + uint32_t(a.rsx_slot) * 4u, off);
            }

            rsx.vp_mat4(0x00Cu, MV_T);
            rsx.vp_mat4(0x008u, World_inv);
            rsx.vp_mat4(0x004u, World_T);
            rsx.vp_mat4(0x000u, MVP_T);
        }

        /* Indexed draw of one batch (up to 256 indices): one reservation */
        if (rsx.reserve(36)) {
            rsx.hdr(0x181Cu, 2);
            rsx.w(pi.sub.idx_rsx_off & 0x7FFFFFFFu);
            rsx.w(0x10u | (pi.sub.idx_rsx_off >> 31));
            rsx.hdr(0x1808u, 1);
            rsx.w(5u);
            rsx.w(0x40040000u | 0x1824u);
            rsx.w((pi.sub.idx_count - 1u) << 24);
            rsx.hdr(0x1808u, 1);
            rsx.w(0u);
        }
        stats.instances_drawn++;
    }

    if (sec_used) {
        const uint32_t n = (sec_used + 15u) & ~15u; /* JMP included */
        if (!sink.put_bytes(sec_slab_ea, sec_tag, sec_buf, n))
            return finish_with(W6Status::kErrorEffectSinkFailed);
        stats.secondary_puts++;
    }

    /* Epilogue: reset all 16 vertex attribute formats */
    for (uint32_t k = 0; k < 16; ++k)
        rsx.cmd1(0x1740u + k * 4u, 2u);

    if (!rsx.finish(jump_patch_ea))
        return finish_with(W6Status::kErrorEffectSinkFailed);

    return finish_with(W6Status::kOk);
}
