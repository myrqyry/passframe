"""Compare bounded block traces within known synthetic pulse windows."""
import argparse
import json
import math
from pathlib import Path
import re

def internal_gaps(rows):
    active=[i for i,r in enumerate(rows) if r[4]>.002]
    if not active: raise ValueError("No active blocks in pulse window")
    rows=rows[active[0]:active[-1]+1]
    zeros=run=longest=0
    for ts,obs,frames,nzero,peak in rows:
        if not frames or not 0<=nzero<=frames or not math.isfinite(peak):
            raise ValueError("Invalid trace block")
        if nzero==frames:
            zeros+=frames;run+=frames;longest=max(longest,run)
        else:run=0
    offsets=[(b[0]-a[0])/1e6-a[2]/48 for a,b in zip(rows,rows[1:])]
    return dict(silent_frames=zeros,max_silent_run_frames=longest,
                max_timestamp_gap_ms=max([0.0]+offsets),
                max_timestamp_overlap_ms=max([0.0]+[-x for x in offsets]),
                span_ms=(rows[-1][0]-rows[0][0])/1e6+rows[-1][2]/48)

def read_stage(log,stage):
    rows=[(int(a),int(b),int(c),int(z),float(p)) for a,b,c,z,p in re.findall(
        rf"^DISPLAY_AUDIO_BLOCK {stage} (\d+) (\d+) (\d+) (\d+) (\S+)$",log,re.M)]
    summary=re.findall(rf"^DISPLAY_AUDIO_TRACE {stage} (\d+) (\d+)$",log,re.M)
    if len(summary)!=1 or tuple(map(int,summary[0]))!=(len(rows),0) or not rows:
        raise ValueError("Missing or incomplete "+stage+" trace")
    return rows

def analyze(producer,receiver):
    marks=[tuple(map(int,r)) for r in re.findall(r"^SOURCE_EVENT (\d+) (\d+) (\d+)$",producer,re.M)]
    if [r[0] for r in marks]!=list(range(1,9)) or any(r[2]<=0 for r in marks):
        raise ValueError("Missing source marker identities")
    report={}
    for stage,log in (("producer",producer),("source",receiver),("mix",receiver)):
        rows=read_stage(log,stage)
        report[stage]=[dict(id=i,**internal_gaps([r for r in rows if t-30_000_000<=r[0]<=t+300_000_000])) for i,_,t in marks]
    return report

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    d=p.parse_args().directory
    r=analyze((d/"producer.log").read_text(errors="replace"),(d/"receiver.log").read_text(errors="replace"))
    (d/"audio-trace-report.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps({s:{"max_silent_run_ms":max(x["max_silent_run_frames"] for x in rows)/48,
        "max_internal_timestamp_gap_ms":max(x["max_timestamp_gap_ms"] for x in rows)} for s,rows in r.items()},indent=2))
