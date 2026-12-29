"""Compare matched isolated replay traces; never label CPU swap intervals as display FPS."""
import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

def compare(off,on):
    if (off.get("capture") is not False or on.get("capture") is not True or
        off.get("mode") not in range(4) or off["mode"]!=on.get("mode")):
        raise ValueError("Expected capture-off/on reports of the same ruleset")
    def metrics(r):
        if r.get("passed") is not True or r.get("actual_judgements")!=20 or r.get("successful_judgements")!=20:
            raise ValueError("Incomplete gameplay")
        f=r["gameplay_frames"]
        if f["missing_sequences"] or f["invalid"] or f["frames"]<2 or f["window_seconds"]<=0:
            raise ValueError("Incomplete frame timing trace")
        intervals=f["adjacent_intervals_ms"]
        values=[f["window_seconds"],*(intervals[k] for k in ("p50","p95","p99"))]
        if not all(math.isfinite(x) and x>0 for x in values):
            raise ValueError("Invalid timing metrics")
        return dict(records=f["frames"],window_s=f["window_seconds"],
                    records_per_s=f["frames"]/f["window_seconds"],
                    p50_ms=intervals["p50"],p95_ms=intervals["p95"],p99_ms=intervals["p99"],
                    stalls=f["freshness"]["producer_stalls"])
    if off.get("matched_hitsounds") is not None or on.get("matched_hitsounds")!=20:
        raise ValueError("Capture evidence inconsistent")
    a,b=metrics(off),metrics(on)
    if abs(a["window_s"]-b["window_s"])>.5:
        raise ValueError("Gameplay windows differ")
    return dict(mode=off["mode"],off=a,on=b,
                timing_record_rate_change_pct=(b["records_per_s"]/a["records_per_s"]-1)*100,
                p95_interval_change_ms=b["p95_ms"]-a["p95_ms"],
                p99_interval_change_ms=b["p99_ms"]-a["p99_ms"],stall_change=b["stalls"]-a["stalls"],
                scope="one paired isolated replay observation; CPU timing records, not physical FPS or causal overhead bound")

def pair_order(n):
    if type(n) is not int or not 1<=n<=16:
        raise ValueError("Select 1–16 pairs")
    return [("off","on") if i%2==0 else ("on","off") for i in range(n)]

def summarize_pairs(rows):
    if not rows or len({r["mode"] for r in rows})!=1:
        raise ValueError("Need complete pairs of one mode")
    def summarize(key):
        values=[r[key] for r in rows]
        if not all(math.isfinite(v) for v in values):raise ValueError("Invalid pair metrics")
        return dict(mean=statistics.mean(values),median=statistics.median(values),
                    min=min(values),max=max(values),sd=statistics.stdev(values) if len(values)>1 else None)
    return dict(pairs=len(rows),mode=rows[0]["mode"],p95_change_ms=summarize("p95_interval_change_ms"),
                p99_change_ms=summarize("p99_interval_change_ms"),
                record_rate_change_pct=summarize("timing_record_rate_change_pct"),
                stall_change=summarize("stall_change"),qualified_overhead_bound=False,
                scope="descriptive paired-run statistics, not independent frames or a confidence bound")

def obs_metrics(log,start,end):
    samples=[]
    for line in log.splitlines():
        if not line.startswith("OBS_PERF "):continue
        ns,total,lagged,output,skipped,average,fps,interval=line.split()[1:]
        ns,total,lagged,output,skipped,average,interval=map(int,(ns,total,lagged,output,skipped,average,interval))
        fps=float(fps)
        if min(ns,total,lagged,output,skipped,average,interval)<0 or not interval or not math.isfinite(fps) or fps<0:
            raise ValueError("Invalid OBS performance sample")
        row=(ns,total,lagged,output,skipped,average,fps,interval)
        if samples and (ns<=samples[-1][0] or any(a<b for a,b in zip(row[1:5],samples[-1][1:5]))):
            raise ValueError("OBS counter reset or out-of-order sample")
        samples.append(row)
    window=[x for x in samples if start<=x[0]<=end]
    if len(window)<2:return None
    a,b=window[0],window[-1]
    if any(y[0]-x[0]>2000000000 for x,y in zip(window,window[1:])):
        raise ValueError("Missing OBS performance sample")
    total,lagged,output,skipped=(y-x for x,y in zip(a[1:5],b[1:5]))
    return dict(samples=len(window),sample_window_s=(b[0]-a[0])/1e9,
                total_frames=total,render_lagged_frames=lagged,video_output_frames=output,
                video_output_skipped_frames=skipped,
                average_render_time_ms=statistics.mean(x[5] for x in window)/1e6,
                configured_interval_ms=statistics.median(x[7] for x in window)/1e6,
                active_fps_median=statistics.median(x[6] for x in window),
                scope="native OBS counters inside sampled gameplay interval; no encoder/network output")

def load_pair(off,on):
    # Compare payloads, not zip creation timestamps.
    import zipfile
    def payloads(p):
        with zipfile.ZipFile(p/"fixture/probe.osz") as z:
            return {name:hashlib.sha256(z.read(name)).hexdigest() for name in z.namelist()}
    if payloads(off)!=payloads(on) or (off/"fixture/probe.osr").read_bytes()!=(on/"fixture/probe.osr").read_bytes():
        raise ValueError("Fixture mismatch")
    return compare(*(json.loads((p/"gameplay.json").read_text()) for p in (off,on)))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("off",type=Path);p.add_argument("on",type=Path)
    a=p.parse_args()
    print(json.dumps(load_pair(a.off,a.on),indent=2,allow_nan=False))
