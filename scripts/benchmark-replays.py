#!/usr/bin/env python3
"""Bounded sequential AB/BA replay benchmark with preserved trial evidence."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from replay_benchmark import load_pair, pair_order, summarize_pairs

def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()

def host_snapshot():
    return dict(loadavg=list(os.getloadavg()),
                free_bytes=shutil.disk_usage(ROOT).free,
                obs_process_present=subprocess.run(["pgrep","-x","obs"],stdout=subprocess.DEVNULL).returncode==0)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fixture",type=Path);p.add_argument("framework",type=Path)
    p.add_argument("--mode",choices=("standard","taiko","catch","mania"),default="catch")
    p.add_argument("--pairs",type=int,default=2)
    a=p.parse_args()
    order=pair_order(a.pairs)
    fixture=a.fixture.resolve();framework=a.framework.resolve()
    if fixture.parent!=ROOT/"build" or not fixture.name.startswith("coop-lazer.") or not framework.is_file():
        raise ValueError("Expected existing isolated fixture and matching framework")
    with (ROOT/"build/replay-benchmark.lock").open("a") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        out=Path(tempfile.mkdtemp(prefix="replay-benchmark.",dir=ROOT/"build"))
        print("Evidence:",out,flush=True)
        # Keep workload identity and all trial status, including failures.
        manifest=dict(mode=a.mode,order=order,framework_sha256=digest(framework),
                      game_sha256=digest(fixture/"app/usr/bin/osu.Game.dll"),
                      receiver_sha256=digest(ROOT/"build/capture-test"),
                      runner_sha256=digest(ROOT/"scripts/test-lazer-replay.sh"),trials=[],pairs=[])
        def save():
            (out/"manifest.json").write_text(json.dumps(manifest,indent=2)+"\n")
        save()
        for i,conditions in enumerate(order,1):
            dirs={}
            for condition in conditions:
                before=host_snapshot()
                if before["free_bytes"]<10*1024**3:
                    raise RuntimeError("Less than 10 GiB free; stop before another trial")
                if digest(ROOT/"scripts/test-lazer-replay.sh")!=manifest["runner_sha256"]:
                    raise RuntimeError("Runner changed during benchmark")
                if digest(ROOT/"build/capture-test")!=manifest["receiver_sha256"] or digest(framework)!=manifest["framework_sha256"]:
                    raise RuntimeError("Benchmark binary changed")
                log=out/f"pair-{i}-{condition}.log"
                row=dict(pair=i,condition=condition,before=before,log=log.name)
                manifest["trials"].append(row);save()
                print(f"Pair {i}/{len(order)}: {condition}",flush=True)
                with log.open("x") as stream:
                    rc=subprocess.run(["bash",str(ROOT/"scripts/test-lazer-replay.sh"),str(fixture),str(framework),a.mode,condition],
                                      cwd=ROOT,stdout=stream,stderr=subprocess.STDOUT).returncode
                row.update(exit=rc,after=host_snapshot())
                paths=[Path(l.removeprefix("Evidence: ")).resolve() for l in log.read_text().splitlines() if l.startswith("Evidence: ")]
                if len(paths)==1:row["evidence"]=str(paths[0])
                save()
                if rc or len(paths)!=1 or paths[0].parent!=ROOT/"build" or not paths[0].name.startswith(f"lazer-replay-{a.mode}-{condition}."):
                    raise RuntimeError(f"Trial failed; evidence retained in {log}")
                report=json.loads((paths[0]/"gameplay.json").read_text())
                if condition=="on" and report.get("obs_performance") is None:
                    raise RuntimeError("Missing native OBS counters")
                dirs[condition]=paths[0]
            pair=load_pair(dirs["off"],dirs["on"])
            pair["obs_performance"]=json.loads((dirs["on"]/"gameplay.json").read_text())["obs_performance"]
            pair["order"]=list(conditions)
            manifest["pairs"].append(pair);save()
            print(f"Pair {i}: p95 change {pair['p95_interval_change_ms']:+.3f} ms; p99 {pair['p99_interval_change_ms']:+.3f} ms",flush=True)
        result=summarize_pairs(manifest["pairs"])
        result["host_load_controlled"]=False
        (out/"summary.json").write_text(json.dumps(result,indent=2)+"\n")
        print(json.dumps(result,indent=2))
    return 0

if __name__=="__main__":
    try:raise SystemExit(main())
    except (ValueError,RuntimeError,OSError,KeyError) as exc:
        print(exc,file=sys.stderr);raise SystemExit(1)
