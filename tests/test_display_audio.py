import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "adapters/linux-display"))
from qualify_display_audio import assess_audio, route_valid

class AudioGateTest(unittest.TestCase):
    log = "DISPLAY_AUDIO blocks=320 audible=180 invalid=0 reversed=0 overlap_ms=3700"
    def test_valid_and_fail_closed(self):
        self.assertTrue(assess_audio(self.log, True, True)["pass"])
        for bad in ("", self.log.replace("audible=180","audible=0"),
                    self.log.replace("invalid=0","invalid=1"),
                    self.log.replace("reversed=0","reversed=1"),
                    self.log.replace("overlap_ms=3700","overlap_ms=0"),
                    self.log+"\n"+self.log):
            self.assertFalse(assess_audio(bad, True, True)["pass"])
        self.assertFalse(assess_audio(self.log, False, True)["pass"])
        self.assertFalse(assess_audio(self.log, True, False)["pass"])

    def test_private_route(self):
        sinks = [{"name": "appbridge_play_view_test", "index": 10}, {"name": "desktop", "index": 11}]
        game = {"sink": 10, "properties": {"application.process.binary": "osu!"}}
        other = {"sink": 11, "properties": {"application.process.binary": "other"}}
        self.assertTrue(route_valid(sinks, [game, other], "appbridge_play_view_test"))
        self.assertFalse(route_valid(sinks, [other], "appbridge_play_view_test"))
        self.assertFalse(route_valid(sinks, [game, dict(other, sink=10)], "appbridge_play_view_test"))
        self.assertFalse(route_valid(sinks, [game], "absent"))
        self.assertFalse(route_valid(sinks + sinks[:1], [game], "appbridge_play_view_test"))
