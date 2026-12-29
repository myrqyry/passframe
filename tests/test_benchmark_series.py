import unittest
from replay_benchmark import summarize_pairs, pair_order, obs_metrics

class SeriesTests(unittest.TestCase):
    def test_balanced_order(self):
        self.assertEqual(pair_order(4),[("off","on"),("on","off"),("off","on"),("on","off")])
        for n in (0,17,True):
            with self.assertRaises(ValueError):pair_order(n)
    def test_run_level_summary(self):
        rows=[dict(mode=2,p95_interval_change_ms=d,p99_interval_change_ms=d*2,
                   timing_record_rate_change_pct=-d,stall_change=0) for d in (-1,2,0,1)]
        r=summarize_pairs(rows)
        self.assertEqual(r["pairs"],4)
        self.assertEqual(r["p95_change_ms"]["mean"],.5)
        self.assertEqual(r["p95_change_ms"]["min"],-1)
        self.assertEqual(r["p95_change_ms"]["max"],2)
        self.assertAlmostEqual(r["p95_change_ms"]["sd"],1.2909944487)
        self.assertFalse(r["qualified_overhead_bound"])
        with self.assertRaises(ValueError):summarize_pairs([rows[0],dict(rows[1],mode=3)])
    def test_native_counter_window(self):
        lines="\n".join([
            "OBS_PERF 1000000000 60 1 60 0 1000000 60.0 16666666",
            "OBS_PERF 2000000000 120 2 120 1 2000000 60.0 16666666",
            "OBS_PERF 3000000000 180 3 180 2 3000000 60.0 16666666",
            "OBS_PERF 4000000000 240 4 240 3 4000000 60.0 16666666"])
        r=obs_metrics(lines,1500000000,3500000000)
        self.assertEqual(r["total_frames"],60)
        self.assertEqual(r["render_lagged_frames"],1)
        self.assertEqual(r["video_output_skipped_frames"],1)
        self.assertEqual(r["sample_window_s"],1)
        self.assertEqual(r["samples"],2)
        self.assertIsNone(obs_metrics(lines,2100000000,2900000000))
        with self.assertRaises(ValueError):obs_metrics(lines.replace("180 3","100 3"),1500000000,3500000000)
