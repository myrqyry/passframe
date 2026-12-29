"""Qualify the isolated stable basic or dense fixture's mixed-audio cadence, not A/V sync."""
import argparse
import json
import statistics
from pathlib import Path
from stable_patterns import expected_onsets

def qualify_roll_windows(ns):
    from stable_patterns import roll_windows
    windows=roll_windows()
    result=dict(qualified=False,av_sync_qualified=False,
                scope="Observed narrowband onset groups in tap and roll time windows; not individual roll tick identity")
    if not ns or any(type(x) is not int or x<=0 for x in ns) or any(b<=a for a,b in zip(ns,ns[1:])):
        return dict(result,reason="Missing or nonmonotonic onset sequence")
    offset=ns[0]-windows[0][0]*1000000
    counts=[0]*len(windows)
    for x in ns:
        t=(x-offset)/1e6
        match=[i for i,(a,b) in enumerate(windows) if a-60<=t<=b+60]
        if len(match)!=1:return dict(result,reason="Onset outside declared tap/roll windows",counts=counts)
        counts[match[0]]+=1
    good=all(c==1 if a==b else c>=2 for c,(a,b) in zip(counts,windows))
    return dict(result,qualified=good,reason="Complete window coverage" if good else "Missing or ambiguous window activity",
                counts=counts,tap_windows=sum(c==1 for c,(a,b) in zip(counts,windows) if a==b),
                roll_windows=sum(c>=2 for c,(a,b) in zip(counts,windows) if a!=b),onsets=len(ns))

def qualify(log,pattern="basic"):
    def fail(reason, count=0):
        return dict(qualified=False,reason=reason,onsets=count,av_sync_qualified=False)
    try:
        expected=expected_onsets(pattern) if pattern!="rolls" else None
        n=len(expected) if expected else None
        rows=[];summaries=[];videos=[]
        for line in log.splitlines():
            if line.startswith("AUDIO_ONSET stable_mix "):
                rows.append(tuple(map(int,line.split()[2:])))
            elif line.startswith("AUDIO_ONSET_SUMMARY stable_mix "):
                summaries.append(tuple(map(int,line.split()[2:])))
            elif line.startswith("VIDEO nonblack="):
                videos.append(tuple(int(x.split("=")[1]) for x in line.split()[1:]))
        if summaries!=[(len(rows),0)] or (n is not None and len(rows)!=n):
            return fail("Incomplete or overflowing mixed-onset trace",len(rows))
        if len(videos)!=1 or videos[0][0]<=10 or videos[0][1]<=3:
            return fail("No qualified changing video output",len(rows))
        if any(len(r)!=3 or not 0<r[1]<=r[0] or r[2]<r[1] for r in rows):
            return fail("Invalid onset observation provenance",len(rows))
        if pattern=="rolls":
            return dict(qualify_roll_windows([row[0] for row in rows]),pattern=pattern,
                        video_nonblack=videos[0][0],video_changes=videos[0][1])
        intervals=[(b[0]-a[0])/1e6 for a,b in zip(rows,rows[1:])]
        # Compare relative cadence to the exact synthetic fixture schedule.
        expected_intervals=[b-a for a,b in zip(expected,expected[1:])]
        tolerance=35 if pattern=="dense" else 60
        if any(abs(x-y)>tolerance for x,y in zip(intervals,expected_intervals)):
            return fail("Unexpected mixed-onset cadence",len(rows))
        return dict(qualified=True,pattern=pattern,onsets=n,video_nonblack=videos[0][0],video_changes=videos[0][1],
                    interval_ms=dict(min=min(intervals),median=statistics.median(intervals),max=max(intervals)),
                    span_ms=(rows[-1][0]-rows[0][0])/1e6,av_sync_qualified=False,
                    scope="Mixed 1700 Hz test-tone sequence and changing OBS video across session; actual gameplay/result screen requires separate inspection; no individual visual identity or split audio buses")
    except (ValueError,IndexError,TypeError) as e:
        return fail("Malformed trace: "+str(e))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("receiver",type=Path)
    p.add_argument("--pattern",choices=("basic","dense","sliders","holds","rolls"),default="basic")
    a=p.parse_args()
    r=qualify(a.receiver.read_text(),a.pattern)
    print(json.dumps(r,indent=2))
    raise SystemExit(0 if r["qualified"] else 1)
