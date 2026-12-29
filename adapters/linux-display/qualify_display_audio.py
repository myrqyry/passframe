"""Strict simultaneous audio/video delivery gate; not an A/V sync measurement."""
import re

def assess_audio(log, video_pass, route_pass):
    matches = re.findall(r"DISPLAY_AUDIO blocks=(\d+) audible=(\d+) invalid=(\d+) reversed=(\d+) overlap_ms=(\d+)", log)
    result = {"pass": False, "video_pass": bool(video_pass), "route_pass": bool(route_pass)}
    if len(matches) != 1:
        return result
    blocks, audible, invalid, reversed_, overlap = map(int, matches[0])
    result.update(blocks=blocks, audible=audible, invalid=invalid,
                  reversed=reversed_, overlap_ms=overlap)
    result["pass"] = (bool(video_pass) and bool(route_pass)
                      and blocks >= audible >= 20 and invalid == reversed_ == 0
                      and overlap >= 500)
    return result

def route_valid(sinks, inputs, name):
    selected = [s for s in sinks if s.get("name") == name]
    if len(selected) != 1:
        return False
    streams = [s for s in inputs if s.get("sink") == selected[0].get("index")]
    return bool(streams) and all(
        s.get("properties", {}).get("application.process.binary") == "osu!"
        for s in streams)

if __name__ == "__main__":
    import json
    import sys
    from pathlib import Path
    d = Path(sys.argv[1])
    video = json.loads((d / "report.json").read_text())
    route = route_valid(json.loads((d / "sinks.json").read_text()),
                        json.loads((d / "sink-inputs.json").read_text()), sys.argv[2])
    result = assess_audio((d / "obs.log").read_text(errors="replace"), video["pass"], route)
    (d / "audio-report.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    raise SystemExit(0 if result["pass"] else 1)
