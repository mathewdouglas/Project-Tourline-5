r"""Copy-patch the FIFO walk (runtime libs/video/cellGcmSys.c) with command-layer accounting scopes.

  walkacct_rt_patch.py <runtime cellGcmSys.c> <output .c>

Writes a PRIVATE copy; the runtime file is only read. Every hook is a bare call statement behind GT5P_WALKACCT_RT
(compiled out to ((void)0) without it, so the copy compiled without the macro must reproduce the production object:
scripts/diag/walkacct_build.py checks that). Positions are chosen so that, WITH the macro, the walk function's PGO
CFG hash is unchanged (its profile is kept; checked by the build): a call placed before a loop, or anywhere in the
burst loop but its first statement, changed the hash in tests, so those hooks sit at the start of loop bodies.
Hooks (src/gt5p_walkacct_core.h categories):
  lock     before the SRW acquire in cellGcm_rsx_process_fifo; back to residual after it
  residual top of every main-loop iteration (header fetch/decode, jumps/calls/returns, parks, unknown words)
  flip     a flip word (0xFEADxxxx)
  m_sync   each data word of a semaphore packet (0x64/0x68/0x6C)
  packet   the fast path once per packet; the general (slow) body once per data word (same class, no clock read
           after the first); data-less headers stay residual
  burst    top of each multi-header burst iteration: the class of the header word about to be decoded (a header
           that ends the burst is classified too, and its few instructions are charged to that class until the
           main loop's next residual switch)
  tail     after the main loop (watchdogs, publication, lock release)
Each anchor must occur exactly once in the source, else nothing is written.
"""
import hashlib
import sys

DECL = """#ifdef GT5P_WALKACCT_RT
#include "gt5p_walkacct_core.h"
void gt5p_wa_sw(int cat);
void gt5p_wa_pkt(u32 type, u32 subch, u32 method, u32 count);
void gt5p_wa_hdrp(const void* header);
#define WA_SW(c) gt5p_wa_sw(c)
#define WA_PKT(t, s, m, n) gt5p_wa_pkt((t), (s), (m), (n))
#define WA_HDRP(p) gt5p_wa_hdrp(p)
#else
#define WA_SW(c) ((void)0)
#define WA_PKT(t, s, m, n) ((void)0)
#define WA_HDRP(p) ((void)0)
#endif
"""

# (name, anchor, replacement); the anchor's text is kept verbatim inside the replacement.
EDITS = [
    ('decl', 'static void gcm_rsx_process_fifo_unlocked(void);\n',
     DECL + 'static void gcm_rsx_process_fifo_unlocked(void);\n'),
    ('lock', '    AcquireSRWLockExclusive(&s_gcm_fifo_lock);\n    gcm_rsx_process_fifo_unlocked();\n',
     '    WA_SW(WA_LOCK);\n    AcquireSRWLockExclusive(&s_gcm_fifo_lock);\n    WA_SW(WA_RESIDUAL);\n    gcm_rsx_process_fifo_unlocked();\n'),
    ('residual', '    while (s_fifo_getoff != put && budget-- > 0) {\n        u32 ea = gcm_io2ea(s_fifo_getoff);\n',
     '    while (s_fifo_getoff != put && budget-- > 0) {\n        WA_SW(WA_RESIDUAL);\n        u32 ea = gcm_io2ea(s_fifo_getoff);\n'),
    ('flip', '        if ((w & 0xFFFF0000u) == 0xFEAD0000u) {\n',
     '        if ((w & 0xFFFF0000u) == 0xFEAD0000u) {\n            WA_SW(WA_FLIP);\n'),
    ('sync', '                int sem_blocked = 0;\n                for (u32 i = 0; i < count; i++) {\n',
     '                int sem_blocked = 0;\n                for (u32 i = 0; i < count; i++) {\n                    WA_SW(WA_M_SYNC);\n'),
    ('fast', '              if (fast && count && !report && (subch == 0 || (subch == 1 && !s1_2d_fast))) {\n',
     '              if (fast && count && !report && (subch == 0 || (subch == 1 && !s1_2d_fast))) {\n                  WA_PKT(type, subch, method, count);\n'),
    ('burst', '                            while (s_fifo_getoff + 4u <= lim && budget > 0) {\n',
     '                            while (s_fifo_getoff + 4u <= lim && budget > 0) {\n                                WA_HDRP(vm_base + cur_ea);\n'),
    ('slow', '            for (u32 i = 0; i < count; i++) {\n                u32 dea = gcm_io2ea(s_fifo_getoff + 4 + i * 4);\n'
             '                if (!dea) break;\n                u32 m = (type == 0) ? method + i * 4 : method;\n'
             '                /* GCM_SET_USER_COMMAND',
     '            for (u32 i = 0; i < count; i++) {\n                WA_PKT(type, subch, method, count);\n'
     '                u32 dea = gcm_io2ea(s_fifo_getoff + 4 + i * 4);\n'
     '                if (!dea) break;\n                u32 m = (type == 0) ? method + i * 4 : method;\n'
     '                /* GCM_SET_USER_COMMAND'),
    ('tail', '        s_fifo_getoff += 4;                    /* unknown word: skip */\n    }\n',
     '        s_fifo_getoff += 4;                    /* unknown word: skip */\n    }\n    WA_SW(WA_TAIL);\n'),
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
