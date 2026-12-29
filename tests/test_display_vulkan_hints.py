import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from vulkan_hint_report import verify

BASE = ("Vulkan worker begun=10 polls=11 collected=10 drained=0\n"
        "stats received=12 dropped=2 rejected=0 submitted=10 published=10 removed=0 early_returned=10\n")

def sample(armed, events, immediate=0, early=0, fallback=0, retired=0):
    return BASE + (f"Vulkan hints armed={armed} events={events} immediate={immediate} "
                   f"early={early} fallback={fallback} retired={retired}\n")

class VulkanHintTests(unittest.TestCase):
    def test_native_and_polling(self):
        self.assertEqual(verify(sample(10,9,early=1))["events"],9)
        self.assertEqual(verify(sample(0,0,immediate=10))["immediate"],10)
        verify(sample(0,0), "polling")
        for bad in (sample(2,3), sample(0,0), sample(5,5,fallback=1)):
            with self.assertRaises(ValueError):
                verify(bad)
    def test_single_fallback(self):
        verify(sample(0,0,fallback=1), "fallback")
        for bad in (sample(0,0),sample(0,0,fallback=2)):
            with self.assertRaises(ValueError):
                verify(bad,"fallback")
