import unittest
from clock_recovery import ClockEstimator

def anchors(ppm=100, jitter_ns=100000, quality="sample_position", jump=False):
    for i in range(41):
        t=i*1000000000
        pos=round(i*48000*(1+ppm/1000000))
        if jump and i>=21: pos+=4800
        yield {"epoch":"a","rate":48000,"frame":pos,"mono_ns":100000000000+t+(jitter_ns if i%2 else -jitter_ns),
               "quality":quality}

class ClockTests(unittest.TestCase):
    def test_drift_and_jitter(self):
        for ppm in (-150,0,100):
            c=ClockEstimator()
            for a in anchors(ppm):c.add(a)
            r=c.report()
            self.assertTrue(r["qualified"],r)
            self.assertAlmostEqual(r["drift_ppm"],ppm,delta=3)
            self.assertAlmostEqual(r["candidate_ratio"],1/(1+ppm/1e6),delta=.000004)
    def test_estimates_never_drive_resampling(self):
        c=ClockEstimator()
        for a in anchors(quality="callback_estimate"):c.add(a)
        self.assertFalse(c.report()["qualified"])
        self.assertIsNone(c.report()["candidate_ratio"])
    def test_jump_and_jitter_hold(self):
        for kw in ({"jump":True},{"jitter_ns":3000000},{"ppm":1200}):
            c=ClockEstimator()
            for a in anchors(**kw):c.add(a)
            self.assertFalse(c.report()["qualified"])
    def test_new_epoch_and_invalid(self):
        c=ClockEstimator()
        for a in anchors():c.add(a)
        a=dict(next(anchors()),epoch="b")
        c.add(a)
        self.assertFalse(c.report()["qualified"])
        self.assertEqual(c.report()["anchors"],1)
        with self.assertRaises(ValueError): c.add(a)
        with self.assertRaises(ValueError): c.add(dict(a,rate=0))

    def test_bounded_anchors_and_deadband(self):
        c=ClockEstimator()
        for i in range(150):
            c.add(dict(epoch="bounded",rate=44100,frame=i*44100,mono_ns=1000000000+i*1000000000,quality="sample_position"))
        r=c.report()
        self.assertEqual(r["anchors"],64)
        self.assertTrue(r["qualified"])
        self.assertEqual(r["candidate_ratio"],1.0)
        with self.assertRaises(ValueError):
            c.add(dict(epoch="bounded",rate=48000,frame=150*48000,mono_ns=151000000000,quality="sample_position"))
