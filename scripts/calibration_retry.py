"""Shared bounded whole-trial retry for calibration and correction diagnostics."""
import os
from pathlib import Path
import subprocess
import sys
import shutil

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from calibration import retryable_recovery

def run_trial(delay, log, env=None):
    log=Path(log)
    # A failed experiment never overwrites a prior log or its evidence.
    for attempt in range(1,4):
        trial_log=log.with_name(log.stem+f".attempt-{attempt}"+log.suffix)
        with trial_log.open("x") as f:
            rc=subprocess.run(["bash","scripts/test-calibration.sh",str(delay)],
                cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=90).returncode
        paths=[line.removeprefix("Evidence: ") for line in trial_log.read_text().splitlines() if line.startswith("Evidence: ")]
        p=Path(paths[0]).resolve() if len(paths)==1 else None
        if p is None or p.parent!=ROOT/"build" or not p.name.startswith(f"calibration-{delay}."):
            raise RuntimeError(f"Invalid trial evidence: {trial_log}")
        if rc==0:
            shutil.copyfile(trial_log,log)
            return p
        producer=p/"producer.log"
        # Only retry known, bounded recovered discontinuities that invalidate
        # marker qualification. Crashes, invalid evidence, and other failures hold.
        status_lines=[line for line in trial_log.read_text().splitlines() if line.startswith("TRIAL_EXIT ")]
        clean_exit=status_lines in (["TRIAL_EXIT producer=0 receiver=0"],["TRIAL_EXIT producer=0 receiver=1"])
        if attempt==3 or not clean_exit or not producer.is_file() or not retryable_recovery(producer.read_text()):
            shutil.copyfile(trial_log,log)
            raise RuntimeError(f"Calibration failed (exit {rc}): {trial_log}")
        print(f"Rejected contaminated trial {p}; retry {attempt}/2",file=sys.stderr,flush=True)

if __name__=="__main__":
    try:
        run_trial(int(sys.argv[1]),Path(sys.argv[2]),os.environ.copy())
    except (OSError,RuntimeError,ValueError,subprocess.SubprocessError) as exc:
        print(exc,file=sys.stderr)
        raise SystemExit(1)
