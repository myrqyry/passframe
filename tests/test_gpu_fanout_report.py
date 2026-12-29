import sys, unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_fanout_report import analyze
def sample(mode):
    return ("GPU_FANOUT mode="+mode+"\n"+
            "".join(f"GPU_FANOUT_TICK {i} 100000 200000 {int(i>1)} {int(i>1)}\n" for i in range(1,181))+
            f"GPU_FANOUT_PROVIDER visits={360 if mode=='shared' else 0}\n"+
            "GPU_FANOUT_RESULT visible_a=179 visible_b=179 changes_a=8 changes_b=8\n"+
            "info: [appbridge-display] stats received=900 dropped=3 rejected=0 submitted=897 published=896 removed=0 early_returned=897\n")
class Fanout(unittest.TestCase):
    def test_real_visits_required(self):
        self.assertEqual(analyze(sample("shared"))["visits"],360)
        self.assertEqual(analyze(sample("fallback"))["visits"],0)
        for bad in (sample("shared").replace("visits=360","visits=0"),sample("fallback").replace("visits=0","visits=360"),
                    sample("shared").replace("visible_b=179","visible_b=0"),sample("shared").replace("rejected=0","rejected=1"),
                    sample("shared").replace("GPU_FANOUT_TICK 180 ","GPU_FANOUT_TICK 179 ")):
            with self.assertRaises(ValueError):analyze(bad)
