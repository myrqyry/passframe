"""Require real borrowed-frame visits and visible processed/restored pixels."""
import json,re,sys
from pathlib import Path

def analyze(log):
    pattern=r"^SIGHT_PAIR_BEGIN\n([\s\S]*?)^SIGHT_PAIR_FILTERED completed=(\d+) gray=(\d+) visible=(\d+)\n[\s\S]*?^SIGHT_PAIR_REMOVED\n([\s\S]*?)^SIGHT_PAIR_RESTORED color=(\d+) visible=(\d+)\n^SIGHT_PAIR_END$"
    matches=re.findall(pattern,log,re.M)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",log)
    if len(matches)!=1 or len(stats)!=1:raise ValueError("Missing pair evidence")
    phase,c,g,v,after,color,visible=matches[0]
    visits=lambda x:len(re.findall(r"^GPU_EXCHANGE_VISIT [1-9]\d*$",x,re.M))
    received,dropped,rejected,submitted,published,removed,returned=map(int,stats[0])
    if not (visits(phase)>=2 and visits(after)>=2 and int(c)>=3 and int(v)>=int(g)>=4
            and int(visible)>=int(color)>=3 and received==dropped+submitted
            and rejected==removed==0 and returned==submitted and published>500):
        raise ValueError("Pair ownership, processing or fallback gate failed")
    return dict(filtered_visits=visits(phase),restored_visits=visits(after),completed=int(c),
                gray=int(g),color=int(color),published=published,dropped=dropped)

if __name__=="__main__":
    d=Path(sys.argv[1]);r=analyze((d/"receiver.log").read_text())
    (d/"gpu-sight.json").write_text(json.dumps(r,indent=2)+"\n");print(json.dumps(r,indent=2))
