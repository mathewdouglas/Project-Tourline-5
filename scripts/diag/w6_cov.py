#!/usr/bin/env python3
"""Observation-only structural coverage of the native W6 pass (src/gt5p_native_w6.h).

  w6_cov.py build <out dir>   relink the engine in build/ with the probe
                              (scripts/diag/w6_cov_probe.cpp) into <out dir>/gt5.exe
  w6_cov.py read <csv>        summarise one window

The build directory is only read: two lifted units are compiled from private copies
with the probe's calls and every other object is the one already there. Run the result
with GT5P_W6_COV=<start s>,<len ms> (unset = the probe does nothing).
"""
import collections
import csv
import pathlib
import re
import shutil
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "scripts" / "test"))
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"
LLD = r"C:\Program Files\LLVM\bin\lld-link.exe"


def build(out: pathlib.Path) -> None:
    import native_w6
    B = REPO / "build"
    out.mkdir(parents=True, exist_ok=True)
    ninja = shutil.which("ninja")
    cmds = subprocess.run([ninja, "-t", "commands", "gt5.exe"], cwd=B, capture_output=True, text=True, check=True).stdout.splitlines()
    body = native_w6.patched_body().replace("if (w6_entry_hook(ctx)) { SPU_RET(ctx); }", "w6cov_pass_enter(ctx);")
    body = body.replace("w6_exit_hook(ctx);", "w6cov_pass_exit(ctx);").replace(
        "int w6_entry_hook(spu_context*); void w6_exit_hook(spu_context*);",
        "void w6cov_pass_enter(spu_context*); void w6cov_pass_exit(spu_context*);")
    # observer hook newer than the objects in build/
    body = body.replace("gt5p_chain_w6_push(ctx); /* spu_native_patch */", "")
    wws = native_w6.LIFTED_WWS.read_text()
    for k in ("start", "end"):
        call = f"gt5p_chain_body_{k}(ctx); /* spu_native_patch */"
        assert wws.count(call) == 1
        wws = wws.replace(call, call + f" w6cov_body_{k}(ctx);")
    decl = "void gt5p_chain_body_end(spu_context* ctx);"
    assert decl in wws
    wws = wws.replace(decl, "void w6cov_body_start(spu_context*); void w6cov_body_end(spu_context*); " + decl, 1)
    swap = {}
    for name, text in (("b0173BF00", body), ("wwsjob", wws)):
        d = out / name
        shutil.copytree(REPO / "generated" / "spu_lifted" / name, d, dirs_exist_ok=True,
                        ignore=lambda _d, n: [x for x in n if not x.endswith(".h")])
        src = d / "spu_recomp.c"
        src.write_text(text.replace('"../../runtime/spu/spu_helpers.h"', '"spu_helpers.h"'))
        line = next(c for c in cmds if c.rstrip().endswith(rf"spu_lifted\{name}\spu_recomp.c"))
        head = re.sub(r"-clang:-M[DTF]\S*", "", line).split(" -c -- ")[0]
        head = head.replace(rf"/FoCMakeFiles\gt5p.dir\generated\spu_lifted\{name}\spu_recomp.c.obj", f"/Fo{d}\\w.obj")
        subprocess.run(f"{head} -c -- {src}", cwd=B, check=True)
        swap[name] = d / "w.obj"
    rt = REPO / "scratch" / "runtime"
    inc = f'/I"{REPO / "src"}" /I"{rt / "runtime" / "spu"}" /I"{rt / "include"}"'
    extra = []
    for src in (REPO / "src" / "gt5p_native_w6.cpp", REPO / "scripts" / "diag" / "w6_cov_probe.cpp"):
        o = out / (src.stem + ".obj")
        subprocess.run(f'"{CLANG}" /nologo /O2 /DNDEBUG /MD /EHsc /std:c++17 /W3 -msse4.1 -ffp-contract=off {inc} /c "{src}" /Fo"{o}"', check=True)
        extra.append(str(o))
    text = (B / "build.ninja").read_text().splitlines()
    i = next(k for k, l in enumerate(text) if l.startswith("build gt5.exe: "))
    inputs = text[i].split(": ", 1)[1].split("|")[0].split()[1:]
    libs = next(l for l in text[i:] if l.strip().startswith("LINK_LIBRARIES")).split("=", 1)[1].split()
    objs = []
    for x in inputs:
        name = next((k for k in swap if x.endswith(f"spu_lifted\\{k}\\spu_recomp.c.obj")), None)
        objs.append(str(swap[name]) if name else x)
    assert sum(o.endswith("w.obj") for o in objs) == 2
    (out / "link.rsp").write_text("\n".join(objs + extra + libs))
    bat = out / "link.cmd"
    bat.write_text("\n".join(["@echo off", f'call "{native_w6.find_vs_vcvars()}" >nul',
                              f'"{LLD}" /nologo @"{out / "link.rsp"}" /out:"{out / "gt5.exe"}" /machine:x64 /MAP:"{out / "gt5.map"}" '
                              "/INCREMENTAL:NO /subsystem:console /call-graph-profile-sort:no", ""]))
    subprocess.run(["cmd", "/c", str(bat)], cwd=B, check=True)
    for f in B.glob("*.dll"):
        shutil.copy2(f, out)
    print(out / "gt5.exe")


