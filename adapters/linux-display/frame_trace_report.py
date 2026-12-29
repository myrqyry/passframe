"""Analyze local frame provenance; unavailable compositor PTS stays unavailable."""
import argparse,json,math,statistics
from collections import defaultdict
from pathlib import Path

def parse(log):
    rows={k:[] for k in ("IN","COPY","PUBLISH","RENDER","TRACE_END")}
    sizes={"IN":4,"COPY":5,"PUBLISH":2,"RENDER":3,"TRACE_END":5}
    for line in log.splitlines():
        fields=line.split()
        if not fields or not fields[0].startswith("FRAME_"):continue
        k=fields[0][6:]
        if k not in rows:continue
        r=tuple(map(int,fields[1:]))
        if len(r)!=sizes[k]:raise ValueError("Invalid frame trace record")
        rows[k].append(r)
    counts=tuple(len(rows[k]) for k in ("IN","COPY","PUBLISH","RENDER"))
    if rows["TRACE_END"]!=[counts+(0,)] or not all(counts):
        raise ValueError("Incomplete or overflowing frame trace")
    return rows

def analyze(log):
    rows=parse(log)
    counts=tuple(len(rows[k]) for k in ("IN","COPY","PUBLISH","RENDER"))
    def keyed(k):
        m={r[0]:r[1:] for r in rows[k]}
        if len(m)!=len(rows[k]):raise ValueError("Duplicate "+k)
        return m
    ingress,copies,pubs=map(keyed,("IN","COPY","PUBLISH"))
    if list(ingress)!=list(range(1,len(ingress)+1)) or not set(pubs)<=set(copies)<=set(ingress):
        raise ValueError("Invalid frame lineage")
    first={}
    for i,frame_time,wall in rows["RENDER"]:
        if i not in pubs or wall<pubs[i][0] or frame_time<=0:raise ValueError("Invalid render")
        first.setdefault(i,wall)
    stages={k:[] for k in ("arrival_to_submit_ms","conversion_ms","graphics_wait_ms","gl_submit_ms","fence_to_publish_ms","publish_to_first_render_ms","arrival_to_first_render_ms")}
    def add(k,a,b):
        if b<a:raise ValueError("Nonmonotonic stage")
        stages[k].append((b-a)/1e6)
    for i,(start,converted,locked,submitted) in copies.items():
        arrival=ingress[i][2]
        for k,a,b in zip(list(stages)[:4],(arrival,start,converted,locked),(start,converted,locked,submitted)):add(k,a,b)
        if i in pubs:add("fence_to_publish_ms",submitted,pubs[i][0])
        if i in first:
            add("publish_to_first_render_ms",pubs[i][0],first[i])
            add("arrival_to_first_render_ms",arrival,first[i])
    def stats(v):
        return dict(n=len(v),p50=statistics.median(v),p95=sorted(v)[math.ceil(.95*len(v))-1],max=max(v)) if v else None
    # Teardown can submit a final copy after the last render; report it
    # separately, never imply that it delayed a displayed frame.
    unpublished=[dict(frame_id=i,graphics_wait_ms=(r[2]-r[1])/1e6)
                 for i,r in copies.items() if i not in pubs]
    return dict(unpublished=unpublished,
                published_graphics_wait_ms=stats([(r[2]-r[1])/1e6 for i,r in copies.items() if i in pubs]),
                received=counts[0],submitted=counts[1],published=counts[2],renders=counts[3],
                rendered_unique=len(first),pts_available=sum(r[1]>=0 for r in ingress.values()),
                sequence_nonincreasing=sum(b[0]<=a[0] for a,b in zip(list(ingress.values()),list(ingress.values())[1:])),
                stages={k:stats(v) for k,v in stages.items()})

def marker_lineage(producer,receiver):
    rows=parse(receiver)
    # Revalidate full trace before correlating any identities.
    analyze(receiver)
    ingress={r[0]:r[1:] for r in rows["IN"]}
    copies={r[0]:r[1:] for r in rows["COPY"]}
    pubs={r[0]:r[1] for r in rows["PUBLISH"]}
    render=defaultdict(list)
    for i,ts,wall in rows["RENDER"]:render[ts].append((i,wall))
    source=defaultdict(list)
    output=defaultdict(list)
    for line in producer.splitlines():
        if line.startswith("SOURCE_EVENT "):
            i,v,a=map(int,line.split()[1:]);source[i].append(v)
    for line in receiver.splitlines():
        if line.startswith("ID_VIDEO "):
            i,t=map(int,line.split()[1:]);output[i].append(t)
    if not source or set(source)!=set(output):raise ValueError("Incomplete marker identities")
    result=[]
    for i,vs in sorted(source.items()):
        ts=output[i]
        if len(vs)!=1 or len(ts)!=1 or len(render[ts[0]])!=1:
            raise ValueError("Marker lacks unique exact render identity")
        t=ts[0];frame,wall=render[t][0];seq,pts,arrival=ingress[frame]
        start,converted,locked,submitted=copies[frame];pub=pubs[frame]
        result.append(dict(id=i,frame_id=frame,sequence=seq,pts=pts,
            source_to_arrival_ms=(arrival-vs[0])/1e6,
            arrival_to_publish_ms=(pub-arrival)/1e6,
            publish_to_render_wall_ms=(wall-pub)/1e6,
            render_wall_minus_output_pts_ms=(wall-t)/1e6,
            source_to_output_pts_ms=(t-vs[0])/1e6,
            graphics_wait_ms=(locked-converted)/1e6))
    return result

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path);d=p.parse_args().directory
    receiver=(d/"receiver.log").read_text(errors="replace")
    r=analyze(receiver)
    r["marker_lineage"]=marker_lineage((d/"producer.log").read_text(errors="replace"),receiver)
    (d/"frame-trace.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2))
