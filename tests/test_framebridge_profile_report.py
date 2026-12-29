import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from framebridge_profile_report import report
from test_gpu_fanout_report import sample

class ProfileReport(unittest.TestCase):
    def test_stage_breakdown_and_slow_call(self):
        row="FB_PROFILE 1000000 800000 0 100000 20000 10000 0 50000\n"
        log=sample("shared")+row*360
        result=report(log)
        self.assertEqual(result["calls"],360)
        self.assertEqual(result["slowest"][0]["dominant"],"graphics_wait")
        self.assertAlmostEqual(result["stages"]["graphics_wait"]["p50"],.8)
        for bad in (log[:-len(row)],log.replace("1000000 800000","100000 800000")):
            with self.assertRaises(ValueError):report(bad)
