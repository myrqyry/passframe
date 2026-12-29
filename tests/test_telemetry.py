import struct, unittest
from telemetry import FrameTrace, BeatmapTimeline
class FrameTests(unittest.TestCase):
    def test_sequence_gaps_and_intervals(self):
        trace=FrameTrace()
        def packet(seq,start,swap,done):
            return struct.pack("<IIQQQQ",0x31544641,1,seq,start,swap,done)
        self.assertTrue(trace.add(packet(1,1000000,2000000,3000000)))
        self.assertTrue(trace.add(packet(2,11000000,12000000,13000000)))
        self.assertTrue(trace.add(packet(4,31000000,32000000,33000000)))
        self.assertFalse(trace.add(packet(3,41000000,42000000,43000000)))
        self.assertFalse(trace.add(packet(5,41000000,40000000,43000000)))
        self.assertFalse(trace.add(b"bad"))
        r=trace.report()
        self.assertEqual(r["frames"],3)
        self.assertEqual(r["missing_sequences"],1)
        self.assertEqual(r["invalid"],3)
        self.assertEqual(r["adjacent_intervals_ms"]["p95"],10)
        self.assertEqual(r["swap_ms"]["p99"],1)
    def test_bounded_storage(self):
        trace=FrameTrace(limit=2)
        for i in range(1,5):
            self.assertTrue(trace.add(struct.pack("<IIQQQQ",0x31544641,1,i,i*100,i*100+1,i*100+2)))
        self.assertEqual(trace.report()["frames"],4)
        self.assertEqual(trace.report()["sample_limit"],2)
class BeatmapTests(unittest.TestCase):
    def test_bpm_and_inherited_kiai_and_break(self):
        m=BeatmapTimeline.parse("""osu file format v14
[TimingPoints]
0,500,4,2,1,60,1,0
750,-50,4,2,1,60,0,1
2000,250,3,2,1,60,1,0
[Events]
2,2200,2400
""")
        self.assertEqual(m.at(750)["bpm"],120)
        self.assertTrue(m.at(750)["kiai"])
        self.assertAlmostEqual(m.at(750)["beat_phase"],.5)
        self.assertEqual(m.at(2250)["bpm"],240)
        self.assertEqual(m.at(2250)["meter"],3)
        self.assertTrue(m.at(2250)["break"])
        self.assertFalse(m.at(2400)["break"])
        self.assertFalse(m.at(2250)["kiai"])
        self.assertIsNone(m.at(-100)["bpm"])
    def test_omit_first_bar_line_is_not_kiai(self):
        m=BeatmapTimeline.parse("[TimingPoints]\n0,500,4,2,1,60,1,8\n")
        self.assertFalse(m.at(0)["kiai"])

    def test_invalid(self):
        for row in ("0,0,4,2,1,60,1,0","0,nan,4,2,1,60,1,0","0,500,0,2,1,60,1,0"):
            with self.assertRaises(ValueError):
                BeatmapTimeline.parse("[TimingPoints]\n"+row)

class CompanionTests(unittest.TestCase):
    def test_partial_updates_and_units(self):
        from telemetry import CompanionState
        s=CompanionState()
        a=s.ingest('{"time":1.25,"mapid":42,"combo":7,"banchoUsername":"ignored"}',100)
        self.assertEqual(a["fields"]["map_time_ms"],1250)
        self.assertNotIn("banchoUsername",a["fields"])
        b=s.ingest('{"combo":8}',200)
        self.assertEqual(b["fields"]["map_time_ms"],1250)
        self.assertEqual(b["observed_ns"]["map_time_ms"],100)
        self.assertEqual(b["observed_ns"]["combo"],200)
        c=s.ingest('{"mapid":43}',300)
        self.assertNotIn("map_time_ms",c["fields"])
        self.assertNotIn("combo",c["fields"])
        with self.assertRaises(ValueError):s.ingest('{"time":NaN}',400)
        with self.assertRaises(ValueError):s.ingest('{"combo":true}',400)
        with self.assertRaises(ValueError):s.ingest('{"mapid":-1}',400)

    def test_loopback_websocket_protocol(self):
        import contextlib,io,json,threading
        from telemetry import companion,CompanionState
        try:
            from websockets.sync.server import serve
        except ImportError:
            self.skipTest("optional websockets dependency absent")
        seen=[]
        def handler(ws):
            seen.extend(json.loads(ws.recv(timeout=2)))
            ws.send('{"mapid":123,"time":0.5,"combo":3}')
            ws.send('{"time":0.6}')
        with serve(handler,"127.0.0.1",0) as server:
            thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
            try:
                output=io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(companion(2,server.socket.getsockname()[1]),2)
                rows=[json.loads(line) for line in output.getvalue().splitlines()]
                self.assertEqual(seen,list(CompanionState.fields_map))
                self.assertEqual(rows[-1]["fields"]["map_time_ms"],600)
                self.assertEqual(rows[-1]["fields"]["combo"],3)
            finally:
                server.shutdown();thread.join(3)

