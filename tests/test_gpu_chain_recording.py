import sys, unittest
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_chain_recording import color_sequence, media_gate
class RecordingChain(unittest.TestCase):
    def test_order_and_restore(self):
        green=np.array([0,255,0],np.uint8)
        gray=np.array([76,76,76],np.uint8)
        colors=np.array([green]*20+[gray]*60+[green]*30)
        self.assertTrue(color_sequence(colors,76,0)["pass"])
        self.assertFalse(color_sequence(colors,150,0)["pass"])
        self.assertFalse(color_sequence(colors[:80],76,0)["pass"])
        self.assertFalse(color_sequence(colors,76,100)["pass"])
    def test_encoder_gate(self):
        good="RECORDING_READY obs_nvenc_h264_tex\nRECORDING total=1020 dropped=0 ok=1\n"
        self.assertTrue(media_gate(good,1020))
        self.assertFalse(media_gate(good.replace("dropped=0","dropped=1"),1020))
        self.assertFalse(media_gate(good.replace("ok=1","ok=0"),1020))
        self.assertFalse(media_gate(good,800))
