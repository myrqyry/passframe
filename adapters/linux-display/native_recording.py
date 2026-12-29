"""Bounded decoded-file gameplay cadence check; not per-hit visual or physical sync."""
import argparse,json,math,re,statistics,subprocess,sys
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from recording_sync import validate_audio_clock
from stable_audio_evidence import qualify
RATE=48000

def detect_onsets(samples):
    x=np.asarray(samples,dtype=np.float64)
    if x.ndim!=1 or not np.isfinite(x).all() or len(x)>125*RATE:raise ValueError("Invalid or excessive PCM")
    w=480
    frames=x[:len(x)//w*w].reshape(-1,w)
    if not len(frames):return []
    t=2*np.pi*1700*np.arange(w)/RATE
    energy=np.sum(frames*frames,axis=1)
    power=(frames@np.cos(t))**2+(frames@np.sin(t))**2
    active=(energy>1e-6)&(power>.12*w*energy)&(np.max(np.abs(frames),axis=1)>.005)
    return (np.flatnonzero(active & ~np.r_[False,active[:-1]])*.01).tolist() if len(active) else []

def compare_cadence(decoded,raw):
    result={"pass":False,"decoded_onsets":len(decoded),"raw_onsets":len(raw),"absolute_sync_qualified":False}
    if len(decoded)!=20 or len(raw)!=20:return dict(result,reason="Incomplete onset sequence")
    if not all(math.isfinite(t) for t in [*decoded,*raw]):return dict(result,reason="Invalid onset timestamps")
    a,b=np.diff(decoded),np.diff(raw)
    if np.any(abs(a-1)>.06) or np.any(abs(b-1)>.06):return dict(result,reason="Unexpected one-second cadence")
    # Align only by the first occurrence. This measures cumulative relative
    # timing change, not the absolute offset between OBS and container clocks.
    error=(np.asarray(decoded)-decoded[0])-(np.asarray(raw)-raw[0])
    worst=float(np.max(abs(error))*1000)
    return dict(result,**{"pass":worst<=30,"max_relative_error_ms":worst,"decoded_interval_ms":float(np.median(a)*1000)})

def analyze(path,log,seconds):
    if not 26<=seconds<=120 or not path.is_file() or path.stat().st_size>128*1024*1024:
        raise ValueError("Recording missing or outside diagnostic bounds")
    def command(args,timeout=45):
        return subprocess.check_output(args,timeout=timeout)
    meta=json.loads(command(["ffprobe","-v","error","-show_streams","-show_format","-of","json",str(path)],10))
    streams=meta["streams"]
    v=[s for s in streams if s.get("codec_type")=="video"]
    a=[s for s in streams if s.get("codec_type")=="audio"]
    from fractions import Fraction
    if len(streams)!=2 or len(v)!=1 or len(a)!=1 or v[0]["codec_name"]!="h264" or a[0]["codec_name"]!="aac" or (v[0]["width"],v[0]["height"])!=(1280,720) or Fraction(v[0]["avg_frame_rate"])!=60 or a[0]["sample_rate"]!="48000" or a[0]["channels"]!=2:
        raise ValueError("Unexpected recording format")
    duration=float(meta["format"]["duration"])
    if not math.isfinite(duration) or abs(duration-seconds)>.5:raise ValueError("Incomplete recording duration")
    def frames(selector,entries):
        return json.loads(command(["ffprobe","-v","error","-select_streams",selector,"-show_frames","-show_entries","frame="+entries,"-of","json",str(path)]))["frames"]
    vf=frames("v:0","best_effort_timestamp_time")
    af=frames("a:0","best_effort_timestamp_time,nb_samples")
    vts=[float(f["best_effort_timestamp_time"]) for f in vf]
    ats=[round(float(f["best_effort_timestamp_time"])*1e9) for f in af]
    ns=[int(f["nb_samples"]) for f in af]
    validate_audio_clock(ats,ns)
    if not all(math.isfinite(t) for t in vts) or len(vts)<(seconds-.5)*60 or len(vts)>(seconds+.5)*60 or any(y<=x for x,y in zip(vts,vts[1:])):
        raise ValueError("Invalid video timestamps")
    if abs((vts[-1]-vts[0]+1/60)-seconds)>.5 or abs(sum(ns)/RATE-seconds)>.5:
        raise ValueError("Incomplete media tracks")
    if abs(vts[0]-ats[0]/1e9)>.25:raise ValueError("Track start mismatch")
    def decode(selector,options,fmt):
        return command(["ffmpeg","-v","error","-xerror","-threads","2","-i",str(path),"-map",selector,*options,"-threads","2","-f",fmt,"-"])
    pcm=np.frombuffer(decode("0:a:0",["-ac","2","-ar","48000"],"f32le"),dtype="<f4").reshape(-1,2)
    video=np.frombuffer(decode("0:v:0",["-vf","scale=64:36","-fps_mode","passthrough","-pix_fmt","rgb24"],"rawvideo"),dtype=np.uint8).reshape(-1,36,64,3)
    if len(pcm)!=sum(ns) or len(video)!=len(vf) or not np.isfinite(pcm).all():
        raise ValueError("Decoded media and timestamp counts disagree")
    visible=np.max(video,axis=(1,2,3))>24
    changes=int(np.count_nonzero(np.any(video[1:]!=video[:-1],axis=(1,2,3))&visible[1:]&visible[:-1]))
    decoded=detect_onsets(pcm[:,0])
    raw=[int(x)/1e9 for x in re.findall(r"^AUDIO_ONSET stable_mix (\d+) \d+ \d+$",log,re.M)]
    raw_gate=qualify(log)
    cadence=compare_cadence(decoded,raw)
    ready=re.findall(r"^RECORDING_READY (\S+)$",log,re.M)
    totals=re.findall(r"^RECORDING total=(\d+) dropped=(\d+) ok=(\d+)$",log,re.M)
    encoder=ready==["obs_nvenc_h264_tex"] and len(totals)==1 and totals[0][2]=="1" and int(totals[0][1])==0 and abs(int(totals[0][0])-len(video))<=30
    media=bool(visible.sum()>=seconds*30 and changes>30)
    return {"pass":bool(raw_gate["qualified"] and cadence["pass"] and encoder and media),"recording_media_pass":media,"encoder_pass":encoder,"video_frames":len(video),"visible_frames":int(visible.sum()),"changing_frames":changes,"audio_sample_frames":len(pcm),"duration_seconds":duration,"continuous_audio_pts":True,"monotonic_video_pts":True,"raw_cadence":raw_gate,"decoded_cadence":cadence,"decoded_onsets_seconds":decoded,"absolute_sync_qualified":False}

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("directory",type=Path);p.add_argument("seconds",type=int);p.add_argument("--recording",type=Path);a=p.parse_args()
    try:r=analyze(a.recording or a.directory/"capture.mkv",(a.directory/"obs.log").read_text(),a.seconds)
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as exc:r={"pass":False,"error":str(exc)}
    (a.directory/"decoded-gameplay.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2));return 0 if r["pass"] else 1
if __name__=="__main__":raise SystemExit(main())
