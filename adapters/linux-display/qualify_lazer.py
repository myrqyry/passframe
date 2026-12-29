#!/usr/bin/env python3
"""Offline, unmodified osu!lazer startup qualification; no gameplay automation."""
import argparse
import json
from pathlib import Path
import re
import sys
from qualify_hybrid import assess

def assess_lazer(producer, obs, game, producer_exit, obs_exit, child_exit, hashes, window):
    # The actual game reports its Vulkan device in its own log, unlike vkcube.
    devices = re.findall(r"Vulkan Device:\s+([^\r\n]+)", game)
    report = assess(producer, obs, producer_exit, obs_exit, game_devices=devices)
    ready = "Renderer initialised!" in game and ("Loaded FirstRunSetupOverlay!" in game or "entered MainMenu" in game)
    report.update(child_exit=child_exit, original_hashes_pass=hashes,
                  window_pass=window, startup_pass=ready,
                  bass_initialized="BASS initialised" in game)
    report["pass"] = bool(report["pass"] and ready and hashes and window and child_exit in (0,124))
    return report

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    args = p.parse_args()
    d = args.directory
    def read(name):
        f = d / name
        return f.read_text(errors="replace") if f.is_file() else ""
    status = dict(re.findall(r"^([A-Z_]+)=(\d+)$", read("status.txt"), re.M))
    logs = list((d / "profile/data/osu/logs").glob("*.runtime.log"))
    game = logs[0].read_text(errors="replace") if len(logs) == 1 else ""
    report = assess_lazer(read("producer.log"), read("obs.log"), game,
                          int(status.get("PRODUCER_EXIT",125)), int(status.get("OBS_EXIT",125)),
                          int(read("child-exit.txt").strip() or 125),
                          status.get("HASHES_PASS") == "1", status.get("WINDOW_PASS") == "1")
    (d / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0 if report["pass"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
