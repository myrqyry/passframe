import unittest

from linux_virtual_display import evaluate, node_serial


class VirtualDisplayTests(unittest.TestCase):
    def test_crashed_compositor_cannot_pass(self):
        result = evaluate(139, 0, 120, 120, 1280, 720, 120)
        self.assertTrue(result["stream_pass"])
        self.assertFalse(result["pass"])

    def test_short_or_non_dmabuf_stream_fails(self):
        self.assertFalse(evaluate(0, 0, 120, 119, 1280, 720, 120)["pass"])
        self.assertFalse(evaluate(0, 0, 119, 119, 1280, 720, 120)["pass"])

    def test_consumer_and_dimensions_are_required(self):
        self.assertFalse(evaluate(0, 1, 120, 120, 1280, 720, 120)["pass"])
        self.assertFalse(evaluate(0, 0, 120, 120, 1920, 720, 120)["pass"])
        self.assertTrue(evaluate(0, 0, 120, 120, 1280, 720, 120)["pass"])

    def test_node_identity_must_be_gamescope_video_source(self):
        info = 'media.class = "Video/Source"\nmedia.name = "gamescope"\nnode.name = "gamescope-brokey"\nobject.serial = "196"'
        self.assertEqual(node_serial(info), "196")
        self.assertRaises(ValueError, node_serial, info.replace("Video/Source", "Audio/Source"))
        self.assertRaises(ValueError, node_serial, info.replace('media.name = "gamescope"', 'media.name = "other"'))
        self.assertRaises(ValueError, node_serial, info.replace('object.serial = "196"', 'object.serial = "bad"'))
