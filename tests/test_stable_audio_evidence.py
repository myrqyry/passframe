import unittest
from stable_audio_evidence import qualify

class StableAudioTests(unittest.TestCase):
    def trace(self):
        rows=[]
        for i in range(20):
            ns=100000000000+i*1000000000
            rows.append(f"AUDIO_ONSET stable_mix {ns} {ns-1000000} {ns+10000000}")
        return "\n".join(rows+["AUDIO_ONSET_SUMMARY stable_mix 20 0","VIDEO nonblack=1000 changes=300"])
    def test_complete(self):
        r=qualify(self.trace())
        self.assertTrue(r["qualified"])
        self.assertEqual(r["onsets"],20)
        self.assertEqual(r["interval_ms"]["median"],1000)
        self.assertFalse(r["av_sync_qualified"])
    def test_fail_closed(self):
        s=self.trace()
        for bad in (s.replace("SUMMARY stable_mix 20 0","SUMMARY stable_mix 20 1"),
                    s.replace("AUDIO_ONSET stable_mix 105000000000","OTHER 105000000000"),
                    s.replace("105000000000","105150000000"),
                    s.replace("VIDEO nonblack=1000 changes=300","VIDEO nonblack=1000 changes=0"),
                    s+"\nAUDIO_ONSET_SUMMARY stable_mix 20 0"):
            self.assertFalse(qualify(bad)["qualified"])

    def test_dense(self):
        from gameplay_patterns import hit_groups
        times=[t for t,_ in hit_groups(0,"dense")]
        rows=[f"AUDIO_ONSET stable_mix {100000000000+t*1000000} {99999000000+t*1000000} {100010000000+t*1000000}" for t in times]
        s="\n".join(rows+["AUDIO_ONSET_SUMMARY stable_mix 64 0","VIDEO nonblack=1000 changes=300"])
        r=qualify(s,"dense")
        self.assertTrue(r["qualified"],r)
        self.assertEqual(r["onsets"],64)
        self.assertEqual(r["interval_ms"]["median"],125)
        self.assertFalse(qualify(s,"basic")["qualified"])
        self.assertFalse(qualify(s.replace("103125000000","103175000000"),"dense")["qualified"])

    def test_taiko_roll_window_coverage(self):
        from stable_patterns import roll_windows
        from stable_audio_evidence import qualify_roll_windows
        expected=roll_windows()
        ns=[100000000000+ms*1000000 for a,b in expected for ms in ([a] if a==b else [a,a+125,a+250])]
        r=qualify_roll_windows(ns)
        self.assertTrue(r["qualified"],r)
        self.assertEqual(r["roll_windows"],8)
        self.assertEqual(r["tap_windows"],8)
        self.assertFalse(qualify_roll_windows(ns[:1]+ns[3:])["qualified"])
        self.assertFalse(qualify_roll_windows(ns+[ns[-1]+2000000000])["qualified"])
        self.assertFalse(qualify_roll_windows(ns[:1]+[ns[0]+20000000]+ns[1:])["qualified"])
