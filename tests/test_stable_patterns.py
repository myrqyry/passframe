import unittest
from stable_patterns import slider_objects, expected_onsets

class StablePatternsTests(unittest.TestCase):
    def test_slider_edges(self):
        objects=slider_objects()
        self.assertEqual(len(objects),16)
        sliders=[line.split(",") for line in objects if line.split(",")[3]=="2"]
        self.assertEqual(len(sliders),8)
        self.assertEqual(sorted(int(x[6]) for x in sliders),[1]*4+[2]*4)
        self.assertTrue(all(x[7]=="112" for x in sliders))
        self.assertEqual(len(expected_onsets("sliders")),28)
        self.assertEqual(expected_onsets("sliders")[:4],[3000,4250,4650,5500])
        self.assertTrue(all(b>a for a,b in zip(expected_onsets("sliders"),expected_onsets("sliders")[1:])))
    def test_previous_contract(self):
        from gameplay_patterns import hit_groups
        for pattern in ("basic","dense"):
            self.assertEqual(expected_onsets(pattern),[t for t,_ in hit_groups(0,pattern)])

    def test_mania_hold_fixture(self):
        from stable_patterns import hold_objects
        objects=hold_objects()
        self.assertEqual(len(objects),16)
        holds=[o.split(",") for o in objects if o.split(",")[3]=="128"]
        self.assertEqual(len(holds),8)
        self.assertEqual([int(h[5].split(":")[0])-int(h[2]) for h in holds],[500,750]*4)
        self.assertTrue(all(int(h[0]) in (64,192,320,448) for h in holds))
        self.assertEqual(expected_onsets("holds"),[3000+i*1250 for i in range(16)])

    def test_taiko_roll_fixture(self):
        from stable_patterns import roll_objects, roll_windows
        objects=roll_objects()
        self.assertEqual(len(objects),16)
        rolls=[o.split(",") for o in objects if o.split(",")[3]=="2"]
        self.assertEqual(len(rolls),8)
        self.assertEqual([int(o[7]) for o in rolls],[140,210]*4)
        self.assertEqual(roll_windows()[1],(4250,4750))
        self.assertEqual(roll_windows()[3],(6750,7500))
        self.assertEqual(roll_windows()[0],(3000,3000))
