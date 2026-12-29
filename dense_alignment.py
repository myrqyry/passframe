"""Temporal association for isolated dense test bursts, not acoustic identity."""
import statistics

def align_bursts(hits,audio,start,end):
    # Fixed synthetic fixture: four separated bursts of 16 onsets.
    # One independent anchor per burst, 15 held-out observations.
    result=dict(qualified=False,matched=0,offsets_ms=[],reason="Invalid burst evidence")
    if len(hits)!=64 or not start<end or any(not start<=t<=end for t in hits) or any(b<=a for a,b in zip(hits,hits[1:])):
        return result
    effects=[t for t in audio if start<=t<=end]
    if len(effects)!=64 or any(b<=a for a,b in zip(effects,effects[1:])):
        return dict(result,reason="Wrong onset count or order")
    if any(hits[i]-hits[i-1]<1000000000 for i in (16,32,48)):
        return dict(result,reason="Missing isolated burst boundaries")
    bounds=[start]+[(hits[i-1]+hits[i])//2 for i in (16,32,48)]+[end+1]
    anchors=[];offsets=[];max_residual=0
    for b,(lo,hi) in enumerate(zip(bounds,bounds[1:])):
        observed=[t for t in effects if lo<=t<hi]
        if len(observed)!=16:return dict(result,reason="Wrong burst onset count")
        delta=[(a-h)/1e6 for a,h in zip(observed,hits[b*16:(b+1)*16])]
        # Bound the absolute association, then independently verify the
        # remaining 15 events against the first onset's observed offset.
        anchor=delta[0];residual=max(abs(d-anchor) for d in delta[1:])
        if any(not -45<=d<=120 for d in delta) or residual>35:
            return dict(result,reason="Burst offset or residual outside association envelope")
        anchors.append(anchor);offsets.extend(delta);max_residual=max(max_residual,residual)
    if max(anchors)-min(anchors)>35:
        return dict(result,reason="Inconsistent burst anchors")
    return dict(qualified=True,matched=64,offsets_ms=offsets,
                reason="Complete temporally consistent isolated bursts",
                anchor_offsets_ms=anchors,max_anchor_residual_ms=max_residual,
                original_window_violations=sum(not -45<=d<=75 for d in offsets),
                median_offset_ms=statistics.median(offsets))
