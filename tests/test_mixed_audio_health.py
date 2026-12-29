import unittest
import numpy as np
from mixed_audio_health import zero_runs, source_gaps, timestamp_jumps

class MixedAudioHealthTests(unittest.TestCase):
    def test_zero_runs(self):
        a=np.ones(480,dtype=np.float32);a[120:400]=0
        # Join contiguous blocks, but never infer silence across a missing block.
        r=zero_runs([(1000000000,a[:240]),(1005000000,a[240:])])
        self.assertEqual(len(r),1)
        self.assertEqual(r[0]["frames"],280)
        self.assertEqual(r[0]["start_ns"],1002500000)
        self.assertEqual(zero_runs([(1000000000,a[:240]),(1020000000,a[240:])]),[])
    def test_source_gap(self):
        rows=[(1000000000,1010000000,480,0),(1010000000,1020000000,480,0),(1090000000,1100000000,480,0)]
        r=source_gaps(rows)
        self.assertEqual(len(r),1)
        self.assertAlmostEqual(r[0]["gap_ms"],70)
        self.assertEqual(r[0]["previous_end_ns"],1020000000)
    def test_timestamp_jump(self):
        r=timestamp_jumps("debug: Audio timestamp for 'fixture audio' exceeded TS_SMOOTHING_THRESHOLD, diff=70000000 ns, expected 1000000000, input 1070000000")
        self.assertEqual(len(r),1)
        self.assertEqual(r[0]["delta_ms"],70)
        self.assertEqual(r[0]["source"],"fixture audio")
    def test_source_trace_completeness(self):
        from mixed_audio_health import inspect
        blocks=[(1000000000,np.ones(480,dtype=np.float32))]
        log="MIX_SOURCE_BLOCK 1000000000 1010000000 480 0\nMIX_SOURCE_BLOCK 1010000000 1020000000 480 480\nMIX_SOURCE_SUMMARY 2 0"
        self.assertTrue(inspect(log,blocks)["source_trace_complete"])
        self.assertEqual(inspect(log,blocks)["source_all_zero_blocks"],1)
        self.assertFalse(inspect(log.replace("SUMMARY 2 0","SUMMARY 2 1"),blocks)["source_trace_complete"])
        self.assertFalse(inspect(log.replace("1020000000","1000000000"),blocks)["source_trace_complete"])
    def test_overflow_prefix_is_not_complete(self):
        from mixed_audio_health import inspect
        blocks=[(1000000000,np.ones(480,dtype=np.float32))]
        log="MIX_SOURCE_BLOCK 1000000000 1010000000 480 0\nMIX_SOURCE_BLOCK 1010000000 1020000000 480 480\nMIX_SOURCE_SUMMARY 2 1\nAUDIO_ONSET stable_mix 1001000000 0 0\nAUDIO_ONSET stable_mix 1018000000 0 0"
        r=inspect(log,blocks)
        self.assertFalse(r["source_trace_complete"])
        self.assertTrue(r["source_retained_prefix_valid"])
        self.assertTrue(r["source_prefix_covers_observed_onset_span"])
        self.assertEqual(r["source_prefix_zero_blocks_inside_span"],1)
        self.assertIsNone(r["source_gaps"])
