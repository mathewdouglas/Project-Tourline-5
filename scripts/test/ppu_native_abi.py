"""Do the callers of a natively replaced PPU function read what the native code leaves
different? Static check over the game executable (input/EMAIN.ELF).

    .venv\\Scripts\\python scripts\\test\\ppu_native_abi.py [0x00D42090] [--keep r3]

The native block copy (src/gt5p_ppu_native.cpp) sets only r3 (and r4); the lifted function
leaves other values in the volatile registers it clobbers (r0, r4-r12, ctr, xer, cr0, cr1,
cr5-cr7). Under the PPC64 ELF ABI no caller may read those after the call. This checks it:
from every return point (the instruction after each `bl` to the function) it follows the
code, both ways at conditional branches, up to --depth instructions per path, and reports
any read of a volatile register before the path writes it. A path ends at a return, an
indirect branch or a call (which clobbers them all again), or at the depth limit
(reported as unresolved, not as clean). Tail branches (`b` to the function) return into
their caller's caller and are listed only.
"""
import argparse, os, struct, sys
_here = os.path.dirname(os.path.abspath(__file__))
sys.path = [p for p in sys.path if os.path.abspath(p or ".") != _here]
from capstone import Cs, CS_ARCH_PPC, CS_MODE_64, CS_MODE_BIG_ENDIAN
from capstone import ppc as cppc

ap = argparse.ArgumentParser()
ap.add_argument("func", nargs="?", default="0x00D42090")
ap.add_argument("--keep", default="r3", help="registers the native code leaves as the lifted one does")
ap.add_argument("--depth", type=int, default=48)
a = ap.parse_args()
target = int(a.func, 16)
keep = set(a.keep.split(","))

elf = os.path.join(_here, "..", "..", "input", "EMAIN.ELF")
d = open(elf, "rb").read()
ph_off = struct.unpack(">Q", d[0x20:0x28])[0]; ph_esz, ph_n = struct.unpack(">HH", d[0x36:0x3A])
segs = []
for i in range(ph_n):
    o = ph_off + i * ph_esz
    typ, flags = struct.unpack(">II", d[o:o + 8])
    off, va = struct.unpack(">QQ", d[o + 8:o + 24]); fsz = struct.unpack(">Q", d[o + 32:o + 40])[0]
    if typ == 1: segs.append((va, off, fsz, flags & 1))
def word(va):
    for base, off, fsz, x in segs:
        if base <= va < base + fsz - 3:
            return struct.unpack(">I", d[off + va - base:off + va - base + 4])[0]
    return None

md = Cs(CS_ARCH_PPC, CS_MODE_64 + CS_MODE_BIG_ENDIAN); md.detail = True
cache = {}
def insn(va):
    if va not in cache:
        w = word(va)
        cache[va] = next(md.disasm(struct.pack(">I", w), va), None) if w is not None else None
    return cache[va]

