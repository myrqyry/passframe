"""Decode and qualify an actual NVENC chain recording, not just raw OBS callbacks."""
import json, re, subprocess, sys
from fractions import Fraction
from pathlib import Path
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from recording_sync import video_events,audio_events,qualify,validate_audio_clock,compare_raw
from calibration import read_markers

def color_sequence(colors,expected,after):
    rgb=np.asarray(colors,dtype=np.int16)
    gray=np.all(np.abs(rgb-expected)<=8,axis=-1)
    green=(rgb[...,0]<35)&(rgb[...,1]>180)&(rgb[...,2]<35)
    # Every selected spatial sample must match, not just the center.
    if gray.ndim>1:gray=np.all(gray,axis=1);green=np.all(green,axis=1)
    ids=np.flatnonzero(gray & (np.arange(len(gray))>after))
    restored=np.flatnonzero(green & (np.arange(len(green))>ids[-1])) if len(ids) else []
    return {"pass":len(ids)>=12 and len(restored)>=12,
            "gray_frames":len(ids),"restored_green_frames":len(restored),
            "first_gray_index":int(ids[0]) if len(ids) else None,
            "last_gray_index":int(ids[-1]) if len(ids) else None}

def media_gate(log,frames):
    totals=re.findall(r"^RECORDING total=(\d+) dropped=(\d+) ok=(\d+)$",log,re.M)
    return (re.findall(r"^RECORDING_READY (\S+)$",log,re.M)==["obs_nvenc_h264_tex"]
            and len(totals)==1 and totals[0][1:]==("0","1")
            and abs(int(totals[0][0])-frames)<=30)

def analyze(path,d,order):
    if not path.is_file() or not 0<path.stat().st_size<=100*1024*1024:
        raise ValueError("Missing or excessive recording")
    def cmd(args):return subprocess.check_output(args,timeout=45)
    def probe(*args):return json.loads(cmd(["ffprobe","-v","error",*args,"-of","json",str(path)]))
    def frames(selector,entries):return probe("-select_streams",selector,"-show_frames","-show_entries","frame="+entries)["frames"]
    def decode(selector,options,fmt):
        return cmd(["ffmpeg","-v","error","-xerror","-threads","2","-i",str(path),"-map",selector,*options,"-threads","2","-f",fmt,"-"])
    meta=probe("-show_streams","-show_format"); streams=meta["streams"]
    v=[s for s in streams if s["codec_type"]=="video"];a=[s for s in streams if s["codec_type"]=="audio"]
    if len(streams)!=2 or len(v)!=1 or len(a)!=1 or v[0]["codec_name"]!="h264" or a[0]["codec_name"]!="aac" or (v[0]["width"],v[0]["height"])!=(1280,720) or Fraction(v[0]["avg_frame_rate"])!=60 or a[0]["sample_rate"]!="48000" or a[0]["channels"]!=2:
        raise ValueError("Unexpected encoded streams")
    duration=float(meta["format"]["duration"])
    if not 16.5<=duration<=17.5:raise ValueError("Incomplete duration")
    vf=frames("v:0","best_effort_timestamp_time")
    af=frames("a:0","best_effort_timestamp_time,nb_samples")
    vts=[round(float(f["best_effort_timestamp_time"])*1e9) for f in vf]
    ats=[round(float(f["best_effort_timestamp_time"])*1e9) for f in af]
    ns=[int(f["nb_samples"]) for f in af]
    validate_audio_clock(ats,ns)
    if not 990<=len(vts)<=1050 or any(y<=x for x,y in zip(vts,vts[1:])) or not 16.5<=sum(ns)/48000<=17.5 or not 16.5<=(vts[-1]-vts[0])/1e9+1/60<=17.5:
        raise ValueError("Incomplete video/audio track or invalid timestamps")
    # Stretch the calibration picture to the existing decoder's normalized 320x240 layout.
    video=np.frombuffer(decode("0:v:0",["-vf","scale=320:240","-fps_mode","passthrough","-pix_fmt","rgb24"],"rawvideo"),np.uint8).reshape(-1,240,320,3)
    pcm=np.frombuffer(decode("0:a:0",["-ac","2","-ar","48000"],"f32le"),dtype="<f4").reshape(-1,2)
    if len(video)!=len(vts) or len(pcm)!=sum(ns) or not np.isfinite(pcm).all():raise ValueError("Decoded frame/sample count mismatch")
    producer=(d/"producer.log").read_text();receiver=(d/"receiver.log").read_text()
    source,_,_=read_markers(producer,"",True)
    ve=video_events(zip(vts,video));ae=audio_events(pcm[:,0],ats[0])
    decoded=qualify(source,ve,ae);raw=json.loads((d/"timing.json").read_text())
    comparison=compare_raw(raw,decoded)
    last=next((i for i,t in enumerate(vts) if ve and t==ve[-1][1]),len(vts))
    colors=video[:,[40,120,200]][:,:,[25,80,160,240,295],:].reshape(len(video),15,3)
    sequence=color_sequence(colors,150 if order=="sight-first" else 76,last)
    encoder=media_gate(receiver,len(video))
    return {"pass":bool(raw["pass"] and decoded["complete"] and comparison["qualified"] and sequence["pass"] and encoder),
            "encoder_pass":encoder,"duration_seconds":duration,"video_frames":len(video),"audio_sample_frames":len(pcm),
            "decoded_video_ids":[i for i,t in ve],"decoded_audio_ids":[i for i,t in ae],"decoded_sync":decoded,
            "raw_comparison":comparison,"colors":sequence,"continuous_audio_pts":True,"monotonic_video_pts":True}

if __name__=="__main__":
    d=Path(sys.argv[1])
    try:r=analyze(Path(sys.argv[2]),d,sys.argv[3])
    except (OSError,ValueError,TypeError,KeyError,subprocess.SubprocessError) as exc:r={"pass":False,"error":str(exc)}
    (d/"gpu-chain-recording.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps({k:v for k,v in r.items() if k!="decoded_sync"},indent=2))
    raise SystemExit(0 if r["pass"] else 1)
