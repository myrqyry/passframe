#!/usr/bin/env bash
# Real OBS/libobs and two owned Gamescope sessions; never modify live scenes.
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-wayland}" in wayland) extra=();; x11) extra=(--x11);; *) exit 2;; esac
if [[ "${APPBRIDGE_TEST_CHANNEL:-0}" == 1 ]]; then extra+=(--channel); fi
plugins="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio/plugins"
display="${APPBRIDGE_DISPLAY_MODULE:-$PWD/build/linux-display-obs/appbridge-virtual-display.so}"
probe="${APPBRIDGE_PERSISTENT_PROBE:-$PWD/build/play-view-obs/persistent-dock-test}"
d=$(mktemp -d "${APPBRIDGE_EVIDENCE_DIR:-$PWD/build}/persistent-display.XXXXXX")
echo "EVIDENCE=$d"
python3 - "$d/tone.wav" <<'PY'
import sys,wave,math,struct
with wave.open(sys.argv[1],"wb") as w:
 w.setnchannels(2);w.setsampwidth(2);w.setframerate(48000)
 cycle=b"".join(struct.pack("<hh",v,v) for v in [int(2500*math.sin(2*math.pi*440*i/48000)) for i in range(48000)])
 for _ in range(15):w.writeframes(cycle)
PY
pactl get-default-sink >"$d/default.before"
sha256sum "$display" "$probe" "$plugins/linux-pipewire-audio/bin/64bit/linux-pipewire-audio.so" >"$d/modules.sha256"
ulimit -c 0
set +e
QT_QPA_PLATFORM=offscreen PIPEWIRE_LATENCY=256/48000 timeout -k 5 100 "$probe" "$display" "$plugins/linux-pipewire-audio/bin/64bit/linux-pipewire-audio.so" "$plugins/linux-pipewire-audio/data" "$d/tone.wav" "${extra[@]}" >"$d/test.log" 2>&1
rc=$?
set -e
tail -35 "$d/test.log"
pactl get-default-sink >"$d/default.after"
cmp "$d/default.before" "$d/default.after"
[[ "$rc" == 0 ]]
grep -q '^PERSISTENT_VIDEO_REBIND_PASS$' "$d/test.log"
grep -q '^LIVE_SIGNAL_HEALTH_PASS$' "$d/test.log"
grep -q '^NESTED_DOCK_PASS$' "$d/test.log"
if [[ "${APPBRIDGE_TEST_CHANNEL:-0}" == 1 ]]; then grep -q '^PERSISTENT_CHANNEL_REBIND_PASS$' "$d/test.log"; fi
python3 - "$d" <<'PY'
import json,re,sys
from pathlib import Path
d=Path(sys.argv[1])
sessions=re.findall(r"^NESTED_READY serial=(\d+) sink=(appbridge_play_view_[a-f0-9]{16})$",(d/"test.log").read_text(),re.M)
assert len(sessions)==2 and sessions[0]!=sessions[1],sessions
for index,(serial,sink) in enumerate(sessions):
 matches=[]
 for p in Path("build").glob("independent-display.*/endpoint.json"):
  try:s=json.loads(p.read_text())
  except (OSError,ValueError):continue
  if s.get("video_serial")==serial and s.get("audio_sink")==sink:matches.append((p,s))
 assert len(matches)==1,matches
 p,s=matches[0]
 assert s["state"]=="closed" and s["pass"] and not s["cleanup_errors"] and s["producer_exit"]==0,s
 (d/f"controller-{index+1}.json").write_text(json.dumps(s,indent=2))
 print("CONTROLLER_CLEAN",p)
PY
# Retain logs, hashes and controller evidence, not generated media.
rm -f "$d/tone.wav" "$d/tone.wav.launch" "$d/tone.wav.pid" "$d/tone.wav.pid.x11"
touch "$d/PASS"
