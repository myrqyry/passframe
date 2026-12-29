import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / "adapters/linux-display/qualify_hybrid.py"
spec = importlib.util.spec_from_file_location("qualify_hybrid", path)
hybrid = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hybrid)


class HybridGateTest(unittest.TestCase):
    producer = """selecting physical device 'AMD Ryzen 7 7700 (RADV RAPHAEL_MENDOCINO)'
Selected GPU 1: NVIDIA GeForce RTX 2070 SUPER, type: DiscreteGpu
Swapchain received new refresh cycle: 6.94ms"""
    obs = """Vulkan matched OBS GPU: NVIDIA GeForce RTX 2070 SUPER
DISPLAY_OBS frames=412 nonblack=392 changes=337 source=1280x720
stats received=844 dropped=92 rejected=0 submitted=752 published=751 removed=0 early_returned=752"""

    def gate(self, p=None, o=None, pe=0, oe=0):
        return hybrid.assess(self.producer if p is None else p,
                             self.obs if o is None else o, pe, oe)["pass"]

    def test_pass_requires_both_exit_and_correct_gpu(self):
        self.assertTrue(self.gate())
        self.assertFalse(self.gate(pe=139))
        self.assertFalse(self.gate(oe=1))
        self.assertFalse(self.gate(p=self.producer.replace("AMD Ryzen", "NVIDIA")))
        self.assertFalse(self.gate(p=self.producer.replace("NVIDIA GeForce", "AMD Radeon")))
        self.assertFalse(self.gate(o=self.obs.replace("NVIDIA GeForce", "AMD Radeon")))

    def test_requires_pixels_and_valid_lease_accounting(self):
        for bad in (
            self.obs.replace("nonblack=392", "nonblack=0"),
            self.obs.replace("source=1280x720", "source=0x0"),
            self.obs.replace("rejected=0", "rejected=1"),
            self.obs.replace("early_returned=752", "early_returned=751"),
            self.obs.replace("received=844", "received=845"),
            self.obs.replace("published=751", "published=700"),
            self.obs + "\n" + self.obs,
        ):
            self.assertFalse(self.gate(o=bad))

    def test_refresh_and_ambiguous_gpu_selection(self):
        self.assertFalse(self.gate(p=self.producer.replace("6.94ms", "16.67ms")))
        self.assertFalse(self.gate(p=self.producer + "\nSelected GPU 0: AMD Radeon"))
