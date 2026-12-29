import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_sight_report import analyze
GOOD="""SIGHT_PAIR_BEGIN
GPU_EXCHANGE_VISIT 7
GPU_EXCHANGE_VISIT 8
SIGHT_PAIR_FILTERED completed=5 gray=8 visible=8
SIGHT_PAIR_REMOVED
GPU_EXCHANGE_VISIT 9
GPU_EXCHANGE_VISIT 10
SIGHT_PAIR_RESTORED color=4 visible=4
SIGHT_PAIR_END
info: [appbridge-display] stats received=900 dropped=3 rejected=0 submitted=897 published=896 removed=0 early_returned=897
"""
class SightPair(unittest.TestCase):
    def test_requires_real_provider_and_pixels(self):
        self.assertEqual(analyze(GOOD)["filtered_visits"],2)
        for bad in (GOOD.replace("GPU_EXCHANGE_VISIT 7\nGPU_EXCHANGE_VISIT 8\n",""),
                    GOOD.replace("completed=5","completed=0"),GOOD.replace("gray=8","gray=0"),
                    GOOD.replace("color=4","color=0"),GOOD.replace("rejected=0","rejected=1")):
            with self.assertRaises(ValueError):analyze(bad)
