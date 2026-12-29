import unittest
from correction import propose, verify

def run(bias, jitter=0, source=80, offset=100):
    rows=[dict(id=i,source_delta_ms=source,output_delta_ms=source+bias+(jitter if i%2 else -jitter),
               transport_delta_ms=bias+(jitter if i%2 else -jitter)) for i in range(1,9)]
    return dict(complete=True,matched=8,expected=8,clock="interleaved_output_pts",events=rows,
                fixture_offset_ms=offset)

class CorrectionTests(unittest.TestCase):
    def test_preserve_source_timing(self):
        p=propose([run(99),run(101)],100)
        self.assertEqual(p["status"],"propose")
        self.assertEqual(p["target_ms"],0)
        self.assertTrue(verify(p,[run(2,offset=0),run(-2,offset=0)])["accepted"])
    def test_no_change_for_small_bias(self):
        self.assertEqual(propose([run(4),run(5)],100)["status"],"no_change")
    def test_decline_unstable_or_incomplete(self):
        for reports in ([run(60),run(100)], [run(80,25),run(80,25)], [run(80),dict(run(80),complete=False)],
                        [run(80),dict(run(80),fixture_offset_ms=80)], [run(80),dict(run(80),clock="raw")],
                        [run(80),run(80,source=120)]):
            self.assertEqual(propose(reports,100)["status"],"hold")
    def test_decline_unavailable_advance(self):
        self.assertEqual(propose([run(160),run(160)],100)["status"],"hold")
    def test_reject_worse_remeasurement(self):
        p=propose([run(99),run(101)],100)
        self.assertFalse(verify(p,[run(90,offset=0),run(90,offset=0)])["accepted"])
        self.assertFalse(verify(p,[run(0,offset=100),run(0,offset=100)])["accepted"])
