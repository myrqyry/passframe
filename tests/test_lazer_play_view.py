import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from qualify_lazer import assess_lazer

class OriginalLazerGateTest(unittest.TestCase):
    producer = """selecting physical device 'AMD Ryzen 7 7700'
Swapchain received new refresh cycle: 6.94ms"""
    obs = """Vulkan matched OBS GPU: NVIDIA GeForce RTX 2070 SUPER
DISPLAY_OBS frames=404 nonblack=393 changes=253 source=1280x720
stats received=394 dropped=1 rejected=0 submitted=393 published=392 removed=0 early_returned=393"""
    game = """Vulkan Device:         NVIDIA GeForce RTX 2070 SUPER
Renderer initialised!
BASS initialised
Loaded FirstRunSetupOverlay!"""

    def gate(self, game=None, producer_exit=0, obs_exit=0, child_exit=124, hashes=True, window=True):
        return assess_lazer(self.producer, self.obs, self.game if game is None else game,
                            producer_exit, obs_exit, child_exit, hashes, window)["pass"]

    def test_pass_and_negative_controls(self):
        self.assertTrue(self.gate())
        self.assertFalse(self.gate(game=self.game.replace("NVIDIA GeForce RTX 2070 SUPER", "AMD Radeon")))
        self.assertFalse(self.gate(game=self.game.replace("Renderer initialised!", "")))
        self.assertFalse(self.gate(game=self.game + "\nVulkan Device: AMD Radeon"))
        self.assertFalse(self.gate(producer_exit=139))
        self.assertFalse(self.gate(obs_exit=1))
        self.assertFalse(self.gate(child_exit=137))
        self.assertFalse(self.gate(hashes=False))
        self.assertFalse(self.gate(window=False))