VOL = {f"r{i}" for i in [0] + list(range(4, 13))} | {"ctr", "xer", "cr0", "cr1", "cr5", "cr6", "cr7"}
VOL -= keep
COND = ("beq", "bne", "blt", "bgt", "ble", "bge", "bso", "bns", "bun", "bnu", "bdnz", "bdz", "bc")
def regs(i):
    """(read, written) register names. This capstone has no regs_access for PPC, so from
    the operands: the first operand is the destination except for stores, compares,
    branches and a few read-modify-write forms; record forms (".") also write cr0."""
    m = i.mnemonic.rstrip("+-")
    rd = {i.reg_name(x) for x in i.regs_read}; wr = {i.reg_name(x) for x in i.regs_write}
    ops = list(i.operands)
    names = []
    for o in ops:
        if o.type == cppc.PPC_OP_REG: names.append(("reg", i.reg_name(o.reg)))
        elif o.type == cppc.PPC_OP_MEM: names.append(("mem", i.reg_name(o.mem.base) if o.mem.base else None))
        else: names.append(("imm", None))
    def regs_of(lst): return {n for t, n in lst if n}
    if m.startswith("cr"):                      # cr logical: operands are CR bit numbers
        bits = [int(x) for x in i.op_str.replace(" ", "").split(",") if x.isdigit()]
        if bits: wr.add(f"cr{bits[0] // 4}"); rd |= {f"cr{b // 4}" for b in bits[1:]}
    elif m.startswith("st") or m.startswith("dcb") or m.startswith("icb"):
        rd |= regs_of(names)
        if m.endswith("u") or m.endswith("ux"): wr |= {n for t, n in names if t == "mem" and n}
    elif m.startswith("cmp") or m.startswith("fcmp"):
        if names and names[0][0] == "reg" and names[0][1].startswith("cr"):
            wr.add(names[0][1]); rd |= regs_of(names[1:])
        else:
            wr.add("cr0" if not m.startswith("fcmp") else "cr0"); rd |= regs_of(names)
    elif m.startswith("b"):
        # capstone lists ctr as an implicit read of every conditional branch; only the
        # decrementing forms and bctr read it
        if not m.startswith(("bdnz", "bdz", "bctr")): rd.discard("ctr")
        rd |= regs_of(names)
        if m.startswith(COND) and not m.startswith(("bctr", "blr")) and not any(n and n.startswith("cr") for t, n in names) and not m.startswith(("bdnz", "bdz")):
            rd.add("cr0")
        if m.startswith(("bdnz", "bdz")): rd.add("ctr"); wr.add("ctr")
    elif m in ("mtctr", "mtlr", "mtxer"):
        wr.add(m[2:]); rd |= regs_of(names)
    elif m in ("mfctr", "mflr", "mfxer"):
        rd.add(m[2:]); wr |= regs_of(names[:1])
    elif m == "mfcr":
        rd |= {f"cr{k}" for k in range(8)}; wr |= regs_of(names[:1])
    elif m.startswith("mtcr"):
        wr |= {f"cr{k}" for k in range(8)}; rd |= regs_of(names[-1:])
    else:
        if names:
            t, n = names[0]
            if t == "reg" and n: wr.add(n)
            rd |= regs_of(names[1:])
            if m.startswith(("rlwimi", "rldimi", "insrwi", "insrdi")) and n: rd.add(n)
            if t == "mem" or (m.startswith("l") and m.endswith(("u", "ux"))):
                wr |= {n2 for t2, n2 in names if t2 == "mem" and n2}
    if i.mnemonic.endswith("."): wr.add("cr0")
    if m.startswith(("sraw", "srad")): wr.add("xer")     # shift right algebraic sets the carry
    if m.startswith(("addc", "adde", "subfc", "subfe", "addic", "subfic", "addze", "addme", "subfze", "subfme")):
        wr.add("xer")
        if m.startswith(("adde", "subfe", "addze", "addme", "subfze", "subfme")): rd.add("xer")
    return rd, wr

# call sites
calls, tails = [], []
for base, off, fsz, x in segs:
    if not x: continue
    for va in range(base, base + fsz - 3, 4):
        w = struct.unpack(">I", d[off + va - base:off + va - base + 4])[0]
        if (w >> 26) != 18: continue
        li = w & 0x03FFFFFC
        if li & 0x02000000: li -= 0x04000000
        t = (li if (w & 2) else va + li) & 0xFFFFFFFF
        if t != target: continue
        (calls if (w & 1) else tails).append(va)
print(f"func_{target:08X}: {len(calls)} call sites, {len(tails)} tail branches; checking reads of {sorted(VOL)}")

bad, unresolved, clean = [], 0, 0
for site in calls:
    viol, unres = [], False
    stack = [(site + 4, frozenset(), 0)]
    seen = set()
    while stack:
        va, written, n = stack.pop()
        if (va, written) in seen: continue
        seen.add((va, written))
        if n >= a.depth: unres = True; continue
        i = insn(va)
        if i is None: unres = True; continue
        rd, wr = regs(i)
        hit = (rd & VOL) - written
        if hit:
            viol.append(f"{va:08X} {i.mnemonic} {i.op_str} reads {','.join(sorted(hit))}")
        m = i.mnemonic
        written = written | (wr & VOL)
        if m in ("blr", "bctr", "blrl", "bctrl") or m.startswith("bl") and m not in ("blt", "ble", "blt-", "blt+", "ble-", "ble+") and not m.startswith("blr"):
            # bl (call): the callee clobbers the volatile set; returns and indirect jumps end the path
            continue
        if m.startswith("b") and i.op_str:
            ops = [o for o in i.operands if o.type == cppc.PPC_OP_IMM]
            tgt = ops[-1].imm & 0xFFFFFFFF if ops else None
            if m == "b":
                if tgt is not None: stack.append((tgt, written, n + 1))
                continue
            if tgt is not None: stack.append((tgt, written, n + 1))
            if m in ("blr", "bctr"): continue
        stack.append((va + 4, written, n + 1))
    if viol: bad.append((site, viol))
    elif unres: unresolved += 1
    else: clean += 1
print(f"clean: {clean}; unresolved within {a.depth} instructions (no read found before the limit): {unresolved}; "
      f"reads of a volatile register: {len(bad)}")
for site, v in bad[:20]:
    print(f"  call at {site:08X}: " + "; ".join(v[:3]))
sys.exit(1 if bad else 0)
