#!/usr/bin/env bash
# Offline, isolated extracted copy only. The original AppImage is never edited.
set -euo pipefail
cd "$(dirname "$0")/.."
app="$(realpath "${1:?Pass original AppImage}")"
framework="$(realpath "${2:?Pass source-built framework DLL}")"
if pgrep -x 'osu!' >/dev/null; then echo "Existing osu! instance active; aborting" >&2; exit 2; fi
# Dedicated extraction, never a user's installed game.
work="$(mktemp -d "$PWD/build/coop-lazer.XXXXXX")"
offset="$("$app" --appimage-offset)"
unsquashfs -quiet -no-progress -o "$offset" -d "$work/app" "$app" >/dev/null
cp "$framework" "$work/app/usr/bin/osu.Framework.dll"
mkdir -p "$work"/{home,config,data,cache,runtime}
chmod 700 "$work/runtime"
export APPBRIDGE_TEST_WORK="$work"
# Capture both producer and receiver in one isolated network namespace; no Internet.
# X11 and PulseAudio use local filesystem sockets.
sink="appbridge_coop_$$"
module="$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgeCooperativeTest)"
trap 'pactl unload-module "$module" || :; echo "Isolated files: $work"' EXIT
export PULSE_SINK="$sink"
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
unshare -Urn bash -eu -c '
  w="$APPBRIDGE_TEST_WORK"
  export XDG_RUNTIME_DIR="$w/runtime"
  # Sender and receiver share the private PCM socket directory.
  build/capture-test "$PWD/.deps/prefix" --cooperative "osu!" "osu!" >build/coop-receiver.log 2>&1 & receiver=$!
  game=
  cleanup() {
    [[ -z "$game" ]] || { kill "$game" 2>/dev/null || :; wait "$game" 2>/dev/null || :; }
    kill "$receiver" 2>/dev/null || :
    wait "$receiver" 2>/dev/null || :
  }
  trap cleanup EXIT
  for i in $(seq 1 100); do
    [[ -S "$XDG_RUNTIME_DIR/appbridge-music.sock" && -S "$XDG_RUNTIME_DIR/appbridge-effects.sock" ]] && break
    kill -0 "$receiver" || exit 1
    sleep .05
  done
  [[ -S "$XDG_RUNTIME_DIR/appbridge-music.sock" && -S "$XDG_RUNTIME_DIR/appbridge-effects.sock" ]]
  HOME="$w/home" XDG_CONFIG_HOME="$w/config" XDG_DATA_HOME="$w/data" XDG_CACHE_HOME="$w/cache" APPBRIDGE_BASS_MIXERS="TrackMixer=music;SampleMixer=effects" LD_LIBRARY_PATH="$PWD/build:${LD_LIBRARY_PATH:-}" timeout --signal=TERM --kill-after=3s 40s ./appbridge.py launch --backend gl -- "$w/app/AppRun" >build/coop-game.log 2>&1 & game=$!
  set +e; wait "$receiver"; ret=$?; set -e
  grep -E "CAPTURE|VIDEO|COOPERATIVE|dmabuf" build/coop-receiver.log || :
  grep -E "AppBridge|Unhandled|Exception|error|capture started" build/coop-game.log | tail -30 || :
  exit "$ret"
'
