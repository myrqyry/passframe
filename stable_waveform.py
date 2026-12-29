"""Independent diagnostic envelope detector for original stable test-tone fixtures."""
import argparse
import json
import struct
from pathlib import Path
import numpy as np

RATE=48000
WINDOW=240 # 5 ms; phase-independent frequency projection
MAX_FRAMES=RATE*121
MAX_BLOCKS=12000

def decode(data):
    if len(data)<16 or len(data)>MAX_FRAMES*4+MAX_BLOCKS*12+16 or data[:4]!=b"ABW1":
        raise ValueError("Invalid waveform header or size")
    hz,n=struct.unpack_from("<IQ",data,4)
    if hz!=RATE or not 0<n<=MAX_BLOCKS:raise ValueError("Invalid waveform format")
    pos=16;rows=[];total=0;last=0
    for _ in range(n):
        if pos+12>len(data):raise ValueError("Truncated block")
        ts,frames=struct.unpack_from("<QI",data,pos);pos+=12
        total+=frames
        if not last<ts or not 0<frames<=4096 or total>MAX_FRAMES or pos+frames*4>len(data):
            raise ValueError("Invalid waveform block")
        a=np.frombuffer(data,dtype="<f4",count=frames,offset=pos)
        if not np.isfinite(a).all():raise ValueError("Nonfinite waveform")
        rows.append((ts,a));pos+=frames*4;last=ts
    if pos!=len(data):raise ValueError("Trailing waveform data")
    return rows

def detect(blocks):
    # Partition discontinuities rather than inventing silence or bridging them.
    spans=[];parts=[];start=0;frames=0;gaps=[]
    for ts,a in blocks:
        if parts and abs(ts-(start+frames*1e9/RATE))>2e6:
            spans.append((start,np.concatenate(parts)));parts=[];frames=0;gaps.append(ts)
        if not parts:start=ts
        parts.append(a);frames+=len(a)
    if parts:spans.append((start,np.concatenate(parts)))
    phase=2*np.pi*1700*np.arange(WINDOW)/RATE
    # Hann window reduces leakage from the 440 Hz music bed.
    w=np.hanning(WINDOW);c=w*np.cos(phase);s=w*np.sin(phase)
    onsets=[];events=[]
    for start,a in spans:
        a=a[:len(a)//WINDOW*WINDOW].reshape(-1,WINDOW).astype(np.float64)
        if not len(a):continue
        amp=2*np.hypot(a@c,a@s)/w.sum()
        rms=np.sqrt(np.sum(a*a*w,axis=1)/w.sum())
        # Distinct tone energy above the original fixture's music leakage.
        hit=(amp>=.006)&(amp>=.35*rms)
        first=None;last=None
        def finish():
            if first is None:return
            # Require >=10ms of evidence; tolerate up to 10ms loss of
            # narrowband confidence, but retain separate events after >=15ms silence.
            if int(hit[first:last+1].sum())>=2:
                ns=start+first*5000000
                onsets.append(ns);events.append(dict(ns=ns,span_ms=(last-first+1)*5,
                    positive_windows=int(hit[first:last+1].sum()),peak=float(amp[first:last+1].max())))
        for i,yes in enumerate(hit):
            if yes:
                if first is None:first=i
                last=i
            elif first is not None and i-last>=3:
                finish();first=last=None
        finish()
    return dict(onsets_ns=onsets,events=events,discontinuities=len(gaps),discontinuity_ns=gaps,
                scope="5ms Hann-window 1700Hz envelope, 15ms release; first-channel fixture diagnostic, not semantic separation")

def qualify_cadence(report,pattern):
    from stable_patterns import expected_onsets
    expected=expected_onsets(pattern)
    ns=report["onsets_ns"]
    tolerance=35 if pattern=="dense" else 60
    if len(ns)!=len(expected):
        return dict(qualified=False,reason="Incorrect independent onset count",observed=len(ns),expected=len(expected))
    if any(ns[0]<=t<=ns[-1] for t in report["discontinuity_ns"]):
        return dict(qualified=False,reason="Discontinuity during onset sequence")
    residual=[(b-a)/1e6-(y-x) for a,b,x,y in zip(ns,ns[1:],expected,expected[1:])]
    return dict(qualified=all(abs(x)<=tolerance for x in residual),observed=len(ns),expected=len(expected),
                max_abs_interval_residual_ms=max(map(abs,residual)),tolerance_ms=tolerance,
                scope="Independent fixture-tone cadence only; does not replace original detector verdict")

def qualify_sequence(report,pattern):
    """Locate a unique isolated contiguous schedule in the full diagnostic session.
    Menus may contain other narrowband energy. Never remove an event inside
    a candidate or choose among multiple matching sequences.
    """
    from stable_patterns import expected_onsets
    ns=report["onsets_ns"]
    n=len(expected_onsets(pattern))
    matches=[]
    if any(a>=b for a,b in zip(ns,ns[1:])):
        return dict(qualified=False,reason="Nonmonotonic event observations")
    for i in range(len(ns)-n+1):
        group=ns[i:i+n]
        # Original fixture has a quiet lead-in and tail. Require separation
        # from unrelated tones; an adjacent extra detection is not waived.
        if i and group[0]-ns[i-1]<500000000:continue
        if i+n<len(ns) and ns[i+n]-group[-1]<500000000:continue
        result=qualify_cadence(dict(report,onsets_ns=group),pattern)
        if result["qualified"]:matches.append((i,result))
    if len(matches)!=1:
        return dict(qualified=False,reason="Expected one isolated complete sequence",candidate_count=len(matches))
    i,r=matches[0]
    return dict(r,first_index=i,last_index=i+n-1,session_events=len(ns),
                outside_events=len(ns)-n,first_ns=ns[i],last_ns=ns[i+n-1],
                scope="Unique isolated contiguous fixture cadence in full waveform; no event removed within sequence; not physical A/V synchronization")

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("waveform",type=Path)
    p.add_argument("--pattern",choices=("basic","dense","sliders","holds"),default="dense")
    a=p.parse_args();result=detect(decode(a.waveform.read_bytes()))
    result["cadence"]=qualify_cadence(result,a.pattern)
    result["sequence"]=qualify_sequence(result,a.pattern)
    print(json.dumps(result,indent=2));raise SystemExit(0 if result["sequence"]["qualified"] else 1)
