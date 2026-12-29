import unittest
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from display_timing import timing_report, timing_route_valid, buffering_evidence, graph_clock, same_configuration

class DisplayTimingTests(unittest.TestCase):
    def test_strict_identity_and_exit_gate(self):
        src = "\n".join(f"SOURCE_EVENT {i} {i*1000000000} {i*1000000000+10000000}" for i in range(1,9))
        out = "\n".join(f"ID_VIDEO {i} {i*1000000000+20000000}\nID_AUDIO {i} {i*1000000000+50000000}" for i in range(1,9))
        self.assertTrue(timing_report(src,out,0,0)["pass"])
        self.assertFalse(timing_report(src,out,139,0)["pass"])
        self.assertFalse(timing_report(src,out,0,1)["pass"])
        self.assertFalse(timing_report(src,out+"\nID_AUDIO 1 9999999999",0,0)["pass"])
        self.assertFalse(timing_report(src,out.replace("ID_VIDEO 8 ","ID_VIDEO 9 "),0,0)["pass"])
        self.assertFalse(timing_report("",out,0,0)["pass"])

    def test_route_is_private_fixture_only(self):
        sinks = [{"name":"appbridge_play_view_timing_123","index":7}]
        stream = {"sink":7,"properties":{"application.process.binary":"marker-fixture"}}
        self.assertTrue(timing_route_valid(sinks,[stream]))
        self.assertFalse(timing_route_valid(sinks,[]))
        self.assertFalse(timing_route_valid(sinks,[stream,{"sink":7,"properties":{"application.process.binary":"other"}}]))
        self.assertFalse(timing_route_valid(sinks+sinks,[stream]))


    def test_fixed_buffer_config(self):
        self.assertTrue(buffering_evidence("AUDIO_BUFFER_CONFIG fixed=1 max_ms=64", "64")["pass"])
        for log in ("", "AUDIO_BUFFER_CONFIG fixed=0 max_ms=64", "AUDIO_BUFFER_CONFIG fixed=1 max_ms=960", "AUDIO_BUFFER_CONFIG fixed=1 max_ms=64\nAUDIO_BUFFER_CONFIG fixed=1 max_ms=64"):
            self.assertFalse(buffering_evidence(log, "64")["pass"])
        self.assertTrue(buffering_evidence("AUDIO_BUFFER_CONFIG fixed=0 max_ms=960", "dynamic")["pass"])

    def test_graph_clock_strict_fields(self):
        fields={"rate":48000,"quantum":1024,"min-quantum":1024,"max-quantum":2048,"force-quantum":0,"force-rate":48000}
        log="\n".join(f"update: id:0 key:'clock.{k}' value:'{v}' type:''" for k,v in fields.items())
        self.assertEqual(graph_clock(log), fields)
        for bad in (log.replace("clock.rate","clock.other"), log+"\n"+log, log.replace("48000","NaN")):
            with self.assertRaises(ValueError):graph_clock(bad)

    def test_pair_module_identity(self):
        a={"module_sha256":"a"*64}
        self.assertTrue(same_configuration(a,dict(a)))
        self.assertFalse(same_configuration(a,{"module_sha256":"b"*64}))
        self.assertFalse(same_configuration(a,{}))
        self.assertTrue(same_configuration({},{}))
