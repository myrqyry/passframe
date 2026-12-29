import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from native_resize_report import verify_resize

def sample():
    body=[]
    for i,(w,h) in enumerate(((1280,720),(960,540),(1280,720)),1):
        body.extend((f"negotiated {w}x{h} BGRx modifier=0x0",
                     f"RESIZE_VISIBLE {i} {w} {h}",
                     f"RESIZE_HELD {i} {w} {h}",
                     f"RESIZE_DRAIN {i} closes={31*i} errors=0"))
    return "\n".join(body+["Vulkan output allocations=3 imports=3",
        "Vulkan command allocations=1 fences=1 completed=93",
        "native fences armed=93 events=90 fallbacks=0",
        "stats received=100 dropped=7 rejected=0 submitted=93 published=90 removed=0 early_returned=93",
        "RESIZE_SOURCE_RETIRED"])
class ResizeTests(unittest.TestCase):
    def test_real_geometry_and_retirement_evidence(self):
        self.assertEqual(verify_resize(sample())["drained"],3)
        for bad in (sample().replace("negotiated 960x540","negotiated 1280x720"),
                    sample().replace("RESIZE_DRAIN 2","RESIZE_DRAIN 1"),
                    sample().replace("closes=62 errors=0","closes=61 errors=1"),
                    sample().replace("allocations=3 imports=3","allocations=1 imports=1"),
                    sample().replace("RESIZE_VISIBLE 2","RESIZE_VISIBLE 1"),
                    sample().replace("fallbacks=0","fallbacks=1"),
                    sample().replace("RESIZE_SOURCE_RETIRED","")):
            with self.assertRaises(ValueError):verify_resize(bad)

    def test_held_input_and_submitted_vulkan_retirements(self):
        for stage in ("producer","vulkan"):
            log=sample()
            for i in (1,2,3):
                log=log.replace(f"RESIZE_DRAIN {i} closes={31*i} errors=0",
                                f"STAGE_DRAIN {i} requeue={int(i==3)}")
            log=log.replace("stats received=100 dropped=7 rejected=0 submitted=93 published=90 removed=0 early_returned=93",
                "stats received=100 dropped=10 rejected=0 submitted=90 published=90 removed=2 early_returned=90"
                if stage=="producer" else
                "stats received=100 dropped=7 rejected=0 submitted=90 published=90 removed=2 early_returned=91")
            if stage=="producer":
                log=log.replace("completed=93","completed=90")
                log+="\nProducer fences accepted=93 ready=90 deferred=3 cancelled=3 removed=2 errors=0 watches=3 fallback=0"
                log+="\nVulkan worker begun=90 polls=90 collected=90 drained=0"
                log+="\nVulkan hints armed=90 events=90 immediate=0 early=0 fallback=0 retired=0"
            else:
                log+="\nProducer fences accepted=93 ready=93 deferred=0 cancelled=0 removed=0 errors=0 watches=0 fallback=0"
                log+="\nVulkan worker begun=93 polls=90 collected=90 drained=3"
                log+="\nVulkan hints armed=93 events=90 immediate=0 early=0 fallback=0 retired=3"
            self.assertEqual(verify_resize(log,stage)["drained"],3)
            for bad in (log.replace("STAGE_DRAIN 2","STAGE_DRAIN 1"),
                        log.replace("published=90","published=89"),
                        log.replace("ready=90","ready=89") if stage=="producer" else log.replace("retired=3","retired=2")):
                with self.assertRaises(ValueError):
                    verify_resize(bad,stage)
