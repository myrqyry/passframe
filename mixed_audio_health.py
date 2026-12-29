"""Diagnose mixed capture discontinuities in preserved isolated-test evidence."""
import argparse
import json
import re
from pathlib import Path
import numpy as np
from stable_waveform import decode

RATE=48000
def zero_runs(blocks):
    # Exact digital zero, not quiet music. Require >=5ms, do not bridge gaps.
    result=[];start=None;parts=[];frames=0
    def flush():
        if not parts:return
        z=np.concatenate(parts)==0
        edges=np.diff(np.r_[False,z,False].astype(np.int8))
        for a,b in zip(np.flatnonzero(edges==1),np.flatnonzero(edges==-1)):
            if b-a>=240:
                result.append(dict(start_ns=start+round(int(a)*1e9/RATE),frames=int(b-a),duration_ms=(int(b)-int(a))*1000/RATE))
    for ts,a in blocks:
        if parts and abs(ts-start-round(frames*1e9/RATE))>2000000:
            flush();parts=[];frames=0
        if not parts:start=ts
        parts.append(a);frames+=len(a)
    flush()
    return result

def timestamp_jumps(log):
    pattern=r"Audio timestamp for '([^']+)' exceeded TS_SMOOTHING_THRESHOLD, diff=(\d+) ns, expected (\d+), input (\d+)"
    return [dict(source=s,reported_abs_ms=int(d)/1e6,expected_ns=int(e),input_ns=int(t),delta_ms=(int(t)-int(e))/1e6)
            for s,d,e,t in re.findall(pattern,log)]

def source_gaps(rows):
    result=[]
    for (ts,obs,n,z),(t,o,m,w) in zip(rows,rows[1:]):
        end=ts+round(n*1e9/RATE);delta=t-end
        if abs(delta)>2000000:
            result.append(dict(previous_end_ns=end,next_ns=t,gap_ms=delta/1e6,
                               previous_observed_ns=obs,next_observed_ns=o))
    return result

def inspect(log,blocks):
    rows=[tuple(map(int,l.split()[1:])) for l in log.splitlines() if l.startswith("MIX_SOURCE_BLOCK ")]
    summaries=[tuple(map(int,l.split()[1:])) for l in log.splitlines() if l.startswith("MIX_SOURCE_SUMMARY ")]
    onsets=[int(l.split()[2]) for l in log.splitlines() if l.startswith("AUDIO_ONSET stable_mix ")]
    zero=zero_runs(blocks)
    # This is the observed onset span, not independent proof of game-time bounds.
    span=[onsets[0],onsets[-1]] if len(onsets)>1 else None
    inside=[z for z in zero if span and span[0]<=z["start_ns"]<=span[1]]
    jumps=timestamp_jumps(log)
    prefix_valid=bool(rows) and len(summaries)==1 and len(summaries[0])==2 and summaries[0][0]==len(rows) and summaries[0][1]>=0 and all(len(r)==4 and 0<r[0]<=r[1]+100000000 and 0<r[2]<=4096 and 0<=r[3]<=r[2] for r in rows)
    prefix_valid=prefix_valid and all(b[1]>=a[1] for a,b in zip(rows,rows[1:]))
    valid=prefix_valid and summaries[0][1]==0
    # Only describe the retained prefix; a bounded trace overflow never
    # qualifies the whole session. Input timestamps can regress.
    coverage=bool(prefix_valid and span and rows[0][0]<=span[0] and rows[-1][0]+round(rows[-1][2]*1e9/RATE)>=span[1])
    gaps=source_gaps(rows) if prefix_valid else []
    in_span=[g for g in gaps if coverage and span[0]<=g["previous_end_ns"]<=span[1]]
    return dict(scope="Exact-zero mixed PCM and OBS timestamp diagnostics; no attribution or hardware sync claim",
                onset_span_ns=span,zero_runs_inside_span=inside,zero_duration_ms=sum(z["duration_ms"] for z in inside),
                obs_timestamp_jumps=jumps,source_trace_complete=valid,
                source_blocks=len(rows),source_overflow=summaries[0][1] if prefix_valid else None,
                source_retained_prefix_valid=prefix_valid,source_prefix_covers_observed_onset_span=coverage,
                source_prefix_all_zero_blocks=sum(r[2]==r[3] for r in rows) if prefix_valid else None,
                source_prefix_gaps_inside_span=in_span if coverage else None,
                source_prefix_zero_blocks_inside_span=sum(r[2]==r[3] for r in rows if span[0]<=r[0]<=span[1]) if coverage else None,
                source_all_zero_blocks=sum(r[2]==r[3] for r in rows) if valid else None,
                source_gaps=source_gaps(rows) if valid else None)

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("receiver",type=Path);p.add_argument("waveform",type=Path)
    a=p.parse_args()
    print(json.dumps(inspect(a.receiver.read_text(),decode(a.waveform.read_bytes())),indent=2))
