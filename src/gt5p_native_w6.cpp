#include "gt5p_native_w6.h"

#include "spu_context.h"
#include "spu_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <vector>

const char* gt5p_native_w6_status_str(W6Status st) {
    switch (st) {
        case W6Status::kOk:                        return "OK";
        case W6Status::kDeclinedNotMdl3:           return "DECLINED_NOT_MDL3";
        case W6Status::kDeclinedModelTables:       return "DECLINED_MODEL_TABLES";
        case W6Status::kDeclinedContext:           return "DECLINED_CONTEXT";
        case W6Status::kDeclinedResources:         return "DECLINED_RESOURCES";
        case W6Status::kDeclinedPassHeader:        return "DECLINED_PASS_HEADER";
        case W6Status::kDeclinedInstanceChain:     return "DECLINED_INSTANCE_CHAIN";
        case W6Status::kDeclinedCamera:            return "DECLINED_CAMERA";
        case W6Status::kDeclinedNode:              return "DECLINED_NODE";
        case W6Status::kDeclinedSubmesh:           return "DECLINED_SUBMESH";
        case W6Status::kDeclinedMaterial:          return "DECLINED_MATERIAL";
        case W6Status::kDeclinedProgram:           return "DECLINED_PROGRAM";
        case W6Status::kDeclinedGuestReadFailed:   return "DECLINED_GUEST_READ_FAILED";
        case W6Status::kDeclinedAlias:             return "DECLINED_OUTPUT_ALIASES_INPUT";
        case W6Status::kDeclinedAllocatorRoom:     return "DECLINED_ALLOCATOR_ROOM";
        case W6Status::kErrorAllocatorFailed:      return "ERROR_ALLOCATOR_FAILED";
        case W6Status::kErrorInputChanged:         return "ERROR_INPUT_CHANGED";
        case W6Status::kErrorEffectSinkFailed:     return "ERROR_EFFECT_SINK_FAILED";
        case W6Status::kDeclinedModelSignature:    return "DECLINED_MODEL_SIGNATURE";
        case W6Status::kDeclinedModelRelocation:   return "DECLINED_MODEL_RELOCATION";
        case W6Status::kDeclinedModelOptionalTables: return "DECLINED_MODEL_OPTIONAL_TABLES";
        case W6Status::kDeclinedModelTableLayout:  return "DECLINED_MODEL_TABLE_LAYOUT";
        case W6Status::kDeclinedModelExpressionShape: return "DECLINED_MODEL_EXPRESSION_SHAPE";
        case W6Status::kDeclinedModelExpressionProgram: return "DECLINED_MODEL_EXPRESSION_PROGRAM";
        case W6Status::kDeclinedModelPointers:     return "DECLINED_MODEL_POINTERS";
        case W6Status::kErrorLateInputUnsupported: return "ERROR_LATE_INPUT_UNSUPPORTED";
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
 * Checked guest reads, and the footprint for the alias check. No deduplication: equal repeated reads in fixtures do
 * not prove the records are immutable.
 * -------------------------------------------------------------------------- */
struct InputRange { uint32_t lo, hi; };

class CheckedGuestMem {
public:
    CheckedGuestMem(W6GuestMem& mem, W6CompileStats& stats, std::vector<InputRange>& foot)
        : mem_(mem), stats_(stats), foot_(foot) {}

    bool read(uint32_t ea, void* dst, uint32_t size) {
        if (!raw(ea, dst, size)) return false;
        foot_.push_back({ea, ea + size});
        return true;
    }
    bool raw(uint32_t ea, void* dst, uint32_t size) {
        if (ea + size < ea || !mem_.read(ea, dst, size)) return false;
        stats_.guest_reads++;
        stats_.guest_read_bytes += size;
        return true;
    }

private:
    W6GuestMem& mem_;
    W6CompileStats& stats_;
    std::vector<InputRange>& foot_;
};

/* --------------------------------------------------------------------------
 * Typed MDL3 / Variant-A descriptors
 * -------------------------------------------------------------------------- */
struct Mdl3Tables {
    enum class ExprKind { kSceneScale, kMaterialColour, kNegate, kAdd, kSubtract, kMultiply };
    struct ExprOp { ExprKind kind; };
    std::vector<ExprOp> expression;
    uint32_t self_ea = 0;
    uint32_t node_table_ea = 0;
    uint32_t submesh_table_ea = 0;
    uint32_t vfmt_table_ea = 0;
    uint32_t mat_table_ea = 0;
    uint32_t spass_table_ea = 0;
    uint32_t tex_table_ea = 0;
    uint32_t state_table_ea = 0;
    uint32_t node_count = 0;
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
    uint32_t hdr_ea = 0;
    uint32_t start = 0; /* first microcode slot */
    uint32_t reg_1ff0_a = 0;
    uint32_t reg_1ff0_b = 0;
    uint32_t reg_1ef8 = 0;
    uint32_t const_count = 0;
    uint32_t const_reg = 0;
    std::vector<uint8_t>  raw;           /* the record as the body keeps it in local store */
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
    uint32_t hdr_ea = 0;
    uint8_t  raw[32]{};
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
 * The body's local-store state this operation shares with the lifted init and
 * finish: GCM context at 0x38000 {begin, end, current}, stream record at 0x39BF0
 * {first EA, EA, room, buffer}, tags and masks at 0x39C00, IO-table software
 * cache at 0x39C80, and the lock-line buffer at 0x80.
 * -------------------------------------------------------------------------- */
struct Ls {
    uint8_t* b;
    uint32_t r(uint32_t a) const { return rd_be32(b + a); }
    void w(uint32_t a, uint32_t v) { wr_be32(b + a, v); }
};

/* The MFC tag channel keeps its last value. Lock-line commands do not use it, and
 * neither the hardware nor the runtime looks at it there, but it is modelled so
 * the whole command state can be compared: reads the body issues and this code
 * does not need are noted with touch(). */
class Mfc {
public:
    Mfc(W6GuestMem& mem, W6EffectSink& sink, W6CompileStats& st, uint32_t latch)
        : mem_(mem), sink_(sink), st_(st), tag_(latch) {}
    bool read(uint32_t ea, void* dst, uint32_t n, uint32_t tag) {
        tag_ = tag;
        st_.guest_reads++;
        st_.guest_read_bytes += n;
        return mem_.read(ea, dst, n);
    }
    void touch(uint32_t tag) { tag_ = tag; }
    bool put(uint32_t lsa, uint32_t ea, uint32_t n, uint32_t tag) {
        tag_ = tag;
        return sink_.put(lsa, ea, n, tag);
    }
    bool getllar(uint32_t lsa, uint32_t ea) { return sink_.getllar(lsa, ea, tag_); }
    int putllc(uint32_t lsa, uint32_t ea) { return sink_.putllc(lsa, ea, tag_); }
    uint32_t latch() const { return tag_; }

private:
    W6GuestMem& mem_;
    W6EffectSink& sink_;
    W6CompileStats& st_;
    uint32_t tag_;
};

/* EA -> RSX IO through the guest's table (one halfword per MiB), with the body's
 * own 8-set, 4-way line cache; the oldest way is refilled. */
class IoTable {
public:
    IoTable(Ls ls, Mfc& mfc) : ls_(ls), mfc_(mfc) {}

    /* One aligned word of guest memory through the same line cache. */
    bool word(uint32_t a, uint32_t* out) {
        uint32_t at;
        if (!lookup(a, &at)) return false;
        *out = ls_.r(at);
        return true;
    }

    bool jump_word(uint32_t ea, uint32_t* out) {
        uint32_t at;
        if (!lookup(ls_.r(0x39BD4) + (ea >> 20) * 2u, &at)) return false;
        const uint32_t e = rd_be16(ls_.b + at);
        const uint32_t io = (e & 0xF000u) ? 0xFFFFFFFFu : ((e << 20) | (ea & 0xFFFFFu));
        *out = (io & 0x7FFFFFFFu) | 0x20000000u;
        return true;
    }

private:
    bool lookup(uint32_t a, uint32_t* at) {
        const uint32_t set = (a >> 3) & 0x70u, tags = 0x39C80u + set, data = 0x39D00u + (set << 5);
        uint32_t t[4], way = 0;
        bool hit = false;
        for (int i = 0; i < 4; ++i) {
            t[i] = ls_.r(tags + i * 4);
            if ((t[i] & 0xFFFFFC00u) == (a & 0xFFFFFC00u)) { hit = true; way |= t[i] & 0x180u; }
        }
        uint32_t line = data + way;
        if (!hit) {
            line = data + (t[0] & 0x180u);
            if (!mfc_.getllar(line, a & ~127u)) return false;
            for (int i = 0; i < 3; ++i) ls_.w(tags + i * 4, t[i + 1] & ~1u);
            ls_.w(tags + 12, (a & 0xFFFFFC00u) | (t[0] & 0x1FEu)); /* the refilled way keeps its number */
        }
        *at = line + (a & 127u);
        return true;
    }

    Ls ls_;
    Mfc& mfc_;
};

/* --------------------------------------------------------------------------
 * RSX stream: two 2048-byte local buffers used in turn, 16 KiB slabs bumped
 * from the shared allocator line. A reservation that does not fit flushes the
 * 16-byte aligned part and carries the rest, or chains a new slab with a jump.
 *
 * Allocator line: top-down arenas {lo, hi} at +0 and {lo, hi} at +0x18 (the
 * second preferred when its hi is not 0). The free list is not used here.
 * -------------------------------------------------------------------------- */
class RsxStream {
public:
    static constexpr uint32_t kBuf = 2048, kSlab = 0x4000, kRing = 0x3AE00;

    RsxStream(Ls ls, IoTable& io, Mfc& mfc, W6CompileStats& stats)
        : ls_(ls), io_(io), mfc_(mfc), stats_(stats),
          begin_(ls.r(0x38000)), end_(ls.r(0x38004)), cur_(ls.r(0x38008)),
          ea_(ls.r(0x39BF4)), rem_(ls.r(0x39BF8)), idx_(ls.r(0x39BFC)), prim_tag_(ls.r(0x39C00)) {}

    uint32_t write_ea() const { return ea_ + (cur_ - begin_); }
    bool failed() const { return failed_; }

    void sync() {
        ls_.w(0x38000, begin_); ls_.w(0x38004, end_); ls_.w(0x38008, cur_);
        ls_.w(0x39BF4, ea_); ls_.w(0x39BF8, rem_); ls_.w(0x39BFC, idx_);
    }

    bool reserve(uint32_t bytes) {
        if (failed_) return false;
        if (cur_ + bytes <= end_) return true;
        const uint32_t used = cur_ - begin_;
        if (rem_ - used > bytes) {
            const uint32_t tail = used & 15u, off = used - tail;
            uint8_t carry[16];
            std::memcpy(carry, ls_.b + begin_ + off, 16);
            put(off);
            idx_ ^= 1u;
            begin_ = kRing + idx_ * kBuf;
            ea_ += off;
            rem_ -= off;
            std::memcpy(ls_.b + begin_, carry, 16);
            cur_ = begin_ + (tail & 12u);
            const uint32_t room = (int32_t)rem_ > 2047 ? kBuf : rem_;
            end_ = begin_ + (room & ~3u) - 4u;
            return !failed_;
        }
        uint32_t next = 0, jmp = 0;
        if (!bump(kSlab, &next) || !io_.jump_word(next, &jmp)) { failed_ = true; return false; }
        ls_.w(cur_, jmp);
        put((used + 19u) & ~15u);
        idx_ ^= 1u;
        begin_ = cur_ = kRing + idx_ * kBuf;
        ea_ = next;
        rem_ = kSlab;
        end_ = begin_ + kBuf - 4u;
        return !failed_;
    }

    void w(uint32_t v) { ls_.w(cur_, v); cur_ += 4; stats_.rsx_primary_words++; }
    void hdr(uint32_t method, uint32_t count) { w((count << 18) | method); }
    void cmd(uint32_t method, const uint32_t* args, uint32_t count) {
        if (!reserve(4u + count * 4u)) return;
        hdr(method, count);
        for (uint32_t i = 0; i < count; ++i) w(args[i]);
    }
    void cmd1(uint32_t method, uint32_t arg) { cmd(method, &arg, 1); }

    void vp_consts(uint32_t reg, const uint32_t* words, uint32_t n) {
        if (!reserve(n * 16u + 8u)) return; /* n < 8 */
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

    bool bump(uint32_t size, uint32_t* out_ea) {
        const uint32_t line_ea = ls_.r(0x39BCC);
        uint8_t* l = ls_.b + 0x80;
        for (;;) {
            if (!mfc_.getllar(0x80, line_ea)) { failed_ = true; return false; }
            uint32_t got = 0;
            const uint32_t hi2 = rd_be32(l + 0x1C), n2 = (hi2 - size) & ~15u;
            if (hi2 != 0 && rd_be32(l + 0x18) <= n2 && n2 != 0) {
                wr_be32(l + 0x1C, n2);
                got = n2;
            } else {
                const uint32_t n1 = (rd_be32(l + 4) - size) & ~15u;
                if (rd_be32(l) > n1 || n1 == 0) { failed_ = true; return false; }
                wr_be32(l + 4, n1);
                got = n1;
            }
            const int c = mfc_.putllc(0x80, line_ea);
            stats_.allocator_atomics++;
            if (c < 0) { failed_ = true; return false; }
            if (c > 0) { *out_ea = got; return true; }
        }
    }

private:
    void put(uint32_t n) {
        if (!mfc_.put(begin_, ea_, n, prim_tag_)) failed_ = true;
        stats_.primary_puts++;
    }

    Ls ls_;
    IoTable& io_;
    Mfc& mfc_;
    W6CompileStats& stats_;
    uint32_t begin_, end_, cur_, ea_, rem_, idx_, prim_tag_;
    bool failed_ = false;
};

/* --------------------------------------------------------------------------
 * Descriptor loaders (all checked; zero side effects)
 * -------------------------------------------------------------------------- */
/* The lifted init has relocated the header's own pointers to local store and kept
 * the difference (model LS - model EA) at 0x273C0. */
W6Status parse_mdl3(const uint8_t* ls, uint32_t mls, Mdl3Tables& out, uint32_t& gates) {
    const uint8_t* mh = ls + mls;
    gates = 0;
    if (rd_be32(mh + 0x0) != 0x4D444C33u || rd_be32(mh + 0xFC) != 0x73484453u) gates |= 1u;
    out.self_ea           = mls - rd_be32(ls + 0x273C0);
    if (rd_be32(mh + 0x8) != mls) gates |= 2u;
    out.node_table_ea     = rd_be32(mh + 0x30);
    out.submesh_table_ea  = rd_be32(mh + 0x38);
    out.vfmt_table_ea     = rd_be32(mh + 0x40);
    out.mat_table_ea      = rd_be32(mh + 0xEC);
    out.spass_table_ea    = rd_be32(mh + 0xF0);
    out.tex_table_ea      = rd_be32(mh + 0xF8);
    out.state_table_ea    = rd_be32(mh + 0xF4);
    out.node_count        = rd_be16(mh + 0x10);
    /* One material expression with the existing scene-scale dependency and
     * material-colour binding. The data program is compiled to typed operations,
     * not SPU instructions (AF00/B174, operands B328/B4CC, arithmetic BA34/BB5C).
     * Its tables sit in the first 512 header bytes delivered by the model DMA. */
    auto h = [mh](uint32_t o) { return rd_be32(mh + o); };
    /* These are recognizer restrictions, not assertions that all nonzero tables
     * are animation or that rejected jobs execute the expression evaluator. */
    if (h(0x20) != 0 || h(0x24) != 0 || h(0x78) != 0 || h(0x7C) != 0) gates |= 4u;
    if (h(0x44) != mls + 0xE4u || h(0x4C) != mls + 0xFCu || h(0x104) != mls + 0xFCu) gates |= 8u;
    if (h(0x12C) != 0x00010003u || h(0x130) != 0x00030000u ||
        h(0x134) != mls + 0x160u || h(0x13C) != mls + 0x18Cu ||
        h(0x160) != 0x00010001u || h(0x168) != mls + 0x170u || rd_be16(mh + 0x170) != 3u ||
        rd_be16(mh + 0x172) < 6u || rd_be16(mh + 0x172) > 8u ||
        h(0x174) != mls + 0x180u || h(0x178) != mls + 0x188u) gates |= 16u;
    /* Dependencies are a separate list, not trailing expression instructions. */
    bool expr_ok = h(0x188) == 0x0001002Cu;
    uint32_t depth = 0, operands = 0;
    const uint32_t code_bytes = rd_be16(mh + 0x172);
    out.expression.clear();
    if (code_bytes < 6u || code_bytes > 8u) expr_ok = false;
    else for (uint32_t pc = 0; pc < code_bytes && expr_ok;) {
        const uint8_t op = mh[0x180u + pc++];
        if (op == 0) { expr_ok = pc == code_bytes && depth == 1u && operands == 2u; break; }
        using K = Mdl3Tables::ExprKind;
        K kind;
        switch (op) {
            case 0x85: /* xyz scene semantic 0x2C, before the material value */
                if (pc == code_bytes || mh[0x180u + pc++] != 0x2Cu || operands != 0u) { expr_ok = false; continue; }
                kind = K::kSceneScale; ++depth; ++operands; break;
            case 0x86: /* xyz material constant 0 */
                if (pc == code_bytes || mh[0x180u + pc++] != 0u || operands != 1u) { expr_ok = false; continue; }
                kind = K::kMaterialColour; ++depth; ++operands; break;
            case 0x90:
                if (depth == 0u) { expr_ok = false; continue; }
                kind = K::kNegate; break;
            case 0x91: case 0x92: case 0x93:
                if (depth != 2u) { expr_ok = false; continue; }
                --depth;
                kind = op == 0x91 ? K::kAdd : op == 0x92 ? K::kSubtract : K::kMultiply;
                break;
            default: expr_ok = false; continue;
        }
        out.expression.push_back({kind});
        /* A declared program must terminate explicitly. */
        if (pc == code_bytes) expr_ok = false;
    }
    if (!expr_ok) gates |= 32u;
    if (!(out.self_ea != 0 && (out.self_ea & 15u) == 0 && out.node_table_ea != 0 && out.submesh_table_ea != 0 &&
           out.vfmt_table_ea != 0 && out.mat_table_ea != 0 && out.spass_table_ea != 0 &&
           out.tex_table_ea != 0 && out.state_table_ea != 0)) gates |= 64u;
    for (uint32_t i = 0; i < 7; ++i)
        if (gates & (1u << i)) return static_cast<W6Status>(static_cast<int>(W6Status::kDeclinedModelSignature) + i);
    return W6Status::kOk;
}

bool load_vp_code(CheckedGuestMem& cmem, uint32_t hdr_ea, VpDesc& out) {
    out.hdr_ea = hdr_ea;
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

    out.raw.assign(hdr_raw, hdr_raw + 32);
    out.raw.insert(out.raw.end(), blob.begin(), blob.end());
    out.static_consts.resize(out.const_count * 4u);
    for (uint32_t i = 0; i < out.const_count * 4u; ++i)
        out.static_consts[i] = rd_be32(blob.data() + i * 4u);

    out.ucode_words.resize(out.ucode_insns * 4u);
    uint32_t ucode_off = out.const_count * 16u;
    for (uint32_t i = 0; i < out.ucode_insns * 4u; ++i)
        out.ucode_words[i] = rd_be32(blob.data() + ucode_off + i * 4u);
    return true;
}

bool load_vp_desc(CheckedGuestMem& cmem, uint32_t vp_ea, VpDesc& out) {
    uint8_t vp_raw[48];
    if (!cmem.read(vp_ea, vp_raw, 48)) return false;
    out.vp_ea = vp_ea;
    uint32_t hdr_ea = rd_be32(vp_raw + 0x00);
    uint16_t ucount = rd_be16(vp_raw + 0x0C);
    uint32_t u_ea   = rd_be32(vp_raw + 0x18);
    if (hdr_ea == 0 || ucount == 0 || ucount > 32 || u_ea == 0) return false;
    if (!load_vp_code(cmem, hdr_ea, out)) return false;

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
    out.hdr_ea = rd_be32(fp_raw + 0x08);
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

/* The expression evaluator's stack holds packed scalars. Each operand copies
 * four words but advances by three; binary arithmetic changes three words only.
 * Keeping the fourth word is necessary for byte-exact fragment-constant PUTs. */
void evaluate_material_expression(const Mdl3Tables& mdl, const uint8_t cam[2784],
                                  const uint8_t mat_rgb[16], uint32_t out[4]) {
    uint32_t stack[8]{};
    uint32_t top = 0;
    using K = Mdl3Tables::ExprKind;
    for (const auto& op : mdl.expression) {
        if (op.kind == K::kSceneScale || op.kind == K::kMaterialColour) {
            const uint8_t* p = op.kind == K::kSceneScale ? cam + 0x30 : mat_rgb;
            for (uint32_t i = 0; i < 4; ++i) stack[top + i] = rd_be32(p + i * 4u);
            top += 3;
        } else if (op.kind == K::kNegate) {
            for (uint32_t i = top - 3u; i < top; ++i) stack[i] ^= 0x80000000u;
        } else {
            top -= 3;
            for (uint32_t i = 0; i < 3; ++i) {
                float a, b;
                std::memcpy(&a, &stack[top - 3u + i], 4);
                std::memcpy(&b, &stack[top + i], 4);
                const float v = op.kind == K::kAdd ? a + b : op.kind == K::kSubtract ? a - b : a * b;
                stack[top - 3u + i] = f32_bits(v);
            }
        }
    }
    std::memcpy(out, stack, 16);
}

bool resolve_fp_uniform(uint32_t sem, const uint8_t cam[2784],
                        const uint32_t material_value[4], const Mat4& Vinv, uint32_t out_w[4]) {
    switch (sem) {
        case 0xFFFFu:
            std::memcpy(out_w, material_value, 16);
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
void emit_rsx_state_block(RsxStream& rsx, const uint8_t st[160]) {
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
void emit_rt_viewport_block(RsxStream& rsx, const uint8_t* ls, uint32_t groups) {
    auto f = [ls](uint32_t o) { return rd_be32(ls + o); };
    const uint32_t wh_x = f(0x38488) << 16, wh_y = f(0x3848C) << 16;
    const uint32_t xy = f(0x38518), wh = f(0x3851C); /* viewport, also the scissor: {x,y}, {w,h} */
    const uint32_t view[2] = { (wh & 0xFFFF0000u) | (xy >> 16), (wh << 16) | (xy & 0xFFFFu) };
    const uint32_t surf = (f(0x384C8) << 12) | 0x0100u | f(0x384C4) | f(0x384C0);
    if ((groups & 0x10u) && rsx.reserve(120)) {
        auto h1 = [&rsx](uint32_t m, uint32_t v) { rsx.hdr(m, 1); rsx.w(v); };
        rsx.hdr(0x0200u, 8);
        for (uint32_t v : { wh_x, wh_y, surf, f(0x384A8), f(0x38498), f(0x384B8), f(0x3849C), f(0x384AC) }) rsx.w(v);
        h1(0x022Cu, f(0x384BC));
        rsx.hdr(0x0280u, 4);
        for (uint32_t v : { f(0x384B0), f(0x384B4), f(0x384A0), f(0x384A4) }) rsx.w(v);
        h1(0x02B8u, 0u);
        h1(0x1D88u, 0x00001000u | f(0x3848C));
        rsx.hdr(0x0194u, 2); rsx.w(0xFEED0000u); rsx.w(0xFEED0000u);
        h1(0x018Cu, 0xFEED0000u);
        rsx.hdr(0x01B4u, 2); rsx.w(0xFEED0000u); rsx.w(0xFEED0000u);
        h1(0x0220u, f(0x384D0) & 0xFFFFu);
    }
    if (groups & 8u) rsx.cmd1(0x1D7Cu, (f(0x384D0) & 0xFFFF0000u) | (f(0x384C8) != 0 ? 1u : 0u));
    if ((groups & 2u) && rsx.reserve(60)) {
        rsx.hdr(0x0A00u, 2); rsx.w(view[0]); rsx.w(view[1]);
        rsx.hdr(0x0394u, 2); rsx.w(f(0x38510)); rsx.w(f(0x38514));
        rsx.hdr(0x0A20u, 8);
        for (uint32_t v : { f(0x384F0), f(0x384F4), f(0x384F8), f(0x384FC),
                            f(0x384E0), f(0x384E4), f(0x384E8), f(0x384EC) }) rsx.w(v);
    }
    if (groups & 4u) rsx.cmd(0x08C0u, view, 2);
}

/* Texture bind from a 52-byte record {hdr, 8 words, hdr, control3, 2 words}. */
void emit_tex_record(RsxStream& rsx, uint8_t unit, const uint32_t w[13]) {
    if (!rsx.reserve(13 * 4)) return;
    rsx.hdr(0x1A00u + uint32_t(unit) * 0x20u, 8);
    for (int i = 1; i < 9; ++i) rsx.w(w[i]);
    rsx.hdr(0x1840u + uint32_t(unit) * 4u, 1);
    for (int i = 10; i < 13; ++i) rsx.w(w[i]);
}

/* Vertex program */
void emit_vp(RsxStream& rsx, const VpDesc& vp) {
    /* One reservation, eight instructions per 0x0B80 */
    if (rsx.reserve(((vp.ucode_insns >> 1) & ~3u) + vp.ucode_insns * 16u + 12u)) {
        rsx.hdr(0x1E9Cu, 1);
        rsx.w(vp.start);
        for (size_t o = 0; o < vp.ucode_words.size(); o += 32) {
            const uint32_t chunk = (uint32_t)std::min<size_t>(32, vp.ucode_words.size() - o);
            rsx.hdr(0x0B80u, chunk);
            for (uint32_t k = 0; k < chunk; ++k) rsx.w(vp.ucode_words[o + k]);
        }
    }
    if (rsx.reserve(28u + vp.const_count * 24u)) {
        rsx.hdr(0x1EA0u, 1); rsx.w(vp.start);
        rsx.hdr(0x1FF0u, 2); rsx.w(vp.reg_1ff0_a); rsx.w(vp.reg_1ff0_b);
        rsx.hdr(0x1EF8u, 1); rsx.w(vp.reg_1ef8);
        if (vp.const_count) {
            rsx.hdr(0x1EFCu, 5); rsx.w(vp.const_reg);
            for (int k = 0; k < 4; ++k) rsx.w(vp.static_consts[k]);
        }
    }
}

void emit_fp(RsxStream& rsx, const FpDesc& fp) {
    if (rsx.reserve(60)) {
        rsx.hdr(0x08E4u, 1); rsx.w(fp.reg_08e4);
        rsx.hdr(0x1D60u, 1); rsx.w(fp.reg_1d60);
        rsx.hdr(0x0B40u, 10);
        for (uint32_t k = 0; k < 10; ++k) rsx.w(((fp.tex_2d >> k) & 1u) | (((fp.tex_centroid >> k) & 1u) << 4));
    }
}

/* Unindexed triangles from vertex 0 (a submesh without indices) */
void emit_arrays(RsxStream& rsx, uint32_t count) {
    if (count == 0) return;
    const uint32_t n = (count + 255u) >> 8;
    if (!rsx.reserve((n + 9u) * 4u)) return;
    rsx.w(0x400C1714u);
    for (int k = 0; k < 3; ++k) rsx.w(0u);
    rsx.hdr(0x1808u, 1);
    rsx.w(5u);
    rsx.w(0x40000000u | (n << 18) | 0x1814u);
    for (uint32_t k = 0; k < n; ++k)
        rsx.w(((std::min(count - k * 256u, 256u) - 1u) << 24) | (k * 256u));
    rsx.hdr(0x1808u, 1);
    rsx.w(0u);
}

/* Indexed triangles, one 0x1824 word per 256 indices */
void emit_draw(RsxStream& rsx, uint32_t idx_rsx_off, uint32_t idx_count) {
    const uint32_t n = (idx_count + 255u) >> 8;
    if (!rsx.reserve((n + 8u) * 4u)) return;
    rsx.hdr(0x181Cu, 2);
    rsx.w(idx_rsx_off & 0x7FFFFFFFu);
    rsx.w(0x10u | (idx_rsx_off >> 31));
    rsx.hdr(0x1808u, 1);
    rsx.w(5u);
    rsx.w(0x40000000u | (n << 18) | 0x1824u);
    for (uint32_t k = 0; k < n; ++k)
        rsx.w(((std::min(idx_count - k * 256u, 256u) - 1u) << 24) | (k * 256u));
    rsx.hdr(0x1808u, 1);
    rsx.w(0u);
}

/* Standard headers, and byte 9 (mip levels) not 0: the body binds a default
 * texture in place of a record whose byte 9 is 0. */
bool tex_record_ok(const uint8_t* r) {
    return rd_be32(r) == 0x00201A00u && rd_be32(r + 36) == 0x00041840u && r[9] != 0;
}

/* Opaque-pass state this compiler reproduces; the body normalises others. */
bool rsx_state_supported(const uint8_t st[160]) {
    auto f = [st](uint32_t o) { return rd_be32(st + o); };
    return f(0x04) == 0 && f(0x0C) == 0 && f(0x10) == 0 && f(0x18) == 0 && f(0x1C) == 0 && f(0x28) == 0 &&
           f(0x84) == 1 && f(0x88) == 1 && f(0x90) == 1 && f(0x98) == 0xFFFF0000u;
}

/* Surface formats 11 and 12: the body sends the alpha reference as a half float. */
bool half_float_surface(const uint8_t* ls) { return rd_be32(ls + 0x384C0) - 11u <= 1u; }

/* The pass context (GL-style state, 0x1C00 bytes at 0x38000) is the job's first
 * input DMA; the lifted init has relocated its matrix-stack pointers to local
 * store. Supported: surface 7 bound as the whole target, every dirty group set,
 * and the one matrix binding set measured for this pass. */
bool context_supported(const uint8_t* ls) {
    auto f = [ls](uint32_t o) { return rd_be32(ls + o); };
    const uint32_t w = f(0x38488), h = f(0x3848C);
    if (w == 0 || w > 4096 || h == 0 || h > 4096 || f(0x38480) || f(0x38484) || f(0x38490) || f(0x38494) ||
        half_float_surface(ls) || f(0x38508) != w || f(0x3850C) != h || f(0x38518) || f(0x3851C) != ((w << 16) | h) ||
        f(0x38550) || f(0x38554) != w || f(0x38558) != (h << 16) || f(0x3855C) ||
        f(0x38520) != 7u || f(0x384CC) || f(0x384D0) != 0xFFFF0001u || f(0x384C8) > 15u || f(0x38010) != 0x1Fu)
        return false;
    for (uint32_t o = 0x38498; o < 0x384C0; o += 4)
        if (f(o) & 0x80000000u) return false;
    return f(0x39A40) == 0 && f(0x39A44) == 0x39A48u && f(0x39A48) == 0x388C0u && f(0x39A4C) == 0x388C0u &&
           f(0x39A58) == 0x390C0u && f(0x39A5C) == 0x390C0u &&
           f(0x39A88) == 0x1FF31FF3u && f(0x39A8C) == 0x1FFE1FB0u &&
           f(0x39A90) == 0x0CB10CB1u && f(0x39A94) == 0x0CB10CB0u &&
           f(0x39B00) == 0x1F7B1FFBu && f(0x39B04) == 0x1FFB1F68u && f(0x39B08) == 0x00000209u &&
           f(0x39B0C) == 0x04073700u && f(0x39B10) == 0x06000000u && f(0x39B14) == 0x00010000u;
}

/* Resources the lifted init took: tags from the manager, no secondary buffer or
 * secondary DMA outstanding, stream at the start of a buffer pair. */
bool resources_supported(const uint8_t* ls) {
    auto f = [ls](uint32_t o) { return rd_be32(ls + o); };
    const uint32_t begin = f(0x38000), end = f(0x38004), cur = f(0x38008);
    return f(0x39C00) < 32u && f(0x39C24) < 32u && f(0x273A0) < 32u && f(0x39C1C) == 0 && f(0x39C20) == 0 &&
           f(0x39BE8) == 0 && f(0x39BEC) == 0 && f(0x39BFC) < 2u && begin == 0x3AE00u + f(0x39BFC) * 2048u &&
           cur >= begin && cur <= end && end <= begin + 2044u && ((cur | end) & 3u) == 0 &&
           f(0x39BF4) != 0 && (f(0x39BF4) & 15u) == 0 && f(0x39BF8) >= 64u && f(0x39BF8) <= 0x4000u &&
           (f(0x39BF8) & 15u) == 0 && f(0x39BCC) != 0 && (f(0x39BCC) & 127u) == 0 && f(0x39BD4) != 0 &&
           f(0x39BDC) != 0 && (f(0x39BDC) & 3u) == 0;
}

/* Second shape: a list of node indices drawn with one model matrix into a depth
 * surface (shadow map). One state record and one program pair for the pass, no
 * fragment constants, one alpha-test texture per submesh. */
struct ListDraw {
    uint32_t vfmt_ea = 0, call_rsx_off = 0;
    uint32_t vtx_rsx_off = 0, idx_rsx_off = 0, idx_count = 0, vtx_count = 0;
    uint8_t  attr_n = 0;
    VAttrSlot attrs[16]{};
    uint8_t  vf[0x78]{};     /* the vertex format record */
    bool     opaque = false; /* material bit 15: the pass's own depth program, no texture */
    uint32_t coverage = 0;   /* material bit 14 */
    uint32_t mat_ea = 0;
    uint8_t  mat[52]{};      /* as recognised; what is drawn comes from the body's own read of it */
    uint32_t tex_ea = 0;
};

struct ListNode {
    bool     skipped = false; /* not this level of detail, or outside the view */
    bool     tail_read = false; /* the program is refilled after its last submesh */
    uint32_t ea = 0;
    uint8_t  raw[48]{};
    uint32_t prog_ea = 0;
    std::vector<uint8_t> prog; /* what the body's program window has held, by program offset */
    std::vector<struct ListVisit> visits;
};

/* One submesh operation of a node program. The record is read again where the body reads it. */
struct ListVisit {
    uint32_t submesh = 0;
    bool     select = false; /* a program select came before: the body forgets the shader pass it has bound */
    bool     drawn = false;
    uint32_t window = 0, next = 0; /* program offsets: the window's start, and past this operation's operands */
    uint8_t  rec[48]{};      /* as recognised */
    ListDraw draw;
};

struct Plan {
    bool list_pass = false, cull_off = false;
    Mat4 mvp{}; /* list pass: the one model-view-projection */
    uint32_t list_ea = 0;
    uint8_t  rec[96]{};          /* list record */
    std::vector<uint32_t> list;  /* node indices, as recognised */
    std::vector<ListNode> nodes; /* by node index */
    std::vector<uint8_t> node_seen;
    uint32_t spass_ea = 0, state_ea = 0;
    uint8_t  spass[40]{};
    bool have_depth = false;
    uint32_t depth_tab_ea = 0;   /* {vertex program, fragment program} of the opaque draws */
    VpDesc depth_vp;
    FpDesc depth_fp;
    uint8_t ph[176];
    uint8_t cam[2784];
    uint8_t st[1280];
    uint8_t mat_rgb[16];
    uint32_t material_value[4];
    uint8_t state[160];
    bool have_state = false;
    uint32_t model_gate_mask = 0;
    uint32_t vfmt_ea = 0;
    Mdl3Tables mdl;
    VpDesc vp;
    FpDesc fp;
    VFmtDesc vfmt;
    std::vector<PreparedInstance> items;
    struct Block { uint32_t ea; uint32_t first; uint8_t bytes[256]; };
    std::vector<Block> blocks;
    std::vector<InputRange> inputs; /* everything read, for the alias check */
};

/* Asset records of one node, checked and loaded (the same for all its instances). */
W6Status prepare_node(CheckedGuestMem& cm, const Mdl3Tables& mdl, Plan& pl, PreparedInstance& pi) {
        /* Node (48 B) */
        pi.node.ea = mdl.node_table_ea + uint32_t(pi.inst.node_idx) * 48u;
        uint8_t node_raw[48];
        if (!cm.read(pi.node.ea, node_raw, 48))
            return (W6Status::kDeclinedGuestReadFailed);
        pi.node.obb_ea       = rd_be32(node_raw + 0x14);
        pi.node.draw_list_ea = rd_be32(node_raw + 0x18);
        /* Node flags: 8 and 16 skip it, 0x1000 changes the pre-draw state path;
         * 0xF000 of the low nibble's neighbours reach the draw (bit 12). */
        pi.node.obb_count = node_raw[0x13];
        pi.node.flags = rd_be16(node_raw + 0x2E);
        if (pi.node.draw_list_ea == 0 || (pi.node.flags & 0x1018u) ||
            rd_be32(node_raw + 0x1C) > 16u || pi.node.obb_count > 8u)
            return (W6Status::kDeclinedNode);
        if (pi.node.obb_count) {
            if (!cm.read(pi.node.obb_ea, pi.node.obb, pi.node.obb_count * 12u))
                return (W6Status::kDeclinedGuestReadFailed);
        }

        uint8_t dl_raw[16];
        if (!cm.read(pi.node.draw_list_ea, dl_raw, 16))
            return (W6Status::kDeclinedGuestReadFailed);
        /* Byte-coded node program: 0x3B <submesh u8> <technique u8>, then 0x00 = end.
         * Any other program (other techniques, state, several submeshes) is declined. */
        if (dl_raw[0] != 0x3Bu || dl_raw[2] != 0x00u || dl_raw[3] != 0x00u)
            return (W6Status::kDeclinedNode);
        pi.node.submesh_idx = dl_raw[1];

        /* Submesh (48 B) */
        uint32_t sub_ea = mdl.submesh_table_ea + uint32_t(pi.node.submesh_idx) * 48u;
        uint8_t sub_raw[48];
        if (!cm.read(sub_ea, sub_raw, 48))
            return (W6Status::kDeclinedGuestReadFailed);
        if (rd_be16(sub_raw) != 0x1045u || rd_be32(sub_raw + 0x0C) == 0 || rd_be32(sub_raw + 0x2C) != 0 ||
             rd_be16(sub_raw + 0x22) != 0xFFFFu)
            return (W6Status::kDeclinedSubmesh);
        pi.sub.fvf_idx     = rd_be16(sub_raw + 0x02);
        pi.sub.mat_idx     = rd_be16(sub_raw + 0x04);
        pi.sub.vtx_count   = rd_be32(sub_raw + 0x08);
        pi.sub.vtx_rsx_off = rd_be32(sub_raw + 0x10);
        pi.sub.idx_count   = rd_be32(sub_raw + 0x14);
        pi.sub.idx_rsx_off = rd_be32(sub_raw + 0x1C);
        pi.sub.box_count   = sub_raw[0x07];
        if (pi.sub.box_count > 8u)
            return (W6Status::kDeclinedSubmesh);
        if (pi.sub.box_count &&
            !cm.read(rd_be32(sub_raw + 0x28), pi.sub.box, pi.sub.box_count * 12u))
            return (W6Status::kDeclinedGuestReadFailed);
        if (pi.sub.idx_count == 0 || pi.sub.idx_count > 256 ||
            pi.sub.vtx_rsx_off == 0 || pi.sub.idx_rsx_off == 0)
            return (W6Status::kDeclinedSubmesh);

        /* VertexFormat */
        pi.vfmt_ea = mdl.vfmt_table_ea + uint32_t(pi.sub.fvf_idx) * 0x78u;
        if (pl.vfmt_ea != pi.vfmt_ea) {
            VFmtDesc vf{};
            if (!load_vfmt_desc(cm, pi.vfmt_ea, vf))
                return (W6Status::kDeclinedSubmesh);
            if (pl.vfmt_ea) return W6Status::kDeclinedMaterial; /* one format per pass */
            pl.vfmt_ea = pi.vfmt_ea;
            pl.vfmt = std::move(vf);
        }

        /* Material (52 B) -> shader pass (40 B) -> state record, VP/FP pair */
        pi.mat_ea = mdl.mat_table_ea + uint32_t(pi.sub.mat_idx) * 52u;
        uint8_t mat_raw[52];
        if (!cm.read(pi.mat_ea, mat_raw, 52))
            return (W6Status::kDeclinedGuestReadFailed);
        /* One texture, no parameter animation */
        bool one_tex = rd_be16(mat_raw + 6) == 0 && rd_be32(mat_raw + 8) == 0xC0010001u;
        for (int k = 0x12; k < 0x30; ++k) one_tex &= mat_raw[k] == 0xFF;
        if (!one_tex) return (W6Status::kDeclinedMaterial);
        const uint16_t spass_idx = rd_be16(mat_raw + 0x04);
        const uint16_t tex0_idx  = rd_be16(mat_raw + 0x10);

        pi.spass_ea = mdl.spass_table_ea + uint32_t(spass_idx) * 40u;
        uint8_t sp_raw[40];
        if (!cm.read(pi.spass_ea, sp_raw, 40))
            return (W6Status::kDeclinedGuestReadFailed);
        if (rd_be32(sp_raw + 0x04) != 1u || rd_be32(sp_raw + 0x08) != 0x01020001u ||
            rd_be32(sp_raw + 0x1C) != 0u || rd_be32(sp_raw + 0x20) != 1u)
            return (W6Status::kDeclinedMaterial);
        pi.rgb_ea = rd_be32(sp_raw + 0x0C);
        pi.param_ea = rd_be32(sp_raw + 0x14);
        pi.rsx_state_ea = mdl.state_table_ea; /* record 0, selected by the fields above */
        const uint32_t vpfp_ea = rd_be32(sp_raw + 0x24);
        if (vpfp_ea == 0 || pi.rsx_state_ea == 0x10u)
            return (W6Status::kDeclinedMaterial);

        if (!pl.have_state) {
            if (!cm.read(pi.rsx_state_ea, pl.state, 160))
                return (W6Status::kDeclinedGuestReadFailed);
            if (!rsx_state_supported(pl.state))
                return (W6Status::kDeclinedMaterial);
            pl.have_state = true;
        }

        uint8_t vpfp_raw[32];
        if (!cm.read(vpfp_ea, vpfp_raw, 32))
            return (W6Status::kDeclinedGuestReadFailed);
        for (int k = 0; k < 12; ++k)
            if (vpfp_raw[k]) return (W6Status::kDeclinedProgram);
        if (rd_be32(vpfp_raw + 0x14) != 0xFFFF0000u || rd_be32(vpfp_raw + 0x18) != 0xFFFF0000u)
            return (W6Status::kDeclinedProgram);
        pi.vp_ea = rd_be32(vpfp_raw + 0x0C);
        const uint32_t fp_ptr = rd_be32(vpfp_raw + 0x10);
        if (pi.vp_ea == 0 || fp_ptr < 8u)
            return (W6Status::kDeclinedProgram);
        pi.fp_ea = fp_ptr - 8u;

        if (pl.vp.vp_ea != pi.vp_ea) {
            VpDesc vp{};
            if (!load_vp_desc(cm, pi.vp_ea, vp))
                return (W6Status::kDeclinedProgram);
            if (!vp_uniforms_supported(vp))
                return (W6Status::kDeclinedProgram);
            if (pl.vp.vp_ea) return W6Status::kDeclinedProgram; /* one program pair per pass */
            pl.vp = std::move(vp);
        }
        if (pl.fp.fp_ea != pi.fp_ea) {
            FpDesc fp{};
            if (!load_fp_desc(cm, pi.fp_ea, fp))
                return (W6Status::kDeclinedProgram);
            if (!fp_uniforms_supported(fp))
                return (W6Status::kDeclinedProgram);
            if (pl.fp.fp_ea) return W6Status::kDeclinedProgram;
            pl.fp = std::move(fp);
        }

        pi.tex0_ea = mdl.tex_table_ea + uint32_t(tex0_idx) * 68u;
        uint8_t tex_raw[52];
        if (!cm.read(pi.tex0_ea, tex_raw, 52))
            return (W6Status::kDeclinedGuestReadFailed);
        if (!tex_record_ok(tex_raw)) return (W6Status::kDeclinedProgram);
        for (int k = 0; k < 13; ++k)
            pi.tex0_words[k] = rd_be32(tex_raw + k * 4);
    return W6Status::kOk;
}

/* ---------------------------------------------------------------------------
 * Node-list pass (instance flags 0x0453): see ListNode above.
 * ------------------------------------------------------------------------- */
constexpr uint32_t kListPassFlags = 0x0453u;
constexpr uint32_t kMaxListNodes = 512, kMaxListDraws = 2048;

/* The model header facts this pass's setup reads: relocated header, table
 * places, and generation tables that stay inside the model's own local store.
 * The optional tables and expressions are not read by this shape. */
bool list_model_supported(const uint8_t* ls, uint32_t mls, const Mdl3Tables& mdl, uint32_t gates) {
    const uint8_t* mh = ls + mls;
    auto h = [mh](uint32_t o) { return rd_be32(mh + o); };
    if (gates & (1u | 2u | 8u | 64u)) return false;
    if (rd_be16(mh + 0xC) <= 2u || h(0x94) != 0 || mdl.node_count == 0) return false;
    if (h(0x7C) != 0 && h(0x80) == 0) return false;
    auto inside = [mls](uint32_t p, uint32_t n) { return p >= mls && p < 0x38000u && n <= 0x38000u - p && (p & 3u) == 0; };
    if (!inside(h(0x13C), rd_be16(mh + 0x130) * 32u)) return false;
    const uint32_t sets = rd_be16(mh + 0x26), set_tab = h(0x78);
    if (sets && !inside(set_tab, sets * 20u)) return false;
    for (uint32_t i = 0; i < sets; ++i) {
        const uint8_t* e = ls + set_tab + i * 20u;
        if (!inside(rd_be32(e + 16), rd_be16(e + 2) * 12u)) return false;
    }
    return true;
}

/* Matrix cache of the context, as this pass uses it (docs: Milestone 4, matrix state).
 *  0x39A48/0x39A58  tops of the model and projection stacks (the sources)
 *  0x39A8C bit 4    the product cached at 0x39400 is out of date; nothing else is consulted
 *  0x39A88 (half)   changes not yet merged into the register-binding dirty words 0x39B00/0x39B04
 *  0x39B08          active vertex registers, bit n = register n
 *  0x39B0C + n      what register n is bound to (4 = the product, transposed)
 *  0x39B2C + n      what was last sent to it (0xFF = nothing)
 * 0x39A8A (the six shadow passes' difference) only drives the fragment-program
 * generation counters (body 0x1C530), which a program without constants never reaches. */
struct ListMatrix {
    static constexpr uint32_t kProduct = 4u;
    uint32_t stale, pending, dirty, active, bound, sent, groups;
};

ListMatrix list_matrix(const uint8_t* ls) {
    return { rd_be32(ls + 0x39A8C) & (1u << ListMatrix::kProduct), rd_be16(ls + 0x39A88), rd_be32(ls + 0x39B04),
             rd_be32(ls + 0x39B08), ls[0x39B0C], ls[0x39B2C], rd_be32(ls + 0x38010) };
}

/* Depth surface bound as a whole target, with its own viewport (also the scissor). */
bool list_context_supported(const uint8_t* ls) {
    auto f = [ls](uint32_t o) { return rd_be32(ls + o); };
    const uint32_t w = f(0x38488), h = f(0x3848C), vp = f(0x38518), vs = f(0x3851C);
    if (w == 0 || w > 4096 || h == 0 || h > 4096 || f(0x38480) || f(0x38484) || f(0x38490) || f(0x38494) ||
        (vp >> 16) + (vs >> 16) > w || (vp & 0xFFFFu) + (vs & 0xFFFFu) > h || (vs >> 16) == 0 || (vs & 0xFFFFu) == 0 ||
        ls[0x38550] || f(0x38520) != 7u || f(0x384CC) || (f(0x384D0) >> 16) != 0xFFFFu || (f(0x384D0) & 0xFFFFu) > 1u ||
        f(0x384C8) > 15u || (f(0x38010) & ~0x3Fu) || (f(0x38538) >> 16) != 0 || half_float_surface(ls))
        return false;
    for (uint32_t o = 0x38498; o < 0x384C0; o += 4)
        if (f(o) & 0x80000000u) return false;
    return f(0x39A40) == 0 && f(0x39A44) == 0x39A48u && f(0x39A48) == 0x388C0u && f(0x39A4C) == 0x388C0u &&
           f(0x39A58) == 0x390C0u && f(0x39A5C) == 0x390C0u &&
           (f(0x39B08) & ~1u) == 0; /* no other register would be sent */
}

W6Status prepare_list_vfmt(CheckedGuestMem& cm, uint32_t vfmt_ea, ListDraw& d) {
    uint8_t vf[0x78], ext[16], va[16 * 8];
    if (!cm.read(vfmt_ea, vf, sizeof vf)) return W6Status::kDeclinedGuestReadFailed;
    const uint32_t vattr_ea = rd_be32(vf + 8), ext_ea = rd_be32(vf + 0x74), n = vf[0x18];
    /* One LOD, n attributes of one interleaved stream; +4, +0x14 and +0x19..0x1B are not read for one stream */
    if (vattr_ea == 0 || ext_ea == 0 || rd_be32(vf + 0xC) != 1u || rd_be32(vf + 0x10) == 0 || n == 0 || n > 16u)
        return W6Status::kDeclinedSubmesh;
    if (!cm.read(ext_ea, ext, 16) || !cm.read(vattr_ea, va, n * 8u)) return W6Status::kDeclinedGuestReadFailed;
    if (rd_be32(ext) != 0 || rd_be32(ext + 4) != 1u || rd_be32(ext + 8) != 0 || rd_be32(ext + 12) != 0x00100000u)
        return W6Status::kDeclinedSubmesh;
    d.vfmt_ea = vfmt_ea;
    std::memcpy(d.vf, vf, sizeof vf);
    d.call_rsx_off = rd_be32(vf + 0x10);
    for (uint8_t slot = 0; slot < 16; ++slot) {
        const uint8_t k = vf[0x1C + slot];
        if (k & 0x80u) continue;
        if (k >= n || va[k * 8 + 7] != 0) return W6Status::kDeclinedSubmesh;
        d.attrs[d.attr_n++] = {slot, va[k * 8 + 4]};
    }
    return W6Status::kOk;
}

W6Status load_fp_header(CheckedGuestMem& cm, uint32_t hdr_ea, FpDesc& out) {
    uint8_t hdr[32];
    if (!cm.read(hdr_ea, hdr, 32)) return W6Status::kDeclinedGuestReadFailed;
    if (rd_be32(hdr + 0x10) != 0x20u || rd_be32(hdr + 0x14) != 0) return W6Status::kDeclinedProgram;
    std::memcpy(out.raw, hdr, 32);
    out.hdr_ea = hdr_ea;
    out.tex_centroid = rd_be16(hdr + 4);
    out.tex_2d = rd_be16(hdr + 6);
    out.reg_1d60 = rd_be32(hdr + 8);
    out.reg_08e4 = rd_be32(hdr + 12);
    return (out.reg_08e4 & 3u) == 1u ? W6Status::kOk : W6Status::kDeclinedProgram;
}

/* The alpha-tested draws' program pair: a single model-view-projection uniform and a
 * fragment program with no constants or samplers of its own. */
W6Status prepare_list_programs(CheckedGuestMem& cm, uint32_t vpfp_ea, Plan& pl) {
    uint8_t pair[32], fp[72];
    if (!cm.read(vpfp_ea, pair, 32)) return W6Status::kDeclinedGuestReadFailed;
    for (int k = 0; k < 12; ++k)
        if (pair[k]) return W6Status::kDeclinedProgram;
    const uint32_t vp_ea = rd_be32(pair + 0xC), fp_ea = rd_be32(pair + 0x10);
    if (rd_be32(pair + 0x14) != 0xFFFFFFFFu || rd_be32(pair + 0x18) != 0xFFFF0000u || vp_ea == 0 || fp_ea == 0)
        return W6Status::kDeclinedProgram;
    if (!load_vp_desc(cm, vp_ea, pl.vp) || pl.vp.uniforms.size() != 1 || pl.vp.const_count != 0)
        return W6Status::kDeclinedProgram;
    const UniformEntry& u = pl.vp.uniforms[0];
    if (u.reg != 0 || u.type_rows != 0x44u || u.semantic != 0x0F000005u) return W6Status::kDeclinedProgram;

    if (!cm.read(fp_ea, fp, sizeof fp)) return W6Status::kDeclinedGuestReadFailed;
    const uint32_t hdr_ea = rd_be32(fp);
    if (hdr_ea == 0 || rd_be16(fp + 0xC) != 0 || fp[0xA] != 0 || rd_be32(fp + 0x3C) != 0xFFFFFFFFu || rd_be32(fp + 0x40) != 0)
        return W6Status::kDeclinedProgram;
    for (int k = 0x20; k < 0x38; ++k)
        if (fp[k]) return W6Status::kDeclinedProgram;
    pl.fp.gen_ea = rd_be32(fp + 0x1C);
    return load_fp_header(cm, hdr_ea, pl.fp);
}

/* Opaque draws use the pass's own pair, from a table in memory (the first one). */
W6Status prepare_depth_programs(const uint8_t* ls, CheckedGuestMem& cm, Plan& pl) {
    if (pl.have_depth) return W6Status::kOk;
    uint8_t t[8];
    pl.depth_tab_ea = rd_be32(ls + 0x39BE0);
    if (pl.depth_tab_ea == 0 || (pl.depth_tab_ea & 3u)) return W6Status::kDeclinedProgram;
    if (!cm.read(pl.depth_tab_ea, t, 8)) return W6Status::kDeclinedGuestReadFailed;
    const uint32_t vp = rd_be32(t), fp = rd_be32(t + 4);
    if (vp == 0 || fp == 0 || (vp & 15u) || (fp & 15u)) return W6Status::kDeclinedProgram;
    if (!load_vp_code(cm, vp, pl.depth_vp) || pl.depth_vp.const_count != 0) return W6Status::kDeclinedProgram;
    const W6Status st = load_fp_header(cm, fp, pl.depth_fp);
    if (st != W6Status::kOk) return st;
    pl.have_depth = true;
    return W6Status::kOk;
}

/* The largest draw one buffer can hold after a flush carries up to 12 bytes: 500 batch words (499 unindexed). */
constexpr uint32_t kMaxIndices = 500u * 256u, kMaxVertices = 499u * 256u;

/* What one submesh record leads to, up to the material record: box, vertex format, material flags. `drawn` is false when
 * it is not this level of detail or not in view. */
W6Status prepare_list_shape(const uint8_t* ls, CheckedGuestMem& cm, Plan& pl, const uint8_t sub[48], ListDraw& d, bool& drawn) {
    const Mdl3Tables& mdl = pl.mdl;
    uint8_t flags[2];
    d = ListDraw{};
    drawn = false;
    /* Flags: 0x4000 and 0x1000 are not consulted by this pass. +6 is the level of detail, here 1. */
    if ((rd_be16(sub) & ~0x5000u) != 0x0845u) return W6Status::kDeclinedSubmesh;
    if (sub[6] != 1u) return W6Status::kOk;
    if (rd_be32(sub + 0x0C) == 0 || rd_be32(sub + 0x20) != 0x0000FFFFu ||
        (rd_be32(sub + 0x24) & 0x00FFFFFFu) == 0 || rd_be32(sub + 0x2C) != 0)
        return W6Status::kDeclinedSubmesh;
    const uint32_t box_count = sub[7];
    d.vtx_rsx_off = rd_be32(sub + 0x10);
    d.idx_count = rd_be32(sub + 0x14);
    d.idx_rsx_off = rd_be32(sub + 0x1C);
    d.vtx_count = rd_be32(sub + 0x08);
    if (box_count > 8u || d.idx_count > kMaxIndices || (d.idx_count == 0 && d.vtx_count > kMaxVertices))
        return W6Status::kDeclinedSubmesh;
    if (box_count) {
        const uint32_t box_ea = rd_be32(sub + 0x28);
        if (box_ea == 0 || (box_ea & 3u)) return W6Status::kDeclinedSubmesh;
        uint8_t box[96];
        if (!cm.read(box_ea, box, box_count * 12u)) return W6Status::kDeclinedGuestReadFailed;
        if (!pl.cull_off && !obb_visible(box, box_count, pl.mvp)) return W6Status::kOk; /* nothing to draw */
    }
    const W6Status vs = prepare_list_vfmt(cm, mdl.vfmt_table_ea + rd_be16(sub + 2) * 0x78u, d);
    if (vs != W6Status::kOk) return vs;

    d.mat_ea = mdl.mat_table_ea + rd_be16(sub + 4) * 52u;
    if (!cm.read(d.mat_ea + 8u, flags, 2)) return W6Status::kDeclinedGuestReadFailed;
    d.coverage = (flags[0] >> 6) & 1u;
    drawn = true;
    if (flags[0] & 0x80u) {
        d.opaque = true;
        return prepare_depth_programs(ls, cm, pl);
    }
    return W6Status::kOk;
}

/* What the lifted code uses of its copy of the material record (0x17DA8): the shader pass at +4, the state at +6, and
 * sixteen texture indices at +10. The flags at +8 are a read of their own (0x18190); the rest is not used. */
bool same_material(const uint8_t* a, const uint8_t* b) {
    return std::memcmp(a + 4, b + 4, 4) == 0 && std::memcmp(a + 0x10, b + 0x10, 32) == 0;
}

/* An alpha-tested draw's material: one texture, the pass's one shader pass and state. The records behind it but the texture's
 * are read here; that one is read when it is bound. */
W6Status prepare_list_material(CheckedGuestMem& cm, Plan& pl, const uint8_t mat[52], ListDraw& d) {
    const Mdl3Tables& mdl = pl.mdl;
    uint8_t sp[40], rec[16];
    if (mat[0x10] & 0x80u) return W6Status::kDeclinedMaterial;
    for (int k = 0x12; k < 0x30; k += 2) /* -1..-255: the unit is left alone */
        if (mat[k] != 0xFF || mat[k + 1] == 0) return W6Status::kDeclinedMaterial;
    const uint32_t spass_ea = mdl.spass_table_ea + rd_be16(mat + 4) * 40u;
    const uint32_t state_ea = mdl.state_table_ea + rd_be16(mat + 6) * 160u;
    if (!pl.have_state) {
        if (!cm.read(spass_ea, sp, 40) || !cm.read(state_ea, pl.state, 160)) return W6Status::kDeclinedGuestReadFailed;
        const uint32_t rec_ea = rd_be32(sp + 0x18), vpfp_ea = rd_be32(sp + 0x24);
        if (rd_be32(sp + 4) != 0 || rd_be32(sp + 8) != 0x01020000u || rd_be32(sp + 0xC) != 0 || rd_be32(sp + 0x1C) != 0 ||
            rd_be32(sp + 0x20) != 1u || rec_ea == 0 || vpfp_ea == 0)
            return W6Status::kDeclinedMaterial;
        if (!cm.read(rec_ea, rec, 16)) return W6Status::kDeclinedGuestReadFailed;
        if (rd_be32(rec + 4) != 0) return W6Status::kDeclinedMaterial;
        /* Alpha reference in 0..255: the body converts it to float and back */
        if (rd_be32(pl.state + 0x0C) > 255u || rd_be32(pl.state + 4) > 1u || rd_be32(pl.state + 0x90) > 1u) return W6Status::kDeclinedMaterial;
        const W6Status ps = prepare_list_programs(cm, vpfp_ea, pl);
        if (ps != W6Status::kOk) return ps;
        pl.spass_ea = spass_ea;
        std::memcpy(pl.spass, sp, sizeof sp);
        pl.state_ea = state_ea;
        pl.have_state = true;
    } else if (spass_ea != pl.spass_ea || state_ea != pl.state_ea) {
        return W6Status::kDeclinedMaterial; /* one state and program pair per pass */
    }

    d.tex_ea = mdl.tex_table_ea + rd_be16(mat + 0x10) * 68u;
    return W6Status::kOk;
}

/* Recognition: the whole operation. */
W6Status prepare_list_draw(const uint8_t* ls, CheckedGuestMem& cm, Plan& pl, const uint8_t sub[48], ListDraw& d, bool& drawn) {
    const W6Status st = prepare_list_shape(ls, cm, pl, sub, d, drawn);
    if (st != W6Status::kOk || !drawn || d.opaque) return st;
    if (!cm.read(d.mat_ea, d.mat, 52)) return W6Status::kDeclinedGuestReadFailed;
    if (rd_be32(d.mat + 8) != 0x40010001u) return W6Status::kDeclinedMaterial;
    for (int k = 0x12; k < 0x30; ++k)
        if (d.mat[k] != 0xFF) return W6Status::kDeclinedMaterial;
    const W6Status ms = prepare_list_material(cm, pl, d.mat, d);
    if (ms != W6Status::kOk) return ms;
    uint8_t tex[52]; /* inspected, not kept */
    if (!cm.read(d.tex_ea, tex, 52)) return W6Status::kDeclinedGuestReadFailed;
    return tex_record_ok(tex) ? W6Status::kOk : W6Status::kDeclinedMaterial;
}

/* Byte-coded node program, for this pass (technique 0, level of detail 1..1):
 * 0x05 select, 0x09/0x0A forward jumps, 0x3B/0x3C draw, 0x00 end. */
W6Status prepare_list_program(const uint8_t* ls, CheckedGuestMem& cm, Plan& pl, uint32_t ea, uint32_t size, ListNode& node) {
    /* The body's 512-byte window: refilled between instructions once the next one starts past 384
     * (last 128 bytes kept), or past 511 (read again from there). What a jump skips is not read. */
    if (size == 0 || size > 0x4000u) return W6Status::kDeclinedNode;
    uint8_t win[512];
    uint32_t base = 0;
    const uint32_t total = (size + 15u) & ~15u;
    if (!cm.read(ea, win, std::min(total, 512u))) return W6Status::kDeclinedGuestReadFailed;
    node.prog_ea = ea;
    node.prog.assign(total, 0);
    auto keep = [&] { std::memcpy(node.prog.data() + base, win, std::min(total - base, 512u)); };
    keep();
    auto u8 = [&win, &base](uint32_t o) { return win[o - base]; };
    auto u16 = [&win, &base](uint32_t o) { return rd_be16(win + (o - base)); };
    auto s16 = [&u16](uint32_t o) { return (int32_t)(int16_t)u16(o); };
    bool select = false;
    auto draw = [&](uint32_t submesh, uint32_t next_op) {
        ListVisit v;
        v.submesh = submesh;
        v.window = base;
        v.next = next_op;
        v.select = select;
        if (!cm.read(pl.mdl.submesh_table_ea + submesh * 48u, v.rec, 48)) return W6Status::kDeclinedGuestReadFailed;
        const W6Status st = prepare_list_draw(ls, cm, pl, v.rec, v.draw, v.drawn);
        select = node.tail_read = false;
        node.visits.push_back(v);
        return st;
    };
    for (uint32_t pc = 0, steps = 0; pc < size && steps < 4096u; ++steps) {
        const uint32_t off = pc - base;
        if (off > 384u) node.tail_read = true;
        if (off >= 512u) {
            base += off & ~15u;
            if (base >= total || !cm.read(ea + base, win, std::min(total - base, 512u))) return W6Status::kDeclinedGuestReadFailed;
            keep();
        } else if (off > 384u) {
            std::memmove(win, win + 384, 128);
            base += 384u;
            const uint32_t left = total - base; /* the body asks for this much past the 128 kept bytes; the program ends sooner */
            if (left > 128u && !cm.read(ea + base + 128u, win + 128, std::min(left - 128u, 384u))) return W6Status::kDeclinedGuestReadFailed;
            keep();
        }
        const uint8_t op = u8(pc++);
        int64_t next;
        switch (op) {
            case 0x00: return W6Status::kOk;
            case 0x05: {
                if (pc + 3u > size) return W6Status::kDeclinedNode;
                const uint32_t key = u16(pc), n = u8(pc + 2), tab = pc + 3u;
                if (n > 60u) return W6Status::kDeclinedNode; /* could leave the window */
                if (key < 10000u || key > 10002u) return W6Status::kDeclinedNode;
                const uint32_t sel = key == 10000u ? 1u : key == 10002u ? 2u : 0u;
                if (tab + n * 2u > size) return W6Status::kDeclinedNode;
                if (sel < n) select = true; /* only an entry that is taken */
                next = sel < n ? (int64_t)tab + sel * 2u + 2 + s16(tab + sel * 2u) : (int64_t)tab + n * 2u;
                break;
            }
            case 0x09:
                if (pc + 1u > size) return W6Status::kDeclinedNode;
                next = (int64_t)pc + 1 + u8(pc);
                break;
            case 0x0A:
                if (pc + 2u > size) return W6Status::kDeclinedNode;
                next = (int64_t)pc + 2 + s16(pc);
                break;
            case 0x3B: { /* draw, byte operands */
                if (pc + 2u > size || u8(pc + 1) != 0) return W6Status::kDeclinedNode;
                const W6Status st = draw(u8(pc), pc + 2u);
                if (st != W6Status::kOk) return st;
                next = (int64_t)pc + 2;
                break;
            }
            case 0x3C: {
                if (pc + 4u > size || u16(pc + 2) != 0) return W6Status::kDeclinedNode;
                const W6Status st = draw(u16(pc), pc + 4u);
                if (st != W6Status::kOk) return st;
                next = (int64_t)pc + 4;
                break;
            }
            default: return W6Status::kDeclinedNode;
        }
        if (next < (int64_t)pc || next >= (int64_t)size) return W6Status::kDeclinedNode; /* forward only */
        pc = (uint32_t)next;
    }
    return W6Status::kDeclinedNode;
}

W6Status prepare_list_node(const uint8_t* ls, CheckedGuestMem& cm, Plan& pl, uint32_t idx, ListNode& node) {
    uint8_t n[48];
    node.ea = pl.mdl.node_table_ea + idx * 48u;
    if (!cm.read(node.ea, n, 48)) return W6Status::kDeclinedGuestReadFailed;
    std::memcpy(node.raw, n, 48);
    /* Level of detail: only nodes whose range holds 1 */
    if (n[0x11] < 1u || n[0x10] > 1u) { node.skipped = true; return W6Status::kOk; }
    if (n[0x12] != 0 || (rd_be16(n + 0x2E) & 0x1000u)) return W6Status::kDeclinedNode;
    const uint32_t obb_count = n[0x13];
    uint8_t obb[96];
    const uint32_t obb_ea = rd_be32(n + 0x14), prog_ea = rd_be32(n + 0x18);
    if (obb_count > 8u || (obb_count && (obb_ea == 0 || (obb_ea & 3u)))) return W6Status::kDeclinedNode;
    if (obb_count) {
        if (!cm.read(obb_ea, obb, obb_count * 12u)) return W6Status::kDeclinedGuestReadFailed;
        if (!pl.cull_off && !obb_visible(obb, obb_count, pl.mvp)) { node.skipped = true; return W6Status::kOk; }
    }
    if (prog_ea == 0) return W6Status::kOk;
    if (prog_ea & 15u) return W6Status::kDeclinedNode;
    return prepare_list_program(ls, cm, pl, prog_ea, rd_be32(n + 0x1C), node);
}

/* The body keeps the last program records in local store and trusts them by address. */
bool stale_program_buffers(const uint8_t* ls, const Plan& pl) {
    const uint32_t vp = rd_be32(ls + 0x39C14), fp = rd_be32(ls + 0x39C18);
    return (vp != 0 && (vp == pl.vp.hdr_ea || vp == pl.depth_vp.hdr_ea)) || (fp != 0 && (fp == pl.fp.hdr_ea || fp == pl.depth_fp.hdr_ea));
}

/* Recognition of the node-list pass; the header is already in pl.ph. */
W6Status make_list_plan(const uint8_t* ls, const W6PassEntry& en, CheckedGuestMem& cm, Plan& pl) {
    const uint8_t* ph = pl.ph;
    if (!list_model_supported(ls, en.model_ls, pl.mdl, pl.model_gate_mask)) return W6Status::kDeclinedModelTables;
    if (!list_context_supported(ls)) return W6Status::kDeclinedContext;
    if (!resources_supported(ls)) return W6Status::kDeclinedResources;
    const uint32_t cam_ea = rd_be32(ph + 0x70), rec_ea = rd_be32(ph + 0x9C);
    if (rd_be32(ph + 0x40) != pl.mdl.self_ea || cam_ea == 0 || (cam_ea & 15u) || rec_ea == 0 || (rec_ea & 15u) ||
        rd_be32(ph + 0x20) != 0x00010000u || rd_be32(ph + 0x24) != 0x00010001u || rd_be32(ph + 0x28) != 0x80007FFFu ||
        rd_be32(ph + 0x2C) != 0x1703FFFFu || ph[0x30] != 0xEFu || (ph[0x31] & 0xFDu) != 0 || ph[0x32] != 0 ||
        rd_be32(ph + 0x44) != 0 || rd_be32(ph + 0x48) != 0 || rd_be32(ph + 0x58) != 0 || rd_be32(ph + 0x5C) != 0x000E0000u ||
        rd_be32(ph + 0x60) != 0 || rd_be32(ph + 0x64) != 0 || rd_be32(ph + 0x6C) != 0 || rd_be32(ph + 0x74) != 0 ||
        rd_be32(ph + 0xA4) != 0 || rd_be32(ph + 0xA8) == 0 || ph[0xAC] != 0)
        return W6Status::kDeclinedPassHeader;
    uint8_t rec[96], ov[48];
    if (!cm.read(cam_ea, pl.cam, 2784) || !cm.read(cam_ea + 2784u, pl.st, 1280) || !cm.read(rec_ea, rec, 96) ||
        !cm.read(rec_ea + 96u, ov, 48))
        return W6Status::kDeclinedGuestReadFailed;
    /* Override block: as in the first shape, plus one 64-byte sampler record */
    if (rd_be32(ov + 24) & ~0x20000000u) return W6Status::kDeclinedPassHeader;
    for (uint32_t o = 28; o < 48; ++o)
        if (ov[o]) return W6Status::kDeclinedPassHeader;
    if (rd_be32(ov + 20) & 0xFFFFC000u) return W6Status::kDeclinedPassHeader;
    uint32_t ov_ea = rec_ea + 96u + 48u;
    for (uint32_t wi = 0; wi < 6; ++wi)
        for (uint32_t bits = rd_be32(ov + wi * 4), bit = 31;; --bit) {
            if ((bits >> bit) & 1u) {
                if (!cm.read(ov_ea, pl.cam + (wi * 32u + bit) * 16u, 16)) return W6Status::kDeclinedGuestReadFailed;
                ov_ea += 16u;
            }
            if (bit == 0) break;
        }
    if (rd_be32(ov + 24) && !cm.read(ov_ea, pl.st + 0x80, 64)) return W6Status::kDeclinedGuestReadFailed;
    if (rd_be32(pl.cam + 0x840) != 0x01010000u) return W6Status::kDeclinedCamera;

    pl.mvp = list_matrix(ls).stale ? mat4_mul_spu(rd_mat4_be(ls + 0x388C0), rd_mat4_be(ls + 0x390C0)) : rd_mat4_be(ls + 0x39400);
    pl.cull_off = (pl.cam[0x853] & 1u) != 0;

    /* List record: {list EA, stride}, per-node streams (none), index size, count */
    for (uint32_t o = 8; o < 0x4C; ++o)
        if (rec[o]) return W6Status::kDeclinedInstanceChain;
    std::memcpy(pl.rec, rec, 96);
    const uint32_t n = rd_be32(rec + 0x50);
    pl.list_ea = rd_be32(rec);
    if (pl.list_ea == 0 || (pl.list_ea & 3u) || rd_be32(rec + 4) != 4u || rd_be32(rec + 0x4C) != 1u || n == 0 || n > kMaxListNodes)
        return W6Status::kDeclinedInstanceChain;
    std::vector<uint8_t> raw(n * 4u);
    if (!cm.read(pl.list_ea, raw.data(), n * 4u)) return W6Status::kDeclinedGuestReadFailed;
    pl.nodes.resize(pl.mdl.node_count);
    pl.node_seen.assign(pl.mdl.node_count, 0);
    uint32_t draws = 0, words = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t idx = rd_be32(raw.data() + i * 4);
        pl.list.push_back(idx);
        if (idx >= pl.mdl.node_count) continue;
        ListNode& node = pl.nodes[idx];
        if (!pl.node_seen[idx]) {
            const W6Status st = prepare_list_node(ls, cm, pl, idx, node);
            if (st != W6Status::kOk) return st;
            pl.node_seen[idx] = 1;
        }
        draws += (uint32_t)node.visits.size();
        for (const auto& v : node.visits) {
            const ListDraw& d = v.draw;
            if (v.drawn) words += 64u + (d.opaque ? (uint32_t)(pl.depth_vp.ucode_words.size() + pl.vp.ucode_words.size()) * 2u + 160u : 0u) + (std::max(d.idx_count, d.vtx_count) + 255u) / 256u;
        }
        if (draws > kMaxListDraws) return W6Status::kDeclinedNode;
    }

    if (stale_program_buffers(ls, pl)) return W6Status::kDeclinedContext;

    /* Allocator room and aliasing, as in the first shape. */
    uint8_t line[128], io[2];
    if (!cm.raw(rd_be32(ls + 0x39BCC), line, 128) ||
        !cm.raw(rd_be32(ls + 0x39BD4) + (rd_be32(ls + 0x39BDC) >> 20) * 2u, io, 2))
        return W6Status::kDeclinedGuestReadFailed;
    const uint32_t lo1 = rd_be32(line), hi1 = rd_be32(line + 4), lo2 = rd_be32(line + 0x18), hi2 = rd_be32(line + 0x1C);
    const uint32_t bytes = 9000u + words * 4u; /* programs up to 512 instructions, state, tail */
    const uint32_t need = (bytes / 0x3000u + 2u) * 0x4000u;
    const uint32_t room1 = hi1 > lo1 ? hi1 - lo1 : 0, room2 = hi2 > lo2 ? hi2 - lo2 : 0;
    if (room1 < need && room2 < need) return W6Status::kDeclinedAllocatorRoom;
    const uint32_t slab = rd_be32(ls + 0x39BF4), slab_hi = slab + rd_be32(ls + 0x39BF8);
    if (slab_hi < slab) return W6Status::kDeclinedAlias;
    const uint32_t jp = rd_be32(ls + 0x39BDC);
    for (const auto& r : pl.inputs)
        if ((r.lo < slab_hi && r.hi > slab) || (hi1 > lo1 && r.lo < hi1 && r.hi > lo1) ||
            (hi2 > lo2 && r.lo < hi2 && r.hi > lo2) || (r.lo < jp + 4u && r.hi > jp))
            return W6Status::kDeclinedAlias;
    return W6Status::kOk;
}

/* What the prefix knows at a list-entry boundary. */
struct ListResume {
    uint32_t tex_ea, vfmt_ea;
    bool have_state, drew;
    uint32_t gen; /* local-store record of the fragment program's generation, once it was bound */
};

/* The submesh operation the prefix stops at, with the bytes of its one record read. */
struct ListMid {
    const ListNode& node;
    const ListVisit& visit;
    const uint8_t* rec;
    uint32_t index;
    bool have_spass;
    const ListDraw* draw; /* after the material read: the operation so far, and the bytes of that read */
    const uint8_t* mat;
    uint32_t mat_size;
    const uint8_t* tex; /* after the texture read: its bytes */
    uint32_t tex_size;
};

/* The lifted pass's state at 0x157E0 with r97 = entry, from the registers at 0x5158, the bytes this pass read and
 * the prefix's own caches. The values and the code that leaves each are in the contract document. Volatile registers,
 * staging buffers and stack below the list frame are left alone: all are written before they are read again. */
void materialize_list_handoff(Ls L, const W6PassEntry& en, const Plan& pl, const ListResume& s, uint32_t entry, const uint8_t* index, const ListMid* mid, W6Handoff& ho) {
    uint8_t* ls = L.b;
    struct R { uint32_t w[4]; };
    auto reg = [&ho](int r) { R v; std::memcpy(v.w, ho.gpr[r], 16); return v; };
    auto splat = [](uint32_t x) { return R{{x, x, x, x}}; };
    auto each = [](const R& a, uint32_t x) { return R{{a.w[0] + x, a.w[1] + x, a.w[2] + x, a.w[3] + x}}; };
    auto rot = [](const R& a, uint32_t words) { R v; for (uint32_t i = 0; i < 4; ++i) v.w[i] = a.w[(i + words) & 3u]; return v; };
    auto quad = [](const uint8_t* p) { return R{{rd_be32(p), rd_be32(p + 4), rd_be32(p + 8), rd_be32(p + 12)}}; };
    auto put = [&L, &ho](uint32_t a, const R& v) { for (uint32_t i = 0; i < 4; ++i) L.w(a + i * 4, v.w[i]); ho.ls_bytes += 16; };
    auto word = [&L, &ho](uint32_t a, uint32_t v) { L.w(a, v); ho.ls_bytes += 4; };
    auto bytes = [ls, &ho](uint32_t a, const void* p, uint32_t n) { std::memcpy(ls + a, p, n); ho.ls_bytes += n; };

    /* Model animation stamps (0x11770), and the pass's header, camera and override copies */
    const uint32_t hdr = 0x273D0u, st = 0x27580u, cam = 0x27D60u, mls = en.model_ls;
    const uint32_t stamp = rd_be32(pl.cam + 0x9C0) + 0xC0000000u;
    const uint32_t anim = L.r(mls + 0x13C), sets = rd_be16(ls + mls + 0x26), set_tab = L.r(mls + 0x78);
    for (uint32_t i = 0; i < rd_be16(ls + mls + 0x130); ++i) { word(anim + i * 32u + 24u, 0); word(anim + i * 32u + 28u, stamp); }
    for (uint32_t i = 0; i < sets; ++i) {
        const uint32_t e = set_tab + i * 20u, tab = L.r(e + 16);
        for (uint32_t k = 0; k < rd_be16(ls + e + 2); ++k) { word(tab + k * 12u + 4u, 0); word(tab + k * 12u + 8u, stamp); }
    }
    if (s.gen) word(s.gen + 4u, rd_be32(pl.cam + 0x9C0));
    bytes(hdr, pl.ph, 176);
    bytes(cam, pl.cam, 2784);
    bytes(cam + 0xB60, pl.st, 1280);
    word(cam + 0xB08, cam + 0xB60);
    word(cam + 0xB0C, cam + 0xBA0);
    for (uint32_t i = 0; i < 4; ++i) word(cam + 0xB10 + i * 4, cam + 0xBE0 + i * 64);
    for (uint32_t i = 0; i < 2; ++i) word(cam + 0xB20 + i * 4, cam + 0xCE0 + i * 64);
    for (uint32_t g = 0; g < 3; ++g)
        for (uint32_t i = 0; i < 4; ++i) word(cam + 0xB28 + g * 16 + i * 4, cam + 0xD60 + g * 256 + i * 64);
    word(cam + 0x1090, 0xFFFFFFFFu);

    /* State block: 0x48E0, 0x5D28, 0x5AA0, then the draws' caches. The shader-pass and program caches are cleared at
     * 0x12C14 before anything reads them. */
    bytes(st, pl.ph, 48);
    bytes(st + 0x30, pl.ph + 0x30, 3);
    ls[st + 0x40] = (uint8_t)(((ls[st + 0x40] & 0x3Fu) | 0x82u) & ~0x19u);
    ls[st + 0x41] &= 0x7Fu;
    ho.ls_bytes += 2;
    word(st + 0x48, mid && mid->have_spass ? pl.spass_ea : 0u);
    word(st + 0x4C, s.have_state ? pl.state_ea : 0u);
    word(st + 0x50, s.vfmt_ea);
    word(st + 0x54, mid && mid->have_spass ? pl.fp.reg_08e4 : 0u);
    word(st + 0x58, mid && mid->have_spass ? pl.vp.vp_ea : 0u);
    word(st + 0x5C, s.drew ? rd_be32(pl.cam + 0xAD0) : rd_be32(pl.cam + 0xAD0) - 1u);
    word(st + 0x60, 0);
    for (uint32_t i = 0; i < 48; ++i) word(st + 0xF0 + i * 4, 0);
    word(st + 0xF0, s.tex_ea);
    if (s.drew)
        for (uint32_t a = 0x2B800; a <= 0x2B820; a += 16) put(a, splat(0xFFFFFFFFu));
    if (pl.vp.hdr_ea && L.r(0x39C14) == pl.vp.hdr_ea) bytes(0x3BE00, pl.vp.raw.data(), (uint32_t)pl.vp.raw.size());
    if (pl.fp.hdr_ea && L.r(0x39C18) == pl.fp.hdr_ea) bytes(0x3C600, pl.fp.raw, 32);

    /* Frame of 0x5158 */
    const R sp0 = reg(1), sp1 = each(sp0, (uint32_t)-352), sp2 = each(sp1, (uint32_t)-624);
    const uint32_t f0 = sp0.w[0], f1 = sp1.w[0], f2 = sp2.w[0];
    const R model = reg(4), ea = reg(3);
    R header;
    for (uint32_t i = 0; i < 4; ++i) header.w[i] = (ea.w[i] & 15u) + hdr + (i ? (uint32_t)-0x5168 : 0u);
    const R base1{{0, (uint32_t)-0x5168, (uint32_t)-0x5168, (uint32_t)-0x5168}};
    const R base2{{0, (uint32_t)-0x151E8, (uint32_t)-0x151E8, (uint32_t)-0x151E8}};
    put(f0 + 0x10, reg(0));
    for (int r = 80; r <= 86; ++r) put(f0 - 0x10u * (uint32_t)(r - 79), reg(r));
    put(f0 - 0x80, reg(126));
    put(f1, sp0);
    word(f1 + 0x20, 0);
    word(f1 + 0x30, header.w[0]);
    word(f1 + 0x34, 0xFFFFFFFFu);
    word(f1 + 0x3C, 0);
    word(f1 + 0x40, 0);
    bytes(f1 + 0x50, pl.ph + 0x40, 48);
    bytes(f1 + 0x80, pl.rec, 96);

    /* Frame of 0x15160: the caller's registers at 0x544C */
    uint8_t turned[16];
    for (uint32_t i = 0; i < 16; ++i) turned[i] = pl.ph[0xA0 + ((i + 14u) & 15u)];
    const R flags = quad(pl.ph + 0xA0), r83 = quad(turned);
    R r80 = r83;
    for (uint32_t i = 0; i < 4; ++i) r80.w[i] &= 15u;
    const R mode = r80;
    put(f1 + 0x10, R{{W6Handoff::kReturnPc, 0, 0, 0}});
    const R saved[7] = { r80, model, header, r83, splat(0), splat(0xFFFF0000u), flags };
    for (int r = 80; r <= 103; ++r) put(f1 - 0x10u * (uint32_t)(r - 79), r <= 86 ? saved[r - 80] : reg(r));
    put(f1 - 0x190, base1);
    put(f2, sp1);

    /* Registers at 0x157E0 */
    auto set = [&ho](int r, const R& v) { std::memcpy(ho.gpr[r], v.w, 16); };
    const R q0 = quad(pl.rec), q1 = quad(pl.rec + 16), q2 = quad(pl.rec + 32), q3 = quad(pl.rec + 48), q4 = quad(pl.rec + 64);
    R any;
    for (uint32_t i = 0; i < 4; ++i) any.w[i] = (rot(q0, 2).w[i] | q1.w[i] | rot(q1, 2).w[i]) ? 1u : 0u;
    R at = q0;
    at.w[0] += entry * 4u;
    set(0, R{{0x1524Cu, 0, 0, 0}});
    set(1, sp2);
    for (int r = 2; r <= 85; ++r) set(r, splat(0));
    set(98, splat(0));
    set(100, splat(0));
    set(86, each(sp1, 128));
    set(87, rot(q1, 2));
    set(88, rot(q0, 2));
    set(89, q1);
    set(90, rot(q3, 2));
    set(91, q4);
    set(92, q3);
    set(93, q2);
    set(94, at);
    set(95, rot(q2, 2));
    set(96, splat(s.drew ? 1u : 0u));
    set(97, splat(entry));
    set(99, any);
    set(101, each(sp1, 80));
    set(102, mode);
    set(103, model);
    set(126, base2);
    ho.taken = true;
    ho.entry = entry;
    ho.pc = W6Handoff::kResumePc;
    if (index) {
        /* The index is read: the body's own copies of it (DMA buffer, staged word) and r98. The other words of r98 are
         * stack residue and no reader uses them. */
        bytes(f2 + 0x50 + ((pl.list_ea + entry * 4u) & 15u), index, 4);
        bytes(f2 + 0x20, index, 4);
        set(98, splat(rd_be32(index)));
        ho.pc = W6Handoff::kIndexPc;
    }
    if (!mid) return;

    /* Inside the entry. Frame of 0x129E0 (496 bytes): the list loop's registers; r80..r85 are written there before they
     * are read. Its return address 0x157A8 is no entry: with no per-node streams (r99 = 0) it goes to 0x157BC, and the only
     * other thing it passes on, r80, ends in r96 and then in r3, which 0x549C overwrites. */
    const R sp3 = each(sp2, (uint32_t)-496), sp4 = each(sp3, (uint32_t)-496);
    const uint32_t f3 = sp3.w[0], f4 = sp4.w[0];
    const R base3{{0, (uint32_t)-0x12A10, (uint32_t)-0x12A10, (uint32_t)-0x12A10}};
    const R base4{{0, (uint32_t)-0x11EE0, (uint32_t)-0x11EE0, (uint32_t)-0x11EE0}};
    set(98, splat(mid->index));
    set(100, rot(q0, 1));
    put(f2 + 0x10, R{{0x157BCu, 0, 0, 0}});
    for (int r = 80; r <= 93; ++r) put(f2 - 0x10u * (uint32_t)(r - 79), r < 86 ? splat(0) : reg(r));
    put(f2 - 0xF0, base2);
    put(f3, sp2);
    /* Its locals: the draw mode (the level blend 0x122F0 computes is 0 for nodes with no fade), and the program reader */
    word(f3 + 0x70, mode.w[0]);
    word(f3 + 0x74, 0);
    ls[f3 + 0x78] = 0;
    const uint32_t total = (uint32_t)mid->node.prog.size(), at_win = mid->visit.window;
    put(f3 + 0x80, R{{mid->node.prog_ea + at_win, total - at_win, 0x2AC00u + (mid->visit.next - at_win), mid->node.prog_ea}});
    bytes(0x2AC00, mid->node.prog.data() + at_win, std::min(total - at_win, 512u));
    bytes(0x29EA0, mid->node.raw, 48);

    /* Frame of 0x11E88 (496 bytes), called from 0x12F68 whose return, 0x12F6C, is one branch to 0x15108 */
    const R pass = each(sp1, 80), drawn_mode = quad(ls + f3 + 0x70);
    const R blend{{drawn_mode.w[1], drawn_mode.w[2], drawn_mode.w[3], drawn_mode.w[0]}};
    const R inner[13] = { splat(0), splat(0), splat(0), splat(0), splat(0), splat(0), splat(0), splat(0), splat(0), pass, model, mode, splat(0) };
    put(f3 + 0x10, R{{0x15108u, 0, 0, 0}});
    for (int r = 80; r <= 92; ++r) put(f3 - 0x10u * (uint32_t)(r - 79), inner[r - 80]);
    put(f3 - 0xE0, base3);
    put(f4, sp3);
    bytes(0x29E70, mid->rec, 48);
    set(0, R{{0x11F40u, 0, 0, 0}});
    set(1, sp4);
    for (int r = 80; r <= 92; ++r) set(r, splat(0));
    set(80, splat(0x29E70u));
    set(81, drawn_mode);
    set(82, model);
    set(83, splat(mid->visit.submesh));
    set(84, pass);
    set(92, blend);
    set(93, each(sp3, 112));
    set(126, base4);
    ho.pc = W6Handoff::kMidPc;
    if (!mid->mat) return;

    /* After the material read. Locals of 0x11E88's frame: no alternate record, the vertex format record and its pointer */
    const ListDraw& d = *mid->draw;
    const uint32_t vf = f4 + 0x70 + (d.vfmt_ea & 15u);
    word(f4 + 0x60, 0);
    word(f4 + 0x100, vf);
    bytes(vf, d.vf, sizeof d.vf);
    /* Frame of 0x17C38 (256 bytes), as if 0x11E88 had called it: the wrapper 0x116F8 only passes the result on, and with
     * technique 0 (header +20 of this shape) 0x16F90 returns 0 without a read, so 0x17C38 returns 1 whatever the records
     * say. From there 0x1174C and 0x12178, no entries, go to 0x121D0, which is one (the submesh record's +0C is not 0). */
    const R sp5 = each(sp4, (uint32_t)-256);
    const R saved4[11] = { splat(0x29E70u), drawn_mode, model, splat(d.vfmt_ea), pass, splat(0), splat(0), splat(0), splat(0), splat(vf), splat(0) };
    put(f4 + 0x10, R{{0x121D0u, 0, 0, 0}});
    for (int r = 80; r <= 90; ++r) put(f4 - 0x10u * (uint32_t)(r - 79), saved4[r - 80]);
    put(f4 - 0xC0, base4);
    put(sp5.w[0], sp4);
    bytes(0x2B220, mid->mat, mid->mat_size);
    set(0, R{{0x17DA8u, 0, 0, 0}});
    set(1, sp5);
    for (int r = 80; r <= 90; ++r) set(r, splat(0));
    set(81, splat(L.r(mls + 0x44)));
    set(86, splat(0x2B220u + (d.mat_ea & 15u)));
    set(87, splat(L.r(mls + 0x78)));
    set(88, pass);
    set(90, splat(L.r(mls + 0x4C)));
    set(126, R{{0, (uint32_t)-0x17C38, (uint32_t)-0x17C38, (uint32_t)-0x17C38}});
    ho.pc = W6Handoff::kMaterialPc;
    if (!mid->tex) return;

    /* After the texture read: the state's commands are in the stream, the unit's cache names this texture. Frames of 0x17418
     * (112 bytes) and 0xF400 (144). Return address 0x17EA4 for 0x17EBC, which is no entry: it is the call of 0x17418 again, with
     * the same material copy; unit 0 is then held by the cache word set here and the others are none, so it reads and emits nothing. */
    const R sp6 = each(sp5, (uint32_t)-112), sp7 = each(sp6, (uint32_t)-144);
    const uint32_t f5 = sp5.w[0], f6 = sp6.w[0], f7 = sp7.w[0];
    const R base5{{0, (uint32_t)-0x17C38, (uint32_t)-0x17C38, (uint32_t)-0x17C38}};
    const R base6{{0, (uint32_t)-0x17428, (uint32_t)-0x17428, (uint32_t)-0x17428}};
    put(f5 + 0x10, R{{0x17EA4u, 0, 0, 0}});
    put(f5 - 0x10, splat(pl.state_ea));
    put(f5 - 0x20, splat(L.r(mls + 0x44)));
    put(f5 - 0x30, splat(0));
    put(f5 - 0x40, splat(pl.spass_ea));
    put(f5 - 0x50, base5);
    put(f6, sp5);
    put(f6 + 0x10, R{{0x174C4u, 0, 0, 0}});
    put(f6 - 0x10, splat(0x2B220u + (d.mat_ea & 15u) + 18u));
    put(f6 - 0x20, base6);
    put(f7, sp6);
    bytes(f7 + 0x20, mid->tex, mid->tex_size);
    word(f7 + 0x60, f7 + 0x20 + (d.tex_ea & 15u));
    bytes(0x2B260 + (pl.spass_ea & 15u), pl.spass, sizeof pl.spass);
    set(0, R{{0xF4A0u, 0, 0, 0}});
    set(1, sp7);
    for (int r = 80; r <= 85; ++r) set(r, splat(0));
    set(82, pass);
    set(83, splat(pl.mdl.tex_table_ea));
    set(84, splat(0x2B260u + (pl.spass_ea & 15u)));
    set(126, base6);
    ho.pc = W6Handoff::kTexturePc;
}

W6Status run_list_plan(Ls L, W6PassEntry& en, Plan& pl, W6GuestMem& mem, W6EffectSink& sink, W6CompileStats& stats, W6Handoff* ho = nullptr) {
    uint8_t* ls = L.b;
    constexpr uint32_t kAsset = 8u;
    Mfc mfc(mem, sink, stats, en.mfc_tag);
    IoTable io(L, mfc);
    RsxStream rsx(L, io, mfc, stats);
    auto done = [&](W6Status st) {
        rsx.sync();
        en.mfc_tag = mfc.latch();
        return st;
    };
    std::vector<InputRange> unused; /* read at its own time: what it sees is what the body sees */
    CheckedGuestMem late(mem, stats, unused);
    uint32_t cur_tex_ea = 0, cur_vfmt_ea = 0, depth_coverage = 0;
    bool depth_mode = false, have_state = false, sent_1ff8 = false, have_spass = false;

    /* Program pairs, with the body's two caches each: the record in local store (a read) and the
     * one the command stream holds (an upload). */
    auto load_vp = [&](const VpDesc& v) {
        if (L.r(0x39C14) != v.hdr_ea) { mfc.touch(kAsset); L.w(0x39C14, v.hdr_ea); }
    };
    auto use_vp = [&](const VpDesc& v) {
        if (L.r(0x3885C) == v.hdr_ea) return;
        load_vp(v);
        L.w(0x3885C, v.hdr_ea);
        emit_vp(rsx, v);
    };
    auto use_fp = [&](const FpDesc& p) {
        if (L.r(0x39C18) != p.hdr_ea) { mfc.touch(kAsset); L.w(0x39C18, p.hdr_ea); }
        if (L.r(0x38860) != p.reg_08e4) emit_fp(rsx, p);
        else if (ls[0x38868]) rsx.cmd1(0x08E4u, p.reg_08e4);
        L.w(0x38860, p.reg_08e4);
        L.w(0x38864, 0);
        ls[0x38868] = 0;
    };

    /* Pass setup: bring the product up to date and keep it for the culling tests. The cache and
     * dirty words are written back as the body leaves them. */
    ListMatrix mx = list_matrix(ls);
    auto store = [&L](uint32_t at, const Mat4& m) {
        for (int i = 0; i < 16; ++i) L.w(at + i * 4u, f32_bits(m.m[i >> 2][i & 3]));
    };
    if (mx.stale) {
        L.w(0x39A8C, L.r(0x39A8C) & ~(1u << ListMatrix::kProduct));
        store(0x39400, pl.mvp);
    }
    std::memmove(ls + 0x39B50, ls + 0x39400, 64);
    /* A program's matrix: a new binding of register 0 is sent whatever the dirty words say. */
    auto bind_product = [&] {
        if ((mx.active & 1u) && mx.bound == ListMatrix::kProduct) return;
        mx.active |= 1u;
        mx.bound = ListMatrix::kProduct;
        mx.sent = 0xFFu;
        mx.groups |= 1u;
        L.w(0x39B08, mx.active);
        ls[0x39B0C] = (uint8_t)mx.bound;
        ls[0x39B2C] = (uint8_t)mx.sent;
    };

    /* The state at an entry boundary can be built only while nothing outside it was touched. */
    bool opaque_drawn = false, fp_bound = false;
    uint32_t gen = 0;
    /* Nothing outside the state below was touched, and the bound program's generation record is in the model's own copy. */
    auto state_known = [&] {
        if (!ho || opaque_drawn) return false;
        gen = fp_bound ? pl.fp.gen_ea + L.r(0x273C0) : 0u; /* 0x43A0 */
        return !fp_bound || (pl.fp.gen_ea != 0 && (gen & 3u) == 0 && gen >= en.model_ls && gen <= 0x38000u - 8u);
    };
    auto hand_off = [&](uint32_t i, const uint8_t* index) {
        materialize_list_handoff(L, en, pl, ListResume{cur_tex_ea, cur_vfmt_ea, have_state, sent_1ff8, gen}, i, index, nullptr, *ho);
        return done(W6Status::kOk);
    };
    uint32_t visit_no = 0;
    auto hand_off_inside = [&](uint32_t i, const ListNode& node, const ListVisit& v, const uint8_t* rec,
                               const ListDraw* d = nullptr, const uint8_t* mat = nullptr, uint32_t mat_size = 0, const uint8_t* tex = nullptr, uint32_t tex_size = 0) {
        const ListMid mid{node, v, rec, pl.list[i], have_spass, d, mat, mat_size, tex, tex_size};
        materialize_list_handoff(L, en, pl, ListResume{cur_tex_ea, cur_vfmt_ea, have_state, sent_1ff8, gen}, i, nullptr, &mid, *ho);
        ho->visit = visit_no;
        return done(W6Status::kOk);
    };

    for (uint32_t i = 0; i < pl.list.size(); ++i) {
        if (ho && i == ho->stop_at && state_known()) return hand_off(i, nullptr);
        uint8_t w[4]; /* the body reads each index as it reaches it */
        if (!mfc.read(pl.list_ea + i * 4u, w, 4, kAsset)) return done(W6Status::kErrorEffectSinkFailed);
        if (ho && i == ho->stop_index && state_known()) return hand_off(i, w);
        if (rd_be32(w) != pl.list[i]) {
            if (ho && ho->mid_entry && state_known()) return hand_off(i, w); /* with the bytes just read: they are not read again */
            return done(W6Status::kErrorInputChanged);
        }
        if (pl.list[i] >= pl.nodes.size()) continue;
        const ListNode& node = pl.nodes[pl.list[i]];
        mfc.touch(kAsset); /* node, box */
        if (node.skipped) {
            stats.instances_culled++;
            continue;
        }
        const uint32_t vis_ea = (node.ea + 0x2Eu) & ~3u;
        uint32_t old_flags = 0;
        for (;;) {
            if (!mfc.getllar(0x80, vis_ea & ~127u)) return done(W6Status::kErrorEffectSinkFailed);
            uint8_t* v = ls + 0x80 + (vis_ea & 127u);
            old_flags = rd_be32(v);
            wr_be32(v, old_flags | ((pl.ph[0x31] & 2u) ? 0x8000u : 0x4000u));
            const int c = mfc.putllc(0x80, vis_ea & ~127u);
            if (c < 0) return done(W6Status::kErrorEffectSinkFailed);
            if (c > 0) break;
        }
        stats.visibility_atomics++;
        if (old_flags & 0x2000u) {
            stats.instances_culled++;
            continue;
        }
        have_spass = false;
        for (const ListVisit& v : node.visits) {
            if (v.select) have_spass = false;
            /* The submesh record, where the body reads it: after the last draw's emission, into a buffer it keeps for this
             * draw. A changed one is taken as it is, with whatever it now leads to. */
            uint8_t sub[48];
            const uint32_t sub_ea = pl.mdl.submesh_table_ea + v.submesh * 48u;
            if (!mfc.read(sub_ea, sub, 48, kAsset)) return done(W6Status::kErrorEffectSinkFailed);
            const bool inside_ok = ho && (sub_ea & 15u) == 0 && state_known();
            if (inside_ok && visit_no == ho->stop_visit) return hand_off_inside(i, node, v, sub);
            ListDraw fresh;
            bool drawn = v.drawn;
            const bool changed = std::memcmp(sub, v.rec, 48) != 0;
            if (changed && prepare_list_shape(ls, late, pl, sub, fresh, drawn) != W6Status::kOk) {
                if (inside_ok && ho->mid_entry) return hand_off_inside(i, node, v, sub);
                return done(W6Status::kErrorLateInputUnsupported);
            }
            if (!drawn) { ++visit_no; continue; }
            const ListDraw* cur = changed ? &fresh : &v.draw;
            uint8_t raw[80];
            uint32_t raw_size = 0;
            if (!cur->opaque) {
                /* The material record, where the body reads it: after the vertex format, before the state, into a buffer it keeps
                 * until the textures are bound. One read; a changed one is taken as it is, or handed over with these bytes. */
                const uint32_t at = cur->mat_ea & 15u, size = raw_size = (at + 67u) & 240u;
                if (!mfc.read(cur->mat_ea - at, raw, size, kAsset)) return done(W6Status::kErrorEffectSinkFailed);
                const uint8_t* mat = raw + at;
                if (inside_ok && visit_no == ho->stop_material) return hand_off_inside(i, node, v, sub, cur, raw, size);
                if (changed || !same_material(mat, cur->mat)) {
                    if (!changed) fresh = v.draw;
                    cur = &fresh;
                    if (prepare_list_material(late, pl, mat, fresh) != W6Status::kOk) {
                        if (inside_ok && ho->mid_entry) return hand_off_inside(i, node, v, sub, cur, raw, size);
                        return done(W6Status::kErrorLateInputUnsupported);
                    }
                }
            }
            const uint32_t here = visit_no++;
            const ListDraw& d = *cur;
            opaque_drawn |= d.opaque;
            if (d.opaque) {
                if (!depth_mode) {
                    uint32_t vp_ea = 0, fp_ea = 0;
                    if (!io.word(pl.depth_tab_ea, &vp_ea)) return done(W6Status::kErrorEffectSinkFailed);
                    if (vp_ea != pl.depth_vp.hdr_ea) return done(W6Status::kErrorInputChanged);
                    use_vp(pl.depth_vp);
                    if (!io.word(pl.depth_tab_ea + 4u, &fp_ea)) return done(W6Status::kErrorEffectSinkFailed);
                    if (fp_ea != pl.depth_fp.hdr_ea) return done(W6Status::kErrorInputChanged);
                    use_fp(pl.depth_fp);
                    mx.active = 0; /* every binding is dropped, then register 0 taken again */
                    bind_product();
                    rsx.cmd1(0x0304u, 0u);
                    rsx.cmd1(0x183Cu, d.coverage);
                    depth_mode = true;
                } else if (d.coverage != depth_coverage) {
                    rsx.cmd1(0x183Cu, d.coverage);
                }
                depth_coverage = d.coverage;
                have_state = have_spass = false;
            } else {
                depth_mode = false;
            }
            if (!d.opaque && !have_state) {
                have_state = true;
                auto f = [&pl](uint32_t o) { return rd_be32(pl.state + o); };
                rsx.cmd1(0x183Cu, f(0x90));
                rsx.cmd1(0x0304u, f(0x04));
                const uint32_t a[2] = { f(0x08), f(0x0C) };
                rsx.cmd(0x0308u, a, 2);
                if (f(0x04) == 0 && (pl.state[0x9B] & 0xF0u)) { /* coverage modes: an alpha test at one half */
                    rsx.cmd1(0x0304u, 1u);
                    const uint32_t b[2] = { 0x204u, 0x80u };
                    rsx.cmd(0x0308u, b, 2);
                }
            }
            if (!d.opaque) {
                if (d.tex_ea != cur_tex_ea) {
                    /* The texture record, where the body reads it: after the state's commands, only when another one is bound,
                     * into a buffer it copies to the stream at once. One read; emitted, or handed over with these bytes. */
                    uint8_t tex[80];
                    uint32_t words[13];
                    const uint32_t at = d.tex_ea & 15u, size = (at + 67u) & 240u;
                    if (!mfc.read(d.tex_ea - at, tex, size, kAsset)) return done(W6Status::kErrorEffectSinkFailed);
                    cur_tex_ea = d.tex_ea;
                    const bool tex_ok = inside_ok && (at & 3u) == 0;
                    const bool bad = !tex_record_ok(tex + at);
                    if (rsx.failed()) return done(W6Status::kErrorAllocatorFailed);
                    if (tex_ok && (here == ho->stop_texture || (bad && ho->mid_entry))) {
                        visit_no = here;
                        return hand_off_inside(i, node, v, sub, cur, raw, raw_size, tex, size);
                    }
                    if (bad) return done(W6Status::kErrorLateInputUnsupported);
                    for (int k = 0; k < 13; ++k) words[k] = rd_be32(tex + at + k * 4);
                    emit_tex_record(rsx, 0, words);
                }
                if (!have_spass) {
                    mfc.touch(kAsset); /* program pair */
                    bind_product();
                    use_vp(pl.vp);
                    load_vp(pl.vp);
                    mfc.touch(kAsset); /* fragment program record */
                    use_fp(pl.fp);
                    have_spass = fp_bound = true;
                }
                if (!sent_1ff8) rsx.cmd1(0x1FF8u, rd_be32(pl.cam + 0x850));
                sent_1ff8 = true;
            }
            rsx.cmd1(0x1DACu, 0u);
            mfc.touch(kAsset); /* vertex format */
            if (d.vfmt_ea != cur_vfmt_ea) {
                if (rsx.reserve(4)) rsx.w((d.call_rsx_off & 0x7FFFFFFFu) | 2u);
                cur_vfmt_ea = d.vfmt_ea;
            }
            for (uint32_t k = 0; k < d.attr_n; ++k)
                rsx.cmd1(0x1680u + uint32_t(d.attrs[k].rsx_slot) * 4u, d.vtx_rsx_off + d.attrs[k].byte_off);
            if (mx.groups) {
                if (mx.groups & 1u) {
                    const uint32_t both = (mx.pending << 16) | mx.pending, bit = 1u << ListMatrix::kProduct;
                    ls[0x39A88] = ls[0x39A89] = 0;
                    L.w(0x39B00, L.r(0x39B00) | both);
                    mx.dirty |= both;
                    if ((mx.dirty & bit) || mx.sent != ListMatrix::kProduct) {
                        mx.dirty &= ~bit;
                        mx.sent = ListMatrix::kProduct;
                        ls[0x39B2C] = (uint8_t)ListMatrix::kProduct;
                        rsx.vp_mat4(0x000u, mat4_transpose(pl.mvp));
                    }
                    L.w(0x39B04, mx.dirty);
                    mx.pending = 0;
                }
                emit_rt_viewport_block(rsx, ls, mx.groups);
                L.w(0x38010, 0);
                mx.groups = 0;
            }
            if (d.idx_count) emit_draw(rsx, d.idx_rsx_off, d.idx_count);
            else emit_arrays(rsx, d.vtx_count);
            if (rsx.failed()) return done(W6Status::kErrorAllocatorFailed);
            stats.instances_drawn++;
        }
        if (node.tail_read) mfc.touch(kAsset);
    }
    if (ho && ho->stop_at == pl.list.size() && state_known()) return hand_off(ho->stop_at, nullptr);
    for (uint32_t k = 0; k < 16; ++k) rsx.cmd1(0x1740u + k * 4u, 2u);
    return done(rsx.failed() ? W6Status::kErrorAllocatorFailed : W6Status::kOk);
}

/* Recognition: reads only, writes nothing. The pass header, camera, override
 * slots and first matrix are the body's own reads before its first effect. */
W6Status make_plan(const uint8_t* ls, const W6PassEntry& en, CheckedGuestMem& cm, Plan& pl) {
    const uint32_t mls = en.model_ls;
    if ((mls & 15u) || mls < 0x28000u || mls > 0x36000u) return W6Status::kDeclinedContext;
    if (rd_be32(ls + mls) != 0x4D444C33u) return W6Status::kDeclinedNotMdl3;
    const W6Status model_status = parse_mdl3(ls, mls, pl.mdl, pl.model_gate_mask);
    /* The node-list shape reads other parts of the model: its gates are its own. */
    if (en.pass_ea != 0 && (en.pass_ea & 15u) == 0 && cm.read(en.pass_ea, pl.ph, 176) &&
        rd_be16(pl.ph + 0xA0) == kListPassFlags) {
        pl.list_pass = true;
        return make_list_plan(ls, en, cm, pl);
    }
    if (model_status != W6Status::kOk) return model_status;
    if (!context_supported(ls)) return W6Status::kDeclinedContext;
    if (!resources_supported(ls)) return W6Status::kDeclinedResources;
    const Mdl3Tables& mdl = pl.mdl;

    if (en.pass_ea == 0 || (en.pass_ea & 15u)) return W6Status::kDeclinedPassHeader;
    uint8_t* ph = pl.ph;
    if (!cm.read(en.pass_ea, ph, 176)) return W6Status::kDeclinedGuestReadFailed;
    const uint32_t cam_ea = rd_be32(ph + 0x70), ovr_ea = rd_be32(ph + 0x9C);
    const uint32_t inst0 = rd_be32(ph + 0xA0), blk0_ea = rd_be32(ph + 0xA4);
    if (rd_be32(ph + 0x40) != mdl.self_ea || cam_ea == 0 || (cam_ea & 15u) ||
        ovr_ea == 0 || (ovr_ea & 15u) || rd_be32(ph + 0xA8) == 0 ||
        rd_be32(ph + 0x20) != 0 || rd_be32(ph + 0x24) != 0x80007FFFu || rd_be32(ph + 0x74) != 0 || ph[0xAC] != 0 ||
        rd_be32(ph + 0x28) != 0x80007FFFu || rd_be32(ph + 0x2C) != 0x1701FFFFu ||
        ph[0x30] != 0xEFu || (ph[0x31] & 0xFDu) != 0 || ph[0x32] != 0)
        return W6Status::kDeclinedPassHeader;
    /* Instance flag halfword: bits 4..15 select what precedes the matrix, low
     * nibble is the node pass. First: override block + matrix; rest: matrix. */
    if ((inst0 >> 16) != 0x1051u) return W6Status::kDeclinedInstanceChain;

    uint8_t* cam = pl.cam;
    uint8_t ov[48];
    if (!cm.read(cam_ea, cam, 2784) || !cm.read(cam_ea + 2784u, pl.st, 1280) || !cm.read(ovr_ea, ov, 48))
        return W6Status::kDeclinedGuestReadFailed;
    /* Override block: a 174-bit mask of 16-byte camera slots, then the slots. */
    for (uint32_t o = 24; o < 48; ++o)
        if (ov[o]) return W6Status::kDeclinedPassHeader;
    if (rd_be32(ov + 20) & 0xFFFFC000u) return W6Status::kDeclinedPassHeader;
    uint32_t ov_ea = ovr_ea + 48u;
    for (uint32_t wi = 0; wi < 6; ++wi)
        for (uint32_t bits = rd_be32(ov + wi * 4), bit = 31;; --bit) {
            if ((bits >> bit) & 1u) {
                const uint32_t slot = wi * 32u + bit;
                if (slot >= 174u || !cm.read(ov_ea, cam + slot * 16u, 16)) return W6Status::kDeclinedGuestReadFailed;
                ov_ea += 16u;
            }
            if (bit == 0) break;
        }
    if (rd_be32(cam + 0x840) != 0x01010000u) return W6Status::kDeclinedCamera; /* fog and shadow on */

    /* Instances: the header's own, then 256-byte blocks of up to 31 entries
     * {matrix EA, flags|node}, next block EA at +248, count at +252. */
    pl.items.clear();
    pl.items.emplace_back();
    pl.items[0].inst.matrix_ea = ov_ea;
    pl.items[0].inst.flags_node = inst0;
    pl.blocks.clear();
    for (uint32_t blk = blk0_ea; blk != 0;) {
        Plan::Block b;
        b.ea = blk;
        b.first = (uint32_t)pl.items.size();
        if ((blk & 15u) || !cm.read(blk, b.bytes, 256)) return W6Status::kDeclinedGuestReadFailed;
        const uint32_t n = rd_be32(b.bytes + 252);
        if (n == 0 || n > 31 || pl.items.size() + n > 256) return W6Status::kDeclinedInstanceChain;
        for (uint32_t i = 0; i < n; ++i) {
            PreparedInstance pi;
            pi.inst.matrix_ea = rd_be32(b.bytes + i * 8);
            pi.inst.flags_node = rd_be32(b.bytes + i * 8 + 4);
            if ((pi.inst.flags_node >> 16) != 0x1001u) return W6Status::kDeclinedInstanceChain;
            pl.items.push_back(pi);
        }
        blk = rd_be32(b.bytes + 248);
        pl.blocks.push_back(b);
    }

    int16_t seen[256];
    std::memset(seen, -1, sizeof(seen));
    for (uint32_t i = 0; i < pl.items.size(); ++i) {
        PreparedInstance& pi = pl.items[i];
        if (pi.inst.matrix_ea == 0 || (pi.inst.matrix_ea & 15u)) return W6Status::kDeclinedInstanceChain;
        pi.inst.node_idx = uint16_t(pi.inst.flags_node & 0xFFFFu);
        if (pi.inst.node_idx >= mdl.node_count || pi.inst.node_idx >= 256u) return W6Status::kDeclinedNode;
        uint8_t probe[64];
        if (!cm.read(pi.inst.matrix_ea, probe, 64)) return W6Status::kDeclinedGuestReadFailed;
        const int16_t k = seen[pi.inst.node_idx];
        if (k >= 0) {
            const InstanceEntry e = pi.inst;
            pi = pl.items[k];
            pi.inst = e;
            continue;
        }
        const W6Status st = prepare_node(cm, mdl, pl, pi);
        if (st != W6Status::kOk) return st;
        if (pi.spass_ea != pl.items[0].spass_ea) return W6Status::kDeclinedMaterial;
        seen[pi.inst.node_idx] = (int16_t)i;
    }

    /* Programs the context says are already in the command stream or in local store */
    if (rd_be32(ls + 0x3885C) == pl.vp.hdr_ea || rd_be32(ls + 0x38860) == pl.fp.reg_08e4 || stale_program_buffers(ls, pl))
        return W6Status::kDeclinedContext;

    /* Material colour and the parameter record the expression reads */
    const uint32_t param_ea = pl.items[0].param_ea;
    uint8_t pr[4], rec[8];
    if (!cm.read(pl.items[0].rgb_ea, pl.mat_rgb, 16) || !cm.read(param_ea + 0x14u, pr, 4))
        return W6Status::kDeclinedGuestReadFailed;
    const uint32_t rec_ea = rd_be32(pr);
    if (!cm.read(rec_ea, rec, 8) || rd_be32(rec) != rec_ea + 4u || rd_be32(rec + 4) != 0x00010000u)
        return W6Status::kDeclinedMaterial;
    evaluate_material_expression(mdl, cam, pl.mat_rgb, pl.material_value);

    /* Generations: every fragment constant is newer than the last upload, and none
     * is newer than the pass, so the set is uploaded once, at the first draw. The
     * record lies inside the 0x200 header bytes every model DMA delivers. */
    const uint32_t off = pl.fp.gen_ea - mdl.self_ea;
    if (pl.fp.gen_ea < mdl.self_ea || off > 0x1F8u || (off & 3u)) return W6Status::kDeclinedProgram;
    const uint32_t cur = rd_be32(cam + 0x9C0);
    const int32_t age_last = (int32_t)(rd_be32(ls + mls + off + 4) - cur);
    for (uint32_t o = 0x9C0; o < 0xAD0; o += 4) {
        const int32_t age = (int32_t)(rd_be32(cam + o) - cur);
        if (age > 0 || age <= age_last) return W6Status::kDeclinedCamera;
    }
    for (const auto& smp : pl.fp.samplers)
        if (!tex_record_ok(smp.semantic == 0x67u ? cam + 0x854 : pl.st + 0x80)) return W6Status::kDeclinedCamera;
    const Mat4 zero{};
    for (const auto& u : pl.fp.uniforms) {
        uint32_t vals[4];
        if (!resolve_fp_uniform(u.semantic, cam, pl.material_value, zero, vals) || u.reg >= pl.fp.patches.size())
            return W6Status::kDeclinedProgram;
    }

    /* The shared line as it is now (a plain read: no reservation is taken). Free
     * space only shrinks, so whatever is allocated later lies inside it; nothing
     * this job reads may. Room for the worst case keeps exhaustion a race only. */
    uint8_t line[128], io[2];
    if (!cm.raw(rd_be32(ls + 0x39BCC), line, 128) ||
        !cm.raw(rd_be32(ls + 0x39BD4) + (rd_be32(ls + 0x39BDC) >> 20) * 2u, io, 2))
        return W6Status::kDeclinedGuestReadFailed;
    const uint32_t lo1 = rd_be32(line), hi1 = rd_be32(line + 4), lo2 = rd_be32(line + 0x18), hi2 = rd_be32(line + 0x1C);
    const uint32_t need = 0x5000u + ((uint32_t)pl.items.size() * 560u / 0x3800u + 2u) * 0x4000u;
    const uint32_t room1 = hi1 > lo1 ? hi1 - lo1 : 0, room2 = hi2 > lo2 ? hi2 - lo2 : 0;
    if (room1 < need && room2 < need) return W6Status::kDeclinedAllocatorRoom;
    const uint32_t slab = rd_be32(ls + 0x39BF4), slab_hi = slab + rd_be32(ls + 0x39BF8);
    if (slab_hi < slab) return W6Status::kDeclinedAlias;
    const uint32_t jp = rd_be32(ls + 0x39BDC);
    for (const auto& r : pl.inputs)
        if ((r.lo < slab_hi && r.hi > slab) || (hi1 > lo1 && r.lo < hi1 && r.hi > lo1) ||
            (hi2 > lo2 && r.lo < hi2 && r.hi > lo2) || (r.lo < jp + 4u && r.hi > jp))
            return W6Status::kDeclinedAlias;
    return W6Status::kOk;
}

/* The pass itself, in the body's read, emission and effect order. */
W6Status run_plan(Ls L, W6PassEntry& en, const Plan& pl, W6GuestMem& mem, W6EffectSink& sink, W6CompileStats& stats) {
    uint8_t* ls = L.b;
    const uint8_t* ph = pl.ph;
    const uint8_t* cam = pl.cam;
    const uint32_t mat_tag = L.r(0x273A0), sec_tag = L.r(0x39C24);
    constexpr uint32_t kAsset = 8u;
    Mfc mfc(mem, sink, stats, en.mfc_tag);
    IoTable io(L, mfc);
    RsxStream rsx(L, io, mfc, stats);
    auto done = [&](W6Status st) {
        rsx.sync();
        en.mfc_tag = mfc.latch();
        return st;
    };

    const Mat4 P = rd_mat4_be(ls + 0x390C0), P_T = mat4_transpose(P);
    const Mat4 Vinv = mat4_inv_spu(rd_mat4_be(ls + 0x39480));
    const Mat4 S_lo_T = mat4_transpose(rd_mat4_be(cam + 0x490));
    const Vec4 light_view = rd_vec4_be(cam + 0x240), fog_vec = rd_vec4_be(cam + 0x270);
    /* Camera switch, or header halfword +0x5C bit 0: node and submesh boxes are not tested */
    const bool cull_off = (cam[0x853] & 1u) != 0 || (ph[0x5D] & 1u) != 0;
    const VpDesc& vp0 = pl.vp;
    const FpDesc& fp0 = pl.fp;

    uint32_t cur_tex0_ea = 0, sec_slab_ea = 0, sec_used = 0, next_block = 0;
    uint8_t* sec = ls + 0x3CE00;
    bool first_draw = true;

    for (uint32_t i = 0; i < pl.items.size(); ++i) {
        const PreparedInstance& pi = pl.items[i];
        if (next_block < pl.blocks.size() && pl.blocks[next_block].first == i) {
            uint8_t b[256];
            if (!mfc.read(pl.blocks[next_block].ea, b, 256, kAsset)) return done(W6Status::kErrorEffectSinkFailed);
            const uint8_t* was = pl.blocks[next_block].bytes; /* entries in use, next block, count */
            if (std::memcmp(b, was, rd_be32(was + 252) * 8u) != 0 || std::memcmp(b + 248, was + 248, 8) != 0)
                return done(W6Status::kErrorInputChanged);
            next_block++;
        }
        uint8_t mv_raw[64];
        if (!mfc.read(pi.inst.matrix_ea, mv_raw, 64, mat_tag)) return done(W6Status::kErrorEffectSinkFailed);
        const Mat4 MV = rd_mat4_be(mv_raw);
        const Mat4 MVP = mat4_mul_spu(MV, P);
        mfc.touch(kAsset); /* node, box */

        if (pi.node.obb_count && !cull_off &&
            !obb_visible(pi.node.obb, pi.node.obb_count, MVP)) {
            stats.instances_culled++;
            continue;
        }
        /* Seen-this-view bit in the node's flag word */
        const uint32_t vis_ea = (pi.node.ea + 0x2Eu) & ~3u;
        uint32_t old_flags = 0;
        for (;;) {
            if (!mfc.getllar(0x80, vis_ea & ~127u)) return done(W6Status::kErrorEffectSinkFailed);
            uint8_t* w = ls + 0x80 + (vis_ea & 127u);
            old_flags = rd_be32(w);
            wr_be32(w, old_flags | ((ph[0x31] & 2u) ? 0x8000u : 0x4000u));
            const int c = mfc.putllc(0x80, vis_ea & ~127u);
            if (c < 0) return done(W6Status::kErrorEffectSinkFailed);
            if (c > 0) break;
        }
        stats.visibility_atomics++;
        if (old_flags & 0x2000u) {
            stats.instances_culled++;
            continue;
        }
        mfc.touch(kAsset); /* program, submesh, box */
        if (pi.sub.box_count && !cull_off && !obb_visible(pi.sub.box, pi.sub.box_count, MVP)) {
            stats.instances_culled++;
            continue;
        }

        const Mat4 MVinv     = mat4_inv_spu(MV);
        const Mat4 World     = mat4_mul_spu(MV, Vinv);
        const Mat4 World_inv = mat4_inv_spu(World);
        const Mat4 Shadow_T  = mat4_transpose(mat4_mul_spu(MV, S_lo_T));
        Vec4 eye_obj; /* camera origin in object space: (0,0,0,1) * MV^-1 */
        for (int k = 0; k < 4; ++k) {
            float t = MVinv.m[0][k] * 0.0f;
            t = fma1(MVinv.m[1][k], 0.0f, t);
            t = fma1(MVinv.m[2][k], 0.0f, t);
            eye_obj.v[k] = fma1(MVinv.m[3][k], 1.0f, t);
        }
        const Vec4 ldir_obj = rows_dot(MV, light_view);

        if (first_draw) emit_rsx_state_block(rsx, pl.state);
        if (pi.tex0_ea != cur_tex0_ea) {
            mfc.touch(kAsset);
            emit_tex_record(rsx, 0, pi.tex0_words);
            cur_tex0_ea = pi.tex0_ea;
        }
        mfc.touch(kAsset); /* program pair, vertex uniforms */
        rsx.vp_vec4(vp0.uniforms[0].reg, eye_obj);
        rsx.vp_vec4(vp0.uniforms[1].reg, fog_vec);
        rsx.vp_vec4(vp0.uniforms[2].reg, ldir_obj);
        rsx.vp_mat4(vp0.uniforms[3].reg, Shadow_T);
        if (first_draw) {
            mfc.touch(kAsset); /* vertex microcode */
            emit_vp(rsx, vp0);
            L.w(0x39C14, vp0.hdr_ea);
        }
        mfc.touch(kAsset); /* fragment program and its tables */
        if (first_draw) {
            L.w(0x39C18, fp0.hdr_ea);
            /* Fragment-constant patches: a 4 KiB side list, published after the draws */
            if (!rsx.bump(0x1000u, &sec_slab_ea)) return done(W6Status::kErrorAllocatorFailed);
            uint32_t sec_jmp = 0, ret_jmp = 0;
            if (!io.jump_word(sec_slab_ea, &sec_jmp)) return done(W6Status::kErrorEffectSinkFailed);
            if (!rsx.reserve(4)) return done(W6Status::kErrorAllocatorFailed);
            rsx.w(sec_jmp);
            if (!io.jump_word(rsx.write_ea(), &ret_jmp)) return done(W6Status::kErrorEffectSinkFailed);
            auto push = [&](uint32_t v) { wr_be32(sec + sec_used, v); sec_used += 4; stats.rsx_secondary_words++; };
            auto scmd = [&](uint32_t m, std::initializer_list<uint32_t> a) {
                push(((uint32_t)a.size() << 18) | m);
                for (uint32_t v : a) push(v);
            };
            scmd(0x6184u, { 0xFEED0000u, 0xFEED0000u });
            scmd(0x630Cu, { fp0.vram_fc_base });
            scmd(0x6300u, { 0x0000000Bu, 0x10001000u });
            for (const auto& u : fp0.uniforms) {
                const uint32_t slot = fp0.patches[u.reg];
                scmd(0xA304u, { ((slot >> 8) << 16) | (slot & 0xFFu) * 4u, 0x00010004u, 0x00010004u });
                uint32_t v[4];
                resolve_fp_uniform(u.semantic, cam, pl.material_value, Vinv, v);
                scmd(0xA400u, { hw_swap32(v[0]), hw_swap32(v[1]), hw_swap32(v[2]), hw_swap32(v[3]) });
            }
            push(ret_jmp);
            mfc.touch(kAsset); /* sampler list */
            for (const auto& smp : fp0.samplers) {
                const uint8_t* r = smp.semantic == 0x67u ? cam + 0x854 : pl.st + 0x80;
                uint32_t t[13];
                for (int k = 0; k < 13; ++k) t[k] = rd_be32(r + k * 4);
                emit_tex_record(rsx, smp.unit, t);
            }
            emit_fp(rsx, fp0);
            rsx.cmd1(0x1FF8u, rd_be32(cam + 0x850));
        }
        rsx.cmd1(0x1DACu, 0u);
        mfc.touch(kAsset); /* vertex format */
        if (first_draw && rsx.reserve(4)) rsx.w((pl.vfmt.call_rsx_off & 0x7FFFFFFFu) | 2u);
        for (const auto& a : pl.vfmt.attrs)
            rsx.cmd1(0x1680u + uint32_t(a.rsx_slot) * 4u, pi.sub.vtx_rsx_off + a.byte_off);
        if (first_draw) rsx.vp_mat4(0x024u, P_T);
        rsx.vp_mat4(0x00Cu, mat4_transpose(MV));
        rsx.vp_mat4(0x008u, World_inv);
        rsx.vp_mat4(0x004u, mat4_transpose(World));
        rsx.vp_mat4(0x000u, mat4_transpose(MVP));
        if (first_draw) emit_rt_viewport_block(rsx, ls, 0x1Fu);
        first_draw = false;

        emit_draw(rsx, pi.sub.idx_rsx_off, pi.sub.idx_count);
        if (rsx.failed()) return done(W6Status::kErrorAllocatorFailed);
        stats.instances_drawn++;
    }

    if (sec_used) {
        if (!mfc.put(0x3CE00u, sec_slab_ea, (sec_used + 15u) & ~15u, sec_tag)) return done(W6Status::kErrorEffectSinkFailed);
        L.w(0x39C20, L.r(0x39C20) | 1u);
        stats.secondary_puts++;
    }
    for (uint32_t k = 0; k < 16; ++k) rsx.cmd1(0x1740u + k * 4u, 2u);
    return done(rsx.failed() ? W6Status::kErrorAllocatorFailed : W6Status::kOk);
}

} /* namespace */

W6Status gt5p_native_w6_recognize(const uint8_t* ls, const W6PassEntry& entry, W6GuestMem& mem, W6CompileStats* out) {
    thread_local Plan pl;
    W6CompileStats st{};
    pl = Plan{};
    CheckedGuestMem cm(mem, st, pl.inputs);
    st.status = make_plan(ls, entry, cm, pl);
    st.model_gate_mask = pl.model_gate_mask;
    st.instances_total = (uint32_t)(pl.list_pass ? pl.list.size() : pl.items.size());
    if (out) *out = st;
    return st.status;
}

namespace {
W6Status run_pass(uint8_t* ls, W6PassEntry& entry, W6GuestMem& mem, W6EffectSink& sink, W6Handoff* ho, W6CompileStats* out) {
    thread_local Plan pl;
    W6CompileStats st{};
    pl = Plan{};
    CheckedGuestMem cm(mem, st, pl.inputs);
    st.status = make_plan(ls, entry, cm, pl);
    st.model_gate_mask = pl.model_gate_mask;
    st.instances_total = (uint32_t)(pl.list_pass ? pl.list.size() : pl.items.size());
    if (st.status == W6Status::kOk) {
        st.effects_started = true;
        st.status = pl.list_pass ? run_list_plan(Ls{ls}, entry, pl, mem, sink, st, ho) : run_plan(Ls{ls}, entry, pl, mem, sink, st);
    }
    if (out) *out = st;
    return st.status;
}
} // namespace

W6Status gt5p_native_w6_pass(uint8_t* ls, W6PassEntry& entry, W6GuestMem& mem, W6EffectSink& sink, W6CompileStats* out) {
    return run_pass(ls, entry, mem, sink, nullptr, out);
}

W6Status gt5p_native_w6_pass_handoff(uint8_t* ls, W6PassEntry& entry, W6GuestMem& mem, W6EffectSink& sink, W6Handoff& handoff, W6CompileStats* out) {
    handoff.taken = false;
    handoff.ls_bytes = 0;
    return run_pass(ls, entry, mem, sink, &handoff, out);
}
