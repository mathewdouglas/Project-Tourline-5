r"""Copy-patch the FIFO walk (runtime libs/video/cellGcmSys.c) with subchannel histogram counters (no clock reads).

  subhist_rt_patch.py <runtime cellGcmSys.c> <output .c>

Writes a PRIVATE copy; the runtime file is only read. Every hook is a bare call statement behind GT5P_SUBHIST_RT
(((void)0) without it), so the copy compiled without the macro must reproduce the production object, and with it the
walk keeps its PGO records (scripts/diag/walkacct_build.py --subhist checks both). Counters: src/gt5p_subhist_core.h.
Hooks:
  hdr   main-loop method header, after its decode and the TCONST_FIFO block (no exit in between), just before the
        semaphore test: every true header of type 0/2 that the main loop decodes (placed there because a call right
        after the decode changed the walk's PGO CFG hash) (headers a multi-header burst consumes never reach it: those are subchannel 0, or 1 only
        without GCM_SUBCH1_M2MF; GT5 sets it, so nonzero-subchannel headers are complete)
  peek  first statement of each burst iteration: the word about to be examined (counted as rejected on a nonzero
        subchannel when it is a method header with data there)
  word  top of each iteration of the general per-word body: an attempted data word (before its IO translation;
        the user-command early exit and driver methods 0xEB00/0xEB04/0xE920/0xE924 are included here)
  x2d   just before gcm_2d_method: a word actually handed to the 2D/copy engines
  copy  in gcm_2d_method's NV0039 branch, just before the memmove: a copy with its length and line count
Each anchor must occur exactly once in the source, else nothing is written.
"""
import hashlib
import sys

DECL = """#ifdef GT5P_SUBHIST_RT
void gt5p_sh_hdr(u32 type, u32 subch, u32 method, u32 count);
void gt5p_sh_word(u32 type, u32 subch, u32 method, u32 i);
void gt5p_sh_x2d(u32 subch, u32 m);
void gt5p_sh_peek(const void* p);
void gt5p_sh_copy(u32 len, u32 count);
#define SH_HDR(t, s, m, n) gt5p_sh_hdr((t), (s), (m), (n))
#define SH_WORD(t, s, m, i) gt5p_sh_word((t), (s), (m), (i))
#define SH_X2D(s, m) gt5p_sh_x2d((s), (m))
#define SH_PEEK(p) gt5p_sh_peek(p)
#define SH_COPY(l, n) gt5p_sh_copy((l), (n))
#else
#define SH_HDR(t, s, m, n) ((void)0)
#define SH_WORD(t, s, m, i) ((void)0)
#define SH_X2D(s, m) ((void)0)
#define SH_PEEK(p) ((void)0)
#define SH_COPY(l, n) ((void)0)
#endif
"""

# (name, anchor, replacement); the anchor's text is kept verbatim inside the replacement.
EDITS = [
    ('decl', 'static void gcm_2d_method(u32 subch, u32 method, u32 data)\n{\n',
     DECL + 'static void gcm_2d_method(u32 subch, u32 method, u32 data)\n{\n'),
    ('copy', '        if (dst > src) {\n',
     '        SH_COPY(m.len, m.count);\n        if (dst > src) {\n'),
    ('hdr', '            if (subch == 0 && (method == 0x64u || method == 0x68u || method == 0x6Cu)) {\n',
     '            SH_HDR(type, subch, method, count);\n'
     '            if (subch == 0 && (method == 0x64u || method == 0x68u || method == 0x6Cu)) {\n'),
    ('peek', '                            while (s_fifo_getoff + 4u <= lim && budget > 0) {\n',
     '                            while (s_fifo_getoff + 4u <= lim && budget > 0) {\n                                SH_PEEK(vm_base + cur_ea);\n'),
    ('word', '            for (u32 i = 0; i < count; i++) {\n                u32 dea = gcm_io2ea(s_fifo_getoff + 4 + i * 4);\n',
     '            for (u32 i = 0; i < count; i++) {\n                SH_WORD(type, subch, method, i);\n'
     '                u32 dea = gcm_io2ea(s_fifo_getoff + 4 + i * 4);\n'),
    ('x2d', '                    g_gcm2d_dea = dea;\n                    gcm_2d_method(subch, m, vm_read32(dea));\n',
     '                    g_gcm2d_dea = dea;\n                    SH_X2D(subch, m);\n                    gcm_2d_method(subch, m, vm_read32(dea));\n'),
]


def patch(text):
    crlf = '\r\n' in text
    s = text.replace('\r\n', '\n')
    for name, a, r in EDITS:
        n = s.count(a)
        if n != 1:
            raise SystemExit(f'anchor {name!r} found {n} times (need exactly 1); nothing written')
        s = s.replace(a, r)
    return s.replace('\n', '\r\n') if crlf else s


def main():
    src, dst = sys.argv[1], sys.argv[2]
    raw = open(src, 'rb').read()
    out = patch(raw.decode('utf-8')).encode('utf-8')
    open(dst, 'wb').write(out)
    print(f'patched {len(EDITS)} sites; source sha256 {hashlib.sha256(raw).hexdigest().upper()}, '
          f'copy sha256 {hashlib.sha256(out).hexdigest().upper()}')


if __name__ == '__main__':
    main()
