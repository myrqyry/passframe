import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_hyper_report import analyze
GOOD="""HYPER_PAIR_BEGIN
GPU_EXCHANGE_VISIT 7
GPU_EXCHANGE_VISIT 8
HYPER_PAIR_FILTERED red=8
HYPER_PAIR_REMOVED
GPU_EXCHANGE_VISIT 9
GPU_EXCHANGE_VISIT 10
HYPER_PAIR_RESTORED green=4
HYPER_PAIR_END
info: [appbridge-display] stats received=900 dropped=3 rejected=0 submitted=897 published=896 removed=0 early_returned=897
"""
class HyperPair(unittest.TestCase):
    def test_requires_actual_visits_and_colors(self):
        self.assertEqual(analyze(GOOD)["filtered_visits"],2)
        for bad in (GOOD.replace("GPU_EXCHANGE_VISIT 7\nGPU_EXCHANGE_VISIT 8\n",""),
                    GOOD.replace("red=8","red=0"),GOOD.replace("green=4","green=0"),
                    GOOD.replace("rejected=0","rejected=1")):
            with self.assertRaises(ValueError):analyze(bad)
