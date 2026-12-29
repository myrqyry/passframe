import unittest
from buffering_guard import assess

class BufferingTests(unittest.TestCase):
    def trace(self, events=(), lag=12):
        start=100000000000
        rows=[]
        for i in range(64):
            t=start+(3000+i//16*5000+i%16*125)*1000000
            rows.append(dict(judgement_ns=t,mix_sample_ns=t+20000000,mix_observed_ns=t+(20+lag)*1000000))
        return dict(qualified=True,groups=64,events=rows,buffer_events=list(events),
                    buffer_event_trace_complete=True,obs_buffering=[])
    def test_stable(self):
        r=assess(self.trace())
        self.assertEqual(r["status"],"stable_observation")
        self.assertFalse(r["automatic_correction_allowed"])
    def test_fixed_buffering(self):
        r=assess(self.trace([dict(ns=100000000000,kind="fixed",total_ms=64)],lag=76))
        self.assertEqual(r["status"],"buffered")
        self.assertEqual(r["epochs"][0]["events"],64)
        self.assertEqual(r["epochs"][0]["median_observation_age_ms"],76)
    def test_transition(self):
        r=assess(self.trace([dict(ns=110000000000,kind="dynamic",total_ms=64)]))
        self.assertEqual(r["status"],"buffering_changed")
        self.assertEqual(sum(x["events"] for x in r["epochs"]),64)
        self.assertFalse(r["automatic_correction_allowed"])
    def test_unlogged_shift(self):
        a=self.trace()
        for row in a["events"][32:]:row["mix_observed_ns"]+=50000000
        self.assertEqual(assess(a)["status"],"unstable_observation")
    def test_fail_closed(self):
        for a in [dict(qualified=False),dict(self.trace(),buffer_event_trace_complete=False),
                  self.trace([dict(ns=100000000001,kind="bogus",total_ms=64)]),
                  self.trace([dict(ns=100000000002,kind="dynamic",total_ms=64),dict(ns=100000000001,kind="dynamic",total_ms=85)])]:
            self.assertEqual(assess(a)["status"],"unqualified")
    def test_unexplained_high_age(self):
        self.assertEqual(assess(self.trace(lag=70))["status"],"unexplained_buffering")
    def test_late_buffer_event_is_not_retroactive(self):
        r=assess(self.trace([dict(ns=130000000000,kind="dynamic",total_ms=64)]))
        self.assertEqual(r["status"],"stable_observation")
        self.assertEqual(r["epochs"][0]["reported_buffer_ms"],0)
