"""Matched two-consumer workload report; wall time, not GPU execution time."""
import json, math, re, statistics, sys
from pathlib import Path

def analyze(log):
    modes=re.findall(r"^GPU_FANOUT mode=(shared|fallback)$",log,re.M)
    ticks=[tuple(map(int,x)) for x in re.findall(r"^GPU_FANOUT_TICK (\d+) (\d+) (\d+) ([01]) ([01])$",log,re.M)]
    visits=re.findall(r"^GPU_FANOUT_PROVIDER visits=(\d+)$",log,re.M)
    results=re.findall(r"^GPU_FANOUT_RESULT visible_a=(\d+) visible_b=(\d+) changes_a=(\d+) changes_b=(\d+)$",log,re.M)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",log)
    if len(modes)!=1 or len(visits)!=1 or len(results)!=1 or len(stats)!=1:
        raise ValueError("Incomplete fanout evidence")
    mode=modes[0]; n=int(visits[0]); va,vb,ca,cb=map(int,results[0])
    received,dropped,rejected,submitted,published,removed,returned=map(int,stats[0])
    if not (len(ticks)==180 and [t[0] for t in ticks]==list(range(1,181))
            and all(a>0 and b>0 for _,a,b,_,_ in ticks)
            and va==sum(t[3] for t in ticks)>=170 and vb==sum(t[4] for t in ticks)>=170
            and ca>=4 and cb>=4 and n==(360 if mode=="shared" else 0)
            and received==dropped+submitted and rejected==removed==0
            and returned==submitted and published>=500 and published<=submitted):
        raise ValueError("Fanout workload, ownership or visible-frame gate failed")
    def dist(seq):
        xs=sorted(x/1e6 for x in seq)
        return dict(p50_ms=statistics.median(xs),p95_ms=xs[math.ceil(.95*len(xs))-1],
                    p99_ms=xs[math.ceil(.99*len(xs))-1],max_ms=xs[-1])
    return dict(mode=mode,visits=n,visible=[va,vb],changes=[ca,cb],received=received,dropped=dropped,
                published=published,consumer_a=dist(t[1] for t in ticks),
                consumer_b=dist(t[2] for t in ticks),combined=dist(t[1]+t[2] for t in ticks))

if __name__=="__main__":
    d=Path(sys.argv[1]); r=analyze((d/"receiver.log").read_text())
    (d/"gpu-fanout.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2))
