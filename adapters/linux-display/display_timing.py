"""Strict identity-matched virtual display calibration (not physical latency)."""
import argparse
import json
import re
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from calibration import correlate_ids, read_markers, verify_pair, recovery_evidence
from session_timing import assess_session

def buffering_evidence(log, requested):
    configs=re.findall(r"^AUDIO_BUFFER_CONFIG fixed=(\d+) max_ms=(\d+)$", log, re.M)
    actual=tuple(map(int, configs[0])) if len(configs)==1 else None
    passed=(actual is not None and
            ((requested=="64" and actual[0]==1 and 64<=actual[1]<=86)
             or (requested=="dynamic" and actual[0]==0 and actual[1]>0)))
    return {"requested":requested,"actual":actual,"pass":passed}

def graph_clock(log):
    keys={"rate","quantum","min-quantum","max-quantum","force-quantum","force-rate"}
    pairs=re.findall(r"key:'clock\.([^']+)' value:'([^']+)'",log)
    relevant=[(k,v) for k,v in pairs if k in keys]
    if len(relevant)!=len(keys) or {k for k,v in relevant}!=keys:
        raise ValueError("Incomplete or duplicate graph clock metadata")
    return {k:int(v) for k,v in relevant}

def timing_route_valid(sinks, inputs):
    targets = [s for s in sinks if s.get("name", "").startswith("appbridge_play_view_timing_")]
    if len(targets) != 1:
        return False
    streams = [s for s in inputs if s.get("sink") == targets[0].get("index")]
    return len(streams) == 1 and streams[0].get("properties", {}).get("application.process.binary") == "marker-fixture"

def timing_report(producer, receiver, producer_exit, receiver_exit):
    try:
        source, video, audio = read_markers(producer, receiver, encoded=True)
        if [row[0] for row in source] != list(range(1, 9)):
            raise ValueError("Expected exactly eight ordered source markers")
        for stream in (source, video, audio):
            if any(b[1] <= a[1] for a, b in zip(stream, stream[1:])):
                raise ValueError("Non-increasing marker timestamps")
        if any(b[2] <= a[2] for a, b in zip(source, source[1:])):
            raise ValueError("Non-increasing source audio timestamps")
        report = correlate_ids(source, video, audio)
        report["pass"] = bool(report["complete"] and report["matched"] == 8
                              and producer_exit == receiver_exit == 0)
    except (ValueError, IndexError, TypeError) as exc:
        report = {"pass": False, "error": str(exc)}
    report.update(producer_exit=producer_exit, receiver_exit=receiver_exit)
    return report

def same_configuration(a,b):
    return all(a.get(k)==b.get(k) for k in ("buffering","graph_clock","module_sha256"))

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    p.add_argument("--compare", type=Path)
    args = p.parse_args()
    d = args.directory
    if args.compare:
        a, b = (json.loads((x / "timing.json").read_text()) for x in (d, args.compare))
        same_config = same_configuration(a,b) and not any("session_challenge" in r for r in (a,b))
        result = verify_pair(a,b) if a["pass"] and b["pass"] and same_config else {"passed":False,"reason":"trial failed or graph/buffering/module configuration differs"}
        result["baseline_residual_p95_ms"] = a.get("transport_residual_p95_ms")
        result["delayed_residual_p95_ms"] = b.get("transport_residual_p95_ms")
        print(json.dumps(result, indent=2))
        return 0 if result["passed"] else 1
    status = json.loads((d / "exit.json").read_text())
    r = timing_report((d / "producer.log").read_text(errors="replace"),
                      (d / "receiver.log").read_text(errors="replace"),
                      status["producer"], status["receiver"])
    try:
        route = timing_route_valid(json.loads((d / "sinks.json").read_text()),
                                   json.loads((d / "sink-inputs.json").read_text()))
    except (OSError, ValueError, TypeError):
        route = False
    recovery = recovery_evidence((d / "producer.log").read_text(errors="replace"))
    child = int((d / "child-exit.txt").read_text().strip())
    r.update(route_pass=route, pcm_recovery=recovery, child_exit=child)
    r["pass"] = bool(r["pass"] and route and child == 0 and recovery["qualified"])
    if (d/"requested-buffering.txt").exists():
        r["buffering"]=buffering_evidence((d/"receiver.log").read_text(errors="replace"),
                                         (d/"requested-buffering.txt").read_text().strip())
        r["pass"]=bool(r["pass"] and r["buffering"]["pass"])
        try:
            before=graph_clock((d/"clock-before.txt").read_text())
            after=graph_clock((d/"clock-after.txt").read_text())
            r["graph_clock"]={"before":before,"after":after,"unchanged":before==after}
            r["pass"]=bool(r["pass"] and before==after)
        except (OSError,ValueError) as exc:
            r["graph_clock"]={"error":str(exc)}
            r["pass"]=False
    if (d/"module-sha256.txt").exists():
        digest=(d/"module-sha256.txt").read_text().strip()
        r["module_sha256"]=digest
        r["pass"]=bool(r["pass"] and re.fullmatch(r"[0-9a-f]{64}",digest))
    if (d/"requested-delay.txt").exists() and (d/"requested-delay.txt").read_text().strip()=="interleaved":
        r["session_challenge"]=assess_session((d/"producer.log").read_text(errors="replace"),r)
        r["pass"]=bool(r["pass"] and r["session_challenge"]["passed"])
    (d / "timing.json").write_text(json.dumps(r,indent=2)+"\n")
    print(json.dumps(r,indent=2))
    return 0 if r["pass"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
