"""Fixture-specific broadband activity after projecting out the original 440 Hz bed.

This measures energy coverage, not drum sample identity or tick count.
"""
import argparse
import json
from pathlib import Path
import numpy as np
from stable_patterns import roll_windows
from stable_waveform import decode

RATE=48000
WINDOW=480
# Strong residual RMS must exceed the original music bed's peak amplitude.
THRESHOLD=.035
START_TOLERANCE=60

def analyze(blocks):
    scope="Native mixed non-bed energy in declared tap/roll windows; not sample or tick identity"
    def fail(reason,**kw):
        return dict(qualified=False,reason=reason,tick_identity_qualified=False,av_sync_qualified=False,scope=scope,**kw)
    if not blocks:return fail("No waveform")
    start=blocks[0][0];frames=0;parts=[]
    for ts,a in blocks:
        if abs(ts-(start+frames*1e9/RATE))>2e6:
            return fail("Waveform discontinuity")
        frames+=len(a);parts.append(a)
    raw=np.concatenate(parts)
    x=raw[:len(raw)//WINDOW*WINDOW].reshape(-1,WINDOW).astype(np.float64)
    if not len(x):return fail("Empty waveform")
    t=np.arange(WINDOW)/RATE
    basis=np.column_stack([np.ones(WINDOW),np.sin(2*np.pi*440*t),np.cos(2*np.pi*440*t)])
    coeff=x@np.linalg.pinv(basis).T
    residual=x-coeff@basis.T
    rms=np.sqrt(np.mean(residual**2,axis=1))
    active=rms>THRESHOLD
    starts=np.flatnonzero(active & ~np.r_[False,active[:-1]])*10
    windows=roll_windows()
    candidates=[]
    for anchor in starts:
        offset=int(anchor)-windows[0][0]
        rows=[]
        for lo,hi in windows:
            a,b=lo+offset,hi+offset
            if a<START_TOLERANCE or b+250>len(active)*10:break
            near=starts[abs(starts-a)<=START_TOLERANCE]
            if not len(near):break
            # Independent sustained activity, not just a head transient.
            if hi!=lo:
                segment=active[a//10:b//10]
                final=segment[len(segment)*2//3:]
                coverage=float(segment.mean())
                if coverage<.5 or not final.any():break
            else:
                segment=active[a//10:(a+150)//10]
                coverage=float(segment.mean())
                if segment.sum()<2:break
            rows.append(dict(start_ms=lo,end_ms=hi,observed_start_ms=int(near[np.argmin(abs(near-a))])-offset,
                             active_fraction=coverage))
        if len(rows)==len(windows):candidates.append((offset,rows))
    if len(candidates)!=1:
        return fail("Expected one complete activity sequence",candidate_count=len(candidates),threshold_rms=THRESHOLD)
    offset,rows=candidates[0]
    return dict(qualified=True,tap_windows=8,roll_windows=8,threshold_rms=THRESHOLD,
                waveform_first_ns=start,sequence_offset_ms=offset,windows=rows,
                tick_identity_qualified=False,av_sync_qualified=False,scope=scope)

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("waveform",type=Path)
    a=p.parse_args()
    result=analyze(decode(a.waveform.read_bytes()))
    print(json.dumps(result,indent=2))
    raise SystemExit(0 if result["qualified"] else 1)
