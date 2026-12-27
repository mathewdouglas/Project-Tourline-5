"""What the port's environment switches cost, and which are leftovers.

    python scripts/diag/switch_audit.py [--uncached] [--rejected] [--csv FILE]

Reads the source of the port and of the patched runtime (PS3RECOMP_DIR, else scratch/runtime). A switch that is read
once and kept in a variable costs one well predicted branch. One that calls getenv each time costs about 0.1 to 1 us
and a lock, so those matter in code that runs per draw, per job or per block transfer. --uncached lists the reads that
are not kept, with the function they are in; whether that function is hot has to be looked at by hand.
--rejected lists where the switches in AGENTS.md's "Tried and not kept" still are in the code.
"""
import argparse, csv, os, pathlib, re, sys
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
GET = re.compile(r'\bgetenv\(\s*"([A-Z][A-Z0-9_]+)"')
FUNC = re.compile(r'^[A-Za-z_].*?\b([A-Za-z_]\w*)\s*\([^;]*$')

def files():
    for base, dirs in ((ROOT, ["src", "launcher"]), (RT, ["libs", "runtime"])):
        for d in dirs:
            for p in sorted((base / d).rglob("*")):
                if p.suffix in (".c", ".cpp", ".h") and "tests" not in p.parts:
                    yield p, p.relative_to(base).as_posix()

def kept(lines, i):
    """Is the read at line i done only once? Looks for the port's idioms close to it."""
    here = " ".join(lines[max(0, i - 5):i + 1])
    line = lines[i]
    if re.search(r'\bstatic\b[^;=]*=\s*(\[|getenv|\()', line): return True                      # C++: static x = ...
    if re.search(r'\bstatic\b[^;]*=\s*\[', " ".join(lines[max(0, i - 3):i + 1])): return True
    if re.search(r'if\s*\((__builtin_expect\()?\s*\(?\s*!?\w[\w.\[\]]*\s*(<\s*0|==\s*-\d|==\s*1\b|==\s*~|\)|==\s*0x)', here): return True
    if re.search(r'(InitOnce|call_once|_init\b|_once\b)', here): return True
    return False

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--uncached", action="store_true"); ap.add_argument("--rejected", action="store_true"); ap.add_argument("--csv")
    a = ap.parse_args()
    reads, where = [], {}
    texts = {name: p.read_text(encoding="utf-8", errors="replace") for p, name in files()}
    # ps3emu/getenv_cache.h: getenv remembers its answer at each place it is called from, also in headers included after it
    cached = {n for n, t in texts.items() if "ps3emu/getenv_cache.h" in t}
    inside = {pathlib.PurePosixPath(h).name for n in cached for h in re.findall(r'#include "([^"]+\.h)"', texts[n])}
    for name, text in texts.items():
        lines = text.splitlines()
        remembered = name in cached or (name.endswith(".h") and pathlib.PurePosixPath(name).name in inside)
        fn = "?"
        for i, l in enumerate(lines):
            if l[:1] not in " \t#/*{}" and l:
                m = FUNC.match(l)
                if m: fn = m.group(1)
            for m in GET.finditer(l):
                r = (m.group(1), name, i + 1, fn, remembered or kept(lines, i))
                reads.append(r); where.setdefault(r[0], []).append(r)
    docs = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in [ROOT / "AGENTS.md", ROOT / "README.md", *(ROOT / "docs").glob("*.md")])
    said = {n for n in where if n in docs}
    print(f"{len(where)} switches, {len(reads)} reads in {len({r[1] for r in reads})} files; {len(where) - len(said)} switches are in no document")
    print(f"{sum(1 for r in reads if not r[4])} reads are not seen to be kept")
    if a.uncached:
        for r in reads:
            if not r[4]: print(f"  {r[1]}:{r[2]}  {r[0]}  in {r[3]}")
    if a.rejected:
        t = (ROOT / "AGENTS.md").read_text(encoding="utf-8")
        t = t[t.index("## Tried and not kept"):t.index("## Where things are")]
        for n in sorted(set(re.findall(r'`([A-Z][A-Z0-9_]{5,})', t))):
            w = where.get(n, [])
            print(f"  {n}: " + (", ".join(f"{r[1]}:{r[2]}" for r in w) if w else "not read any more"))
    if a.csv:
        with open(a.csv, "w", newline="", encoding="utf-8") as f:
            c = csv.writer(f); c.writerow(["switch", "file", "line", "function", "kept", "documented"])
            c.writerows([*r, r[0] in said] for r in reads)
    return 0
sys.exit(main())
