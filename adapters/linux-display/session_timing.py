"""Balanced, within-session delay challenge; never compare different clock origins."""
import statistics,re,math
SCHEDULE=(0,80,80,0,80,0,0,80)

def assess_session(producer,report):
    marks=[tuple(map(int,m)) for m in re.findall(r"^SOURCE_DELAY (\d+) (\d+)$",producer,re.M)]
    if marks!=list(enumerate(SCHEDULE,1)) or not report.get("complete") or report.get("matched")!=8:
        return dict(passed=False,reason="Missing or invalid balanced delay schedule or identities")
    rows=report["events"]
    if [r["id"] for r in rows]!=list(range(1,9)):
        return dict(passed=False,reason="Invalid ordered event identities")
    groups=[[r for r,d in zip(rows,SCHEDULE) if d==delay] for delay in (0,80)]
    def summarize(g):
        keys=("source_delta_ms","output_delta_ms","transport_delta_ms")
        m={k:statistics.median(r[k] for r in g) for k in keys}
        m["residual_p95_ms"]=max(abs(r["transport_delta_ms"]-m["transport_delta_ms"]) for r in g)
        return m
    a,b=map(summarize,groups)
    if not all(math.isfinite(x) for group in (a,b) for x in group.values()):
        return dict(passed=False,reason="Non-finite timing evidence")
    src=b["source_delta_ms"]-a["source_delta_ms"]
    out=b["output_delta_ms"]-a["output_delta_ms"]
    bias=b["transport_delta_ms"]-a["transport_delta_ms"]
    return dict(passed=abs(src-80)<=15 and abs(out-src)<=20 and abs(bias)<=20 and max(a["residual_p95_ms"],b["residual_p95_ms"])<=20,
                expected_shift_ms=80,measured_source_shift_ms=src,measured_output_shift_ms=out,
                transport_bias_change_ms=bias,baseline=a,delayed=b)
