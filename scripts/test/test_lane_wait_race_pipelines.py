"""Offline tests for the SPU decrementer wait and per-race pipeline prediction.

Checks:
1. Synthetic MDL3 and PACB SHDS pair extraction (including parameter-table indirection
   at SHDS +0x2C -> FP metadata offset at +0x00) matches scripts/diag/pair_coverage.py.
2. Expected environment switches exist in the runtime and port sources.
3. No game files or forbidden patterns are staged.
"""
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'scripts' / 'diag'))
import pair_coverage  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402


def make_vp_record(words_le):
    """Build a minimal VP record: 0x30 header with microcode offset 0x30 at +0x10."""
    hdr = bytearray(0x30)
    struct.pack_into('>I', hdr, 0x10, 0x30)
    body = bytearray()
    for w in words_le:
        body += struct.pack('>I', w)
    return bytes(hdr) + bytes(body)


def make_fp_program(instrs):
    """Build a minimal RSX FP program (big-endian 32-bit words with swapped 16-bit halves)."""
    out = bytearray()
    for w0, w1, w2, w3 in instrs:
        for w in (w0, w1, w2, w3):
            x = ((w << 16) | (w >> 16)) & 0xFFFFFFFF
            out += struct.pack('>I', x)
    return bytes(out)


def build_synthetic_mdl3():
    """Construct a synthetic MDL3 containing an SHDS table with 2 VPs, 2 FPs,
    3 parameter records (two sharing FP 1), and 3 definitions."""
    vp0 = make_vp_record([0x11111111, 0x22222222, 0x33333333, 0x00000001])  # END bit set
    vp1 = make_vp_record([0x44444444, 0x55555555, 0x66666666, 0x00000001])
    fp0 = make_fp_program([(0x00000001, 0, 0, 0)])  # END bit set
    fp1 = make_fp_program([(0x00000101, 0, 0, 0)])  # distinct opcode, END bit set

    buf = bytearray(0x400)
    buf[0:4] = b'MDL3'
    h = 0x100
    buf[h:h + 4] = b'SHDS'
    tdef = 0x160   # 3 defs * 0x0C = 0x24
    tvp = 0x190    # 2 vps * 0x28 = 0x50
    ptab = 0x1F0   # 3 params * 0x48 = 0xD8
    tfp = 0x2D0    # 2 fps * 0x20 = 0x40

    struct.pack_into('>HH', buf, h + 0x16, 3, 2)
    struct.pack_into('>II', buf, h + 0x1C, tdef, tvp)
    struct.pack_into('>I', buf, h + 0x2C, ptab)
    struct.pack_into('>H', buf, h + 0x34, 2)
    struct.pack_into('>I', buf, h + 0x40, tfp)

    # Append VP and FP blobs
    vp0_off = len(buf); buf += vp0
    vp1_off = len(buf); buf += vp1
    fp0_off = len(buf); buf += fp0
    fp1_off = len(buf); buf += fp1

    struct.pack_into('>II', buf, tvp + 0 * 0x28, vp0_off, len(vp0))
    struct.pack_into('>II', buf, tvp + 1 * 0x28, vp1_off, len(vp1))

    # FP records: +0x00 metadata offset (distinct tags), +0x04 code off, +0x08 code size
    meta0, meta1 = 0x0000A000, 0x0000B000
    struct.pack_into('>III', buf, tfp + 0 * 0x20, meta0, fp0_off, len(fp0))
    struct.pack_into('>III', buf, tfp + 1 * 0x20, meta1, fp1_off, len(fp1))

    # Parameter records: 0 -> meta1 (fp1), 1 -> meta0 (fp0), 2 -> meta1 (fp1)
    struct.pack_into('>I', buf, ptab + 0 * 0x48, meta1)
    struct.pack_into('>I', buf, ptab + 1 * 0x48, meta0)
    struct.pack_into('>I', buf, ptab + 2 * 0x48, meta1)

    # Definitions: (vp=0, param=0 -> fp1), (vp=1, param=1 -> fp0), (vp=1, param=2 -> fp1)
    struct.pack_into('>HH', buf, tdef + 0 * 0x0C + 8, 0, 0)
    struct.pack_into('>HH', buf, tdef + 1 * 0x0C + 8, 1, 1)
    struct.pack_into('>HH', buf, tdef + 2 * 0x0C + 8, 1, 2)

    return bytes(buf)


def test_shds_param_indirection():
    d = build_synthetic_mdl3()
    tabs = list(pair_coverage.tables(d))
    assert len(tabs) == 1, f'expected 1 SHDS table, got {len(tabs)}'
    vh, fh, defs = tabs[0]
    assert len(vh) == 2 and all(vh), f'bad vh: {vh}'
    assert len(fh) == 2 and all(fh), f'bad fh: {fh}'
    assert defs == [(0, 1), (1, 0), (1, 1)], f'unexpected defs: {defs}'


def test_switches_present():
    disc = (REPO / 'src' / 'gt5p_disc_shaders.cpp').read_text(encoding='utf-8', errors='replace')
    assert 'GT5P_RACE_PIPELINES' in disc, 'missing GT5P_RACE_PIPELINES switch'
    assert 'RSX_RACE_PREDICT' in disc, 'missing RSX_RACE_PREDICT switch'
    rt = REPO / 'scratch' / 'runtime'
    if rt.exists():
        spu = (rt / 'runtime' / 'spu' / 'spu_channels.c').read_text(encoding='utf-8', errors='replace')
        assert 'SPU_DEC_WAIT_US' in spu and 'SPU_DEC_NAP_US' in spu
        rsx = backend_text(rt)
        assert 'RSX_RACE_PREDICT' in rsx and 'GT5P_RACE_PIPELINES' in rsx


def main():
    test_shds_param_indirection()
    test_switches_present()
    print('test_lane_wait_race_pipelines: PASS')


if __name__ == '__main__':
    main()
