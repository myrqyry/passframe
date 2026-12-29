"""Both real filter orders must preserve distinct luminance results."""
import json,re,sys
from pathlib import Path

def analyze(log,order):
    if order not in ("sight-first","hyper-first"):raise ValueError("Invalid order")
    pattern=(r"^CHAIN_BEGIN order=(sight-first|hyper-first)\n([\s\S]*?)"
             r"^CHAIN_FILTERED completed=(\d+) expected=(\d+) matching=(\d+) samples=(\d+)\n[\s\S]*?"
             r"^CHAIN_REMOVED\n([\s\S]*?)^CHAIN_RESTORED green=(\d+) samples=(\d+)\n^CHAIN_END$")
    matches=re.findall(pattern,log,re.M)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",log)
    if len(matches)!=1 or len(stats)!=1:raise ValueError("Missing chain evidence")
    actual,phase,c,level,matched,samples,after,green,tail=matches[0]
    c,level,matched,samples,green,tail=map(int,(c,level,matched,samples,green,tail))
    visits=lambda x:len(re.findall(r"^GPU_EXCHANGE_VISIT [1-9]\d*$",x,re.M))
    received,dropped,rejected,submitted,published,removed,returned=map(int,stats[0])
    if not(actual==order and level==(150 if order=="sight-first" else 76)
           and visits(phase)>=2 and visits(after)>=2 and c>=3 and samples==48 and 48>=matched>=4
           and tail==12 and 12>=green>=3 and received==dropped+submitted and rejected==removed==0
           and returned==submitted and 500<published<=submitted):
        raise ValueError("Order, luminance, ownership or restore gate failed")
    return dict(order=order,filtered_visits=visits(phase),restored_visits=visits(after),
                completed=c,expected=level,matching=matched,green=green,published=published,dropped=dropped)

if __name__=="__main__":
    d=Path(sys.argv[1]);r=analyze((d/"receiver.log").read_text(),sys.argv[2])
    (d/"gpu-chain.json").write_text(json.dumps(r,indent=2)+"\n");print(json.dumps(r,indent=2))
