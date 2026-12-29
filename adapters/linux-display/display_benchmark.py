"""Summarize bounded synthetic application-side swap traces, not physical FPS."""
import argparse,json,math,re,statistics
from pathlib import Path

def frame_stats(rows):
    if len(rows)<100 or any(a<0 or b<a for a,b in rows) or any(c<b or c<=a for (a,b),(c,d) in zip(rows,rows[1:])):
        raise ValueError("Invalid or incomplete swap trace")
    intervals=[(c-a)/1e6 for (a,b),(c,d) in zip(rows,rows[1:])]
    swaps=[(b-a)/1e6 for a,b in rows]
    def p(values,q):
        return sorted(values)[math.ceil(len(values)*q)-1]
    return dict(frames=len(rows),duration_s=(rows[-1][0]-rows[0][0])/1e9,
                interval_p50_ms=statistics.median(intervals),interval_p95_ms=p(intervals,.95),
                interval_p99_ms=p(intervals,.99),swap_p50_ms=statistics.median(swaps),
                swap_p99_ms=p(swaps,.99),interval_over_16_7_ms=sum(x>16.7 for x in intervals))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    d=p.parse_args().directory
    log=(d/"producer.log").read_text(errors="replace")
    renderer=re.findall(r"^BENCH_RENDERER (.+)$",log,re.M)
    rows=[tuple(map(int,r)) for r in re.findall(r"^BENCH_SWAP (\d+) (\d+)$",log,re.M)]
    result=frame_stats(rows)
    result.update(renderer=renderer,exit=json.loads((d/"exit.json").read_text()))
    result["pass"]=len(renderer)==1 and "NVIDIA" in renderer[0] and result["duration_s"]>=8.8 and result["exit"]=={"producer":0,"receiver":0}
    (d/"benchmark.json").write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result,indent=2))
    return 0 if result["pass"] else 1

if __name__=="__main__":raise SystemExit(main())
