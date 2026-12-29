import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]

class ProfileTests(unittest.TestCase):
    def setUp(self):
        t=tempfile.TemporaryDirectory();self.addCleanup(t.cleanup)
        self.root=Path(t.name)
        self.profiles=self.root/"profiles"
        self.prefix=self.root/"prefix"
        (self.prefix/"lib").mkdir(parents=True)
        (self.prefix/"lib/libobs_glcapture.so").touch()
        self.app=self.root/"game with spaces"
        self.app.write_text("#!/bin/sh\nexit 0\n")
        self.app.chmod(0o755)
    def cli(self,*args):
        return subprocess.run([sys.executable,str(ROOT/"appbridge.py"),"--prefix",str(self.prefix),"--profiles-dir",str(self.profiles),*args],text=True,capture_output=True)
    def add(self,name="game"):
        return self.cli("profile","add",name,"--backend","gl","--capture-name","game-capture","--audio-name","Game Audio","--",str(self.app),"argument with spaces")
    def test_roundtrip(self):
        r=self.add();self.assertEqual(r.returncode,0,r.stderr)
        r=self.cli("profile","show","game");self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual(json.loads(r.stdout)["argv"],[str(self.app),"argument with spaces"])
        r=self.cli("profile","run","game","--dry-run");self.assertEqual(r.returncode,0,r.stderr)
        p=json.loads(r.stdout)
        self.assertEqual(p["argv"],[str(self.app),"argument with spaces"])
        self.assertEqual(p["env"]["OBS_VKCAPTURE_NAME"],"game-capture")
        self.assertEqual(json.loads(self.cli("profile","list").stdout),["game"])
    def test_refuse_overwrite_invalid_and_missing(self):
        self.assertEqual(self.add().returncode,0)
        old=(self.profiles/"game.json").read_bytes()
        self.assertNotEqual(self.add().returncode,0)
        self.assertEqual((self.profiles/"game.json").read_bytes(),old)
        self.assertNotEqual(self.add("../escape").returncode,0)
        self.app.unlink()
        self.assertNotEqual(self.cli("profile","run","game","--dry-run").returncode,0)
    def test_invalid_profile(self):
        self.profiles.mkdir()
        (self.profiles/"bad.json").write_text('{"argv":["/bin/true"],"backend":"auto"}')
        self.assertNotEqual(self.cli("profile","run","bad","--dry-run").returncode,0)
    def test_desktop_file(self):
        self.assertEqual(self.add().returncode,0)
        r=self.cli("profile","desktop","game")
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn("[Desktop Entry]",r.stdout)
        self.assertIn("profile run game",r.stdout)
        self.assertNotIn("argument with spaces",r.stdout)
