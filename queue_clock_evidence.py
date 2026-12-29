"""Bounded experimental PipeWire queue-time trace analysis."""
import argparse
import json
import statistics
from pathlib import Path

def stats(values):
    return dict(min=min(values),median=statistics.median(values),max=max(values)) if values else None

def inspect(log):
    rows=[];summaries=[]
    try:
        for l in log.splitlines():
            if "AB_PW_CLOCK " in l: rows.append(tuple(map(int,l.split("AB_PW_CLOCK ",1)[1].split())))
            elif "AB_PW_SUMMARY " in l:summaries.append(tuple(map(int,l.split("AB_PW_SUMMARY ",1)[1].split())))
        if not rows or len(summaries)!=1 or len(summaries[0])!=5:raise ValueError("Missing summary or trace")
        count,overflow,selected,fallback,no_buffer=summaries[0]
        if overflow or count!=len(rows) or selected+fallback!=count or sum(r[11] for r in rows)!=selected:raise ValueError("Incomplete trace")
        if any(len(r)!=12 or not 0<r[6]<=4800 or not 0<r[7]<=384000 or r[11] not in (0,1) or r[0]<=0 or r[5]<=0 for r in rows):raise ValueError("Malformed row")
        valid=[r for r in rows if r[1]>0 and -2000000<=r[0]-r[1]<=250000000 and r[1]>r[6]*1000000000//r[7]]
        valid_set=set(valid)
        if any(r[11] and (r not in valid_set or r[5]!=r[1]-r[6]*1000000000//r[7]) for r in rows):
            raise ValueError("Selected timestamp does not match queue metadata")
        def gaps(key):
            v=[(b[key]-a[key]-a[6]*1000000000/a[7])/1e6 for a,b in zip(rows,rows[1:]) if a[key]>0 and b[key]>0 and a[7]==b[7] and a[8]==b[8]]
            return dict(count_over_2ms=sum(abs(x)>2 for x in v),count_over_20ms=sum(abs(x)>20 for x in v),
                        max_abs_ms=max(map(abs,v),default=0),signed_ms=stats(v),adjacent_pairs=len(v))
        return dict(complete=True,blocks=count,selected=selected,fallback=fallback,no_buffer=no_buffer,
                    queue_mode_fully_applied=selected==count,
                    valid_queue_metadata=len(valid),callback_age_ms=stats([(r[0]-r[1])/1e6 for r in valid]),
                    queue_matches_graph_ns=sum(r[1]==r[2] and r[1]>0 for r in rows),
                    graph_clock_ids=sorted(set(r[8] for r in rows)),frames=sorted(set(r[6] for r in rows)),
                    empty_chunks=sum(bool(r[10]&2) for r in rows),corrupt_chunks=sum(bool(r[10]&1) for r in rows),
                    queue_discontinuities=gaps(1),used_discontinuities=gaps(5),
                    scope="Queue cycle and estimated timestamps, not sample identity, hardware latency or proof of loss")
    except (ValueError,IndexError) as e:
        return dict(complete=False,reason=str(e))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("log",type=Path)
    a=p.parse_args();r=inspect(a.log.read_text())
    print(json.dumps(r,indent=2));raise SystemExit(0 if r["complete"] else 1)
