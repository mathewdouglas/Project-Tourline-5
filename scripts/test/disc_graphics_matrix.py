"""Audit the ten Monza smoke logs without starting a game.

Use gt5boot -Monza -FrameTest with RSX_CMD_CHECK=1, GT5P_RESOLUTION=1440p,
GT5P_ULTRAWIDE=1, RSX_AA=off|dlss_q|dlaa and RSX_FG=0|2x. A 100 Hz display
needs RSX_FG_REFRESH_GUARD=0 for the test process to exercise generation.
Pass each log as TARGET:MODE:FG:FILE.err, e.g. 211:dlss_q:2x:smoke.err.
Keep the paired .out file in the same folder. Logs can share a warmed cache.
"""
import argparse
from pathlib import Path
import re

CASES = {(target, mode, fg) for target in ("104", "211")
         for mode in ("off", "dlss_q", "dlaa") for fg in ("0", "2x")
         if mode != "off" or fg != "0"}


def check(mode, fg, path):
    log = path.read_text(errors="replace")
    out = path.with_suffix(".out").read_text(errors="replace")
    failures = []
    if "resolution=1440p" not in out or "rendered 3440x1440" not in log:
        failures.append("wrong display mode")
    if "[milestone] RaceStart at " not in out or "screen RaceStart" not in log:
        failures.append("race not reached")
    if not re.search(r"\[cmd-check\].* 0 reports", log):
        failures.append("command validation missing")
    if re.search(r"\[cmd-check\].* [1-9]\d* reports|CMD_CHECK|PSO FAIL|pso_fail [1-9]|"
                 r"\[(?:dlss|fg)\].*(?:failed|disabled|generation paused)", log):
        failures.append("renderer error or fallback")
    if re.search(r"\[disc-pipelines\].*(?:mismatch|failed) [1-9]", log):
        failures.append("profile validation failed")
    dlss = re.findall(r"\[dlss\] eval #\d+ .*?: (\d+x\d+) -> 3440x1440", log)
    generated = re.findall(r"\[fg\] eval #\d+ .*?gen=1\): out 3440x1440, mv (\d+x\d+)", log)
    size = "2292x960" if mode == "dlss_q" else "3440x1440"
    if (set(dlss) != ({size} if mode != "off" else set()) or
            set(generated) != ({size} if fg == "2x" else set())):
        failures.append("unexpected or missing DLSS/FG evaluations")
    if mode != "off" and not re.search(r"\[mv\] per-object target .*?, 1 sample\b", log):
        failures.append("expected single-sample motion target")
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+")
    args = parser.parse_args()
    seen = set()
    failed = False
    for spec in args.logs:
        target, mode, fg, filename = spec.split(":", 3)
        key = target, mode, fg
        if key not in CASES or key in seen:
            parser.error(f"unexpected or repeated case {key}")
        seen.add(key)
        failures = check(mode, fg, Path(filename))
        print(*key, ", ".join(failures) if failures else "ok")
        failed |= bool(failures)
    if seen != CASES:
        parser.error(f"missing {sorted(CASES - seen)}")
    raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
