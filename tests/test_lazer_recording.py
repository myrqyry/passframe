import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"adapters/linux-display"))
from qualify_lazer_recording import assess_recording
class RecordingTest(unittest.TestCase):
    def test_hardware_and_decoded_media_required(self):
        log="RECORDING_READY obs_nvenc_h264_tex\nRECORDING total=720 dropped=0 ok=1"
        streams=[{"codec_name":"h264","width":1280,"height":720,"avg_frame_rate":"60/1"},{"codec_name":"aac","sample_rate":"48000","channels":2}]
        stats=dict(video_frames=718,visible_frames=710,changes=100,audio_samples=574464,audible_blocks=300,invalid=0,video_duration_s=11.97,audio_duration_s=11.968,overlap_s=11.9,audio_clock_pass=True,video_clock_pass=True)
        self.assertTrue(assess_recording(log,streams,stats,True)["pass"])
        for bad in (log.replace("obs_nvenc_h264_tex","x264"),log.replace("ok=1","ok=0"),log.replace("dropped=0","dropped=720")):
            self.assertFalse(assess_recording(bad,streams,stats,True)["pass"])
        for key,value in (("visible_frames",0),("audible_blocks",0),("audio_clock_pass",False),("overlap_s",0),("video_duration_s",1)):
            self.assertFalse(assess_recording(log,streams,dict(stats,**{key:value}),True)["pass"])
        self.assertFalse(assess_recording(log,streams,stats,False)["pass"])
