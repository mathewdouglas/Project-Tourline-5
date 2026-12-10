#!/usr/bin/env python3
"""Offline checks of the release gate's soak parser (Gate 6) on synthetic
RSX_FRAME_CSV files: windows, race-clock ratio, hang gap, queue growth and a
torn last line. No game run."""
from __future__ import annotations

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_gate as rg  # noqa: E402

COLS = ["frame", "clock_ms", "walker_active_ms", "replay_work_ms", "dxgi_hr", "dxgi_present_cnt", "present_ret_qpc_ms"]
fails = 0


def check(name: str, ok: bool, detail: str = "") -> None:
    global fails
    print(f"{'PASS' if ok else 'FAIL'} {name} {detail}")
    fails += 0 if ok else 1


def write(path: Path, seconds: float, *, pre_s: float = 30.0, gap_at: float | None = None, gap_ms: float = 0.0,
          queue_after: float | None = None, clock_rate: float = 1.0, torn: bool = False, lap_s: float = 0.0) -> None:
    lines = [",".join(COLS)]
    q, frame, clk, shown = 1000.0, 0, 0.0, 0
    t = -pre_s
    while t < seconds:
        dt = 1000.0 / 60.0
        if gap_at is not None and abs(t - gap_at) < dt / 2000.0:
            dt += gap_ms
        q += dt
        t += dt / 1000.0
        frame += 1
        if t > 0:
            clk += dt * clock_rate
            if lap_s and clk >= lap_s * 1000.0:
                clk = 1.0  # lap reset
        held = 2 if (queue_after is not None and t >= queue_after) else 0
        shown = max(shown, frame - held)
        c = 0 if t < -pre_s + 5 else (clk if t > 0 else 5.0)  # countdown: valid, still
        lines.append(f"{frame},{c:.0f},4.0,3.0,0,{shown},{q:.3f}")
    if torn:
        lines.append("99999,12")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


with tempfile.TemporaryDirectory() as d:
    p = Path(d) / "f.csv"

    write(p, 600, lap_s=100)
    m = rg.parse_soak_csv(p, 120)
    check("steady race at 1x", 0.99 <= m["overall"]["clock_ratio"] <= 1.01, f"clock {m['overall']['clock_ratio']}")
    check("countdown excluded from clock", m["race_seconds"] > 600, f"race {m['race_seconds']} s")
    check("windows 60 FPS", abs(m["early"]["fps"] - 60) < 0.5 and abs(m["late"]["fps"] - 60) < 0.5)
    check("no queue", m["late"]["queue_mean"] - m["early"]["queue_mean"] < 0.1)

    write(p, 600, gap_at=300.0, gap_ms=3000.0)
    m = rg.parse_soak_csv(p, 120)
    check("hang gap found", m["max_gap_ms"] > 2900, f"max gap {m['max_gap_ms']}")

    write(p, 600, queue_after=400.0)
    m = rg.parse_soak_csv(p, 120)
    check("queue growth found", m["late"]["queue_mean"] - m["early"]["queue_mean"] > 1.5,
          f"{m['early']['queue_mean']} -> {m['late']['queue_mean']}")

    write(p, 600, clock_rate=0.9)
    m = rg.parse_soak_csv(p, 120)
    check("slow clock found", m["overall"]["clock_ratio"] < 0.92, f"clock {m['overall']['clock_ratio']}")

    write(p, 600, torn=True)
    m = rg.parse_soak_csv(p, 120)
    check("torn last line skipped", m["frames"] > 30000)

    write(p, 100)
    try:
        rg.parse_soak_csv(p, 120)
        check("short race refused", False)
    except RuntimeError:
        check("short race refused", True)

print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
