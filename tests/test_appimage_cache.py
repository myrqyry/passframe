import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from appimage_cache import prepare_appimage
from play_session import game_command


class CacheTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.app = self.root/"original.AppImage"
        self.app.write_bytes(b"version one")
        self.cache = self.root/"cache"
        self.log = self.root/"extract.log"

    def extract(self, app, target, log):
        (target/"usr/bin").mkdir(parents=True)
        (target/"AppRun").write_bytes(b"launcher")
        (target/"AppRun").chmod(0o755)
        (target/"usr/bin/osu.Framework.dll").write_bytes(app.read_bytes())
        (target/"other").write_bytes(b"asset")
        (target/"link").symlink_to("other")

    def prepare(self):
        return prepare_appimage(self.app, self.cache, self.log)

    def test_reuse_and_content_change(self):
        with patch("appimage_cache.extract_appimage", side_effect=self.extract) as extract:
            first = self.prepare()
            second = self.prepare()
            self.assertFalse(first.hit)
            self.assertTrue(second.hit)
            self.assertEqual(first.tree, second.tree)
            self.assertEqual(extract.call_count, 1)
            self.app.write_bytes(b"version two")
            third = self.prepare()
            self.assertNotEqual(first.tree, third.tree)
            self.assertFalse(third.hit)
            self.assertEqual(extract.call_count, 2)
            self.app.write_bytes(b"version three")
            with self.assertRaisesRegex(RuntimeError, "capacity"):
                self.prepare()
            self.assertTrue(first.tree.is_dir())

    def test_modified_payload_fails_closed(self):
        with patch("appimage_cache.extract_appimage", side_effect=self.extract) as extract:
            first = self.prepare()
            (first.tree/"other").write_bytes(b"changed")
            with self.assertRaisesRegex(RuntimeError, "integrity"):
                self.prepare()
            self.assertEqual(extract.call_count, 1)

    def test_failed_extraction_never_publishes(self):
        def broken(app, target, log):
            target.mkdir()
            raise RuntimeError("interrupted")
        with patch("appimage_cache.extract_appimage", side_effect=broken):
            with self.assertRaisesRegex(RuntimeError, "interrupted"):
                self.prepare()
        self.assertEqual(list(self.cache.glob("[0-9a-f]*")), [])
        with patch("appimage_cache.extract_appimage", side_effect=self.extract):
            self.assertFalse(self.prepare().hit)

    def test_source_change_during_extraction_rejected(self):
        def changed(app, target, log):
            self.extract(app, target, log)
            app.write_bytes(b"changed")
        with patch("appimage_cache.extract_appimage", side_effect=changed):
            with self.assertRaisesRegex(RuntimeError, "changed"):
                self.prepare()

    def test_external_symlink_rejected(self):
        def escaped(app, target, log):
            self.extract(app, target, log)
            (target/"outside").symlink_to(self.app)
        with patch("appimage_cache.extract_appimage", side_effect=escaped):
            with self.assertRaisesRegex(RuntimeError, "symlink"):
                self.prepare()

    def test_cached_launch_has_explicit_read_only_mount(self):
        tree = self.cache/"hash/app"
        session = self.root/"session"
        cmd = game_command(session, session/"profile", "private", "test", 30, app_tree=tree)
        self.assertIn(f"--filesystem={tree}:ro", cmd)
        self.assertIn(str(tree/"AppRun"), cmd)
        self.assertNotIn(f"--filesystem={self.cache}", cmd)
        self.assertIn("--unshare=network", cmd)
