r"""Copy-patch the runtime for the fragment-constant patch observer (src/gt5p_fkobs.cpp, GT5P_FKOBS=1).

  fkobs_rt_patch.py gcm     <runtime libs/video/cellGcmSys.c>        <output .c>
  fkobs_rt_patch.py backend <runtime libs/video/rsx_d3d12_backend.c> <output .c>

Writes a PRIVATE copy; the runtime file is only read. Each hook is a bare call statement behind GT5P_FKOBS_RT
(((void)0) without it), so the copy compiled without the macro must reproduce the production object, and with it the
functions keep their PGO records (scripts/diag/walkacct_build.py --fkobs checks both, per file). Hooks:
  gcm      inline   gcm_2d_method, NV308A colour word: just before its vm_write32, with the surface base, the word's
                    address, the value, the word index and the DMA (the hook reads the guest word at that address
                    before the store; the store itself is unchanged)
  backend  draw     vp_record_cb, just after the fragment-constant collector has read the bound program's ucode:
                    the program's EA, the same bytes and the collector's bound
Each anchor must occur exactly once in its file, else nothing is written. A #line directive after each insertion keeps
the original line numbers (the backend embeds __LINE__ in its log and check macros).
"""
import hashlib
import sys

GCM_DECL = """#ifdef GT5P_FKOBS_RT
void gt5p_fk_inline(u32 base, u32 at, u32 data, u32 idx, int local);
#define FK_INLINE(b, a, d, i, l) gt5p_fk_inline((b), (a), (d), (i), (l))
#else
#define FK_INLINE(b, a, d, i, l) ((void)0)
#endif
"""
BACKEND_DECL = """#ifdef GT5P_FKOBS_RT
void gt5p_fk_draw(u32 ea, const u8* ucode, u32 max);
#define FK_DRAW(e, u, m) gt5p_fk_draw((e), (u), (m))
#else
#define FK_DRAW(e, u, m) ((void)0)
#endif
"""
STORE = '            vm_write32(base + py * dst_pitch + px * 4, data);\n'
CLAMP = '                if (kn > FP_CB_CONSTS) kn = FP_CB_CONSTS;\n'
RECORD = 'static u32 vp_record_cb(u32 slot, int vs_idx, const D3D12DrawRecord* dr)\n'
EDITS = {
    'gcm': [
        ('decl', 'static void gcm_2d_method(u32 subch, u32 method, u32 data)\n{\n',
         GCM_DECL + 'static void gcm_2d_method(u32 subch, u32 method, u32 data)\n{\n'),
        ('inline', STORE, '            FK_INLINE(base, base + py * dst_pitch + px * 4, data, idx, local);\n' + STORE),
    ],
    'backend': [
        ('decl', RECORD, BACKEND_DECL + RECORD),
        ('draw', CLAMP, '                FK_DRAW(foff, vm_base + foff, FP_UCODE_MAX);\n' + CLAMP),
    ],
}


def patch(kind, text):
    crlf = '\r\n' in text
    s = text.replace('\r\n', '\n')
    for name, a, r in EDITS[kind]:
        n = s.count(a)
        if n != 1:
            raise SystemExit(f'{kind}: anchor {name!r} found {n} times (need exactly 1); nothing written')
        assert r.endswith(a)
    # Inserted lines are followed by a #line directive giving the anchor its original line number, so __LINE__ (the
    # backend's log/check macros embed it) is unchanged everywhere outside the inserted text itself.
    orig = s
    for name, a, r in EDITS[kind]:
        line = orig[:orig.index(a)].count('\n') + 1
        s = s.replace(a, r[:-len(a)] + f'#line {line}\n' + a)
    return s.replace('\n', '\r\n') if crlf else s


def main():
    kind, src, dst = sys.argv[1], sys.argv[2], sys.argv[3]
    if kind not in EDITS:
        sys.exit(f'kind must be one of {sorted(EDITS)}')
    raw = open(src, 'rb').read()
    out = patch(kind, raw.decode('utf-8')).encode('utf-8')
    open(dst, 'wb').write(out)
    print(f'{kind}: patched {len(EDITS[kind])} sites; source sha256 {hashlib.sha256(raw).hexdigest().upper()}, '
          f'copy sha256 {hashlib.sha256(out).hexdigest().upper()}')


if __name__ == '__main__':
    main()
