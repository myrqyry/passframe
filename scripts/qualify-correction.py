#!/usr/bin/env python3
"""Automate repeated calibration and remeasurement in isolated OBS processes."""
import fcntl
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
from correction import propose, verify
from calibration_retry import run_trial

def main():
    os.chdir(root)
    Path("build").mkdir(exist_ok=True)
    with open("build/calibration-suite.lock","a") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        out=Path(tempfile.mkdtemp(prefix="correction-suite.",dir=root/"build"))
        print("Evidence:",out,flush=True)
        def run(label,offset):
            env=dict(os.environ,APPBRIDGE_ALIGNED_PROBE="1",APPBRIDGE_TEST_OFFSET_MS=str(offset))
            log=out/(label+".log")
            p=run_trial(80,log,env)
            report=json.loads((p/"aligned.json").read_text())
            (out/(label+".json")).write_text(json.dumps(report,indent=2)+"\n")
            print(label, "offset",offset,"bias",report["transport_delta_median_ms"],flush=True)
            return report
        try:
            plan=propose([run("before1",100),run("before2",100)],100)
            (out/"plan.json").write_text(json.dumps(plan,indent=2)+"\n")
            print(json.dumps(plan,indent=2),flush=True)
            result=verify(plan,[run("after1",plan["target_ms"]),run("after2",plan["target_ms"])]) if plan["status"]=="propose" else dict(accepted=False,reason="No qualified proposal",retained_ms=100)
        except (OSError,ValueError,RuntimeError,subprocess.SubprocessError,KeyError) as exc:
            result=dict(accepted=False,reason=str(exc),retained_ms=100)
        result["scope"]="isolated fixture only; no live settings modified"
        (out/"result.json").write_text(json.dumps(result,indent=2)+"\n")
        print(json.dumps(result,indent=2),flush=True)
        return 0 if result["accepted"] else 1

if __name__=="__main__":
    raise SystemExit(main())
