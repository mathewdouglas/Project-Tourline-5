"""Compare both preload modes on identical recorded D3D12 race sessions.

Pass the compiler-specific *pre-race* cache directory followed by one or
more warmup-v1/race-sessions/*.txt files. Bytecode file presence is an
upper bound. Only the running renderer verifies the final pipeline hash.
"""
import argparse
from pathlib import Path
import re


def candidates(profile, cache):
    files = {p.stem.lower() for p in cache.glob("*.dxbc") if p.is_file()}
    all_ids, race_ids = set(), set()
    pattern = re.compile(
        r"\{0x([0-9a-f]{16})ull,0x([0-9a-f]{16})ull,0x([0-9a-f]{16})ull,\d+,([123])\},"
    )
    for line in profile.read_text(encoding="ascii").splitlines():
        if not line.lstrip().startswith("{0x"):
            continue
        match = pattern.fullmatch(line.strip())
        if not match:
            raise ValueError(f"Unexpected pipeline entry in {profile}")
        key, vs, ps, flags = match.groups()
        if vs in files and ps in files:
            all_ids.add(key)
            if int(flags) & 2:
                race_ids.add(key)
    if not all_ids:
        raise ValueError("No matching shader pairs. Check the compiler cache and profile.")
    return all_ids, race_ids


def session_ids(path):
    ids = set()
    for line in path.read_text(encoding="ascii").splitlines():
        key, ms = line.split()
        if not re.fullmatch(r"[0-9a-fA-F]{16}", key) or not ms.isdecimal():
            raise ValueError(f"Invalid race session line in {path}")
        ids.add(key.lower())
    if not ids:
        raise ValueError(f"Empty session {path}")
    return ids


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("sessions", type=Path, nargs="+")
    parser.add_argument("--profile", type=Path,
                        default=Path(__file__).resolve().parents[2] / "src/gt5p_disc_pipelines.inc")
    args = parser.parse_args()
    full, race = candidates(args.profile, args.cache)
    print(f"Candidate pairs: all {len(full)}, race {len(race)}")
    for path in args.sessions:
        drawn = session_ids(path)
        print(f"{path}: {len(drawn)} drawn, all {len(full & drawn)}, race {len(race & drawn)}, "
              f"menu-only matches lost {len((full - race) & drawn)}")
