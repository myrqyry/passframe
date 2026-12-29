import unittest
import struct
import numpy as np
from stable_waveform import decode, detect

class WaveformTests(unittest.TestCase):
    def test_wire(self):
        a=np.zeros(480,dtype="<f4")
        data=b"ABW1"+struct.pack("<IQ",48000,1)+struct.pack("<QI",1000000000,len(a))+a.tobytes()
        blocks=decode(data)
        self.assertEqual(len(blocks),1)
        self.assertEqual(blocks[0][0],1000000000)
        for bad in (data[:-1],data+b"x",data[:4]+struct.pack("<I",44100)+data[8:]):
            with self.assertRaises(ValueError):decode(bad)
    def test_tone_on_music_with_short_dropout(self):
        rate=48000
        t=np.arange(rate)/rate
        a=.035*np.sin(2*np.pi*440*t)
        for start in (.1,.225,.35):
            idx=(t>=start)&(t<start+.035)
            a[idx]+=.12*np.sin(2*np.pi*1700*t[idx])
        # A 5ms detector dropout inside the first known 35ms event.
        idx=(t>=.115)&(t<.12)
        a[idx]=.035*np.sin(2*np.pi*440*t[idx])
        r=detect([(1000000000,a.astype("float32"))])
        self.assertEqual(len(r["onsets_ns"]),3,r)
        self.assertTrue(all(abs(x-y)<10000000 for x,y in zip(r["onsets_ns"],[1100000000,1225000000,1350000000])))
    def test_resolves_separate_events(self):
        rate=48000;t=np.arange(rate)/rate
        a=np.zeros(rate)
        for start in (.1,.16):
            idx=(t>=start)&(t<start+.035);a[idx]=.1*np.sin(2*np.pi*1700*t[idx])
        self.assertEqual(len(detect([(1000000000,a)])["onsets_ns"]),2)
    def test_gap_is_not_silence(self):
        a=np.zeros(480,dtype="float32")
        r=detect([(1000000000,a),(1030000000,a)])
        self.assertEqual(r["discontinuities"],1)
    def test_cadence_is_independent_of_detector(self):
        from stable_waveform import qualify_cadence
        from gameplay_patterns import hit_groups
        expected=[100000000000+t*1000000 for t,_ in hit_groups(0,"dense")]
        result=dict(onsets_ns=expected,discontinuity_ns=[])
        self.assertTrue(qualify_cadence(result,"dense")["qualified"])
        self.assertFalse(qualify_cadence(dict(result,onsets_ns=expected+[expected[-1]+30000000]),"dense")["qualified"])
        bad=expected.copy();bad[4]+=45000000
        self.assertFalse(qualify_cadence(dict(result,onsets_ns=bad),"dense")["qualified"])
        self.assertFalse(qualify_cadence(dict(result,discontinuity_ns=[expected[20]]),"dense")["qualified"])
    def test_unique_isolated_sequence(self):
        from stable_waveform import qualify_sequence
        from gameplay_patterns import hit_groups
        ns=[100000000000+t*1000000 for t,_ in hit_groups(0,"dense")]
        report=dict(onsets_ns=[ns[0]-4000000000]+ns+[ns[-1]+2000000000],discontinuity_ns=[])
        r=qualify_sequence(report,"dense")
        self.assertTrue(r["qualified"],r)
        self.assertEqual(r["outside_events"],2)
        self.assertFalse(qualify_sequence(dict(report,onsets_ns=ns[:20]+[ns[19]+30000000]+ns[20:]),"dense")["qualified"])
        self.assertFalse(qualify_sequence(dict(report,onsets_ns=ns+ [x+30000000000 for x in ns]),"dense")["qualified"])
        self.assertFalse(qualify_sequence(dict(report,onsets_ns=[ns[0]-100000000]+ns),"dense")["qualified"])
