import fcntl,json,os,socket,sys,tempfile,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from independent_display import client_env, read_live, compositor_command
from nested_x11 import auth_record, validate_x11, xwayland_command
from play_lease import PlayLease
class IndependentDisplayTests(unittest.TestCase):
    def test_live_wayland_endpoint_and_stale_rejection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            with PlayLease(root) as lease:
                d=lease.directory/"wl.test"
                d.mkdir(mode=0o700)
                sock=socket.socket(socket.AF_UNIX)
                self.addCleanup(sock.close)
                sock.bind(str(d/"gamescope-0"))
                lease.publish("123","appbridge_play_view_0123456789abcdef")
                manifest=lease.directory/"display.json"
                manifest.write_text(json.dumps(dict(video_serial="123",audio_sink="appbridge_play_view_0123456789abcdef",wayland_socket=str(d/"gamescope-0"))))
                manifest.chmod(0o600)
                endpoint=read_live(root)
                env=client_env({"DISPLAY":":0","PATH":"/bin"},endpoint)
                self.assertNotIn("DISPLAY",env)
                self.assertEqual(env["WAYLAND_DISPLAY"],str(d/"gamescope-0"))
                self.assertEqual(env["PULSE_SINK"],endpoint["audio_sink"])
                lease.publish("456","appbridge_play_view_0123456789abcdef")
                with self.assertRaises(ValueError):read_live(root)
            with self.assertRaises(ValueError):read_live(root)
    def test_compositor_has_no_game_dependency(self):
        c=compositor_command(Path("/tmp/session"),Path("/run/user/1000/appbridge-play-view/wl.test"))
        self.assertIn("--expose-wayland"," ".join(c))
        self.assertIn("--unshare=network",c)
        self.assertNotIn("AppRun"," ".join(c))
        self.assertIn("sleep", " ".join(c))

    def test_x11_launch_explicit_and_no_desktop_fallback(self):
        endpoint=dict(wayland_socket="/tmp/private/gamescope-0",audio_sink="private",x11_display=":17",x11_authority="/tmp/private/Xauthority")
        env=client_env({"DISPLAY":":0","WAYLAND_DISPLAY":"old","WAYLAND_SOCKET":"8","XAUTHORITY":"/tmp/desktop"},endpoint,x11=True)
        self.assertEqual(env["DISPLAY"],":17")
        self.assertEqual(env["XAUTHORITY"],"/tmp/private/Xauthority")
        self.assertNotIn("WAYLAND_DISPLAY",env)
        self.assertNotIn("WAYLAND_SOCKET",env)
        self.assertEqual(env["QT_QPA_PLATFORM"],"xcb")
        with self.assertRaises(ValueError):client_env({"DISPLAY":":0"},{"audio_sink":"private"},x11=True)
        with self.assertRaises(ValueError):client_env({"DISPLAY":":17"},endpoint,x11=True)
    def test_xauthority_record_and_server_args(self):
        record=auth_record(bytes(range(16)))
        self.assertEqual(record[:6],bytes.fromhex("ffff00000000"))
        self.assertEqual(record[-16:],bytes(range(16)))
        with self.assertRaises(ValueError):auth_record(b"short")
        args=xwayland_command(7,Path("/tmp/private/Xauthority"))
        self.assertIn("-auth",args)
        self.assertIn("-nolisten",args)
        self.assertNotIn("-ac",args)
    def test_x11_identity_rejects_bad_path_and_permissions(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);a=d/"Xauthority";a.write_bytes(auth_record(os.urandom(16)));a.chmod(0o600)
            validate_x11(dict(x11_display=":17",x11_authority=str(a)),d)
            for value in (":0.1","localhost:17","-1",""):
                with self.assertRaises(ValueError):validate_x11(dict(x11_display=value,x11_authority=str(a)),d)
            a.chmod(0o644)
            with self.assertRaises(ValueError):validate_x11(dict(x11_display=":17",x11_authority=str(a)),d)
