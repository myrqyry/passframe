#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
delay="${1:-0}"
[[ "$delay" == 0 || "$delay" == 80 || "$delay" == 650 ]] || { echo "usage: $0 [0|80|650]" >&2; exit 2; }
mode=direct
export APPBRIDGE_ENCODED_MARKERS=1
export APPBRIDGE_CALIBRATION_DELAY_MS="$delay" APPBRIDGE_TEST_SECONDS=17
exec 9>build/calibration-test.lock
flock -n 9
out=$(mktemp -d "$PWD/build/calibration-$delay.XXXXXX")
echo "Evidence: $out"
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
    export APPBRIDGE_PCM_BUS="fixture-$$"
    XDG_RUNTIME_DIR="$socketdir" build/capture-test "$prefix" --direct >"$out/receiver.log" 2>&1 & receiver=$!
    for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
    for i in $(seq 1 100); do [[ -S "$socketdir/appbridge-$APPBRIDGE_PCM_BUS.sock" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
    [[ -S "$socketdir/appbridge-$APPBRIDGE_PCM_BUS.sock" ]]
    PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native" XDG_RUNTIME_DIR="$socketdir" PULSE_SINK="$sink" SDL_AUDIODRIVER=pulseaudio ./appbridge.py --prefix "$prefix" launch --backend gl -- "$PWD/build/appbridge-fixture" >"$out/producer.log" 2>&1 & fixture=$!
set +e
wait "$fixture"; fr=$?; fixture=""
wait "$receiver"; rr=$?; receiver=""
set -e
printf "TRIAL_EXIT producer=%s receiver=%s\n" "$fr" "$rr"
[[ "$fr" == 0 && "$rr" == 0 ]]
python3 calibration.py --encoded "$out/producer.log" "$out/receiver.log" | tee "$out/report.json"

if [[ "${APPBRIDGE_ALIGNED_PROBE:-0}" == 1 ]]; then
    python3 calibration.py --aligned "$out/producer.log" "$out/receiver.log" | tee "$out/aligned.json"
fi
