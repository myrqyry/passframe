import sys, unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from native_fence_report import verify_native

def fixture(mode, armed, events, fallbacks, submitted=100, published=99):
    return (f"NATIVE_FAULT {mode}\n" if mode!="none" else "") + (
        f"info: [appbridge-display] native fences armed={armed} events={events} fallbacks={fallbacks}\n"
        f"info: [appbridge-display] stats received=102 dropped=2 rejected=0 submitted={submitted} published={published} removed=0 early_returned={submitted}\n"
    )

class NativeFenceTests(unittest.TestCase):
    def test_delayed_delivery_keeps_native_notifications(self):
        log=fixture("late",100,99,0)
        with self.assertRaises(ValueError):verify_native(log,"late")
        self.assertEqual(verify_native(log+"native wakeup recovered at deadline\n","late")["events"],99)
        with self.assertRaises(ValueError):verify_native(fixture("late",1,0,1),"late")
    def test_rejects_missing_injection(self):
        with self.assertRaises(ValueError):
            verify_native(fixture("none",1,0,1),"missing")
    def test_fault_must_fall_back_and_continue(self):
        for mode,armed in (("export",0),("register",0),("missing",1),("error",1),("early",1)):
            self.assertEqual(verify_native(fixture(mode,armed,0,1),mode)["fallbacks"],1)
            with self.assertRaises(ValueError):
                verify_native(fixture(mode,armed,0,0),mode)
    def test_normal_requires_native_events_and_no_fallback(self):
        self.assertEqual(verify_native(fixture("none",100,99,0),"none")["events"],99)
        with self.assertRaises(ValueError):
            verify_native(fixture("none",1,0,1),"none")
    def test_rejects_rejection_or_early_return_mismatch(self):
        log=fixture("missing",1,0,1)
        for bad in (log.replace("rejected=0","rejected=1"),log.replace("early_returned=100","early_returned=99"),log.replace("published=99","published=1"),log+log):
            with self.assertRaises(ValueError):verify_native(bad,"missing")
