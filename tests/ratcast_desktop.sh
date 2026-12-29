#!/usr/bin/env bash
# Full OBS application, isolated XDG and display. No live profile or hardware
# devices are imported. Test-only fixture drives the actual Tools QAction.
set -euo pipefail
work=$(mktemp -d "$PWD/ratcast-desktop.XXXXXX")
trap 'if [[ -f "$work/pass" ]]; then rm -rf -- "$work"; else echo "Desktop fixture evidence: $work"; fi' EXIT
export XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache" XDG_DATA_HOME="$work/data"
export XDG_STATE_HOME="$work/state"
root="$XDG_CONFIG_HOME/obs-studio"
mkdir -p "$root/basic/profiles/Qualification" "$root/basic/scenes"
cat > "$root/user.ini" <<'INI'
[General]
FirstRun=true
[Basic]
Profile=Qualification
ProfileDir=Qualification
SceneCollection=Qualification
SceneCollectionFile=Qualification.json
INI
cat > "$root/global.ini" <<'INI'
[General]
LastVersion=536870912
EnableAutoUpdates=false
INI
cat > "$root/basic/profiles/Qualification/basic.ini" <<'INI'
[General]
Name=Qualification
[Video]
BaseCX=320
BaseCY=180
OutputCX=320
OutputCY=180
FPSCommon=30
ColorFormat=NV12
ColorSpace=709
ColorRange=Partial
[Audio]
SampleRate=48000
ChannelSetup=Stereo
[Output]
Mode=Simple
INI
# Minimal scene data; no desktop/microphone device capture.
printf '%s\n' '{"name":"Qualification","sources":[],"scene_order":[]}' > "$root/basic/scenes/Qualification.json"
for module in "$3" "$4" "$5"; do
    name=$(basename "$module" .so)
    mkdir -p "$root/plugins/$name/bin/64bit"
    cp "$module" "$root/plugins/$name/bin/64bit/"
done
export APPBRIDGE_DESKTOP_PORT
APPBRIDGE_DESKTOP_PORT=$(python3 - <<'PYTHON'
import socket
with socket.socket() as s:
    s.bind(('127.0.0.1',0))
    print(s.getsockname()[1])
PYTHON
)
ulimit -c 0
# Use software GL and private display; never launch a stream or recording.
set +e
LIBGL_ALWAYS_SOFTWARE=1 "$2" -a timeout -k 3 35 "$1" --multi --profile Qualification --collection Qualification --disable-updater --disable-missing-files-check > "$work/obs.log" 2>&1
rc=$?
set -e
grep -E 'RATCAST_DESKTOP|\[appbridge-ratcast\]|AppBridge Ratcast sender|Failed to load' "$work/obs.log" || true
if [[ "$rc" != 0 ]]; then tail -80 "$work/obs.log"; exit 1; fi
for marker in occupied_port_error=1 menu_started=1 hide_reopen_active=1 'restarted=1 exit_with_active_sender=1' exit_event=1; do
    grep -q "RATCAST_DESKTOP $marker" "$work/obs.log"
done
! grep -q 'RATCAST_DESKTOP_FAIL' "$work/obs.log"
python3 - <<'PYTHON'
import os,socket
p=int(os.environ['APPBRIDGE_DESKTOP_PORT'])
with socket.socket() as s:
    s.bind(('127.0.0.1',p))
with socket.socket(type=socket.SOCK_DGRAM) as s:
    s.bind(('127.0.0.1',p))
print('RATCAST_DESKTOP port_released=1')
PYTHON
touch "$work/pass"
