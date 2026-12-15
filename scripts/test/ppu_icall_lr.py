#!/usr/bin/env python3
"""Regression test for #119: lifted indirect calls with link set LR.

`bctrl`, `blrl` and their conditional forms must store the return address
(instruction + 4) in ctx->lr before dispatching, as `bl` does and as the
hardware does. Without it the callee saved a stale LR, and the guest C++
exception search (src/gt5p_guest_eh.cpp) read a wrong return address and gave
up (GT5 2.11: "throw ... not delivered", then terminate, exit code 1).

Lifts a synthetic ELF with ps3recomp's tools/ppu_lifter.py (PS3RECOMP_DIR or
../ps3recomp-tourline5) twice: default (expects the LR stores) and with
PPU_LIFT_ICALL_LR=0 (expects the old code). No game data.
"""
from __future__ import annotations

import json
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VA = 0x00010000

# addr offset -> (encoding, mnemonic, needs an LR store)
CODE = [
    (0x00, 0x7C0802A6, "mflr r0", False),
    (0x04, 0x4E800421, "bctrl", True),
    (0x08, 0x4E800021, "blrl", True),
    (0x0C, 0x2C030000, "cmpwi r3,0", False),
    (0x10, 0x4C820421, "bnectrl", True),
    (0x14, 0x4C820021, "bnelrl", True),
    (0x18, 0x7C0803A6, "mtlr r0", False),
    (0x1C, 0x4E800020, "blr", False),
]


def make_elf(path: Path) -> None:
    seg_off, size = 0x100, 0x100
    ehdr = bytearray(64)
    ehdr[0:4] = b"\x7fELF"
    ehdr[4] = 2
    ehdr[5] = 2
    struct.pack_into(">Q", ehdr, 0x20, 64)
    struct.pack_into(">HH", ehdr, 0x36, 56, 1)
    phdr = struct.pack(">IIQQQQQQ", 1, 5, seg_off, VA, VA, size, size, 0x1000)
    code = bytearray(size)
    for off, enc, _, _ in CODE:
        struct.pack_into(">I", code, off, enc)
    blob = bytearray(seg_off + size)
    blob[0:64] = ehdr
    blob[64:120] = phdr
    blob[seg_off:] = code
    path.write_bytes(bytes(blob))


def lift(lifter: Path, elf: Path, funcs: Path, out: Path, icall_lr: str | None) -> str:
    env = dict(os.environ)
    env.pop("PPU_LIFT_ICALL_LR", None)
    if icall_lr is not None:
        env["PPU_LIFT_ICALL_LR"] = icall_lr
    env["PYTHONUTF8"] = "1"
    subprocess.run([sys.executable, str(lifter), str(elf), "--functions", str(funcs),
                    "--single-file", "-o", str(out)],
                   capture_output=True, text=True, check=True, env=env)
    return (out / "ppu_recomp.c").read_text(encoding="utf-8")


def lr_stores(src: str) -> set[int]:
    """Addresses stored to ctx->lr right before an indirect call."""
    return {int(m, 16) for m in re.findall(r"ctx->lr = 0x([0-9A-Fa-f]{8}); ps3_indirect_call", src)}


def main() -> int:
    runtime = Path(os.environ.get("PS3RECOMP_DIR") or (ROOT.parent / "ps3recomp-tourline5"))
    lifter = runtime / "tools" / "ppu_lifter.py"
    if not lifter.exists():
        print(f"ppu_icall_lr: SKIP, no lifter at {lifter}")
        return 0
    want = {VA + off + 4 for off, _, _, link in CODE if link}
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        elf = t / "t.elf"
        make_elf(elf)
        funcs = t / "funcs.json"
        funcs.write_text(json.dumps([{"start": f"0x{VA:08X}", "end": f"0x{VA + 0x20:08X}"}]),
                         encoding="utf-8")
        src = lift(lifter, elf, funcs, t / "on", None)
        got = lr_stores(src)
        assert got == want, f"LR stores {sorted(map(hex, got))}, want {sorted(map(hex, want))}\n{src}"
        assert src.count("ps3_indirect_call(ctx)") == 4, src
        old = lift(lifter, elf, funcs, t / "off", "0")
        assert not lr_stores(old), f"PPU_LIFT_ICALL_LR=0 still stores LR\n{old}"
        assert old.count("ps3_indirect_call(ctx)") == 4, old
    print(f"ppu_icall_lr: PASS ({len(want)} indirect calls with link set LR; =0 gives the old code)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
