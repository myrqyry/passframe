import unittest
from replay_benchmark import compare

def trial(capture, mode=2, frames=1000, p95=25):
    return dict(capture=capture,mode=mode,passed=True,actual_judgements=20,successful_judgements=20,
                matched_hitsounds=20 if capture else None,
                gameplay_frames=dict(frames=frames,window_seconds=25,missing_sequences=0,invalid=0,
                   adjacent_intervals_ms=dict(p50=24,p95=p95,p99=30),freshness=dict(producer_stalls=1)))

class BenchmarkTests(unittest.TestCase):
    def test_comparison(self):
        r=compare(trial(False),trial(True,frames=900,p95=27.5))
        self.assertAlmostEqual(r["timing_record_rate_change_pct"],-10)
        self.assertAlmostEqual(r["p95_interval_change_ms"],2.5)
    def test_invalid_pairs(self):
        for a,b in [(trial(True),trial(True)),(trial(False),trial(True,mode=3)),
                    (trial(False),dict(trial(True),passed=False))]:
            with self.assertRaises(ValueError): compare(a,b)
        b=trial(True); b["gameplay_frames"]["missing_sequences"]=1
        with self.assertRaises(ValueError): compare(trial(False),b)
