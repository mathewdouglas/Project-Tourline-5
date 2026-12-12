"""Exercise window selection and W4 slot accounting on a synthetic CPU trace."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

DIAG = Path(__file__).resolve().parents[1] / "diag" / "critpath.py"


class Capacity(unittest.TestCase):
    def check_trace(self, change=None, fail=None, options=("--window", "1", "2", "--w4")):
        lines = ["#qpc_hz 1000", "#tsc_hz 1000", "#armed 0 3000", "#thread 0 walker 7 0"]
        for i in range(4):
            t = i * 1000
            lines.append(f"{t},0,{i*2},u,0,0,0,{t}")
            if i < 3:
                lines.append(f"{t+1},0,{i*2+1},I,0,0,0,{t}")
        for lane in range(4):
            tid = lane + 1
            lines.extend([f"#thread {tid} lane{lane} 2 0",
                          f"{1100+100*lane},{tid},0,l,{1024+lane},1,0,0",
                          f"1900,{tid},2,L,{1024+lane},1,0,500"])
        trace = "\n".join(lines) + "\n"
        if change:
            self.assertIn(change[0], trace)
            trace = trace.replace(*change)
        with tempfile.TemporaryDirectory() as d:
            rec, out = Path(d) / "rec.csv", Path(d) / "result.json"
            rec.write_text(trace)
            run = subprocess.run([sys.executable, str(DIAG), str(rec), *options, "--json", str(out)],
                                 text=True, capture_output=True)
            if fail:
                self.assertNotEqual(run.returncode, 0)
                self.assertIn(fail, run.stderr)
                return
            self.assertEqual(run.returncode, 0, run.stderr)
            return json.loads(out.read_text())

    def test_window(self):
        data = self.check_trace()
        self.assertEqual(data["frames"], 1)
        w = data["w4"]
        self.assertEqual(w["lane_cpu_ms"], 2000)
        self.assertEqual(w["cpu_per_slot_ms"], 500)
        self.assertEqual(w["off_cpu_per_slot_ms"], 150)
        self.assertEqual(w["outside_runs_per_slot_ms"], 350)
        self.assertEqual([w[f"occupied_{i}_ms"] for i in range(5)], [200, 100, 100, 100, 500])
        self.assertEqual(w["frame_ms"], data["mean_ms"])

    def test_original_scope(self):
        data = self.check_trace(options=())
        self.assertEqual(data["frames"], 3)
        self.assertNotIn("w4", data)

    def test_park(self):
        # Wait once without a covering write, retry, then wake 10 ms after
        # the matching PUT. The earlier wait stays unattributed.
        io = 0x1000000
        rows = [
            f"1200,0,4,k,{io},200,5,1100", f"1210,0,5,i,{io},0,0,1110",
            f"1240,0,6,I,{io},0,0,1110", f"1241,0,7,k,{io},200,9,1111",
            f"1250,0,8,i,{io},0,0,1120", f"1300,0,9,I,{io},0,0,1120",
            "2000,0,10,u,0,0,0,2000", "2001,0,11,I,0,0,0,2000",
            "3000,0,12,u,0,0,0,3000", "1290,1,1,w,192,16,2,100",
        ]
        original = "2000,0,4,u,0,0,0,2000\n2001,0,5,I,0,0,0,2000\n3000,0,6,u,0,0,0,3000"
        data = self.check_trace((original, "\n".join(rows)))
        self.assertEqual(data["w4"]["park_ms"], {
            "prior_same_address_ms": 30, "before_put_ms": 40, "after_put_ms": 10})
        self.assertEqual(data["resource_ms"]["SPU w4 lane running"], 50)

    def test_reject(self):
        self.check_trace(("1100,1", "900,1"), "crosses cycle start")
        self.check_trace(("1900,1", "2100,1"), "crosses cycle end")
        self.check_trace(("L,1024,1", "L,1024,2"), "invalid lane pair")
        self.check_trace(("lane0 2 0", "lane0 2 1"), "drop-free")
        self.check_trace(options=("--window", "2", "2"), fail="window requires")


if __name__ == "__main__":
    unittest.main()
