import unittest
from gameplay_patterns import hit_groups

class PatternTests(unittest.TestCase):
    def test_basic_regression(self):
        for mode in range(4):
            groups=hit_groups(mode)
            self.assertEqual([t for t,_ in groups],list(range(3000,23000,1000)))
            self.assertTrue(all(len(p)==1 for _,p in groups))

    def test_dense_schedule(self):
        for mode in range(4):
            groups=hit_groups(mode,"dense")
            self.assertEqual(len(groups),64)
            self.assertEqual(sum(len(p) for _,p in groups),80 if mode==3 else 64)
            self.assertEqual(min(b[0]-a[0] for a,b in zip(groups,groups[1:])),125)
            self.assertEqual(sum(b[0]-a[0]==125 for a,b in zip(groups,groups[1:])),60)
            self.assertTrue(all(len(set(p))==len(p) for _,p in groups))
            self.assertTrue(all(0<=x<512 and 0<=y<384 for _,p in groups for x,y in p))
        self.assertEqual(sum(len(p)==2 for _,p in hit_groups(3,"dense")),16)
        self.assertGreater(len({p[0][0] for _,p in hit_groups(2,"dense")}),1)

    def test_invalid_selection(self):
        for mode,pattern in ((True,"basic"),(4,"dense"),(0,"unknown")):
            with self.assertRaises(ValueError):hit_groups(mode,pattern)
