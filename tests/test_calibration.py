import unittest
from calibration import correlate

MS=1000000
class CalibrationTests(unittest.TestCase):
    def test_differential_and_known_source_offset(self):
        src=[(i,i*1000*MS,(i*1000+80)*MS) for i in range(1,7)]
        video=[v+20*MS for _,v,a in src]
        audio=[a+30*MS for _,v,a in src]
        r=correlate(src,video,audio)
        self.assertEqual(r["matched"],6)
        self.assertEqual(r["output_delta_median_ms"],90)
        self.assertEqual(r["transport_delta_median_ms"],10)
        self.assertEqual(r["source_delta_median_ms"],80)
        self.assertTrue(r["complete"])
    def test_missing_ambiguous_and_extraneous_are_not_reused(self):
        src=[(1,1000*MS,1000*MS),(2,2000*MS,2000*MS),(3,3000*MS,3000*MS)]
        r=correlate(src,[1020*MS,2020*MS,2030*MS,3020*MS],[1030*MS,3030*MS,4500*MS])
        self.assertEqual(r["matched"],2)
        self.assertEqual(r["unmatched_ids"],[2])
        self.assertFalse(r["complete"])
        self.assertEqual(r["unmatched_audio"],1)
        self.assertEqual(r["unmatched_video"],2)
    def test_invalid_or_overlapping_windows(self):
        for src in ([(1,0,100)],[(1,1000*MS,1000*MS),(1,2000*MS,2000*MS)],[(1,1000*MS,1000*MS),(2,1200*MS,1200*MS)]):
            with self.assertRaises(ValueError): correlate(src,[],[])
        with self.assertRaises(ValueError): correlate([(1,1000*MS,1000*MS)],[1000*MS,1000*MS],[])

    def test_calibration_pair_rejects_incomplete_or_wrong_shift(self):
        from calibration import verify_pair
        src=[(i,i*1000*MS,i*1000*MS) for i in range(1,9)]
        a=correlate(src,[v+20*MS for _,v,_ in src],[a+10*MS for _,_,a in src])
        shifted=[(i,v,a+80*MS) for i,v,a in src]
        b=correlate(shifted,[v+20*MS for _,v,_ in shifted],[a+10*MS for _,_,a in shifted])
        self.assertTrue(verify_pair(a,b)["passed"])
        self.assertFalse(verify_pair(a,a)["passed"])
        self.assertFalse(verify_pair(a,{**b,"complete":False})["passed"])

    def test_identity_matching_beyond_windows(self):
        from calibration import correlate_ids
        src=[(i,i*1000*MS,i*1000*MS+650*MS) for i in range(1,9)]
        video=[(i,v+20*MS) for i,v,a in src]
        audio=[(i,a+10*MS) for i,v,a in src]
        r=correlate_ids(src,video,audio)
        self.assertTrue(r["complete"])
        self.assertEqual(r["matched"],8)
        self.assertEqual(r["output_delta_median_ms"],640)
        self.assertEqual(r["transport_delta_median_ms"],-10)
        r=correlate_ids(src,video,audio+[(1,9999*MS)])
        self.assertFalse(r["complete"])
        self.assertIn(1,r["unmatched_ids"])
        self.assertFalse(correlate_ids(src,video,audio[1:]+[(99,9999*MS)])["complete"])

    def test_aligned_output_relative_clock(self):
        from calibration import correlate_aligned
        src=[(i,i*1000*MS+900000*MS,i*1000*MS+900080*MS) for i in range(1,9)]
        video=[(i,i*1000*MS) for i in range(1,9)]
        audio=[(i,(i*1000+95)*MS) for i in range(1,9)]
        r=correlate_aligned(src,video,audio)
        self.assertTrue(r["complete"])
        self.assertEqual(r["output_delta_median_ms"],95)
        self.assertEqual(r["transport_delta_median_ms"],15)
        self.assertNotIn("video_latency_median_ms",r)
        self.assertNotIn("audio_latency_median_ms",r)
        self.assertFalse(correlate_aligned(src,video,audio[:-1])["complete"])
