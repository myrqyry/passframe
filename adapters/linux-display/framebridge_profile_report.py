"""CPU wall-time decomposition; no inference about GPU execution or scheduling."""
import json,re,sys,statistics,math
from pathlib import Path
from gpu_fanout_report import analyze
NAMES=("total","graphics_wait","resources","map","cpu_copy","unmap","draw","stage")

def report(log):
    fanout=analyze(log)
    rows=[tuple(map(int,x)) for x in re.findall(r"^FB_PROFILE "+r"(\d+) "*7+r"(\d+)$",log,re.M)]
    if len(rows)!=360 or any(r[0]<=0 or sum(r[1:])>r[0] for r in rows):
        raise ValueError("Incomplete or inconsistent timing breakdown")
    def stats(values):
        v=sorted(x/1e6 for x in values)
        return dict(p50=statistics.median(v),p95=v[math.ceil(.95*len(v))-1],max=v[-1])
    slow=[]
    for i,r in sorted(enumerate(rows,1),key=lambda x:x[1][0],reverse=True)[:10]:
        breakdown=dict(zip(NAMES,r))
        breakdown["other"]=r[0]-sum(r[1:])
        slow.append(dict(call=i,dominant=max(NAMES[1:]+("other",),key=breakdown.get),
                         ms={k:v/1e6 for k,v in breakdown.items()}))
    return dict(mode=fanout["mode"],calls=len(rows),stages={k:stats([r[i] for r in rows]) for i,k in enumerate(NAMES)},slowest=slow)

if __name__=="__main__":
    d=Path(sys.argv[1]);r=report((d/"receiver.log").read_text())
    (d/"framebridge-profile.json").write_text(json.dumps(r,indent=2)+"\n")
    print(r["mode"],r["stages"])
    for x in r["slowest"][:3]:print(x)
