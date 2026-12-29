import os, pathlib, subprocess, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
class LaunchTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.prefix = pathlib.Path(self.tmp.name)
        (self.prefix / "lib").mkdir()
        (self.prefix / "lib/libobs_glcapture.so").touch()
        (self.prefix / "lib/libVkLayer_obs_vkcapture.so").touch()
        (self.prefix / "share/vulkan/implicit_layer.d").mkdir(parents=True)
        (self.prefix / "share/vulkan/implicit_layer.d/obs_vkcapture_64.json").touch()
    def launch(self, backend, *args):
        return subprocess.run([sys.executable, str(ROOT / "appbridge.py"), "--prefix", str(self.prefix), "launch", "--backend", backend, "--dry-run", "--", *args], text=True, capture_output=True)
    def test_gl_only_preserves_argv(self):
        import json
        r = self.launch("gl", "some app", "arg with spaces")
        self.assertEqual(r.returncode, 0, r.stderr)
        p = json.loads(r.stdout)
        self.assertEqual(p["argv"], ["some app", "arg with spaces"])
        self.assertIn(str(self.prefix / "lib/libobs_glcapture.so"), p["env"]["LD_PRELOAD"])
        self.assertEqual(p["env"]["DISABLE_OBS_VKCAPTURE"], "1")
    def test_vulkan_does_not_preload_gl(self):
        import json
        r = self.launch("vulkan", "wine", "osu!.exe")
        self.assertEqual(r.returncode, 0, r.stderr)
        p = json.loads(r.stdout)
        self.assertNotIn("LD_PRELOAD", p["env"])
        self.assertEqual(p["env"]["OBS_VKCAPTURE"], "1")
        self.assertIn("VK_LAYER_OBS_vkcapture_64", p["env"]["VK_INSTANCE_LAYERS"])
    def test_gl_32_explicit(self):
        import json
        (self.prefix / "lib32").mkdir()
        (self.prefix / "lib32/libobs_glcapture.so").touch()
        r = subprocess.run([sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"launch","--backend","gl","--arch","32","--dry-run","--","wine","osu!.exe"],text=True,capture_output=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn(str(self.prefix/"lib32/libobs_glcapture.so"),json.loads(r.stdout)["env"]["LD_PRELOAD"])
    def test_vulkan_32_explicit_and_missing(self):
        import json
        cmd=[sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"launch","--backend","vulkan","--arch","32","--dry-run","--","wine","osu!.exe"]
        self.assertNotEqual(subprocess.run(cmd,capture_output=True).returncode,0)
        (self.prefix/"lib32").mkdir()
        (self.prefix/"lib32/libVkLayer_obs_vkcapture.so").touch()
        (self.prefix/"share/vulkan/implicit_layer.d/obs_vkcapture_32.json").touch()
        r=subprocess.run(cmd,text=True,capture_output=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual(json.loads(r.stdout)["env"]["VK_INSTANCE_LAYERS"],"VK_LAYER_OBS_vkcapture_32")
    def test_private_capture_name_and_socket(self):
        import json
        sock=self.prefix/"video.sock"
        (self.prefix/"appbridge-private-endpoint").touch()
        cmd=[sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"launch","--backend","vulkan","--name","appbridge-stable","--socket",str(sock),"--dry-run","--","wine","osu!.exe"]
        r=subprocess.run(cmd,text=True,capture_output=True)
        self.assertEqual(r.returncode,0,r.stderr)
        env=json.loads(r.stdout)["env"]
        self.assertEqual(env["OBS_VKCAPTURE_NAME"],"appbridge-stable")
        self.assertEqual(env["APPBRIDGE_CAPTURE_SOCKET"],str(sock))
        for bad in ("", "a"*48, "a/b", "bad\nname"):
            cmd[cmd.index("--name")+1]=bad
            self.assertNotEqual(subprocess.run(cmd,capture_output=True).returncode,0)
        cmd[cmd.index("--name")+1]="stable"
        cmd[cmd.index("--socket")+1]="/tmp/not-private.sock"
        self.assertNotEqual(subprocess.run(cmd,capture_output=True).returncode,0)
    def test_private_socket_requires_capable_build(self):
        sock=self.prefix/"video.sock"
        cmd=[sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"launch","--backend","gl","--socket",str(sock),"--dry-run","--","game"]
        self.assertNotEqual(subprocess.run(cmd,capture_output=True).returncode,0)
        env={**os.environ,"APPBRIDGE_CAPTURE_SOCKET":str(sock)}
        self.assertNotEqual(subprocess.run(cmd[:7]+["--dry-run","--","game"],env=env,capture_output=True).returncode,0)
    def test_capture_layer_is_not_duplicated(self):
        import json
        env={**os.environ,"VK_INSTANCE_LAYERS":"VK_LAYER_OBS_vkcapture_64"}
        r=subprocess.run([sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"launch","--backend","vulkan","--dry-run","--","game"],env=env,text=True,capture_output=True)
        self.assertEqual(json.loads(r.stdout)["env"]["VK_INSTANCE_LAYERS"],"VK_LAYER_OBS_vkcapture_64")
    def test_missing_dependency_fails_closed(self):
        (self.prefix / "lib/libobs_glcapture.so").unlink()
        self.assertNotEqual(self.launch("gl", "game").returncode, 0)
    def test_gameplay_qualification_help(self):
        r=subprocess.run([sys.executable,str(ROOT/"appbridge.py"),"qualify-gameplay","--help"],capture_output=True,text=True)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("APPIMAGE",r.stdout)
        self.assertIn("26..120",r.stdout)
    def test_no_command_rejected(self):
        self.assertNotEqual(self.launch("gl").returncode, 0)
if __name__ == "__main__":
    unittest.main()
