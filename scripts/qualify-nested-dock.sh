#!/usr/bin/env bash
# Real nested display, isolated libobs + Qt widget, silent physical monitoring.
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-wayland}" in wayland) extra=();; x11) extra=(--x11);; *) exit 2;; esac
plugins="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio/plugins"
d=$(mktemp -d "$PWD/build/nested-dock.XXXXXX")
echo "EVIDENCE=$d"
python3 - "$d/tone.wav" <<'PY'
import sys,wave,math,struct
with wave.open(sys.argv[1],"wb") as w:
 w.setnchannels(2);w.setsampwidth(2);w.setframerate(48000)
 cycle=b"".join(struct.pack("<hh",v,v) for v in [int(2500*math.sin(2*math.pi*440*i/48000)) for i in range(48000)])
 for _ in range(15):w.writeframes(cycle)
PY
pactl get-default-sink >"$d/default.before"
sha256sum "$plugins/appbridge-virtual-display/bin/64bit/appbridge-virtual-display.so" "$plugins/linux-pipewire-audio/bin/64bit/linux-pipewire-audio.so" >"$d/modules.sha256"
ulimit -c 0
set +e
QT_QPA_PLATFORM=offscreen PIPEWIRE_LATENCY=256/48000 timeout -k 5 65 build/play-view-obs/nested-dock-test "$plugins/appbridge-virtual-display/bin/64bit/appbridge-virtual-display.so" "$plugins/linux-pipewire-audio/bin/64bit/linux-pipewire-audio.so" "$plugins/linux-pipewire-audio/data" "$d/tone.wav" "${extra[@]}" >"$d/test.log" 2>&1
rc=$?
set -e
tail -45 "$d/test.log"
pactl get-default-sink >"$d/default.after"
cmp "$d/default.before" "$d/default.after"
[[ "$rc" == 0 ]]
grep -q '^NESTED_DOCK_PASS$' "$d/test.log"
if [[ "${1:-wayland}" == x11 ]]; then grep -q '^DOCK_X11_AUTH_MODE_PASS$' "$d/test.log"; fi
# Verify the exact owned session's cleanup, not an arbitrary recent session.
python3 - "$d" <<'PY'
import json, re, sys
from pathlib import Path
d=Path(sys.argv[1])
log=(d/"test.log").read_text()
m=re.search(r"^NESTED_READY serial=(\d+) sink=(appbridge_play_view_[a-f0-9]{16})$",log,re.M)
assert m
matches=[]
for p in Path("build").glob("independent-display.*/endpoint.json"):
 try:s=json.loads(p.read_text())
 except (OSError,ValueError):continue
 if s.get("video_serial")==m[1] and s.get("audio_sink")==m[2]:matches.append((p,s))
assert len(matches)==1,matches
p,s=matches[0]
assert s["state"]=="closed" and s["pass"] and not s["cleanup_errors"] and s["producer_exit"]==0
(d/"controller.json").write_text(json.dumps(s,indent=2))
print("CONTROLLER_CLEAN",p)
PY
touch "$d/PASS"
