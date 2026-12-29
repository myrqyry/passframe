#!/usr/bin/env python3
"""Conservative isolated-fixture correction policy. Never edits OBS profiles."""
import math
import statistics

def measure(reports, offset):
    if len(reports)<2 or type(offset) is not int or not 0<=offset<=250:
        raise ValueError("Need repeated runs at a supported nonnegative offset")
    medians=[]; source_medians=[]; residuals=[]
    for r in reports:
        if (r.get("complete") is not True or r.get("matched")!=8 or r.get("expected")!=8
            or r.get("clock")!="interleaved_output_pts" or r.get("fixture_offset_ms")!=offset):
            raise ValueError("Incomplete or mismatched measurement context")
        rows=r["events"]
        if len(rows)!=8 or {row["id"] for row in rows}!=set(range(1,9)):
            raise ValueError("Invalid marker identities")
        values=[]; sources=[]
        for row in rows:
            s,o,b=(row[k] for k in ("source_delta_ms","output_delta_ms","transport_delta_ms"))
            if not all(type(v) in (int,float) and math.isfinite(v) for v in (s,o,b)) or abs(o-s-b)>.001:
                raise ValueError("Invalid differential measurement")
            values.append(b); sources.append(s)
        m=statistics.median(values)
        medians.append(m);source_medians.append(statistics.median(sources))
        residuals.append(max(abs(v-m) for v in values))
    if max(medians)-min(medians)>15 or max(residuals)>20 or max(source_medians)-min(source_medians)>15:
        raise ValueError("Unstable measurements")
    return dict(bias_ms=statistics.median(medians),source_ms=statistics.median(source_medians),
                run_bias_ms=medians,worst_residual_ms=max(residuals))

def propose(reports, offset):
    try:
        m=measure(reports,offset)
    except (ValueError,KeyError,TypeError,OverflowError) as e:
        return dict(status="hold",reason=str(e))
    bias=m["bias_ms"]
    result=dict(original_ms=offset,baseline=m)
    # Dead band includes sampling uncertainty; do not chase small residuals.
    if abs(bias)<=max(20,m["worst_residual_ms"]):
        return dict(status="no_change",**result)
    target=offset-round(bias)
    if not 0<=target<=250 or abs(target-offset)>200:
        return dict(status="hold",reason="Correction requires unsupported advance or excessive delay",**result)
    return dict(status="propose",target_ms=target,**result)

def verify(plan, reports):
    if plan.get("status")!="propose":
        return dict(accepted=False,reason="No qualified proposal")
    try:
        m=measure(reports,plan["target_ms"])
    except (ValueError,KeyError,TypeError,OverflowError) as e:
        return dict(accepted=False,reason=str(e))
    before=plan["baseline"]; old=abs(before["bias_ms"]);new=abs(m["bias_ms"])
    expected=plan["target_ms"]-plan["original_ms"]
    good=(abs(m["source_ms"]-before["source_ms"])<=15 and new<=20
          and new<=old*.5 and abs(m["bias_ms"]-before["bias_ms"]-expected)<=20
          and m["worst_residual_ms"]<=max(15,before["worst_residual_ms"]+5))
    return dict(accepted=good,remeasured=m,improvement_ms=old-new,
                retained_ms=plan["target_ms"] if good else plan["original_ms"],
                reason="Verified improvement" if good else "Improvement or repeatability gate failed; retain original")
