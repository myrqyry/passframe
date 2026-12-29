#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
delay="${1:-0}"
[[ "$delay" == 0 || "$delay" == 80 ]] || exit 2
exec 9>build/calibration-test.lock
flock -n 9
# Match the installed encoder module's package, not a possibly different
# obs-ffmpeg-mux in PATH. The native module resolves beside the executable.
test -x /usr/bin/obs-ffmpeg-mux
if [[ ! -e build/obs-ffmpeg-mux && ! -L build/obs-ffmpeg-mux ]]; then
    ln -s /usr/bin/obs-ffmpeg-mux build/obs-ffmpeg-mux
fi
[[ "$(realpath build/obs-ffmpeg-mux)" == /usr/bin/obs-ffmpeg-mux ]]
if [[ "${APPBRIDGE_TEST_RECORDING_ENCODER:-x264}" == nvenc ]]; then
    test -x /usr/bin/obs-nvenc-test
    if [[ ! -e build/obs-nvenc-test && ! -L build/obs-nvenc-test ]]; then
        ln -s /usr/bin/obs-nvenc-test build/obs-nvenc-test
    fi
    [[ "$(realpath build/obs-nvenc-test)" == /usr/bin/obs-nvenc-test ]]
fi
ulimit -c 0
root=$(realpath "${APPBRIDGE_RECORDING_EVIDENCE_ROOT:-build}")
[[ -d "$root" && -w "$root" ]]
out=$(mktemp -d "$root/recording-sync-$delay.XXXXXX")
echo "Evidence: $out"
prefix="$PWD/.deps/private-prefix"
socketdir=$(mktemp -d /tmp/apb-recording.XXXXXX)
sink="appbridge_recording_$$"
module= fixture= receiver= monitor=
cleanup(){
    [[ -z "$monitor" ]] || { kill "$monitor" 2>/dev/null || :; wait "$monitor" 2>/dev/null || :; }
    [[ -z "$fixture" ]] || { kill "$fixture" 2>/dev/null || :; wait "$fixture" 2>/dev/null || :; }
    [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
    [[ -z "$module" ]] || pactl unload-module "$module" || :
    rm -f "$socketdir/capture.sock"; rmdir "$socketdir"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
unset APPBRIDGE_PCM_BUS APPBRIDGE_ALIGNED_PROBE APPBRIDGE_TEST_OFFSET_MS APPBRIDGE_TEST_STALL_AT_MS
export APPBRIDGE_CAPTURE_SOCKET="$socketdir/capture.sock"
export APPBRIDGE_ENCODED_MARKERS=1 APPBRIDGE_TEST_MIXED_MARKERS=1
export APPBRIDGE_CALIBRATION_DELAY_MS="$delay" APPBRIDGE_TEST_SECONDS=17
export APPBRIDGE_TEST_RECORDING="$out/capture.mkv"
if [[ "${APPBRIDGE_PW_CLOCK_TRACE:-}" == 1 ]]; then
    export APPBRIDGE_TEST_MIXED_SOURCE_TRACE=1 APPBRIDGE_TEST_STABLE_REPLAY=1
    export APPBRIDGE_TEST_STABLE_WAVEFORM="$out/mixed-waveform.abw"
    { cat /proc/loadavg; free -m; nvidia-smi --query-gpu=name,utilization.gpu,memory.used,utilization.encoder --format=csv; } >"$out/host-before.txt" 2>&1 || :
    pw-top -b -n 1 >"$out/pw-top-before.txt" 2>&1 || :
fi
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgeRecordingTest)
if [[ "${APPBRIDGE_PW_CLOCK_TRACE:-}" == 1 ]]; then
    pw-top -b -n 22 >"$out/pw-top-during.txt" 2>&1 9>&- & monitor=$!
fi
build/capture-test "$prefix" --sink appbridge-recording "$sink" >"$out/receiver.log" 2>&1 9>&- & receiver=$!
for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
[[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
for i in $(seq 1 100); do
    kill -0 "$receiver" || exit 1
    grep -q '^RECORDING_READY$' "$out/receiver.log" && break
    sleep .05
done
grep -q '^RECORDING_READY$' "$out/receiver.log"
PULSE_SINK="$sink" SDL_AUDIODRIVER=pulseaudio ./appbridge.py --prefix "$prefix" launch --backend gl --name appbridge-recording -- "$PWD/build/appbridge-fixture" >"$out/producer.log" 2>&1 9>&- & fixture=$!
set +e
wait "$fixture"; fr=$?; fixture=
wait "$receiver"; rr=$?; receiver=
set -e
[[ -z "$monitor" ]] || { kill "$monitor" 2>/dev/null || :; wait "$monitor" 2>/dev/null || :; monitor=; }
echo "TRIAL_EXIT producer=$fr receiver=$rr"
if [[ "${APPBRIDGE_PW_CLOCK_TRACE:-}" == 1 ]]; then
    pw-top -b -n 1 >"$out/pw-top-after.txt" 2>&1 || :
    { cat /proc/loadavg; free -m; nvidia-smi --query-gpu=name,utilization.gpu,memory.used,utilization.encoder --format=csv; } >"$out/host-after.txt" 2>&1 || :
fi
[[ "$fr" == 0 && "$rr" == 0 ]]
test -s "$out/capture.mkv"
set +e
python3 calibration.py --encoded "$out/producer.log" "$out/receiver.log" >"$out/raw.json"; raw_rc=$?
OPENBLAS_NUM_THREADS=1 python3 recording_sync.py "$out/capture.mkv" "$out/producer.log" >"$out/recording.json"; file_rc=$?
set -e
OPENBLAS_NUM_THREADS=1 python3 - "$out" <<'PYCOMPARE'
import json,sys
from pathlib import Path
from recording_sync import compare_raw
p=Path(sys.argv[1])
r=compare_raw(json.loads((p/'raw.json').read_text()),json.loads((p/'recording.json').read_text()))
(p/'raw-vs-recording.json').write_text(json.dumps(r,indent=2))
raise SystemExit(0 if r['qualified'] else 1)
PYCOMPARE
[[ "$raw_rc" == 0 && "$file_rc" == 0 ]]
cat "$out/recording.json"
