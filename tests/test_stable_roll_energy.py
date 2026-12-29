import unittest
import numpy as np
from stable_patterns import roll_windows
from stable_roll_energy import analyze

class RollEnergyTests(unittest.TestCase):
    def waveform(self,missing=None,short=False):
        rate=48000
        t=np.arange(rate*25)/rate
        a=.035*np.sin(2*np.pi*440*t)
        for i,(lo,hi) in enumerate(roll_windows()):
            if i==missing:continue
            end=hi+80 if hi!=lo and not short else lo+80
            idx=(t>=lo/1000)&(t<end/1000)
            a[idx]+=.15*np.sin(2*np.pi*2230*t[idx])
        return [(100000000000,a.astype(np.float32))]
    def test_native_activity(self):
        r=analyze(self.waveform())
        self.assertTrue(r["qualified"],r)
        self.assertEqual(r["roll_windows"],8)
        self.assertEqual(r["tap_windows"],8)
        self.assertFalse(r["tick_identity_qualified"])
    def test_missing_or_short_activity(self):
        for b in (self.waveform(0),self.waveform(7),self.waveform(short=True)):
            self.assertFalse(analyze(b)["qualified"])
    def test_tone_only_and_discontinuity(self):
        a=np.arange(48000)/48000
        tone=(.035*np.sin(2*np.pi*440*a)).astype(np.float32)
        self.assertFalse(analyze([(1000000000,tone)])["qualified"])
        self.assertFalse(analyze([(1000000000,tone),(3000000000,tone)])["qualified"])
