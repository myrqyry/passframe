import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from producer_fence_report import verify
from vulkan_worker_report import qualify

BASE = ("Vulkan worker begun=30 polls=30 collected=30 drained=0\n"
        "Producer fences accepted=31 ready=30 deferred=1 cancelled=1 removed=1 errors=0 watches=1 fallback=0\n"
        "stats received=55 dropped=25 rejected=0 submitted=30 published=30 removed=1 early_returned=30\n")

class ProducerFenceTests(unittest.TestCase):
    def test_cancelled_before_gpu_submission(self):
        self.assertEqual(verify(BASE,cancelled=1,deferred=True)["removed"],1)
        self.assertIn("PASS",qualify(BASE))
        self.assertEqual(verify(BASE.replace("removed=1","removed=0"),cancelled=1)["removed"],0)
        for bad in (BASE.replace("ready=30","ready=31"),BASE.replace("cancelled=1","cancelled=0"),
                    BASE.replace("early_returned=30","early_returned=29"),
                    BASE.replace("dropped=25","dropped=24"),
                    BASE.replace("errors=0","errors=1"),BASE.replace("watches=1","watches=2")):
            with self.assertRaises(ValueError):
                verify(bad,cancelled=1,deferred=True)
    def test_deferred_lease_can_submit(self):
        log=BASE.replace("accepted=31","accepted=30").replace("cancelled=1","cancelled=0").replace("removed=1","removed=0")
        self.assertEqual(verify(log,cancelled=0,deferred=True)["ready"],30)