def read(path: pathlib.Path) -> None:
    lines = path.read_text().splitlines()
    freq = int(lines[0].split()[2])

    def ms(q: float) -> float:
        return q * 1000.0 / freq

    rows = list(csv.DictReader(lines[1:]))
    print(f"{lines[0][2:]}; {len(rows)} W6 jobs; window "
          f"{ms(max(int(r['body1']) for r in rows) - min(int(r['body0']) for r in rows)):.1f} ms")
    g = collections.defaultdict(list)
    for r in rows:
        r["body"] = ms(int(r["body1"]) - int(r["body0"]) - int(r["rec"]))
        r["pass"] = ms(int(r["pass1"]) - int(r["pass0"])) if r["status"] != "NO_PASS" else 0.0
        g[r["status"] if r["src_ea"] == "0173BF00" else f"body {r['src_ea']}"].append(r)
    total = sum(r["body"] for r in rows)
    print(f"{'result':32s} {'jobs':>6s} {'%jobs':>6s} {'body ms':>9s} {'%body':>6s} {'pass ms':>9s} {'us/job':>7s} {'instances':>9s}")
    for k, v in sorted(g.items(), key=lambda kv: -sum(r["body"] for r in kv[1])):
        b = sum(r["body"] for r in v)
        print(f"{k:32s} {len(v):6d} {100 * len(v) / len(rows):6.1f} {b:9.2f} {100 * b / total:6.1f} "
              f"{sum(r['pass'] for r in v):9.2f} {1000 * b / len(v):7.1f} {sum(int(r['instances']) for r in v):9d}")
    print(f"total body {total:.2f} ms; probe work {ms(sum(int(r['rec']) for r in rows)):.2f} ms, taken out of the body figures")
    for what in ("magic", "desc_size"):
        c = collections.defaultdict(lambda: [0, 0.0])
        for r in rows:
            e = c[(r["status"], r[what])]
            e[0] += 1
            e[1] += r["body"]
        print(f"by {what}:", "; ".join(f"{k[0]} {k[1]}: {n} jobs {b:.1f} ms" for k, (n, b) in sorted(c.items(), key=lambda kv: -kv[1][1])[:8]))
    ok = [r for r in rows if r["status"] == "OK"]
    if ok:
        chg = [r for r in ok if int(r["changed"])]
        print(f"eligible: {len(ok)} jobs, {len({r['pass_ea'] for r in ok})} distinct pass addresses; read data changed while the lifted "
              f"pass ran: {len(chg)}; recognition after the pass not OK: {sum(r['again'] != 'OK' for r in ok)}")
        print("  first changed read:", collections.Counter((r["chg_ea"], r["chg_n"]) for r in chg).most_common(6))


if __name__ == "__main__":
    build(pathlib.Path(sys.argv[2])) if sys.argv[1] == "build" else read(pathlib.Path(sys.argv[2]))
