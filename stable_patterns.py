"""Native stable Auto fixture objects and expected audible edge times.

Sliders use 112 px at 1.4x slider multiplier and 500 ms beat length:
400 ms per span. No interior tick at tick rate one.
"""
from gameplay_patterns import hit_groups

def _slider_plan():
    for i in range(16):
        t=3000+i*1250
        x,y=(160,120) if i%4<2 else (352,264)
        spans=0 if i%2==0 else 1+(i//2)%2
        yield x,y,t,spans

def slider_objects():
    lines=[]
    for x,y,t,spans in _slider_plan():
        if not spans:
            lines.append(f"{x},{y},{t},1,0,1:0:0:100:")
        else:
            end=x+112 if x<256 else x-112
            sounds="|".join(["0"]*(spans+1))
            sets="|".join(["1:0"]*(spans+1))
            lines.append(f"{x},{y},{t},2,0,L|{end}:{y},{spans},112,{sounds},{sets},1:0:0:100:")
    return lines

def hold_objects():
    """Eight taps and eight sustained Mania holds; head sounds are the test target."""
    result=[]
    for i in range(16):
        t=3000+i*1250
        x=64+128*(i%4)
        if i%2==0:result.append(f"{x},192,{t},1,0,1:0:0:100:")
        else:
            end=t+(500 if i%4==1 else 750)
            result.append(f"{x},192,{t},128,0,{end}:1:0:0:100:")
    return result

def roll_windows():
    """Native Taiko roll intervals. No assumed tick count or sample identity."""
    return [(3000+i*1250,3000+i*1250+(0 if i%2==0 else 500 if i%4==1 else 750))
            for i in range(16)]

def roll_objects():
    result=[]
    for start,end in roll_windows():
        if start==end:
            result.append(f"256,192,{start},1,0,1:0:0:100:")
        else:
            length=(end-start)*140//500
            result.append(f"160,192,{start},2,0,L|{160+length}:192,1,{length},0|0,1:0|1:0,1:0:0:100:")
    return result

def expected_onsets(pattern):
    if pattern=="holds":return [3000+i*1250 for i in range(16)]
    if pattern!="sliders":return [t for t,_ in hit_groups(0,pattern)]
    return [t+400*edge for _,_,t,spans in _slider_plan() for edge in range(spans+1)]
