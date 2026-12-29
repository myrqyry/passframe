"""Decode the private game recording; no gameplay or sync claim."""
import argparse,json,math,re,subprocess,sys
from pathlib import Path
from fractions import Fraction
import numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from recording_sync import ffprobe,validate_audio_clock

def assess_recording(log,streams,s,upstream):
    ready=re.findall(r"^RECORDING_READY (\S+)$",log,re.M)
    counts=re.findall(r"^RECORDING total=(\d+) dropped=(\d+) ok=(\d+)$",log,re.M)
    v=[x for x in streams if x.get("codec_name")=="h264"]
    a=[x for x in streams if x.get("codec_name")=="aac"]
    try:
        fmt=len(streams)==2 and len(v)==len(a)==1 and (v[0]["width"],v[0]["height"])==(1280,720) and Fraction(v[0]["avg_frame_rate"])==60 and int(a[0]["sample_rate"])==48000 and a[0]["channels"]==2
        total,dropped,ok=map(int,counts[0]) if len(counts)==1 else (0,0,0)
        duration=all(math.isfinite(s[k]) and 8<=s[k]<=20 for k in ("video_duration_s","audio_duration_s")) and abs(s["video_duration_s"]-s["audio_duration_s"])<=.25 and s["overlap_s"]>=8
        pixels=480<=s["video_frames"]<=total and 0<=s["video_frames"]-s["visible_frames"]<=60 and s["visible_frames"]>=s["changes"]>30
        audio=s["audio_samples"]>=384000 and s["audible_blocks"]>=20 and s["invalid"]==0
        health=ready==["obs_nvenc_h264_tex"] and ok==1 and 0<=dropped<total and total-s["video_frames"]<=60
        return dict(s,**{"pass":bool(upstream and fmt and duration and pixels and audio and health and s["audio_clock_pass"] and s["video_clock_pass"]),"format_pass":fmt,"duration_pass":duration,"encoder_pass":health,"upstream_pass":bool(upstream),"total_frames":total,"reported_drops":dropped})
    except (KeyError,TypeError,ValueError,ZeroDivisionError):
        return {"pass":False,"reason":"Invalid recording evidence"}

def decode(path):
    meta=json.loads(subprocess.check_output(["ffprobe","-v","error","-show_streams","-show_format","-of","json",str(path)],timeout=10))
    if not 8<=float(meta["format"]["duration"])<=20:raise ValueError("Recording duration outside bounded fixture")
    vf=ffprobe(path,"v:0","best_effort_timestamp_time,width,height")
    af=ffprobe(path,"a:0","best_effort_timestamp_time,nb_samples")
    if not 480<=len(vf)<=1200 or not 300<=len(af)<=1000:raise ValueError("Unexpected frame counts")
    vts=[float(x["best_effort_timestamp_time"]) for x in vf]
    ats=[round(float(x["best_effort_timestamp_time"])*1e9) for x in af];n=[int(x["nb_samples"]) for x in af]
    validate_audio_clock(ats,n)
    def raw(stream,options,fmt):
        return subprocess.check_output(["ffmpeg","-v","error","-threads","2","-i",str(path),"-map",stream,*options,"-f",fmt,"-threads","2","-"],timeout=30)
    frames=np.frombuffer(raw("0:v:0",["-vf","scale=160:90","-fps_mode","passthrough","-pix_fmt","rgb24"],"rawvideo"),dtype=np.uint8).reshape(-1,90,160,3)
    pcm=np.frombuffer(raw("0:a:0",["-ac","2","-ar","48000"],"f32le"),dtype="<f4").reshape(-1,2)
    if len(frames)!=len(vf) or len(pcm)!=sum(n):raise ValueError("Decoded frame counts disagree")
    visible=np.max(frames,axis=(1,2,3))>24
    changes=int(np.count_nonzero(np.any(frames[1:]!=frames[:-1],axis=(1,2,3)) & visible[1:] & visible[:-1]))
    blocks=pcm[:len(pcm)//1024*1024].reshape(-1,1024,2)
    ve=vts[-1]+1/60;ae=ats[-1]/1e9+n[-1]/48000
    return meta["streams"],dict(video_frames=len(vf),visible_frames=int(visible.sum()),changes=changes,audio_samples=len(pcm),audible_blocks=int(np.sum(np.max(np.abs(blocks),axis=(1,2))>.002)),invalid=int(np.sum(~np.isfinite(pcm))),video_duration_s=ve-vts[0],audio_duration_s=ae-ats[0]/1e9,overlap_s=min(ve,ae)-max(vts[0],ats[0]/1e9),audio_clock_pass=True,video_clock_pass=all(y>x for x,y in zip(vts,vts[1:])))

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("directory",type=Path);d=p.parse_args().directory
    try:
        streams,stats=decode(d/"capture.mkv")
        upstream=json.loads((d/"audio-report.json").read_text())["pass"]
        r=assess_recording((d/"obs.log").read_text(errors="replace"),streams,stats,upstream)
    except (OSError,ValueError,KeyError,RuntimeError,subprocess.SubprocessError) as exc:r={"pass":False,"error":str(exc)}
    (d/"recording-report.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2))
    return 0 if r["pass"] else 1
if __name__=="__main__":raise SystemExit(main())
