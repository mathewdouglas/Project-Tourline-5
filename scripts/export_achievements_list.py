"""Export a Recomp Achievements PS3 native list JSON from a local TROPHY.TRP.

Reads TROP.SFM from the player's own Gran Turismo 5 disc (e.g.
PS3_GAME/TROPDIR/NPWR00651_00/TROPHY.TRP) and writes a format-1 native list
JSON suitable for RecompLauncher's achievements/dev-lists/<game>.json or the
RecompStore developer hub. Platinum (id 0) is omitted per Recomp Achievements
SPEC.md (finishing the list earns Mastered).

Do not commit the generated JSON to this repository (it contains Sony/PD text).

Usage:
    python scripts/export_achievements_list.py <path-to-TROPHY.TRP> [-o out.json]
"""
from __future__ import annotations

import argparse
import json
import struct
import xml.etree.ElementTree as ET
from pathlib import Path

GRADE_POINTS = {
    "B": 5,
    "S": 10,
    "G": 50,
}


def read_trop_sfm(trp_path: Path) -> str:
    data = trp_path.read_bytes()
    if len(data) < 64:
        raise ValueError("TROPHY.TRP is too small")
    magic, _ver, fsize, nfiles, esize, _dev = struct.unpack(">IIQIII", data[:28])
    if magic != 0xDCA24D00:
        raise ValueError(f"unexpected TRP magic 0x{magic:08X}")
    off = 64
    for _ in range(nfiles):
        entry = data[off : off + esize]
        off += esize
        name = entry[:32].split(b"\x00", 1)[0].decode("ascii", "replace")
        e_off, e_sz = struct.unpack(">QQ", entry[32:48])
        if name == "TROP.SFM":
            if e_off + e_sz > len(data) or e_off + e_sz > fsize:
                raise ValueError("TROP.SFM entry out of bounds")
            return data[e_off : e_off + e_sz].decode("utf-8")
    raise ValueError("TROP.SFM not found inside TROPHY.TRP")


def build_list(trp_path: Path, game_id: str, versions: str) -> dict:
    root = ET.fromstring(read_trop_sfm(trp_path))
    achievements = []
    for node in root.findall("trophy"):
        tid = int(node.attrib["id"])
        grade = (node.attrib.get("ttype") or "B").upper()
        if tid == 0 or grade == "P":
            continue
        title = (node.findtext("name") or "").strip()
        desc = (node.findtext("detail") or "").strip()
        achievements.append(
            {
                "id": tid,
                "title": title,
                "description": desc,
                "points": GRADE_POINTS.get(grade, 5),
            }
        )
    return {
        "format": 1,
        "game": game_id,
        "source": "native",
        "console": "ps3",
        "versions": versions,
        "achievements": achievements,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("trp", type=Path, help="Path to PS3_GAME/TROPDIR/NPWR00651_00/TROPHY.TRP")
    ap.add_argument("--game", default="project-tourline-5", help="RecompLauncher catalog id")
    ap.add_argument("--versions", default=">=0.3.2", help="Version constraint for the list")
    ap.add_argument("-o", "--out", type=Path, help="Output JSON path (default: stdout)")
    args = ap.parse_args()

    payload = json.dumps(build_list(args.trp, args.game, args.versions), indent=2, ensure_ascii=False)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(payload + "\n", encoding="utf-8")
    else:
        print(payload)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
