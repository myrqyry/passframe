import sys, unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from frame_trace_report import analyze, marker_lineage
class FrameTraceTests(unittest.TestCase):
    def test_join_by_local_id_and_unavailable_pts(self):
        log="""FRAME_IN 1 8 -1 1000000000
FRAME_IN 2 9 -1 1010000000
FRAME_COPY 1 1001000000 1003000000 1004000000 1005000000
FRAME_PUBLISH 1 1006000000
FRAME_RENDER 1 1010000000 1011000000
FRAME_RENDER 1 1020000000 1021000000
FRAME_TRACE_END 2 1 1 2 0
"""
        r=analyze(log)
        self.assertEqual(r["pts_available"],0)
        self.assertEqual(r["received"],2)
        self.assertEqual(r["rendered_unique"],1)
        self.assertEqual(r["stages"]["conversion_ms"]["p50"],2)
        self.assertEqual(r["stages"]["publish_to_first_render_ms"]["p50"],5)
        self.assertEqual(r["stages"]["arrival_to_first_render_ms"]["p50"],11)
        for bad in (log.replace("FRAME_RENDER 1","FRAME_RENDER 3"),log.replace("FRAME_TRACE_END 2 1 1 2 0","FRAME_TRACE_END 2 1 1 2 1"),log.replace("1006000000","1002000000")):
            with self.assertRaises(ValueError):analyze(bad)

    def test_exact_render_timestamp_not_nearest(self):
        log="""FRAME_IN 1 8 -1 1000000000
FRAME_COPY 1 1001000000 1003000000 1004000000 1005000000
FRAME_PUBLISH 1 1006000000
FRAME_RENDER 1 1010000000 1011000000
FRAME_TRACE_END 1 1 1 1 0
ID_VIDEO 1 1010000000
"""
        r=marker_lineage("SOURCE_EVENT 1 990000000 990000000",log)
        self.assertEqual(r[0]["frame_id"],1)
        self.assertEqual(r[0]["source_to_arrival_ms"],10)
        self.assertEqual(r[0]["render_wall_minus_output_pts_ms"],1)
        with self.assertRaises(ValueError):
            marker_lineage("SOURCE_EVENT 1 990000000 990000000",log.replace("ID_VIDEO 1 1010000000","ID_VIDEO 1 1010000001"))
        with self.assertRaises(ValueError):
            marker_lineage("SOURCE_EVENT 1 990000000 990000000",log.replace("FRAME_TRACE_END 1 1 1 1 0","FRAME_TRACE_END 1 1 1 2 0").replace("FRAME_RENDER 1 1010000000 1011000000","FRAME_RENDER 1 1010000000 1011000000\nFRAME_RENDER 1 1010000000 1012000000"))
