"""Decode real OBS H.264/AAC recording marker identities and presentation timestamps."""
import argparse
import json
import subprocess
import statistics
from pathlib import Path
import numpy as np
from calibration import correlate_aligned, read_markers

def video_events(frames):
    result=[];last=0
    for ts,f in frames:
        r,g,b=map(int,f[120,160])
        id=0
        if r>180 and g<70 and b<70:
            code=0;valid=True
            for i in range(8):
                p=f[50,35+i*35]
                if min(p)>180:code|=1<<i
                elif max(p)>=70:valid=False
            n=code&15
            if valid and 1<=n<=8 and code>>4==15-n:id=n
        if id and id!=last:result.append((id,ts))
        last=id
    return result

def audio_events(a,start):
    # Silence-separated 200 ms marker pulses. Paired independent frequencies
    # reject a wrong ID, rather than using proximity to the expected time.
    rate=48000;w=960
    phase=2*np.pi*np.arange(w)/rate
    freq=np.r_[600+100*np.arange(8),1800+100*(7-np.arange(8))]
    c=np.cos(freq[:,None]*phase);s=np.sin(freq[:,None]*phase)
    result=[];last=0;onset=None
    for k in range(0,len(a)-w+1,w):
        x=a[k:k+w].astype(np.float64)
        energy=x@x
        if np.max(np.abs(x))<.003:
            last=0;onset=None;continue
        if onset is None:
            above=np.flatnonzero(np.abs(x)>.012)
            if len(above):onset=k+int(above[0])
        if onset is None or energy<1e-6:continue
        p=(c@x)**2+(s@x)**2
        l,h=np.argmax(p[:8]),np.argmax(p[8:])
        if l==h and p[l]>4*np.sort(p[:8])[-2] and p[h+8]>4*np.sort(p[8:])[-2] and min(p[l],p[h+8])>.2*max(p[l],p[h+8]) and p[l]+p[h+8]>.35*w*energy:
            id=int(l)+1
            if id!=last:
                result.append((id,start+round(onset*1e9/rate)));last=id
    return result

def qualify(source,v,a):
    expected=list(range(1,9))
    if any([r[0] for r in seq]!=expected for seq in (source,v,a)) or any(any(y[1]<=x[1] for x,y in zip(seq,seq[1:])) for seq in (v,a)):
        return dict(complete=False,reason="Missing, repeated or unordered marker identities",video_ids=[x[0] for x in v],audio_ids=[x[0] for x in a])
    # Matroska presentation timestamps may start at zero. Shift both output
    # timelines together only to satisfy the existing positive-time validator.
    shift=max(0,1-min(v[0][1],a[0][1]))
    return correlate_aligned(source,[(i,t+shift) for i,t in v],[(i,t+shift) for i,t in a])

def ffprobe(path,selector,entries):
    return json.loads(subprocess.check_output(["ffprobe","-v","error","-select_streams",selector,"-show_frames","-show_entries","frame="+entries,"-of","json",str(path)]))["frames"]

def validate_audio_clock(ats,n):
    # A constant sample clock must agree with every decoded frame PTS,
    # not just its neighbor. Matroska timestamps are rounded to 1 ms.
    if not ats or len(ats)!=len(n) or any(k<=0 or k>4096 for k in n):
        raise ValueError("Invalid audio sample counts")
    frames=0
    for t,k in zip(ats,n):
        if abs(t-ats[0]-round(frames*1e9/48000))>2000000:
            raise ValueError("Audio timestamp discontinuity or accumulated drift")
        frames+=k

def compare_raw(raw,decoded):
    if not raw.get("complete") or not decoded.get("complete"):
        return dict(qualified=False,reason="Incomplete raw or decoded markers")
    expected=list(range(1,9))
    a,b=raw["events"],decoded["events"]
    if [r["id"] for r in a]!=expected or [r["id"] for r in b]!=expected:
        return dict(qualified=False,reason="Marker identity mismatch")
    diff=[y["output_delta_ms"]-x["output_delta_ms"] for x,y in zip(a,b)]
    # One 60 Hz output frame plus 1 ms Matroska timestamp granularity.
    return dict(qualified=all(abs(v)<=18 for v in diff),median_ms=statistics.median(diff),
                max_abs_ms=max(map(abs,diff)),events_ms=diff,limit_ms=18,
                scope="Additional decoded-file A/V difference relative to raw OBS output, not source or physical latency")

def analyze(path,producer):
    if path.stat().st_size>100*1024*1024:raise ValueError("Recording exceeds diagnostic size limit")
    def raw(selector,args):
        return subprocess.check_output(["ffmpeg","-v","error","-i",str(path),"-map",selector,*args,"-"])
    vf=ffprobe(path,"v:0","best_effort_timestamp_time,width,height")
    if not 1<=len(vf)<=1200 or any((f["width"],f["height"])!=(320,240) for f in vf):raise ValueError("Unexpected video format")
    vb=raw("0:v:0",["-fps_mode","passthrough","-pix_fmt","rgb24","-f","rawvideo"])
    frames=np.frombuffer(vb,dtype=np.uint8).reshape(-1,240,320,3)
    if len(frames)!=len(vf):raise ValueError("Frame timestamp mismatch")
    vts=[round(float(f["best_effort_timestamp_time"])*1e9) for f in vf]
    if any(b<=a for a,b in zip(vts,vts[1:])):raise ValueError("Nonmonotonic video PTS")
    v=video_events(zip(vts,frames))
    af=ffprobe(path,"a:0","best_effort_timestamp_time,nb_samples")
    if not 1<=len(af)<=1200:raise ValueError("Unexpected audio frame count")
    ats=[round(float(f["best_effort_timestamp_time"])*1e9) for f in af]
    n=[int(f["nb_samples"]) for f in af]
    validate_audio_clock(ats,n)
    ab=raw("0:a:0",["-ac","1","-ar","48000","-f","f32le"])
    a=np.frombuffer(ab,dtype="<f4")
    if len(a)!=sum(n) or not np.isfinite(a).all():raise ValueError("Audio sample timestamp mismatch")
    source,_,_=read_markers(producer,"",True)
    events=audio_events(a,ats[0])
    result=qualify(source,v,events)
    result.update(clock="decoded_recording_pts",video_frames=len(frames),audio_samples=len(a),video_events=v,audio_events=events)
    return result

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("recording",type=Path);p.add_argument("producer",type=Path)
    args=p.parse_args()
    r=analyze(args.recording,args.producer.read_text())
    print(json.dumps(r,indent=2));raise SystemExit(0 if r["complete"] else 1)
