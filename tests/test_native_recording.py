import sys,unittest
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from native_recording import detect_onsets, compare_cadence
class NativeRecordingTests(unittest.TestCase):
    def test_mixed_fixture_detects_all_pulses(self):
        t=np.arange(26*48000)/48000
        x=.035*np.sin(2*np.pi*440*t)
        for i in range(20):
            m=(t>=3+i)&(t<3+i+.085)
            x[m]+=.22*np.sin(2*np.pi*1700*t[m])
        hits=detect_onsets(x)
        self.assertEqual(len(hits),20)
        self.assertTrue(compare_cadence(hits,[100+i for i in range(20)])["pass"])
        self.assertFalse(compare_cadence(hits[:-1],[100+i for i in range(20)])["pass"])
        self.assertFalse(compare_cadence(hits,[100+i+(0.1 if i==5 else 0) for i in range(20)])["pass"])
    def test_music_only_and_malformed(self):
        t=np.arange(48000)/48000
        self.assertEqual(detect_onsets(.035*np.sin(2*np.pi*440*t)),[])
        with self.assertRaises(ValueError):detect_onsets(np.array([np.nan]))
        self.assertFalse(compare_cadence([0]*20,list(range(20)))["pass"])
