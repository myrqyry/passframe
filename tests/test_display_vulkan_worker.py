import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from vulkan_worker_report import qualify


class VulkanWorkerTests(unittest.TestCase):
    def test_completed_and_drained_leases(self):
        log = ("Vulkan worker begun=31 polls=60 collected=30 drained=1\n"
               "stats received=100 dropped=69 rejected=0 submitted=30 published=30 removed=0 early_returned=31\n")
        self.assertIn("PASS", qualify(log))
        self.assertIn("PASS", qualify(log.replace("removed=0 early_returned=31", "removed=1 early_returned=30")))
        for bad in (log.replace("drained=1", "drained=0"),
                    log.replace("early_returned=31", "early_returned=30"),
                    log.replace("dropped=69", "dropped=68"),
                    log.replace("rejected=0", "rejected=1"),
                    log.replace("polls=60", "polls=29"),
                    log.splitlines()[1]):
            with self.assertRaises(ValueError):
                qualify(bad)
