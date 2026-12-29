"""Validate real scoped graph input and restored raw color."""
import json,re,sys
from pathlib import Path

def analyze(log):
    pattern=r"^HYPER_PAIR_BEGIN\n([\s\S]*?)^HYPER_PAIR_FILTERED red=(\d+)\n[\s\S]*?^HYPER_PAIR_REMOVED\n([\s\S]*?)^HYPER_PAIR_RESTORED green=(\d+)\n^HYPER_PAIR_END$"
    matches=re.findall(pattern,log,re.M)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",log)
    if len(matches)!=1 or len(stats)!=1:raise ValueError("Missing graph pair evidence")
    phase,red,after,green=matches[0]
    visits=lambda x:len(re.findall(r"^GPU_EXCHANGE_VISIT [1-9]\d*$",x,re.M))
    received,dropped,rejected,submitted,published,removed,returned=map(int,stats[0])
    if not (visits(phase)>=2 and visits(after)>=2 and 48>=int(red)>=4 and 12>=int(green)>=3
            and received==dropped+submitted and rejected==removed==0
            and returned==submitted and 500<published<=submitted):
        raise ValueError("Graph pair ownership or pixel gate failed")
    return dict(filtered_visits=visits(phase),restored_visits=visits(after),red=int(red),
                green=int(green),published=published,dropped=dropped)

if __name__=="__main__":
    d=Path(sys.argv[1]);r=analyze((d/"receiver.log").read_text())
    (d/"gpu-hyper.json").write_text(json.dumps(r,indent=2)+"\n");print(json.dumps(r,indent=2))
