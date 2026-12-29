import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from audio_trace_report import internal_gaps

class TraceTests(unittest.TestCase):
    def test_internal_silence_not_leading_or_trailing(self):
        # 10 ms blocks; only the two internal silent blocks count.
        rows=[(i*10_000_000,i*10_000_000+1000,480,480 if i in (0,3,4,7) else 0,0 if i in (0,3,4,7) else .08) for i in range(8)]
        self.assertEqual(internal_gaps(rows)["silent_frames"],960)
        self.assertEqual(internal_gaps(rows)["max_silent_run_frames"],960)
    def test_timestamp_hole_preserved(self):
        rows=[(0,100,480,0,.08),(30_000_000,30_000_100,480,0,.08)]
        self.assertEqual(internal_gaps(rows)["max_timestamp_gap_ms"],20)
    def test_reject_no_tone(self):
        with self.assertRaises(ValueError): internal_gaps([(0,1,480,480,0)])
