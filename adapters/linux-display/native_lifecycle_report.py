"""Check each independently created capture source retired its pending lease."""
import argparse,json,re
from pathlib import Path
from vulkan_hint_report import verify as verify_vulkan_hints

def verify_lifecycle(log,w,h,cycles,stage="native"):
    blocks=re.findall(r"^LIFECYCLE_BEGIN (\d+)\n(.*?)^LIFECYCLE_END (\d+) (\d+) (\d+) (\d+) (-?\d+)$",log,re.M|re.S)
    if len(blocks)!=cycles:
        raise ValueError("Incomplete lifecycle run")
    initial_delta=0
    for i,(begin,body,end,width,height,visible,fd_delta) in enumerate(blocks,1):
        delta=int(fd_delta)
        if i==1:initial_delta=delta
        if (int(begin),int(end),int(width),int(height))!=(i,i,w,h) or int(visible)<15 or (delta not in (0,1,2) if i==1 else delta!=0):
            raise ValueError(f"Cycle {i}: geometry, visibility or descriptor leak")
        if stage=="vulkan":
            hints=verify_vulkan_hints(body)
            if hints["retired"]!=1:
                raise ValueError(f"Cycle {i}: pending notification not retired")
            if any(body.count(x)!=1 for x in ("VULKAN_DRAIN_HELD","VULKAN_DRAIN_CLEAN","Vulkan command allocations=1 fences=1 completed=31","native fences armed=30 events=30 fallbacks=0")):
                raise ValueError(f"Cycle {i}: missing Vulkan retirement evidence")
            expected_counts=(0,30,30,0,31)
        else:
            expected=("NATIVE_DRAIN_HELD","NATIVE_DRAIN_CLEAN closes=31 errors=0","Vulkan output allocations=1 imports=1",
                  "Vulkan command allocations=1 fences=1 completed=31","native fences armed=31 events=30 fallbacks=0")
            if any(body.count(x)!=1 for x in expected):
                raise ValueError(f"Cycle {i}: missing retirement evidence")
            expected_counts=(0,31,30,0,31)
        stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",body)
        if len(stats)!=1:
            raise ValueError(f"Cycle {i}: missing stats")
        received,dropped,rejected,submitted,published,removed,early=map(int,stats[0])
        if (rejected,submitted,published,removed,early)!=expected_counts or received!=early+dropped:
            raise ValueError(f"Cycle {i}: incorrect lease retirement")
    return dict(cycles=cycles,width=w,height=h,submitted=(30 if stage=="vulkan" else 31)*cycles,published=30*cycles,drained=cycles,initial_sync_fd_delta=initial_delta,post_warmup_growth=0,pass_=True)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("log",type=Path);p.add_argument("width",type=int);p.add_argument("height",type=int);p.add_argument("cycles",type=int)
    p.add_argument("--stage",choices=("native","vulkan"),default="native")
    a=p.parse_args();print(json.dumps(verify_lifecycle(a.log.read_text(),a.width,a.height,a.cycles,a.stage),indent=2))
if __name__=="__main__":main()
