import unittest
from visual_sync import qualify
class VisualSyncTests(unittest.TestCase):
    def trace(self):
        g=[];v=[];rows=[]
        for i in range(1,65):
            t=100000000000+i*125000000
            g.extend([f"PROBE_JUDGEMENT {i} {i*125} {i*125} Great 1 {t}",f"PROBE_VISUAL_DRAW {i} {t+10000000}"])
            v.append(f"PROBE_VISUAL_CAPTURE {i} {t+20000000} {t+30000000}")
            rows.append(dict(judgement_ns=t,input_sample_ns=t+5000000,mix_sample_ns=t+15000000,mix_observed_ns=t+40000000))
        return "\n".join(g),"\n".join(v+["PROBE_VISUAL_SUMMARY 64"]),dict(qualified=True,groups=64,events=rows,buffering_guard=dict(status="stable_observation"))
    def test_identity_and_differential(self):
        g,v,a=self.trace();r=qualify(g,v,a)
        self.assertTrue(r["qualified"],r)
        self.assertEqual(r["matched"],64)
        self.assertEqual(r["transport_differential_ms"]["median"],0)
        self.assertFalse(r["automatic_correction_allowed"])
    def test_missing_or_duplicate(self):
        g,v,a=self.trace()
        for bad in (v.replace("PROBE_VISUAL_CAPTURE 5 ","UNKNOWN 5 "),v.replace("PROBE_VISUAL_CAPTURE 5 ","PROBE_VISUAL_CAPTURE 6 "),v.replace("SUMMARY 64","SUMMARY 63")):
            self.assertFalse(qualify(g,bad,a)["qualified"])
        bad=qualify(g,v,dict(a,qualified=False))
        self.assertFalse(bad["qualified"])
        self.assertTrue(bad["visual_qualified"])
        self.assertEqual(bad["draw_to_capture_observed_ms"]["median"],20)
        self.assertFalse(qualify(g,v.replace("100155000000","1"),dict(a,qualified=False))["qualified"])
