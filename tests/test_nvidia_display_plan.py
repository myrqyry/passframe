import sys, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"adapters/nvidia-display"))
from provision import make_edid, plan_config

BASE = '''Section "Device"
    Identifier "Device0"
    Driver "nvidia"
EndSection
Section "Screen"
    Identifier "Screen0"
    Device "Device0"
    Option "metamodes" "HDMI-0: 3840x2160_60 +0+0, DP-2: 1920x1080_60 +905+2160"
EndSection
Section "Screen"
    Identifier "Screen1"
    Device "Device0"
EndSection
'''
class NvidiaDisplayPlan(unittest.TestCase):
    def test_edid_checksum_and_preferred_mode(self):
        e = make_edid()
        self.assertEqual(len(e),128)
        self.assertEqual(e[:8],bytes.fromhex("00 ff ff ff ff ff ff 00"))
        self.assertEqual(sum(e)%256,0)
        self.assertEqual(e[126],0)
        self.assertIn(b"AppBridge", e)
        d=e[54:72]
        self.assertEqual(int.from_bytes(d[:2],"little")*10000,74250000)
        w=d[2]+((d[4]&240)<<4)
        h=d[5]+((d[7]&240)<<4)
        hb=d[3]+((d[4]&15)<<8)
        vb=d[6]+((d[7]&15)<<8)
        self.assertEqual((w,h), (1280,720))
        self.assertEqual(74250000/((w+hb)*(h+vb)),60)
    def test_patch_preserves_original_configuration(self):
        p=plan_config(BASE,"Screen0",["DFP-2","DFP-3"],"DFP-5")
        self.assertIn('Option "ConnectedMonitor" "DFP-2, DFP-3, DFP-5"',p)
        self.assertIn('Option "CustomEDID" "DFP-5:/etc/X11/appbridge-virtual.edid"',p)
        self.assertEqual("\n".join(l for l in p.splitlines() if "ConnectedMonitor" not in l and "CustomEDID" not in l)+"\n",BASE)
    def test_refuse_existing_overrides_and_ambiguous_target(self):
        for b in (BASE.replace('    Device "Device0"','    Option "CustomEDID" "DFP-0:/other"\n    Device "Device0"',1),
                  BASE.replace('Driver "nvidia"','Driver "modesetting"'),
                  BASE+BASE):
            with self.subTest(b=b):
                with self.assertRaises(ValueError): plan_config(b,"Screen0",["DFP-2","DFP-3"],"DFP-5")
        for physical,target in [(["DFP-2"],"DFP-2"),([], "DFP-5"),(["DFP-2","DFP-2"],"DFP-5"),(["DP-2"],"DFP-5"),(["DFP-2"],"DFP-5;bad")]:
            with self.subTest(physical=physical,target=target):
                with self.assertRaises(ValueError):plan_config(BASE,"Screen0",physical,target)
