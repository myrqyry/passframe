#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(realpath "${1:?Pass the isolated prepared Winello test directory}")
[[ "$w" == /dev/shm/appbridge-winello.* || "$w" == "$PWD"/build/stable-fixture.* ]] || { echo "Refusing a non-test prefix" >&2; exit 2; }
[[ -f "$w/.appbridge-stable-fixture" ]] || { echo "Missing isolated fixture marker" >&2; exit 2; }
mode="${2:-app}"
export APPBRIDGE_TEST_SECONDS="${APPBRIDGE_TEST_SECONDS:-22}"
[[ "$APPBRIDGE_TEST_SECONDS" =~ ^[0-9]{1,3}$ ]] && (( 10#$APPBRIDGE_TEST_SECONDS >= 15 && 10#$APPBRIDGE_TEST_SECONDS <= 120 )) || exit 2
export APPBRIDGE_GAME_TIMEOUT="$((10#$APPBRIDGE_TEST_SECONDS + 4))"
[[ "$mode" == app || "$mode" == sink ]] || exit 2
[[ -f "$w/osu-prefix/drive_c/AppBridgeOsu/osu!.exe" ]]
for path in osu-prefix osu-prefix/drive_c osu-prefix/drive_c/AppBridgeOsu home config data cache runtime; do
 [[ -d "$w/$path" && "$(realpath "$w/$path")" == "$w/$path" ]] || { echo "Unsafe fixture path: $path" >&2; exit 2; }
done
[[ -x "$w/wine-osu/bin/wine" ]]
exec 9>build/stable-test.lock
flock -n 9 || { echo "A stable test is already active" >&2; exit 2; }
! pgrep -x 'osu!.exe' >/dev/null
[[ ! -e /tmp/.X11-unix/X481 && ! -e /tmp/.X481-lock ]]
if ss -xl | grep -F '/tmp/.X11-unix/X481' >/dev/null; then echo "Display :481 is in use" >&2; exit 2; fi
socketdir=$(mktemp -d /tmp/apb-stable.XXXXXX)
export APPBRIDGE_CAPTURE_SOCKET="$socketdir/capture.sock"
export APPBRIDGE_TEST_WORK="$w" APPBRIDGE_ROOT="$PWD"
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
sink="appbridge_stable_$$"
module= receiver= game=
export PULSE_SINK="$sink"
cleanup() {
 [[ -z "$game" ]] || { wait "$game" 2>/dev/null || :; }
 [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
 [[ -z "$module" ]] || pactl unload-module "$module" || :
 rm -f "$APPBRIDGE_CAPTURE_SOCKET"; rmdir "$socketdir"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgeStableTest)
if [[ "$mode" == sink ]]; then selector=(--sink appbridge-stable "$sink"); else selector=(--application appbridge-stable "osu!"); fi
build/capture-test "$PWD/.deps/private-prefix" "${selector[@]}" >build/stable-app-receiver.log 2>&1 & receiver=$!
for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
[[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
unshare -Urn bash -eu -c '
w="$APPBRIDGE_TEST_WORK"; p="$w/wine-osu"
Xvfb :481 -screen 0 1280x720x24 -nolisten tcp >"$APPBRIDGE_ROOT/build/stable-app-xvfb.log" 2>&1 & xv=$!
trap '"'"'WINEPREFIX="$w/osu-prefix" "$p/bin/wineserver" -k 2>/dev/null || :; kill "$xv" 2>/dev/null || :; wait "$xv" 2>/dev/null || :'"'"' EXIT
export DISPLAY=:481; unset XAUTHORITY
for i in $(seq 1 100); do kill -0 "$xv" || exit 1; xdpyinfo >/dev/null 2>&1 && break; sleep .05; done
kill -0 "$xv"; xdpyinfo >/dev/null
export HOME="$w/home" XDG_CONFIG_HOME="$w/config" XDG_DATA_HOME="$w/data" XDG_CACHE_HOME="$w/cache" XDG_RUNTIME_DIR="$w/runtime"
export WINEPREFIX="$w/osu-prefix" WINELOADER="$p/bin/wine" WINESERVER="$p/bin/wineserver" WINEDEBUG=-all
export PATH="$p/bin:$PATH" LD_LIBRARY_PATH="$p/lib/wine/x86_64-unix" OBS_VKCAPTURE_NAME=appbridge-stable
export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json DXVK_LOG_LEVEL=info DXVK_LOG_PATH="$w/client"
timeout --signal=TERM --kill-after=3s "${APPBRIDGE_GAME_TIMEOUT}s" "$APPBRIDGE_ROOT/appbridge.py" --prefix "$APPBRIDGE_ROOT/.deps/private-prefix" launch --backend vulkan --arch 64 --name appbridge-stable --socket "$APPBRIDGE_CAPTURE_SOCKET" -- "$p/bin/wine" "C:\\AppBridgeOsu\\osu!.exe"
' >build/stable-app-game.log 2>&1 & game=$!
sleep 10
pactl -f json list sink-inputs | python3 -c 'import json,sys; print([(x["sink"],{k:v for k,v in x["properties"].items() if k in ("application.name","application.process.binary","media.name")}) for x in json.load(sys.stdin) if x["sink"] == int(sys.argv[1])])' "$(pactl -f json list sinks | python3 -c 'import json,sys; print(next(x["index"] for x in json.load(sys.stdin) if x["name"]==sys.argv[1]))' "$sink")" >build/stable-app-audio-stream.txt
set +e;wait "$receiver";rc=$?;receiver=;set -e
grep -E 'adapter|CAPTURE|VIDEO|dmabuf|Client|Cannot create EGLImage' build/stable-app-receiver.log
cat build/stable-app-audio-stream.txt
tail -12 build/stable-app-game.log
exit "$rc"
