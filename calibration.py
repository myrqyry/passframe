#!/usr/bin/env python3
"""Correlate deliberately generated, separated test pulses; not arbitrary gameplay."""
import argparse
import bisect
import json
import math
import statistics
from pathlib import Path

def correlate(source, video, audio, window_ms=250):
    if not 0<window_ms<=250 or not source:
        raise ValueError("Need source markers and a bounded matching window")
    w=int(window_ms*1e6)
    for values in (video,audio):
        if any(t<=0 for t in values) or any(b<=a for a,b in zip(values,values[1:])):
            raise ValueError("Output timestamps must be positive and strictly increasing")
    if any(i<=0 or v<=0 or a<=0 for i,v,a in source):
        raise ValueError("Invalid source marker")
    for (i,v,a),(j,x,y) in zip(source,source[1:]):
        if j<=i or x-v<=2*w or y-a<=2*w:
            raise ValueError("Source IDs must increase and matching windows must not overlap")
    rows=[]; unmatched=[]
    def candidates(values,t):
        return values[bisect.bisect_left(values,t-w):bisect.bisect_right(values,t+w)]
    for i,v,a in source:
        vs,as_=candidates(video,v),candidates(audio,a)
        if len(vs)!=1 or len(as_)!=1:
            unmatched.append(i)
            continue
        vl,al=(vs[0]-v)/1e6,(as_[0]-a)/1e6
        rows.append(dict(id=i,source_delta_ms=(a-v)/1e6,
                         output_delta_ms=(as_[0]-vs[0])/1e6,
                         video_latency_ms=vl,audio_latency_ms=al,transport_delta_ms=al-vl))
    return summarize(source,video,audio,rows,unmatched)

def summarize(source,video,audio,rows,unmatched):
    report=dict(matched=len(rows),expected=len(source),unmatched_ids=unmatched,
                unmatched_audio=len(audio)-len(rows),unmatched_video=len(video)-len(rows),
                complete=len(rows)==len(source)==len(video)==len(audio),events=rows)
    for key in ("source_delta_ms","output_delta_ms","transport_delta_ms","video_latency_ms","audio_latency_ms"):
        report[key.replace("_ms","_median_ms")]=statistics.median(r[key] for r in rows) if rows else None
    if rows:
        vals=sorted(abs(r["transport_delta_ms"]-report["transport_delta_median_ms"]) for r in rows)
        report["transport_residual_p95_ms"]=vals[math.ceil(len(vals)*.95)-1]
    return report

def correlate_ids(source, video, audio):
    """Match explicit marker identities, with no nearest-timestamp assumption."""
    if not source or any(i<=0 or v<=0 or a<=0 for i,v,a in source) or len({i for i,_,_ in source})!=len(source):
        raise ValueError("Invalid or duplicate source ID")
    from collections import defaultdict
    def group(values):
        by_id=defaultdict(list)
        for i,t in values:
            if i<=0 or t<=0: raise ValueError("Invalid output marker")
            by_id[i].append(t)
        return by_id
    vg,ag=group(video),group(audio)
    rows=[]; unmatched=[]
    for i,v,a in source:
        vs,as_=vg[i],ag[i]
        if len(vs)!=1 or len(as_)!=1:
            unmatched.append(i);continue
        vl,al=(vs[0]-v)/1e6,(as_[0]-a)/1e6
        rows.append(dict(id=i,source_delta_ms=(a-v)/1e6,
                         output_delta_ms=(as_[0]-vs[0])/1e6,
                         video_latency_ms=vl,audio_latency_ms=al,transport_delta_ms=al-vl))
    return summarize(source,video,audio,rows,unmatched)

def correlate_aligned(source, video, audio):
    # Interleaved packet PTS shares an output-relative origin, not the
    # producer monotonic epoch. Only differences are physically meaningful.
    report=correlate_ids(source,video,audio)
    for row in report["events"]:
        row.pop("video_latency_ms")
        row.pop("audio_latency_ms")
        row["transport_delta_ms"]=row["output_delta_ms"]-row["source_delta_ms"]
    for key in ("video_latency_median_ms","audio_latency_median_ms"):
        report.pop(key)
    if report["events"]:
        values=[r["transport_delta_ms"] for r in report["events"]]
        median=statistics.median(values)
        report["transport_delta_median_ms"]=median
        residual=sorted(abs(v-median) for v in values)
        report["transport_residual_p95_ms"]=residual[math.ceil(len(values)*.95)-1]
    report["clock"]="interleaved_output_pts"
    return report

