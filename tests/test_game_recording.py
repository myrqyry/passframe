import unittest
import numpy as np
from game_recording import tone_onsets, qualify_cadence, compare_cadence, video_clock
from stable_patterns import expected_onsets

class GameRecordingTests(unittest.TestCase):
    def test_strict_tone(self):
        t=np.arange(48000)/48000
        x=.035*np.sin(2*np.pi*440*t)
        for at in (.1,.5):
            mask=(t>=at)&(t<at+.085)
            x[mask]+=.12*np.sin(2*np.pi*1700*t[mask])
        events=tone_onsets(x,1000000000)
        self.assertEqual(len(events),2)
        self.assertLessEqual(abs(events[1]-events[0]-400000000),10000000)
    def test_cadence_gate(self):
        ns=[1000000000+t*1000000 for t in expected_onsets("sliders")]
        self.assertTrue(qualify_cadence(ns,"sliders")["qualified"])
        self.assertFalse(qualify_cadence(ns[:-1],"sliders")["qualified"])
        self.assertFalse(qualify_cadence(ns+[ns[-1]+30000000],"sliders")["qualified"])
        self.assertTrue(compare_cadence(ns,[x+2000000000 for x in ns],"sliders")["qualified"])
        bad=ns.copy();bad[10]+=30000000
        self.assertFalse(compare_cadence(ns,bad,"sliders")["qualified"])
    def test_video_clock(self):
        ns=[round(i*1e9/60/1000000)*1000000 for i in range(180)]
        self.assertTrue(video_clock(ns)["qualified"])
        bad=ns[:50]+ns[51:]
        self.assertFalse(video_clock(bad)["qualified"])
        self.assertFalse(video_clock(ns[::-1])["qualified"])
    def test_gameplay_gap_scope(self):
        from game_recording import window_clock
        ns=[round(i*1e9/60/1000000)*1000000 for i in range(180)]
        bad=ns[:150]+ns[151:]
        self.assertFalse(video_clock(bad)["qualified"])
        self.assertTrue(window_clock(bad,500000000,2000000000)["qualified"])
        self.assertFalse(window_clock(bad,2400000000,2800000000)["qualified"])
        self.assertFalse(window_clock(bad,-100000000,2000000000)["qualified"])
