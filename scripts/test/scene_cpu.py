"""Offline boundary checks for the scene CPU report."""
import csv
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from scene_cpu import measure


def reject(path, message):
    try:
        measure(path, 2000, 2200)
    except ValueError as exc:
        assert message in str(exc), exc
    else:
        raise AssertionError(message)


with tempfile.TemporaryDirectory() as temp:
    path = Path(temp) / "frames.csv"
    times = path.with_suffix(".times")
    fields = "frame clock_ms present_ret_qpc_ms dxgi_hr dxgi_present_cnt draws pso_new_creates pso_create_ms".split()
    rows = [[i, 2000 + 20*i, 500 + 25*i, 0, 10+i, 2000, 0, 0] for i in range(11)]

    def save():
        with path.open("w", newline="") as file:
            writer = csv.writer(file)
            writer.writerow(fields)
            writer.writerows(rows)
            file.write("11,2220,")

    save()
    times.write_text("490 1.0\n590 1.2\n690 1.4\n790 1.6\n")
    result = measure(path, 2000, 2200)
    assert abs(result["clock"] - 0.8) < 1e-9 and result["fps"] == 40
    assert abs(result["cpu_ms_frame"] - 50) < 1e-6
    assert abs(result["cores"] - 2) < 1e-6
    assert abs(result["cpu_s_sim_s"] - 2.5) < 1e-6
    times.write_text("490 1.0\n790 1.6\n")
    reject(path, "gap")
    times.write_text("510 1.0\n750 1.6\n")
    reject(path, "span")
    rows[4][3] = 1
    save()
    reject(path, "failed present")
    rows[4][3] = 0
    rows.pop(4)
    save()
    reject(path, "discontinuous")
print("scene_cpu offline checks passed")
