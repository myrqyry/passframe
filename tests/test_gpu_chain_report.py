import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_chain_report import analyze
def fixture(order):
    level=150 if order=="sight-first" else 76
    return f"""CHAIN_BEGIN order={order}
GPU_EXCHANGE_VISIT 17
GPU_EXCHANGE_VISIT 18
CHAIN_FILTERED completed=8 expected={level} matching=30 samples=48
CHAIN_REMOVED
GPU_EXCHANGE_VISIT 19
GPU_EXCHANGE_VISIT 20
CHAIN_RESTORED green=11 samples=12
CHAIN_END
info: [appbridge-display] stats received=900 dropped=3 rejected=0 submitted=897 published=896 removed=0 early_returned=897
"""
class Chain(unittest.TestCase):
    def test_both_orders_and_semantic_evidence(self):
        for order in ("sight-first","hyper-first"):
            log=fixture(order)
            self.assertEqual(analyze(log,order)["filtered_visits"],2)
            for bad in (log.replace("GPU_EXCHANGE_VISIT 17\nGPU_EXCHANGE_VISIT 18\n",""),
                        log.replace("completed=8","completed=0"),
                        log.replace("matching=30","matching=0"),
                        log.replace("green=11","green=0"),
                        log.replace("rejected=0","rejected=1"),
                        log.replace("expected="+str(150 if order=="sight-first" else 76),"expected=128")):
                with self.assertRaises(ValueError):analyze(bad,order)
            with self.assertRaises(ValueError):analyze(log,"hyper-first" if order=="sight-first" else "sight-first")
