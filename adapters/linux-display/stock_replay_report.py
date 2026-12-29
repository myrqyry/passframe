"""Conservative stock-client screen evidence, separate from decoded audio cadence."""
import argparse,json,re
from pathlib import Path

def analyze(log):
    lines=log.splitlines()
    def positions(pattern):
        return [i for i,l in enumerate(lines) if re.search(pattern,l)]
    beatmaps=positions(r"\bImported 1 of 1 beatmaps$")
    scores=positions(r"\bImported 1 of 1 scores$")
    fixture=positions(r"\bImported AppBridge Fixture playing AppBridge - AppBridge Gameplay Probe \(AppBridge\) \[Standard probe\]! Click to view\.$")
    loaders=positions(r"\bOsuScreenStack#\d+\(depth:\d+\) entered ReplayPlayerLoader#\d+$")
    players=positions(r"\bOsuScreenStack#\d+\(depth:\d+\) entered ReplayPlayer#\d+$")
    imported=bool(beatmaps and scores and fixture)
    entered=bool(imported and any(max(beatmaps[0],scores[0],fixture[0])<l<p for l in loaders for p in players))
    return {"pass":entered,"fixture_imported":imported,"replay_loader_entered":bool(loaders),
            "replay_player_entered":entered,"reason":None if entered else
            ("Stock replay screen not entered after fixture import" if imported else "Fixture import evidence incomplete"),
            "scope":"Native client screen evidence; not per-hit visual synchronization or completed replay proof"}

def ready_to_arm(log):
    """No replay may have started loading before the recording is armed."""
    return analyze(log)["fixture_imported"] and not re.search(
        r"\bOsuScreenStack#\d+\(depth:\d+\) (?:loading|entered) ReplayPlayer(?:Loader)?#\d+$",log,re.M)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("profile",type=Path);p.add_argument("output",type=Path);p.add_argument("--arm-check",action="store_true");a=p.parse_args()
    logs=list((a.profile/"data/osu/logs").glob("*.runtime.log"))
    if len(logs)!=1:
        result={"pass":False,"reason":"Expected one runtime log from fresh profile"}
    else:
        log=logs[0].read_text(errors="replace")
        result=analyze(log)
        if a.arm_check:
            ready=ready_to_arm(log)
            result["pass"]=ready
            result["reason"]=None if ready else "Fixture not imported or replay already loading; do not start capture"
        result["runtime_log"]=str(logs[0])
    a.output.write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result,indent=2));return 0 if result["pass"] else 1

if __name__=="__main__":raise SystemExit(main())