def verify_pair(base, shifted):
    """Qualify the eight-marker fixture against a known 80 ms source shift."""
    if any(not r.get("complete") or r.get("matched")!=8 for r in (base,shifted)):
        return {"passed":False,"reason":"incomplete calibration run"}
    source_shift=shifted["source_delta_median_ms"]-base["source_delta_median_ms"]
    output_shift=shifted["output_delta_median_ms"]-base["output_delta_median_ms"]
    bias_change=shifted["transport_delta_median_ms"]-base["transport_delta_median_ms"]
    # 60 Hz output has a 16.67 ms sampling interval. These limits qualify
    # a diagnostic fixture, not the correctness of live gameplay.
    passed=(abs(source_shift-80)<=15 and abs(output_shift-source_shift)<=20
            and abs(bias_change)<=20
            and max(r["transport_residual_p95_ms"] for r in (base,shifted))<=20)
    return dict(passed=passed, expected_shift_ms=80, measured_source_shift_ms=source_shift,
                measured_output_shift_ms=output_shift, transport_bias_change_ms=bias_change)

def recovery_evidence(producer):
    """Validate explicit discontinuity evidence. Legacy reports stay readable."""
    gaps=[]
    summaries=[]
    try:
        for line in producer.splitlines():
            if line.startswith("PCM_GAP "):
                begin,end,unsafe,reason=map(int,line.split()[1:])
                if begin<0 or end<=begin or begin%256 or end%256 or end-begin>12000 or unsafe not in (0,1) or reason not in (2,3):
                    raise ValueError("Invalid recovery interval")
                if gaps and begin<gaps[-1][1]:
                    raise ValueError("Overlapping recovery intervals")
                gaps.append((begin,end,unsafe,reason))
            elif line.startswith("PCM_RECOVERY "):
                parts=line.split()[1:]
                if len(parts)!=3: raise ValueError("Invalid recovery summary")
                summaries.append(dict((k,int(v)) for k,v in (p.split("=") for p in parts)))
        if not gaps and not summaries:
            return {"reported":False,"qualified":True}
        skipped=sum(end-begin for begin,end,_,_ in gaps)
        unsafe=sum(row[2] for row in gaps)
        if len(summaries)!=1 or summaries[0]!={"gaps":len(gaps),"skipped_frames":skipped,"unsafe":unsafe}:
            raise ValueError("Inconsistent recovery evidence")
        return dict(reported=True,qualified=not unsafe and len(gaps)<=64 and skipped<=24000,
                    gaps=len(gaps),skipped_frames=skipped,skipped_ms=skipped/48,unsafe=unsafe)
    except (ValueError,TypeError):
        return dict(reported=True,qualified=False,reason="Invalid recovery evidence")

def retryable_recovery(producer):
    r=recovery_evidence(producer)
    return (r.get("reported") is True and r.get("unsafe",0)>0 and
            r.get("gaps",65)<=64 and r.get("skipped_frames",24001)<=24000 and
            "Paced PCM failure:" not in producer)

def read_markers(producer,receiver,encoded=False,aligned=False):
    source=[]; video=[];audio=[]
    for line in producer.splitlines():
        if line.startswith("SOURCE_EVENT "):
            source.append(tuple(map(int,line.split()[1:])))
    for line in receiver.splitlines():
        if not encoded and line.startswith("OUTPUT_VIDEO "):video.append(int(line.split()[1]))
        if encoded and not aligned and line.startswith("ID_VIDEO "):video.append(tuple(map(int,line.split()[1:])))
        if not encoded and line.startswith("OUTPUT_AUDIO "):audio.append(int(line.split()[1]))
        if encoded and not aligned and line.startswith("ID_AUDIO "):audio.append(tuple(map(int,line.split()[1:])))
        if aligned and line.startswith("ALIGNED_VIDEO "):video.append(tuple(map(int,line.split()[1:])))
        if aligned and line.startswith("ALIGNED_AUDIO "):audio.append(tuple(map(int,line.split()[1:])))
    return source,video,audio

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--encoded",action="store_true")
    p.add_argument("--aligned",action="store_true")
    p.add_argument("--compare",action="store_true",help="Compare baseline and delayed JSON reports")
    p.add_argument("producer",type=Path);p.add_argument("receiver",type=Path)
    args=p.parse_args()
    if args.compare:
        report=verify_pair(json.loads(args.producer.read_text()),json.loads(args.receiver.read_text()))
        print(json.dumps(report,indent=2))
        return 0 if report["passed"] else 1
    report=(correlate_aligned if args.aligned else correlate_ids if args.encoded else correlate)(*read_markers(args.producer.read_text(),args.receiver.read_text(),args.encoded or args.aligned,args.aligned))
    recovery=recovery_evidence(args.producer.read_text())
    report["pcm_recovery"]=recovery
    report["complete"]=report["complete"] and recovery["qualified"]
    if args.aligned:
        offsets=[int(line.split()[1]) for line in args.receiver.read_text().splitlines() if line.startswith("FIXTURE_OFFSET_MS ")]
        if len(offsets)==1: report["fixture_offset_ms"]=offsets[0]
    print(json.dumps(report,indent=2))
    return 0 if report["complete"] and (report["matched"]==8 if args.encoded or args.aligned else report["matched"]>=6) else 1
if __name__=="__main__":
    raise SystemExit(main())
