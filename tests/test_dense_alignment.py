import unittest
from dense_alignment import align_bursts

class DenseAlignmentTests(unittest.TestCase):
    def setUp(self):
        self.hits=[(3000+5000*b+125*i)*1000000 for b in range(4) for i in range(16)]
        self.audio=[t+(65000000+(i%5)*3000000) for i,t in enumerate(self.hits)]

    def test_consistent_delay_not_missing(self):
        r=align_bursts(self.hits,self.audio,0,24000000000)
        self.assertTrue(r["qualified"])
        self.assertEqual(r["matched"],64)
        self.assertGreater(r["original_window_violations"],0)
        self.assertLessEqual(r["max_anchor_residual_ms"],12)

    def test_fail_closed(self):
        for audio in (self.audio[:-1],self.audio+[self.audio[0]],
                      [x+125000000 for x in self.audio],
                      self.audio[:20]+[self.audio[20]+50000000]+self.audio[21:],
                      self.audio[:16]+[x+40000000 for x in self.audio[16:]]):
            self.assertFalse(align_bursts(self.hits,audio,0,24000000000)["qualified"])
    def test_outside_gameplay_ignored(self):
        self.assertTrue(align_bursts(self.hits,self.audio+[25000000000],0,24000000000)["qualified"])
