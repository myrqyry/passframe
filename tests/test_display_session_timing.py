import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from session_timing import assess_session
class SessionTimingTests(unittest.TestCase):
    def fixture(self):
        schedule=[0,80,80,0,80,0,0,80]
        src="\n".join(f"SOURCE_DELAY {i} {d}" for i,d in enumerate(schedule,1))
        rows=[dict(id=i,source_delta_ms=d,output_delta_ms=d-12,transport_delta_ms=-12) for i,d in enumerate(schedule,1)]
        return src,dict(pass_=True,complete=True,matched=8,events=rows)
    def test_known_shift(self):
        s,r=self.fixture()
        self.assertTrue(assess_session(s,r)["passed"])
        r["events"][2]["output_delta_ms"]+=65
        r["events"][2]["transport_delta_ms"]+=65
        self.assertFalse(assess_session(s,r)["passed"])
    def test_incomplete_or_wrong_schedule(self):
        s,r=self.fixture()
        for bad in (s+"\nSOURCE_DELAY 1 0",s.replace("SOURCE_DELAY 2 80","SOURCE_DELAY 2 0"),""):
            self.assertFalse(assess_session(bad,r)["passed"])
        r["complete"]=False
        self.assertFalse(assess_session(s,r)["passed"])
