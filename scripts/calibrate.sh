#!/usr/bin/env bash
# Automated, isolated diagnostic. Never changes live OBS settings.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
export APPBRIDGE_ALIGNED_PROBE=1
ulimit -c 0
exec 8>build/calibration-suite.lock
flock -n 8
out=$(mktemp -d "$PWD/build/calibration-suite.XXXXXX")
for delay in 0 80 650; do
    python3 scripts/calibration_retry.py "$delay" "$out/run-$delay.log" || {
        cat "$out/run-$delay.log" >&2; exit 1;
    }
    path=$(sed -n 's/^Evidence: //p' "$out/run-$delay.log")
    [[ "$path" == "$PWD"/build/calibration-"$delay".* && -f "$path/report.json" ]]
    cp "$path/report.json" "$out/$delay.json"
    cp "$path/aligned.json" "$out/$delay.aligned.json"
done
python3 - "$out" <<'PY'
import json,sys,pathlib
from calibration import verify_pair
p=pathlib.Path(sys.argv[1])
def qualify(suffix):
    a,b,c=(json.loads((p/f'{n}{suffix}.json').read_text()) for n in (0,80,650))
    small=verify_pair(a,b)
    large_shift=c["source_delta_median_ms"]-a["source_delta_median_ms"]
    large_output=c["output_delta_median_ms"]-a["output_delta_median_ms"]
    large_ok=(c["complete"] and c["matched"]==8 and abs(large_shift-650)<=20
              and abs(large_output-large_shift)<=35 and c["transport_residual_p95_ms"]<=35)
    return {"passed":small["passed"] and large_ok,"small_shift":small,
            "large_shift":{"passed":large_ok,"source_ms":large_shift,"output_ms":large_output},
            "baseline_transport_bias_ms":a["transport_delta_median_ms"],
            "baseline_jitter_p95_ms":a["transport_residual_p95_ms"]}
raw=qualify("")
aligned=qualify(".aligned")
report={"passed":raw["passed"] and aligned["passed"],"raw":raw,"aligned":aligned,
        "scope":"isolated synthetic capture; not a live source correction"}
(p/"summary.json").write_text(json.dumps(report,indent=2)+"\n")
print(json.dumps(report,indent=2))
print("Evidence:",p)
raise SystemExit(0 if report["passed"] else 1)
PY
