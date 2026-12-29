"""Fail-closed evidence gate for native-fence fault trials."""
import argparse
import json
import re
from pathlib import Path
from frame_trace_report import analyze, marker_lineage

MODES=("none","export","register","missing","error","early","late")

def verify_native(log, mode):
    if mode not in MODES:
        raise ValueError("Unknown native fault")
    faults=re.findall(r"^NATIVE_FAULT (\w+)$",log,re.M)
    counts=re.findall(r"native fences armed=(\d+) events=(\d+) fallbacks=(\d+)$",log,re.M)
    stats=re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)$",log,re.M)
    if faults!=([] if mode=="none" else [mode]) or len(counts)!=1 or len(stats)!=1:
        raise ValueError("Missing or ambiguous native evidence")
    armed,events,fallbacks=map(int,counts[0])
    received,dropped,rejected,submitted,published,removed,early=map(int,stats[0])
    if rejected or removed or submitted<30 or early!=submitted or published not in (submitted,submitted-1) or received!=submitted+dropped:
        raise ValueError("Capture did not continue cleanly")
    if mode in ("none","late"):
        if armed!=submitted or events!=published or fallbacks:
            raise ValueError("Normal native path not qualified")
    elif (armed,events,fallbacks)!= (int(mode in ("missing","error","early")),0,1):
        raise ValueError("Fault did not trigger a single persistent fallback")
    if mode=="late" and log.count("native wakeup recovered at deadline")!=1:
        raise ValueError("Delayed delivery was not recovered")
    return dict(mode=mode,armed=armed,events=events,fallbacks=fallbacks,submitted=submitted,published=published,dropped=dropped)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    p.add_argument("mode",choices=MODES)
    a=p.parse_args();d=a.directory
    log=(d/"receiver.log").read_text(errors="replace")
    r=verify_native(log,a.mode)
    timing=json.loads((d/"timing.json").read_text())
    trace=analyze(log)
    lineage=marker_lineage((d/"producer.log").read_text(errors="replace"),log)
    if not timing["pass"] or len(lineage)!=8 or trace["submitted"]!=r["submitted"] or trace["published"]!=r["published"]:
        raise ValueError("Timing or frame lineage failed")
    r["stages"]=trace["stages"]
    r["transport_residual_p95_ms"]=timing["transport_residual_p95_ms"]
    r["pass"]=True
    (d/"native-fence-report.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2))
if __name__=="__main__":main()
