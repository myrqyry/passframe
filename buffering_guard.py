"""Classify OBS observation epochs; never turn audio-only evidence into A/V correction."""
import statistics

def assess(report):
    def result(status,reason,**kw):
        return dict(status=status,reason=reason,automatic_correction_allowed=False,**kw)
    try:
        if report.get("qualified") is not True or report.get("buffer_event_trace_complete") is not True:
            return result("unqualified","Missing qualified and timed stage evidence")
        rows=report["events"]
        if len(rows)!=64 or report.get("groups")!=64:return result("unqualified","Incomplete onset trace")
        events=report["buffer_events"]
        prev=0;total=0
        for e in events:
            if (type(e["ns"]) is not int or e["ns"]<=prev or e["kind"] not in ("fixed","dynamic") or
                type(e["total_ms"]) is not int or not total<e["total_ms"]<=10000):
                return result("unqualified","Invalid buffer event sequence")
            prev,total=e["ns"],e["total_ms"]
        times=[r["mix_observed_ns"] for r in rows]
        if any(type(x) is not int or x<=0 for x in times) or any(a>=b for a,b in zip(times,times[1:])):
            return result("unqualified","Invalid observation order")
        start,end=times[0],times[-1]
        epochs=[];i=0;current=0;ages=[]
        def finish():
            if ages:epochs.append(dict(reported_buffer_ms=current,events=len(ages),
                median_observation_age_ms=statistics.median(ages),range_ms=max(ages)-min(ages)))
        for row in rows:
            sample,observed=row["mix_sample_ns"],row["mix_observed_ns"]
            if type(sample) is not int or not 0<sample<=observed+100000000:
                return result("unqualified","Invalid sample time")
            while i<len(events) and events[i]["ns"]<=observed:
                finish();ages=[];current=events[i]["total_ms"];i+=1
            ages.append((observed-sample)/1e6)
        finish()
        kw=dict(epochs=epochs,buffer_events=events)
        if any(start<e["ns"]<=end for e in events):
            return result("buffering_changed","Buffering changed during measured audio; invalidate prior timing assumptions",**kw)
        # Compare independent burst medians; a 25 ms step exceeds one OBS block.
        ages=[(r["mix_observed_ns"]-r["mix_sample_ns"])/1e6 for r in rows]
        medians=[statistics.median(ages[i:i+16]) for i in range(0,64,16)]
        kw["burst_medians_ms"]=medians
        if max(medians)-min(medians)>25:
            return result("unstable_observation","Observation delay shifted without a timed buffer event",**kw)
        if epochs[0]["reported_buffer_ms"]:
            return result("buffered","Known buffering; sample timestamps and callback observations are different clocks of interest",**kw)
        # An unusually old callback observation can exist without a recognized
        # OBS event. This is a diagnostic threshold, not a latency target.
        if statistics.median(ages)>45:
            return result("unexplained_buffering","High observation age without a matching native buffering event",**kw)
        return result("stable_observation","Audio observation stable; no independent video identity or physical clock evidence",**kw)
    except (KeyError,TypeError,ValueError,OverflowError) as e:
        return result("unqualified","Malformed stage evidence: "+str(e))
