import unittest
import numpy as np
from recording_sync import video_events, audio_events, qualify
class RecordingTests(unittest.TestCase):
    def test_visual_id(self):
        f=np.zeros((240,320,3),dtype=np.uint8)
        f[120,160]=[255,0,0]
        code=3|((15-3)<<4)
        for i in range(8): f[50,35+i*35]=255 if code&(1<<i) else 0
        self.assertEqual(video_events([(0,f),(16666667,f)]),[(3,0)])
        f[50,35+7*35]=127
        self.assertEqual(video_events([(0,f)]),[])
    def test_audio_identity(self):
        t=np.arange(9600)/48000
        a=np.r_[np.zeros(4800),.04*(np.sin(2*np.pi*800*t)+np.sin(2*np.pi*2300*t)),np.zeros(4800)]
        self.assertEqual([i for i,_ in audio_events(a,0)],[3])
    def test_gate(self):
        source=[(i,10000000000+i*1000000000,10000000000+i*1000000000) for i in range(1,9)]
        v=[(i,i*1000000000) for i in range(1,9)]
        a=[(i,i*1000000000+10000000) for i in range(1,9)]
        self.assertTrue(qualify(source,v,a)["complete"])
        self.assertFalse(qualify(source,v,a[:-1])["complete"])
        self.assertFalse(qualify(source,v,a[::-1])["complete"])
    def test_audio_clock(self):
        from recording_sync import validate_audio_clock
        validate_audio_clock([0,21000000,43000000,64000000],[1024]*4)
        with self.assertRaises(ValueError):validate_audio_clock([0,22000000,44000000,66000000,88000000],[1024]*5)
        with self.assertRaises(ValueError):validate_audio_clock([0,21000000,10000000],[1024]*3)
    def test_raw_recording_comparison(self):
        from recording_sync import compare_raw
        raw=dict(complete=True,events=[dict(id=i,output_delta_ms=10) for i in range(1,9)])
        decoded=dict(complete=True,events=[dict(id=i,output_delta_ms=11) for i in range(1,9)])
        self.assertTrue(compare_raw(raw,decoded)["qualified"])
        decoded["events"][4]["output_delta_ms"]=50
        self.assertFalse(compare_raw(raw,decoded)["qualified"])
        self.assertFalse(compare_raw(dict(raw,complete=False),decoded)["qualified"])
