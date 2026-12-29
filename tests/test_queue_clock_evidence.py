import unittest
from queue_clock_evidence import inspect

class QueueClockTests(unittest.TestCase):
    def log(self,mode=1):
        t=10000000000
        lines=[]
        for i in range(4):
            q=t+i*10000000+(10000000 if i>=2 else 0)
            obs=q+(1000000 if i!=1 else 40000000)
            used=q-10000000 if mode else obs-10000000
            lines.append(f"info: AB_PW_CLOCK {obs} {q} {q} {i*480} 480 {used} 480 48000 4 0 0 {mode}")
        return "\n".join(lines+[f"info: AB_PW_SUMMARY 4 0 {4 if mode else 0} {0 if mode else 4} 0"])
    def test_queue_gap_not_erased(self):
        r=inspect(self.log())
        self.assertTrue(r["complete"])
        self.assertEqual(r["queue_discontinuities"]["count_over_2ms"],1)
        self.assertEqual(r["used_discontinuities"]["count_over_2ms"],1)
        self.assertEqual(r["callback_age_ms"]["max"],40)
    def test_missing_trace(self):
        self.assertFalse(inspect(self.log().replace("SUMMARY 4 0","SUMMARY 4 1"))["complete"])
        self.assertFalse(inspect(self.log().replace("SUMMARY 4 0 4 0","SUMMARY 4 0 3 1"))["complete"])
    def test_selected_timestamp_provenance(self):
        log=self.log()
        self.assertTrue(inspect(log)["queue_mode_fully_applied"])
        self.assertFalse(inspect(self.log(0))["queue_mode_fully_applied"])
        self.assertFalse(inspect(log.replace("9990000000","9991000000"))["complete"])