class RhythmTests(unittest.TestCase):
    def test_native_snapshots_are_atomic_and_rewindable(self):
        import json
        from telemetry import RhythmState
        s=RhythmState()
        frame={"version":1,"session":"a"*32,"mode":"musicdiver","sequence":1,
               "source_ns":100,"map_time_ms":1500,"score":500,"combo":3,
               "accuracy":1.0,"health":1.0,"input_mask":128,"judged_count":3,
               "miss_count":0,"replay":True,"paused":False,"fever":False,
               "beat":.5,"phase":.2,"kiai":True,"has_audio":True,
               "energy":.4,"bass":.2,"mids":.3,"highs":.6,"onset":.7}
        a=s.ingest(json.dumps(frame),200)
        self.assertEqual(a["fields"]["input_mask"],128)
        self.assertEqual(a["clock"],"producer_monotonic")
        frame.update(sequence=2,source_ns=110,map_time_ms=500,score=0,combo=0,judged_count=0,input_mask=0)
        b=s.ingest(json.dumps(frame),220)
        self.assertEqual(b["fields"]["combo"],0)
        self.assertEqual(b["fields"]["map_time_ms"],500)
        with self.assertRaises(ValueError): s.ingest(json.dumps(frame),230)
        frame.update(sequence=3,source_ns=120,input_mask=256)
        with self.assertRaises(ValueError): s.ingest(json.dumps(frame),240)
        frame.update(input_mask=0,session="b"*32,sequence=1)
        self.assertEqual(s.ingest(json.dumps(frame),250)["fields"]["sequence"],1)
        frame.update(session="a"*32,sequence=1,source_ns=100)
        with self.assertRaises(ValueError): s.ingest(json.dumps(frame),260)
        frame.update(sequence=3,source_ns=130)
        self.assertEqual(s.ingest(json.dumps(frame),270)["fields"]["sequence"],3)
        frame.update(sequence=4,mode="groovecoaster")
        with self.assertRaises(ValueError): s.ingest(json.dumps(frame),280)

class FrameFreshnessTests(unittest.TestCase):
    def test_stale_delivery_not_latest(self):
        t=FrameTrace()
        def p(i,ns):return struct.pack("<IIQQQQ",0x31544641,1,i,ns-1000,ns-500,ns)
        self.assertTrue(t.add(p(1,1000000000),received_ns=1001000000))
        self.assertTrue(t.add(p(2,1010000000),received_ns=1100000000))
        self.assertEqual(t.report()["freshness"]["stale"],1)
        self.assertEqual(t.report()["freshness"]["latest_sequence"],1)
        self.assertTrue(t.add(p(3,1110000000),received_ns=1112000000))
        self.assertEqual(t.report()["freshness"]["latest_sequence"],3)
        self.assertEqual(t.report()["freshness"]["resumed"],1)
        self.assertEqual(t.report()["freshness"]["producer_stalls"],1)
    def test_future_timestamp_is_not_fresh(self):
        t=FrameTrace()
        p=struct.pack("<IIQQQQ",0x31544641,1,1,1000000000,1000000100,1000000200)
        self.assertFalse(t.add(p,received_ns=900000000))
        self.assertEqual(t.report()["invalid"],1)

    def test_freshness_timeout(self):
        t=FrameTrace()
        self.assertFalse(t.report(now_ns=1000000000)["freshness"]["current"])
        p=struct.pack("<IIQQQQ",0x31544641,1,1,1000000000,1000000100,1000000200)
        self.assertTrue(t.add(p,received_ns=1000000300))
        self.assertTrue(t.report(now_ns=1001000000)["freshness"]["current"])
        self.assertFalse(t.report(now_ns=1100000000)["freshness"]["current"])
