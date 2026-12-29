#!/usr/bin/env bash
# Real offline Vulkan + two PCM buses + frame telemetry; fixture only.
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(realpath "${1:?Pass existing build/coop-lazer.* fixture}")
framework=$(realpath "${2:?Pass pinned source-built framework DLL}")
[[ "$w" == "$PWD"/build/coop-lazer.* && -f "$framework" ]]
for part in app app/usr app/usr/bin home config data data/osu cache; do
    [[ -d "$w/$part" && "$(realpath "$w/$part")" == "$w/$part" ]]
done
dll="$w/app/usr/bin/osu.Framework.dll"
config="$w/data/osu/framework.ini"
[[ -f "$dll" && ! -L "$dll" && -f "$config" && ! -L "$config" ]]
exec 9>build/frame-test.lock
flock -n 9
! pgrep -x 'osu!' >/dev/null
[[ ! -e /tmp/.X483-lock && ! -e /tmp/.X11-unix/X483 ]]
if ss -xl | grep -F '/tmp/.X11-unix/X483' >/dev/null; then exit 2; fi
runtime=$(mktemp -d /tmp/apb-combined.XXXXXX)
out=$(mktemp -d "$PWD/build/lazer-combined.XXXXXX")
echo "Evidence: $out"
module= receiver= collector= game=
cleanup() {
 [[ -z "$game" ]] || { wait "$game" 2>/dev/null || :; }
 [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
 [[ -z "$collector" ]] || { kill "$collector" 2>/dev/null || :; wait "$collector" 2>/dev/null || :; }
 [[ -z "$module" ]] || pactl unload-module "$module" || :
 if [[ -f "$runtime/original.dll" ]]; then cp "$runtime/original.dll" "$dll"; fi
 if [[ -f "$runtime/framework.ini" ]]; then cp "$runtime/framework.ini" "$config"; fi
 rm -f "$runtime"/{original.dll,framework.ini,capture.sock,appbridge-frame-v1.sock,appbridge-music.sock,appbridge-music.sock.lock,appbridge-effects.sock,appbridge-effects.sock.lock}
 rmdir "$runtime"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp "$dll" "$runtime/original.dll"
cp "$config" "$runtime/framework.ini"
cp "$framework" "$dll"
sed -i 's/^Renderer = .*/Renderer = Deferred_Vulkan/;s/^WindowMode = .*/WindowMode = Windowed/;s/^WindowedSize = .*/WindowedSize = 960x540/' "$config"
export APPBRIDGE_ROOT="$PWD" APPBRIDGE_TEST_WORK="$w" APPBRIDGE_TEST_RUNTIME="$runtime" APPBRIDGE_TEST_OUT="$out"
export APPBRIDGE_CAPTURE_SOCKET="$runtime/capture.sock" PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
sink="appbridge_combined_$$"
module=$(pactl load-module module-null-sink sink_name="$sink")
export PULSE_SINK="$sink"
XDG_RUNTIME_DIR="$runtime" APPBRIDGE_TEST_SECONDS=35 build/capture-test "$PWD/.deps/private-prefix" --cooperative appbridge-lazer osu! >"$out/receiver.log" 2>&1 & receiver=$!
XDG_RUNTIME_DIR="$runtime" python3 telemetry.py frames --seconds 38 --raw "$out/frames.aft" >"$out/frames.json" & collector=$!
for i in $(seq 1 120); do
 [[ -S "$runtime/capture.sock" && -S "$runtime/appbridge-music.sock" && -S "$runtime/appbridge-effects.sock" && -S "$runtime/appbridge-frame-v1.sock" ]] && break
 kill -0 "$receiver"; kill -0 "$collector"; sleep .05
done
[[ -S "$runtime/capture.sock" && -S "$runtime/appbridge-music.sock" && -S "$runtime/appbridge-effects.sock" && -S "$runtime/appbridge-frame-v1.sock" ]]
unshare -Urn bash -eu -c '
 w="$APPBRIDGE_TEST_WORK"; root="$APPBRIDGE_ROOT"
 export DISPLAY=:483 XDG_RUNTIME_DIR="$APPBRIDGE_TEST_RUNTIME"
 unset XAUTHORITY
 Xvfb :483 -screen 0 960x540x24 -nolisten tcp >"$APPBRIDGE_TEST_OUT/xvfb.log" 2>&1 & xv=$!
 trap '"'"'kill "$xv" 2>/dev/null || :; wait "$xv" 2>/dev/null || :'"'"' EXIT
 for i in $(seq 1 100); do kill -0 "$xv"; xdpyinfo >/dev/null 2>&1 && break; sleep .05; done
 kill -0 "$xv"; xdpyinfo >/dev/null
 export HOME="$w/home" XDG_CONFIG_HOME="$w/config" XDG_DATA_HOME="$w/data" XDG_CACHE_HOME="$w/cache"
 export APPBRIDGE_FRAME_TIMING=1 APPBRIDGE_BASS_MIXERS="TrackMixer=music;SampleMixer=effects"
 export LD_LIBRARY_PATH="$root/build:${LD_LIBRARY_PATH:-}"
 timeout --signal=TERM --kill-after=3s 37s "$root/appbridge.py" --prefix "$root/.deps/private-prefix" launch --backend vulkan --arch 64 --name appbridge-lazer --socket "$APPBRIDGE_CAPTURE_SOCKET" -- "$w/app/AppRun"
' >"$out/game.log" 2>&1 & game=$!
set +e
wait "$receiver"; rr=$?;receiver=
wait "$collector"; cr=$?;collector=
wait "$game"; gr=$?;game=
set -e
echo "receiver=$rr collector=$cr game=$gr"
grep -E 'adapter|CAPTURE|VIDEO|COOPERATIVE|dmabuf|Client' "$out/receiver.log"
cat "$out/frames.json"
[[ "$rr" == 0 && "$cr" == 0 && ( "$gr" == 0 || "$gr" == 124 ) ]]
