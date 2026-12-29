"""Inspect decoded original stable gameplay recordings, not physical A/V synchronization."""
import argparse
import json
import statistics
import subprocess
from pathlib import Path
import numpy as np
from recording_sync import ffprobe, validate_audio_clock
from stable_patterns import expected_onsets
from stable_audio_evidence import qualify as qualify_raw

RATE=48000
WINDOW=480

def tone_onsets(samples,start_ns):
    # Equivalent 10 ms spectral power gate to ToneProbe (not the broader
    # waveform detector). No data-dependent thresholds or event deletion.
    x=np.asarray(samples)
    x=x[:len(x)//WINDOW*WINDOW].reshape(-1,WINDOW).astype(np.float64)
    phase=2*np.pi*1700*np.arange(WINDOW)/RATE
    energy=np.sum(x*x,axis=1)
    power=(x@np.cos(phase))**2+(x@np.sin(phase))**2
    hit=(energy>1e-6)&(power>.12*WINDOW*energy)&(np.max(np.abs(x),axis=1)>.005)
    rising=np.flatnonzero(hit & ~np.r_[False,hit[:-1]])
    return [start_ns+round((i*WINDOW+int(np.flatnonzero(np.abs(x[i])>.005)[0]))*1e9/RATE) for i in rising]

def qualify_cadence(ns,pattern):
    expected=expected_onsets(pattern)
    if len(ns)!=len(expected) or any(b<=a for a,b in zip(ns,ns[1:])):
        return dict(qualified=False,observed=len(ns),expected=len(expected),reason="Incomplete or extra events")
    residual=[(b-a)/1e6-(y-x) for a,b,x,y in zip(ns,ns[1:],expected,expected[1:])]
    limit=35 if pattern=="dense" else 60
    return dict(qualified=all(abs(v)<=limit for v in residual),observed=len(ns),expected=len(expected),
                max_interval_residual_ms=max(map(abs,residual)),limit_ms=limit)

def compare_cadence(raw,decoded,pattern):
    if not qualify_cadence(raw,pattern)["qualified"] or not qualify_cadence(decoded,pattern)["qualified"]:
        return dict(qualified=False,reason="Raw or decoded sequence incomplete")
    # Different clock origins: only relative event times can be compared.
    diff=[((b-decoded[0])-(a-raw[0]))/1e6 for a,b in zip(raw,decoded)]
    return dict(qualified=all(abs(v)<=20 for v in diff),max_abs_ms=max(map(abs,diff)),
                median_ms=statistics.median(diff),events_ms=diff,limit_ms=20,
                scope="Change in relative hitsound cadence; no absolute audio/video alignment")

def video_clock(ns):
    if len(ns)<2:return dict(qualified=False,frames=len(ns),reason="No frame timeline")
    diffs=[(b-a)/1e6 for a,b in zip(ns,ns[1:])]
    # 60 fps rounded to milliseconds; no missing presentation timestamp.
    return dict(qualified=all(15<=d<=18 for d in diffs),frames=len(ns),
                gap_intervals_ms=[[a/1e6,b/1e6] for a,b,d in zip(ns,ns[1:],diffs) if not 15<=d<=18],
                min_interval_ms=min(diffs),max_interval_ms=max(diffs),gaps=sum(not 15<=d<=18 for d in diffs),
                scope="Frame PTS cadence only; repeated images can have valid timestamps")

def window_clock(ns,begin,end):
    if not ns or not ns[0]<=begin<end<=ns[-1]:
        return dict(qualified=False,reason="Window not covered by decoded video")
    # Include the frame interval that crosses either boundary.
    selected=[i for i,(a,b) in enumerate(zip(ns,ns[1:])) if a<=end and b>=begin]
    if not selected:return dict(qualified=False,reason="No frame intervals in window")
    r=video_clock(ns[selected[0]:selected[-1]+2])
    return dict(r,window_ms=[begin/1e6,end/1e6])

def inspect(path,log,pattern):
    if not 0<path.stat().st_size<=100*1024*1024:raise ValueError("Unexpected recording size")
    meta=json.loads(subprocess.check_output(["ffprobe","-v","error","-show_streams","-of","json",str(path)],timeout=30))["streams"]
    if len(meta)!=2:raise ValueError("Expected one video and one audio stream")
    v,a=next(s for s in meta if s["codec_type"]=="video"),next(s for s in meta if s["codec_type"]=="audio")
    if (v["codec_name"],v["width"],v["height"],v["r_frame_rate"])!=("h264",1280,720,"60/1") or (a["codec_name"],a["sample_rate"],a["channels"])!=("aac","48000",2):
        raise ValueError("Unexpected recording format")
    vf=ffprobe(path,"v:0","best_effort_timestamp_time")
    af=ffprobe(path,"a:0","best_effort_timestamp_time,nb_samples")
    if not 1<len(vf)<=7300 or not 1<len(af)<=6000:raise ValueError("Unexpected decoded duration")
    ts=lambda f:round(float(f["best_effort_timestamp_time"])*1e9)
    vts=[ts(f) for f in vf];ats=[ts(f) for f in af]
    n=[int(f["nb_samples"]) for f in af]
    validate_audio_clock(ats,n)
    data=subprocess.check_output(["ffmpeg","-v","error","-i",str(path),"-map","0:a:0","-af","pan=mono|c0=c0","-ar","48000","-f","f32le","-"],timeout=60)
    samples=np.frombuffer(data,dtype="<f4")
    if len(samples)!=sum(n) or not np.isfinite(samples).all():raise ValueError("Decoded audio sample mismatch")
    decoded=tone_onsets(samples,ats[0])
    raw=[int(l.split()[2]) for l in log.splitlines() if l.startswith("AUDIO_ONSET stable_mix ")]
    raw_report=qualify_raw(log,pattern)
    cadence=qualify_cadence(decoded,pattern)
    comparison=compare_cadence(raw,decoded,pattern)
    vc=video_clock(vts)
    gameplay=window_clock(vts,decoded[0],decoded[-1]) if cadence["qualified"] else dict(qualified=False,reason="Audio cadence not qualified")
    return dict(qualified=raw_report["qualified"] and cadence["qualified"] and comparison["qualified"] and vc["qualified"],
                av_sync_qualified=False,video_clock=vc,gameplay_audio_span_video_clock=gameplay,raw_audio=raw_report,decoded_audio=cadence,
                audio_cadence_comparison=comparison,decoded_onsets_ns=decoded,
                audio_samples=len(samples),audio_first_pts_ns=ats[0],video_first_pts_ns=vts[0],
                scope="Real original-client encoded gameplay video timeline and mixed hitsound cadence, not per-hit visual identity or source-relative A/V alignment")

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("recording",type=Path);p.add_argument("receiver",type=Path)
    p.add_argument("--pattern",choices=("basic","dense","sliders","holds"),default="sliders")
    a=p.parse_args();r=inspect(a.recording,a.receiver.read_text(),a.pattern)
    print(json.dumps(r,indent=2));raise SystemExit(0 if r["qualified"] else 1)
