import sys,unittest,tempfile
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from play_session import monitor_route, select_video, game_command, monitor_latency, stage_imports
class SessionTests(unittest.TestCase):
    def test_native_notifications_selection_and_polling_default(self):
        from play_session import argument_parser
        parse_args=argument_parser().parse_args
        base=["--appimage","/tmp/game.AppImage"]
        self.assertFalse(parse_args(base).native_fence)
        self.assertTrue(parse_args(base+["--native-fence"]).native_fence)
        self.assertFalse(parse_args(base+["--no-native-fence"]).native_fence)

    def test_route_requires_both_legs_and_exact_owner(self):
        sinks=[dict(name="private",index=10),dict(name="hdmi",index=11)]
        sources=[dict(name="private.monitor",index=12)]
        inputs=[dict(owner_module="42",sink=11)]
        outputs=[dict(owner_module="42",source=12)]
        self.assertTrue(monitor_route(sinks,sources,inputs,outputs,"private","hdmi",42))
        self.assertFalse(monitor_route(sinks,sources,inputs,outputs,"private","private",42))
        self.assertFalse(monitor_route(sinks,sources,inputs,[dict(owner_module="43",source=12)],"private","hdmi",42))
        self.assertFalse(monitor_route(sinks,sources,inputs+inputs,outputs,"private","hdmi",42))
    def test_node_must_be_new_and_exact(self):
        info='media.class = "Video/Source"\nmedia.name = "gamescope"\nnode.name = "gamescope-brokey"\nobject.serial = "1234"\n'
        self.assertEqual(select_video("stream available on node ID: 21",info,{"1200"}),"1234")
        for log,old in [("stream available on node ID: 21",{"1234"}),("stream available on node ID: 21\nstream available on node ID: 22",set()),("",set())]:
            with self.assertRaises(ValueError):select_video(log,info,old)
    def test_launch_scope(self):
        cmd=game_command(Path("/tmp/App Bridge"),Path("/tmp/App Bridge/profile"),"private","org.appbridge.test",30)
        self.assertIn("--unshare=network",cmd)
        self.assertIn("--filesystem=/tmp/App Bridge/app:ro",cmd)
        self.assertIn("--env=PULSE_SINK=private",cmd)
        self.assertIn("-o",cmd)
        self.assertEqual(cmd[cmd.index("-o")+1],"144")
        self.assertEqual(cmd[-1],"30")
    def test_monitor_latency_is_bounded_and_opt_in(self):
        self.assertEqual(monitor_latency("60"),60)
        self.assertEqual(monitor_latency("30"),30)
        for x in ("0","-1","15","301","30.5","auto"):
            with self.assertRaises(ValueError):monitor_latency(x)

    def test_import_staging_copies_inputs_and_keeps_order(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp)
            mapfile=d/"map with spaces.osz";mapfile.write_bytes(b"map")
            replay=d/"replay.osr";replay.write_bytes(b"replay")
            target=d/"session";target.mkdir()
            result=stage_imports(target,[mapfile,replay])
            self.assertEqual([x.read_bytes() for x in result],[b"map",b"replay"])
            self.assertEqual([x.suffix for x in result],[".osz",".osr"])
            result[0].unlink()
            self.assertEqual(mapfile.read_bytes(),b"map")
            self.assertEqual(game_command(target,target/"profile","private","test",30,result)[-2:],[str(x) for x in result])
    def test_import_rejects_unknown_type(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);f=d/"bad.exe";f.write_bytes(b"bad")
            with self.assertRaises(ValueError):stage_imports(d,[f])
