"""Shared contract for original offline replay fixtures and evidence validation."""
def hit_groups(mode, pattern="basic"):
    if type(mode) is not int or mode not in range(4) or pattern not in ("basic","dense"):
        raise ValueError("Unknown mode or pattern")
    times=([3000+i*1000 for i in range(20)] if pattern=="basic" else
           [3000+burst*5000+i*125 for burst in range(4) for i in range(16)])
    groups=[]
    for i,t in enumerate(times):
        if mode==2:
            x=256 if pattern=="basic" else [192,224,256,288,320,288,256,224][i%8]
            positions=[(x,192)]
        elif mode==3:
            positions=[(64+128*(i%4),192)]
            if pattern=="dense" and i%4==0:positions.append((320,192))
        else:
            positions=[([128,256,384][i%3],[128,256][i%2])]
        groups.append((t,positions))
    return groups
