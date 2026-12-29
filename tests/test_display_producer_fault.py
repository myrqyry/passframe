import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from producer_fence_report import verify_failure

BASE = """PRODUCER_FAULT timeout
warning: [appbridge-display] DMA-BUF producer fence not ready (serial 42)
info: [appbridge-display] Producer fence failed lease returned=1
info: [appbridge-display] Vulkan command allocations=1 fences=1 completed=30
info: [appbridge-display] Vulkan worker begun=30 polls=30 collected=30 drained=0
info: [appbridge-display] Producer fences accepted=31 ready=30 deferred=1 cancelled=0 removed=0 errors=1 watches=1 fallback=1
info: [appbridge-display] stats received=55 dropped=24 rejected=1 submitted=30 published=30 removed=0 early_returned=30
DISPLAY_OBS frames=1000 nonblack=30 changes=0 source=0x0
"""

class ProducerFaultTests(unittest.TestCase):
    def test_timeout_retires_unread_input_without_submitting(self):
        self.assertEqual(verify_failure(BASE,"timeout")["published"],30)
        for bad in (BASE.replace("returned=1","returned=0"),
                    BASE.replace("completed=30","completed=31"),
                    BASE.replace("source=0x0","source=1280x720"),
                    BASE.replace("rejected=1","rejected=0"),
                    BASE.replace("deferred=1","deferred=0")):
            with self.assertRaises(ValueError): verify_failure(bad,"timeout")
    def test_error_retires_unread_input(self):
        log=BASE.replace("FAULT timeout","FAULT error").replace(
            "producer fence not ready","producer fence failed").replace(
            "deferred=1","deferred=0").replace("watches=1 fallback=1","watches=0 fallback=0")
        self.assertEqual(verify_failure(log,"error")["published"],30)
        with self.assertRaises(ValueError): verify_failure(log,"timeout")
