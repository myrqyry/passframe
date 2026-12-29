import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from stock_replay_report import analyze
PREFIX="2026-12-02 15:41:13 [verbose]: "
def line(message):return PREFIX+message+"\n"
IMPORT=line("⚠️ Imported 1 of 1 beatmaps")+line("⚠️ Imported 1 of 1 scores")+line("⚠️ Imported AppBridge Fixture playing AppBridge - AppBridge Gameplay Probe (AppBridge) [Standard probe]! Click to view.")
LOADER=line("📺 OsuScreenStack#248(depth:4) entered ReplayPlayerLoader#100")
PLAYER=line("📺 OsuScreenStack#248(depth:5) entered ReplayPlayer#101")
class StockReplay(unittest.TestCase):
    def test_requires_actual_replay_screen(self):
        self.assertTrue(analyze(IMPORT+LOADER+PLAYER)["pass"])
        self.assertFalse(analyze(IMPORT)["pass"])
        self.assertFalse(analyze(IMPORT+LOADER)["pass"])
        self.assertFalse(analyze(IMPORT+LOADER+PLAYER.replace("entered","loading"))["pass"])
        self.assertFalse(analyze(LOADER+PLAYER+IMPORT)["pass"])
        self.assertFalse(analyze(IMPORT+LOADER+PLAYER.replace("ReplayPlayer#","Player#"))["pass"])
        self.assertFalse(analyze(IMPORT.replace("AppBridge Fixture","Another score")+LOADER+PLAYER)["pass"])

    def test_arm_only_after_fixture_import_before_replay(self):
        from stock_replay_report import ready_to_arm
        self.assertTrue(ready_to_arm(IMPORT))
        self.assertFalse(ready_to_arm(""))
        self.assertFalse(ready_to_arm(IMPORT+LOADER))
        self.assertFalse(ready_to_arm(IMPORT+PLAYER))
        self.assertFalse(ready_to_arm(IMPORT+LOADER.replace("entered","loading")))
