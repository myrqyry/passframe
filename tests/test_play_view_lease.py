import sys, tempfile, unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from play_lease import PlayLease
class PlayLeaseTests(unittest.TestCase):
    def test_publish_and_retire(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            with PlayLease(root) as lease:
                endpoint=root/"appbridge-play-view/endpoint"
                self.assertFalse(endpoint.exists())
                lease.publish("123","appbridge_play_view_0123456789abcdef")
                self.assertEqual(endpoint.read_text(),"123\nappbridge_play_view_0123456789abcdef\n")
                self.assertEqual(endpoint.stat().st_mode&0o777,0o600)
                with self.assertRaises(BlockingIOError):
                    with PlayLease(root):pass
            self.assertFalse(endpoint.exists())
    def test_native_opt_in_and_legacy_polling(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            with PlayLease(root) as lease:
                endpoint=root/"appbridge-play-view/endpoint"
                lease.publish("123","appbridge_play_view_0123456789abcdef",native_fence=True)
                self.assertEqual(endpoint.read_text(),"123\nappbridge_play_view_0123456789abcdef\nnative-fence\n")
                lease.publish("123","appbridge_play_view_0123456789abcdef")
                self.assertEqual(endpoint.read_text(),"123\nappbridge_play_view_0123456789abcdef\n")
                with self.assertRaises(ValueError):lease.publish("123","appbridge_play_view_0123456789abcdef",native_fence="false")
    def test_refuse_symlink_and_invalid_endpoint(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            with PlayLease(root) as lease:
                with self.assertRaises(ValueError):lease.publish("0","bad")
            directory=root/"appbridge-play-view"
            (directory/"lease").unlink()
            (directory/"lease").symlink_to(root/"other")
            with self.assertRaises(OSError):
                with PlayLease(root):pass
