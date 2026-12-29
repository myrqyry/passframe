#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-gl}"
[[ "$mode" == gl || "$mode" == vulkan || "$mode" == direct ]] || { echo "usage: $0 [gl|vulkan|direct]" >&2; exit 2; }
mkdir -p build
prefix="$PWD/.deps/private-prefix"
[[ -f "$prefix/lib/obs-plugins/linux-vkcapture.so" ]] || { echo "Run scripts/build-private-capture.sh first" >&2; exit 2; }
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
# A temporary private sink keeps the fixture tone out of the user's speakers.
sink="appbridge_test_$$"
socketdir=$(mktemp -d /tmp/apb-fixture.XXXXXX)
export APPBRIDGE_CAPTURE_SOCKET="$socketdir/capture.sock"
module=""
fixture=""
receiver=""
cleanup() {
    [[ -z "$fixture" ]] || { kill "$fixture" 2>/dev/null || :; wait "$fixture" 2>/dev/null || :; }
    [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
    [[ -z "$module" ]] || pactl unload-module "$module" || :
    rm -f "$APPBRIDGE_CAPTURE_SOCKET" "$socketdir"/appbridge-fixture-$$.sock "$socketdir"/appbridge-fixture-$$.sock.lock; rmdir "$socketdir"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgeTest)
if [[ "$mode" == vulkan ]]; then
    build/capture-test "$prefix" --vulkan >build/receiver-vulkan.log 2>&1 & receiver=$!
    for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
    ./appbridge.py --prefix "$prefix" launch --backend vulkan -- vkcube --width 320 --height 240 >build/fixture-vulkan.log 2>&1 & fixture=$!
elif [[ "$mode" == direct ]]; then
    export APPBRIDGE_PCM_BUS="fixture-$$"
    XDG_RUNTIME_DIR="$socketdir" build/capture-test "$prefix" --direct >build/receiver-direct.log 2>&1 & receiver=$!
    for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
    for i in $(seq 1 100); do [[ -S "$socketdir/appbridge-$APPBRIDGE_PCM_BUS.sock" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$socketdir/appbridge-$APPBRIDGE_PCM_BUS.sock" ]]
    PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native" XDG_RUNTIME_DIR="$socketdir" PULSE_SINK="$sink" SDL_AUDIODRIVER=pulseaudio ./appbridge.py --prefix "$prefix" launch --backend gl -- "$PWD/build/appbridge-fixture" >build/fixture-direct.log 2>&1 & fixture=$!
else
    build/capture-test "$prefix" >build/receiver-gl.log 2>&1 & receiver=$!
    for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
    PULSE_SINK="$sink" SDL_AUDIODRIVER=pulseaudio ./appbridge.py --prefix "$prefix" launch --backend gl -- "$PWD/build/appbridge-fixture" >build/fixture-gl.log 2>&1 & fixture=$!
fi
set +e
wait "$receiver"; result=$?; receiver=""
set -e
cat "build/receiver-$mode.log"
cat "build/fixture-$mode.log"
exit "$result"
