import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / "adapters/linux-display/play_view.py"
spec = importlib.util.spec_from_file_location("play_view", path)
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)

class PlayViewTests(unittest.TestCase):
    def test_native_command_preserves_arguments(self):
        command = play.native_command("/usr/bin/gamescope", 1280, 720, 144,
                                      960, 540, "1002:164e",
                                      ["/tmp/My Game", "--flag", "a b"])
        self.assertEqual(command[:3], ["/usr/bin/gamescope", "--backend", "sdl"])
        self.assertEqual(command[command.index("--")+1:], ["/tmp/My Game", "--flag", "a b"])
        self.assertNotIn("--grab", command)
        self.assertNotIn("--fullscreen", command)
        self.assertEqual(command[command.index("-r")+1], "144")

    def test_invalid_geometry_and_missing_app(self):
        for args in ((0,720,144,960,540), (1280,720,0,960,540),
                     (1280,720,9999,960,540), (1280,720,144,0,540)):
            with self.assertRaises(ValueError):
                play.native_command("gamescope", *args, None, ["game"])
        with self.assertRaises(ValueError):
            play.native_command("gamescope",1280,720,144,960,540,None,[])
        with self.assertRaises(ValueError):
            play.native_command("gamescope",1280,720,144,960,540,"invalid",["game"])

    def test_gate_requires_all_three_live_window_phases(self):
        phases = {p: {"samples": 8, "nonblack": 8, "changes": 7} for p in play.PHASES}
        self.assertTrue(play.view_gate(phases, True, True))
        self.assertFalse(play.view_gate(phases, False, True))
        self.assertFalse(play.view_gate(phases, True, False))
        phases["after"]["changes"] = 0
        self.assertFalse(play.view_gate(phases, True, True))
        del phases["before"]
        self.assertFalse(play.view_gate(phases, True, True))

    def test_window_identity(self):
        self.assertTrue(play.window_identity("gamescope", ("gamescope-brokey", "org.appbridge.Probe"), "org.appbridge.Probe"))
        self.assertFalse(play.window_identity("gamescope", ("gamescope-brokey", "other"), "org.appbridge.Probe"))
        self.assertFalse(play.window_identity("unrelated", ("gamescope-brokey", "org.appbridge.Probe"), "org.appbridge.Probe"))
