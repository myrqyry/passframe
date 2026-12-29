#!/usr/bin/env python3
"""Estimate clock drift from explicit sample-position anchors, not PCM arrival times."""
import argparse
from collections import deque
import json
import math
import statistics
from pathlib import Path

class ClockEstimator:
    """Bounded robust estimate. Ratio is advisory, never changes playback."""
    def __init__(self):
        self.points=deque(maxlen=64)
        self.identity=None
        self.last=None

    def add(self, a):
        if not isinstance(a,dict):
            raise ValueError("Expected clock anchor")
        epoch,rate,quality=(a.get(k) for k in ("epoch","rate","quality"))
        frame,ns=(a.get(k) for k in ("frame","mono_ns"))
        if (not isinstance(epoch,str) or not 1<=len(epoch)<=64 or
            type(rate) is not int or rate not in (44100,48000) or
            quality not in ("sample_position","callback_estimate","synthetic") or
            type(frame) is not int or not 0<=frame<=2**63-1 or
            type(ns) is not int or not 0<ns<=2**63-1):
            raise ValueError("Invalid clock anchor")
        identity=(epoch,rate,quality)
        if self.identity and epoch==self.identity[0] and identity!=self.identity:
            raise ValueError("Rate or clock quality changed without new epoch")
        if identity!=self.identity:
            self.points.clear()
            self.last=None
            self.identity=identity
        if self.last and (frame<=self.last[0] or ns<=self.last[1]):
            raise ValueError("Clock anchor did not advance; start a new epoch")
        self.last=(frame,ns)
        # At most one point per second, bounded work and storage.
        if not self.points or ns-self.points[-1][1]>=999000000:
            self.points.append((frame,ns))

    @staticmethod
    def slope(points,rate):
        estimates=[]
        for i,(f,t) in enumerate(points):
            for g,u in points[i+1:]:
                if u-t>=10000000000-1000000:
                    estimates.append((g-f)*1e9/((u-t)*rate))
        return statistics.median(estimates) if estimates else None

    def report(self):
        n=len(self.points)
        result=dict(anchors=n,qualified=False,drift_ppm=None,candidate_ratio=None,
                    reason="Insufficient anchor span")
        if self.identity:
            result.update(epoch=self.identity[0],rate=self.identity[1],quality=self.identity[2])
        if n<20:return result
        pts=list(self.points)
        span=(pts[-1][1]-pts[0][1])/1e9
        result["span_s"]=span
        if span<30:return result
        rate=self.identity[1]
        slope=self.slope(pts,rate)
        left=self.slope(pts[:n//2],rate)
        right=self.slope(pts[n//2:],rate)
        if slope is None or left is None or right is None:return result
        ppm=(slope-1)*1e6
        result["drift_ppm"]=ppm
        if not math.isfinite(ppm) or abs(ppm)>500:
            return dict(result,reason="Rate outside drift envelope")
        f0,t0=pts[0]
        errors=[(f-f0)/rate/slope-(t-t0)/1e9 for f,t in pts]
        center=statistics.median(errors)
        residual=max(abs(e-center) for e in errors)*1000
        split=abs(left-right)*1e6
        uncertainty=2*residual*1000/span
        result.update(max_residual_ms=residual,split_disagreement_ppm=split,
                      residual_span_ppm=uncertainty)
        if residual>1 or split>30 or uncertainty>30:
            return dict(result,reason="Unstable sample clock or discontinuity")
        if self.identity[2]!="sample_position":
            return dict(result,reason="No authoritative sample-position anchor")
        # Do not chase errors within noise/deadband; ratio maps input frames
        # onto nominal-rate output frames. No controller is activated here.
        ratio=1.0 if abs(ppm)<=max(10,uncertainty) else 1/slope
        return dict(result,qualified=True,candidate_ratio=ratio,
                    reason="Within deadband" if ratio==1.0 else "Stable rate estimate")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("anchors",type=Path,help="JSONL sample-position anchors")
    args=p.parse_args()
    estimator=ClockEstimator()
    with args.anchors.open() as stream:
        for line in stream:
            if len(line)>4096:raise ValueError("Oversized anchor")
            if line.strip():estimator.add(json.loads(line))
    report=estimator.report()
    print(json.dumps(report,indent=2,allow_nan=False))
    return 0 if report["qualified"] else 1

if __name__=="__main__":
    raise SystemExit(main())
