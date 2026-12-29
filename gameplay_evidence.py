"""Qualify original offline ruleset replay using actual judgement and PCM evidence."""
import argparse
import json
import statistics
from pathlib import Path
from gameplay_patterns import hit_groups

def qualify(game,receiver,mode=None,capture=True,pattern="basic"):
    hits=[];effects=[];entered=[];results=[]
    for line in game.splitlines():
        if line.startswith("PROBE_PLAYER_ENTER "):entered.append(int(line.split()[1]))
        if line.startswith("PROBE_PLAYER_RESULTS "):results.append(tuple(map(int,line.split()[1:])))
        if line.startswith("PROBE_JUDGEMENT "):
            i,obj,when,result,hit,ns=line.split()[1:]
            hits.append((int(i),float(obj),float(when),result,int(hit),int(ns)))
    for line in receiver.splitlines():
        if line.startswith("GAME_EFFECT "):effects.append(int(line.split()[1]))
    modes=[int(l.split()[1]) for l in game.splitlines() if l.startswith("PROBE_MODE ")]
    mode_valid=mode is None or (mode in range(4) and modes==[mode])
    groups=hit_groups(mode if mode is not None else 0,pattern)
    expected=[t for t,positions in groups for _ in positions]
    valid=(mode_valid and game.splitlines().count("PROBE_MAP_IMPORTED")==1 and game.splitlines().count("PROBE_REPLAY_IMPORTED")==1
           and len(entered)==len(results)==1 and results[0][:2]==(1,0)
           and "entered SoloResultsScreen" in game and "PROBE_FAILED" not in game
           and len(hits)==len(expected) and all(i==j+1 and obj==expected[j] and hit==1
               and entered[0]<=ns<=results[0][2] for j,(i,obj,when,result,hit,ns) in enumerate(hits))
           and all(a[-1]<b[-1] for a,b in zip(hits,hits[1:])))
    if not capture:
        return dict(mode=modes[0] if len(modes)==1 else None,passed=bool(valid and not effects),
                    capture=False,pattern=pattern,actual_judgements=len(hits),
                    successful_judgements=sum(row[4]==1 for row in hits),matched_hitsounds=None,
                    scope="capture-disabled replay; no audio or video capture claim")
    # Simultaneous notes share a mixed effect onset. Never count a chord
    # as individually identifiable audio events. Dense groups need narrower
    # matching windows than the original one-second-spaced fixture.
    matched=[];used=set();ambiguous=0
    grouped={}
    for _,obj,_,_,_,ns in hits:grouped.setdefault(obj,[]).append(ns)
    before,after=(45000000,75000000) if pattern=="dense" else (250000000,250000000)
    for times in grouped.values():
        ns=min(times)
        candidates=[(i,t) for i,t in enumerate(effects) if -before<=t-ns<=after]
        if len(candidates)==1 and candidates[0][0] not in used:
            i,t=candidates[0];used.add(i);matched.append((t-ns)/1e6)
        else:ambiguous+=1
    extra=sum(entered[0]<=t<=results[0][2] and i not in used for i,t in enumerate(effects)) if len(entered)==len(results)==1 else len(effects)
    report=dict(capture=True,mode=modes[0] if len(modes)==1 else None,pattern=pattern,passed=bool(valid and len(matched)==len(groups) and not ambiguous and not extra),
        actual_judgements=len(hits),successful_judgements=sum(row[4]==1 for row in hits),
        matched_hitsounds=len(matched) if all(len(pos)==1 for _,pos in groups) else None,
        expected_effect_groups=len(groups),matched_effect_groups=len(matched),ambiguous=ambiguous,extra_effects_in_gameplay=extra,
        judgement_to_audio_median_ms=statistics.median(matched) if matched else None,
        judgement_to_audio_min_ms=min(matched) if matched else None,
        judgement_to_audio_max_ms=max(matched) if matched else None,
        scope="ruleset judgement callback to raw OBS effects onset; not physical latency or video frame identity")
    if pattern=="dense":
        from dense_alignment import align_bursts
        report["sequence_alignment"]=(align_bursts([min(v) for v in grouped.values()],effects,entered[0],results[0][2])
                                      if valid else dict(qualified=False,matched=0,reason="Incomplete gameplay"))
    return report

def gameplay_frames(game, raw):
    from telemetry import FRAME, FrameTrace
    start=int(next(l.split()[1] for l in game.splitlines() if l.startswith("PROBE_PLAYER_ENTER ")))
    end=int(next(l.split()[3] for l in game.splitlines() if l.startswith("PROBE_PLAYER_RESULTS ")))
    if len(raw)%FRAME.size or end<=start:
        raise ValueError("Invalid gameplay frame trace")
    trace=FrameTrace()
    for i in range(0,len(raw),FRAME.size):
        packet=raw[i:i+FRAME.size]
        if start<=FRAME.unpack(packet)[-1]<=end and not trace.add(packet):
            raise ValueError("Invalid gameplay timing packet")
    if not trace.frames:
        raise ValueError("No gameplay frames")
    report=trace.report()
    report["window_seconds"]=(end-start)/1e9
    return report

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("game",type=Path);p.add_argument("receiver",type=Path)
    p.add_argument("--frames",type=Path)
    p.add_argument("--mode",type=int,choices=range(4))
    p.add_argument("--capture-off",action="store_true")
    p.add_argument("--pattern",choices=("basic","dense"),default="basic")
    a=p.parse_args();game=a.game.read_text();r=qualify(game,a.receiver.read_text(),a.mode,not a.capture_off,a.pattern)
    observed=r["passed"] or r.get("sequence_alignment",{}).get("qualified",False)
    if a.frames and observed:
        r["gameplay_frames"]=gameplay_frames(game,a.frames.read_bytes())
    if observed and not a.capture_off:
        from replay_benchmark import obs_metrics
        start=int(next(l.split()[1] for l in game.splitlines() if l.startswith("PROBE_PLAYER_ENTER ")))
        end=int(next(l.split()[3] for l in game.splitlines() if l.startswith("PROBE_PLAYER_RESULTS ")))
        r["obs_performance"]=obs_metrics(a.receiver.read_text(),start,end)
    print(json.dumps(r,indent=2))
    raise SystemExit(0 if r["passed"] else 1)
