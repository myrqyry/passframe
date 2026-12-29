"""Strict gate for same-source live mode changes with held native fences."""
import argparse,json,re
from pathlib import Path
from producer_fence_report import verify as verify_producer
from vulkan_hint_report import verify as verify_hints

def verify_resize(log,stage="native"):
    geometry=[(1280,720),(960,540),(1280,720)]
    modes=[tuple(map(int,x)) for x in re.findall(r"negotiated (\d+)x(\d+) BGRx modifier=0x0\b",log)]
    if modes!=geometry:raise ValueError("Wrong or missing negotiated geometry")
    for marker in ("VISIBLE","HELD"):
        actual=[tuple(map(int,x)) for x in re.findall(rf"^RESIZE_{marker} (\d+) (\d+) (\d+)$",log,re.M)]
        if actual!=[(i,w,h) for i,(w,h) in enumerate(geometry,1)]:
            raise ValueError(f"Missing or incorrect {marker} geometry")
    if stage!="native":
        drains=[tuple(map(int,x)) for x in re.findall(r"^STAGE_DRAIN (\d+) requeue=([01])$",log,re.M)]
        if [i for i,_ in drains]!=[1,2,3]:
            raise ValueError("Missing stage retirement")
        for i in (1,2,3):
            if log.index(f"RESIZE_HELD {i} ")>log.index(f"STAGE_DRAIN {i} ") or (i<3 and log.index(f"STAGE_DRAIN {i} ")>log.index(f"RESIZE_HELD {i+1} ")):
                raise ValueError("Unexpected stage retirement order")
        producer=verify_producer(log,cancelled=3 if stage=="producer" else 0,
                                 deferred=stage=="producer")
        hints=verify_hints(log)
        if producer["published"]!=90 or hints["retired"]!=(3 if stage=="vulkan" else 0):
            raise ValueError("Unexpected publication or notification retirement")
        for expected in ("Vulkan output allocations=3 imports=3","RESIZE_SOURCE_RETIRED",
                         f"Vulkan command allocations=1 fences=1 completed={90 if stage=='producer' else 93}"):
            if log.count(expected)!=1:raise ValueError("Missing "+expected)
        return dict(geometry=geometry,stage=stage,published=90,drained=3,
                    requeued=sum(x[1] for x in drains),pass_=True)
    drains=[tuple(map(int,x)) for x in re.findall(r"^RESIZE_DRAIN (\d+) closes=(\d+) errors=(\d+)$",log,re.M)]
    if drains!=[(1,31,0),(2,62,0),(3,93,0)]:raise ValueError("Missing or failed lease drain")
    for i in (1,2):
        if log.index(f"RESIZE_HELD {i} ")>log.index(f"RESIZE_DRAIN {i} ") or log.index(f"RESIZE_DRAIN {i} ")>log.index(f"RESIZE_HELD {i+1} "):
            raise ValueError("Unexpected retirement order")
    for expected in ("Vulkan output allocations=3 imports=3","Vulkan command allocations=1 fences=1 completed=93",
                     "native fences armed=93 events=90 fallbacks=0","RESIZE_SOURCE_RETIRED"):
        if log.count(expected)!=1:raise ValueError("Missing "+expected)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)",log)
    if len(stats)!=1:raise ValueError("Expected one source lifetime")
    received,dropped,rejected,submitted,published,removed,early=map(int,stats[0])
    if (rejected,submitted,published,removed,early)!=(0,93,90,0,93) or received!=submitted+dropped:
        raise ValueError("Unexpected capture counts")
    return dict(geometry=geometry,submitted=submitted,published=published,drained=3,native_fd_closes=93,pass_=True)
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("log",type=Path);p.add_argument("--stage",choices=("native","producer","vulkan"),default="native");a=p.parse_args()
    print(json.dumps(verify_resize(a.log.read_text(),a.stage),indent=2))
