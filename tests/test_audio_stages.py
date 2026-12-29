import unittest
from audio_stages import analyze

class StagesTests(unittest.TestCase):
    def evidence(self):
        start=100000000000
        end=start+24000000000
        game=f"PROBE_PLAYER_ENTER {start}\n"
        rows=[]
        for i,ms in enumerate([3000+b*5000+j*125 for b in range(4) for j in range(16)],1):
            t=start+ms*1000000
            game+=f"PROBE_JUDGEMENT {i} {ms} {ms} Great 1 {t}\n"
            rows.extend([f"AUDIO_PACKET effects {t+20000000} {t+1000000} {t+2000000} {t+3000000} 256 48000",
                f"AUDIO_ONSET input {t+21000000} {t+20000000} {t+3000000}",
                f"AUDIO_ONSET source {t+21000000} {t+20000000} {t+3100000}",
                f"AUDIO_ONSET mix {t+22000000} {t+20000000} {t+85000000}"])
        game+=f"PROBE_PLAYER_RESULTS 1 0 {end}\n"
        rows.extend(["AUDIO_TRACE_SUMMARY effects 64 0 0 0","AUDIO_TRACE_SUMMARY music 1 0 0 0","AUDIO_PACKET music 100000000000 100000000000 100000000001 100000000002 256 48000","AUDIO_ONSET_SUMMARY source 64 0","AUDIO_ONSET_SUMMARY mix 64 0","info: adding 64 milliseconds of audio buffering, total audio buffering is now 64 milliseconds (source: effects)"])
        return game,"\n".join(rows)
    def test_stage_boundaries(self):
        g,r=self.evidence()
        a=analyze(g,r)
        self.assertTrue(a["qualified"],a)
        self.assertEqual(a["groups"],64)
        self.assertAlmostEqual(a["stages_ms"]["send_to_receipt"]["median"],1)
        self.assertAlmostEqual(a["stages_ms"]["judgement_to_mix_observed"]["median"],85)
        self.assertAlmostEqual(a["stages_ms"]["mix_timestamp_to_observed"]["median"],63)
        self.assertEqual(a["obs_buffering"][-1]["total_ms"],64)
    def test_incomplete_rejected(self):
        g,r=self.evidence()
        for bad in (r.replace("AUDIO_ONSET mix","OTHER",1),r.replace("effects 64 0 0 0","effects 64 1 0 0"),r.replace("AUDIO_PACKET effects","OTHER",1)):
            self.assertFalse(analyze(g,bad)["qualified"])

    def test_reconcile_buffer_event_trace(self):
        g,r=self.evidence()
        self.assertFalse(analyze(g,r)["buffer_event_trace_complete"])
        correct=r+"\nOBS_BUFFER_EVENT 100000000000 dynamic 64\nOBS_BUFFER_SUMMARY 1 0\n"
        a=analyze(g,correct)
        self.assertTrue(a["buffer_event_trace_complete"])
        self.assertEqual(a["buffering_guard"]["status"],"buffered")
        for bad in (correct.replace("dynamic 64","dynamic 85"),
                    correct.replace("dynamic 64","fixed 64"),
                    correct.replace("SUMMARY 1 0","SUMMARY 1 1")):
            a=analyze(g,bad)
            self.assertFalse(a["buffer_event_trace_complete"])
            self.assertEqual(a["buffering_guard"]["status"],"unqualified")
