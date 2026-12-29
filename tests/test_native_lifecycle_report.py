import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from native_lifecycle_report import verify_lifecycle

def sample():
    return "\n".join(
        f"LIFECYCLE_BEGIN {i}\n"
        "NATIVE_DRAIN_HELD\n"
        "NATIVE_DRAIN_CLEAN closes=31 errors=0\n"
        "info: [appbridge-display] Vulkan output allocations=1 imports=1\n"
        "info: [appbridge-display] Vulkan command allocations=1 fences=1 completed=31\n"
        "info: [appbridge-display] native fences armed=31 events=30 fallbacks=0\n"
        "info: [appbridge-display] stats received=80 dropped=49 rejected=0 submitted=31 published=30 removed=0 early_returned=31\n"
        f"LIFECYCLE_END {i} 1280 720 30 0"
        for i in range(1,5))

class LifecycleTests(unittest.TestCase):
    def test_first_cycle_warmup_is_bounded_but_no_later_growth(self):
        log=sample().replace("1280 720 30 0","1280 720 30 2",1)
        self.assertEqual(verify_lifecycle(log,1280,720,4)["initial_sync_fd_delta"],2)
        with self.assertRaises(ValueError):
            verify_lifecycle(log.replace("LIFECYCLE_END 2 1280 720 30 0","LIFECYCLE_END 2 1280 720 30 1"),1280,720,4)
        with self.assertRaises(ValueError):
            verify_lifecycle(log.replace("LIFECYCLE_END 1 1280 720 30 2","LIFECYCLE_END 1 1280 720 30 3"),1280,720,4)
    def test_each_source_must_retire_pending_work(self):
        self.assertEqual(verify_lifecycle(sample(),1280,720,4)["cycles"],4)
        for bad in (sample().replace("NATIVE_DRAIN_CLEAN","",1), sample().replace("completed=31","completed=30",1),
                    sample().replace("published=30","published=31",1),sample().replace("LIFECYCLE_END 2 1280 720 30 0","LIFECYCLE_END 2 1280 720 30 1",1),
                    sample().replace("1280 720 30 0","960 540 30 0",1),sample().replace("fallbacks=0","fallbacks=1",1),sample().replace("closes=31 errors=0","closes=30 errors=1",1)):
            with self.assertRaises(ValueError):verify_lifecycle(bad,1280,720,4)


    def test_pending_vulkan_notification_must_retire(self):
        log=sample().replace("NATIVE_DRAIN_HELD","VULKAN_DRAIN_HELD").replace(
            "NATIVE_DRAIN_CLEAN closes=31 errors=0","VULKAN_DRAIN_CLEAN").replace(
            "native fences armed=31 events=30","native fences armed=30 events=30").replace(
            "stats received=80","Vulkan worker begun=31 polls=30 collected=30 drained=1\n"
            "Vulkan hints armed=31 events=30 immediate=0 early=0 fallback=0 retired=1\n"
            "stats received=80").replace("submitted=31","submitted=30")
        self.assertEqual(verify_lifecycle(log,1280,720,4,"vulkan")["drained"],4)
        with self.assertRaises(ValueError):
            verify_lifecycle(log.replace("retired=1","retired=0",1),1280,720,4,"vulkan")
