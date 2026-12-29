import unittest
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from display_benchmark import frame_stats

class DisplayBenchmarkTests(unittest.TestCase):
    def test_intervals_and_swap(self):
        rows=[(i*10000000,i*10000000+1000000) for i in range(900)]
        stats=frame_stats(rows)
        self.assertEqual(stats["interval_p95_ms"],10)
        self.assertEqual(stats["swap_p99_ms"],1)
        self.assertEqual(stats["frames"],900)
    def test_reject_invalid_trace(self):
        for rows in ([],[(1,2),(1,3)],[(3,2)],[(1,3),(2,4)]):
            with self.assertRaises(ValueError):frame_stats(rows)
