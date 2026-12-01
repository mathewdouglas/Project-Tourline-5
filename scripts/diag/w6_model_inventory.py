"""Inventory the model schema in existing private W6 fixtures. No game run.

The manager's input DMA precedes the capture's first MFC event. Inspect the
initial local-store header, using its original self EA to resolve header-local
pointers. This is a structural inventory, not native eligibility or CPU cost.
Uninterpreted fields keep their offsets as names. Raw bytes stay private.
"""
from __future__ import annotations

import argparse
import collections
import json
import pathlib
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "test"))
from w6_replay import load_fixture

MODEL_LS = 0x2C400


def inspect(path: pathlib.Path) -> dict:
    header, ls, _, ops, _, _ = load_fixture(path)
    u32 = lambda off: struct.unpack_from(">I", ls, off)[0]
    descriptor = 0xEB0 + header["wws_slot"] * 256
    # wwsjob's packed input-DMA size field, as used by the bounded capturer.
    size = (u32(descriptor + 8) >> 4) & 0xFFF00
    model = ls[MODEL_LS:MODEL_LS + size]
    result = {"fixture": str(path), "truncated": bool(header["truncated"]),
              "model_bytes": size, "mfc_ops": len(ops)}
    if len(model) < 0x180 or model[:4] != b"MDL3":
        result["inventory_error"] = "no complete MDL3 header input"
        return result
    w = lambda off: struct.unpack_from(">I", model, off)[0]
    h = lambda off: struct.unpack_from(">H", model, off)[0]
    base = w(8)

    def local(ea: int, n: int) -> int:
        off = (ea - base) & 0xFFFFFFFF
        if off > len(model) or n > len(model) - off:
            raise ValueError("range is outside the manager-delivered model header")
        return off

    result.update(model_ea=f"{base:08X}", nodes=h(0x10),
                  fields={f"h{o:03X}": f"{w(o):08X}" for o in
                          (0x20, 0x24, 0x44, 0x4C, 0x78, 0x7C, 0x104, 0x12C, 0x130)},
                  expression_groups=[])
    # AF00/AF40: sHDS +0x38 -> 16-byte group, group +8 ->
    # 16-byte expression record; B174 decodes the low six opcode bits.
    # Group count is the header's u16 +0x12C. Report both group halfwords;
    # require equal observed bounds rather than assuming unequal shapes fit.
    try:
        ng = h(0x12C)
        groups = local(w(0x134), ng * 16)
        for i in range(ng):
            at = groups + i * 16
            hi, lo = h(at), h(at + 2)
            group = {"index": i, "halfwords": [hi, lo],
                     "binding_ea": f"{w(at + 4):08X}", "programs": []}
            result["expression_groups"].append(group)
            if hi != lo or lo > 256:
                group["inventory_error"] = "unequal/unbounded group counts are not interpreted"
                continue
            records = local(w(at + 8), lo * 16)
            for j in range(lo):
                rec = records + j * 16
                n = h(rec + 2)
                code = local(w(rec + 4), n)
                deps = local(w(rec + 8), 2)
                nd = h(deps)
                local(w(rec + 8), 2 + nd * 2)
                program = model[code:code + n]
                group["programs"].append({"index": j, "result_scalars": h(rec),
                                          "code": program.hex(),
                                          "dependencies": [h(deps + 2 + k * 2) for k in range(nd)]})
    except (ValueError, struct.error) as e:
        result["inventory_error"] = str(e)
    return result


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("fixtures", nargs="+", type=pathlib.Path)
    ap.add_argument("--json", type=pathlib.Path, help="private detailed result path")
    args = ap.parse_args()
    files = [f for p in args.fixtures for f in (sorted(p.glob("w6_job_*.bin")) if p.is_dir() else [p])]
    if not files:
        ap.error("no fixture files")
    rows = [inspect(f) for f in files]
    if args.json:
        args.json.write_text(json.dumps(rows, indent=2) + "\n", encoding="utf-8")
    families = collections.defaultdict(list)
    for r in rows:
        families[r.get("model_ea", "unknown")].append(r)
    for model, rr in sorted(families.items(), key=lambda kv: -len(kv[1])):
        shapes = collections.Counter(tuple((g["halfwords"][0], g["halfwords"][1],
                                            tuple((p["result_scalars"], p["code"], tuple(p["dependencies"]))
                                                  for p in g["programs"])) for g in r.get("expression_groups", []))
                                     for r in rr)
        print(f"model {model}: {len(rr)} fixtures; nodes {sorted({r.get('nodes') for r in rr})}; "
              f"expression layouts {len(shapes)}; inventory incomplete "
              f"{sum('inventory_error' in r or any('inventory_error' in g for g in r.get('expression_groups', [])) for r in rr)}")
        for shape, n in shapes.items():
            print(f"  {n} fixtures: {shape}")
    print("Structural observations only; no eligibility, live coverage or cost measured.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
