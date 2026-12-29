import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from gpu_preflight import assess_driver

class DisplayGPUPreflightTests(unittest.TestCase):
    def test_matching_loaded_and_userspace(self):
        result=assess_driver("620.73.04",0,"620.73.04\n620.73.04\n","")
        self.assertTrue(result["pass"])
        self.assertEqual(result["userspace_versions"],["620.73.04"])
    def test_live_update_mismatch(self):
        result=assess_driver("615.71.09",18,"","Failed to initialize NVML: Driver/library version mismatch")
        self.assertFalse(result["pass"])
        self.assertIn("mismatch",result["error"])
    def test_nvml_failure_printed_to_stdout(self):
        r=assess_driver("615.71.09",18,"Failed to initialize NVML: Driver/library version mismatch\nNVML library version: 620.73","")
        self.assertFalse(r["pass"])
        self.assertIn("Driver/library version mismatch",r["error"])
        self.assertEqual(r["userspace_versions"],[])
    def test_reject_unverified_or_inconsistent_identity(self):
        for loaded,rc,out in [("",0,"620.73.04"),("615.71.09",0,"620.73.04"),("620.73.04",0,""),("620.73.04",0,"620.73.04\n615.71.09"),("620.73.04",1,"620.73.04"),("620.73.04",0,"unavailable")]:
            with self.subTest(loaded=loaded,rc=rc,out=out):
                self.assertFalse(assess_driver(loaded,rc,out,"")["pass"])
