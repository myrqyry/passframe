#!/usr/bin/env bash
# Reuse an existing isolated extracted cooperative fixture. Never modify installed game.
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(realpath "${1:?Pass existing build/coop-lazer.* fixture}")
framework=$(realpath "${2:?Pass pinned source-built framework DLL}")
[[ "$w" == "$PWD"/build/coop-lazer.* && -f "$w/app/usr/bin/osu.Framework.dll" ]]
for part in app app/usr app/usr/bin home config data cache; do
    [[ "$(realpath "$w/$part")" == "$w/$part" && -d "$w/$part" ]]
done
[[ ! -L "$w/app/usr/bin/osu.Framework.dll" && -f "$framework" ]]
exec 9>build/frame-test.lock
flock -n 9
! pgrep -x 'osu!' >/dev/null
[[ ! -e /tmp/.X482-lock && ! -e /tmp/.X11-unix/X482 ]]
if ss -xl | grep -F '/tmp/.X11-unix/X482' >/dev/null; then exit 2; fi
runtime=$(mktemp -d /tmp/apb-frames.XXXXXX)
backup="$runtime/framework-original.dll"
module=
cleanup() {
    [[ ! -f "$backup" ]] || cp "$backup" "$w/app/usr/bin/osu.Framework.dll"
    [[ -z "$module" ]] || pactl unload-module "$module" || :
    rm -f "$backup" "$runtime/appbridge-frame-v1.sock"
    rmdir "$runtime"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp "$w/app/usr/bin/osu.Framework.dll" "$backup"
cp "$framework" "$w/app/usr/bin/osu.Framework.dll"
export APPBRIDGE_TEST_WORK="$w" APPBRIDGE_ROOT="$PWD" APPBRIDGE_TEST_RUNTIME="$runtime"
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
sink="appbridge_frame_$$"
module=$(pactl load-module module-null-sink sink_name="$sink")
export PULSE_SINK="$sink"
# Raw output has unique path; never overwrite previous evidence.
export APPBRIDGE_RAW="$PWD/build/frame-trace-$(date +%s)-$$.aft"
unshare -Urn bash -eu -c '
w="$APPBRIDGE_TEST_WORK"; root="$APPBRIDGE_ROOT"
export XDG_RUNTIME_DIR="$APPBRIDGE_TEST_RUNTIME" DISPLAY=:482
unset XAUTHORITY
Xvfb :482 -screen 0 960x540x24 -nolisten tcp >"$root/build/frame-xvfb.log" 2>&1 & xv=$!
collector= game=
cleanup() {
 [[ -z "$game" ]] || { kill "$game" 2>/dev/null || :; wait "$game" 2>/dev/null || :; }
 [[ -z "$collector" ]] || { kill "$collector" 2>/dev/null || :; wait "$collector" 2>/dev/null || :; }
 kill "$xv" 2>/dev/null || :; wait "$xv" 2>/dev/null || :
}
trap cleanup EXIT
for i in $(seq 1 100); do kill -0 "$xv"; xdpyinfo >/dev/null 2>&1 && break; sleep .05; done
kill -0 "$xv"; xdpyinfo >/dev/null
python3 "$root/telemetry.py" frames --seconds 25 --raw "$APPBRIDGE_RAW" >"$root/build/lazer-frame-trace.json" & collector=$!
for i in $(seq 1 100); do [[ -S "$XDG_RUNTIME_DIR/appbridge-frame-v1.sock" ]] && break; kill -0 "$collector"; sleep .05; done
[[ -S "$XDG_RUNTIME_DIR/appbridge-frame-v1.sock" ]]
export HOME="$w/home" XDG_CONFIG_HOME="$w/config" XDG_DATA_HOME="$w/data" XDG_CACHE_HOME="$w/cache"
export APPBRIDGE_FRAME_TIMING=1 LD_LIBRARY_PATH="$root/build:${LD_LIBRARY_PATH:-}"
timeout --signal=TERM --kill-after=3s 28s "$w/app/AppRun" >"$root/build/lazer-frame-game.log" 2>&1 & game=$!
wait "$collector"; collector=
cat "$root/build/lazer-frame-trace.json"
'
printf 'Raw CPU boundary trace: %s\n' "$APPBRIDGE_RAW"
