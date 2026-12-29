#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
if [[ "${1:-}" == --help || "${1:-}" == -h ]]; then
    echo "Usage: appbridge qualify-gameplay APPIMAGE [record seconds 26..120]"
    echo "Fresh offline replay fixture; select Watch Replay manually. Records and validates private NVENC output."
    echo "Uses current source-built module and pinned audio dependency, not installed OBS plugins."
    echo "APPBRIDGE_GAMEPLAY_RECORD_DIRECTORY: existing directory for new MKV."
    echo "APPBRIDGE_GAMEPLAY_NATIVE_FENCE=1: request native EGL notifications."
    echo "Interactive terminal: navigate to the score before pressing Enter to arm recording (90s limit)."
    echo "APPBRIDGE_GAMEPLAY_INTERACTIVE=0: immediate capture for unattended negative controls."
    exit 0
fi
[[ $# -ge 1 && $# -le 2 ]] || { echo "Usage: appbridge qualify-gameplay APPIMAGE [record seconds 26..120]" >&2; exit 2; }
app="${1:?usage: qualify_native_gameplay.sh APPIMAGE [record seconds 26..120]}"
seconds="${2:-60}"
[[ "$seconds" =~ ^[0-9]+$ && "$seconds" -ge 26 && "$seconds" -le 120 ]]
[[ -n "${DISPLAY:-}" && -n "${XDG_RUNTIME_DIR:-}" ]]
native="${APPBRIDGE_GAMEPLAY_NATIVE_FENCE:-0}"
[[ "$native" == 0 || "$native" == 1 ]]
interactive="${APPBRIDGE_GAMEPLAY_INTERACTIVE:-}"
if [[ -z "$interactive" ]]; then
    if [[ -t 0 && -t 1 ]]; then interactive=1; else interactive=0; fi
fi
[[ "$interactive" == 0 || "$interactive" == 1 ]]
if [[ "$interactive" == 1 && ! -t 0 ]]; then
    echo "Interactive replay qualification requires a terminal." >&2
    exit 2
fi
arm_seconds=0
if [[ "$interactive" == 1 ]]; then arm_seconds=90; fi
# Use current source and the pinned dependency without modifying installed OBS.
audio="$PWD/.deps/prefix/lib/obs-plugins/linux-pipewire-audio.so"
audio_data="$PWD/.deps/prefix/share/obs/obs-plugins/linux-pipewire-audio"
[[ -f "$audio" && -d "$audio_data" ]]
d=$(mktemp -d "$PWD/build/native-gameplay.XXXXXX")
echo "EVIDENCE=$d"
python3 tests/lazer-gameplay/fixtures.py "$d/fixture" --mode standard
sha256sum "$d/fixture"/probe.{osz,osr} >"$d/originals.sha256"
python3 adapters/linux-display/gpu_preflight.py "$d/gpu-preflight.json"
pw-metadata -n settings >"$d/clock-before.txt"
cmake -S adapters/linux-display -B "$d/display-build" -DAPPBRIDGE_VULKAN_PROBE=ON -DCMAKE_BUILD_TYPE=Release >"$d/build.log" 2>&1
cmake --build "$d/display-build" --target appbridge-virtual-display -j2 >>"$d/build.log" 2>&1
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I/usr/local/include/obs -Iinclude \
    adapters/linux-display/display_av_test.cpp -L/usr/local/lib -lobs -lX11 -pthread -o "$d/display-av-test"
cp "$audio" "$d/linux-pipewire-audio.so"
sha256sum "$d/display-build/appbridge-virtual-display.so" "$d/display-av-test" "$d/linux-pipewire-audio.so" >"$d/modules.sha256"
mkdir "$d/module-config"
record_dir=$(realpath "${APPBRIDGE_GAMEPLAY_RECORD_DIRECTORY:-$d}")
[[ -d "$record_dir" ]]
if [[ "$record_dir" == "$d" ]]; then record="$d/capture.mkv"; else record="$record_dir/$(basename "$d").mkv"; fi
[[ ! -e "$record" ]]
printf '%s\n' "$record" >"$d/recording-path.txt"
extra=()
launcher_extra=()
if [[ "$native" == 1 ]]; then
    extra=(APPBRIDGE_DISPLAY_NATIVE_FENCE=1)
    launcher_extra=(--native-fence)
fi
ln -s /usr/bin/obs-ffmpeg-mux "$d/obs-ffmpeg-mux"
ln -s /usr/bin/obs-nvenc-test "$d/obs-nvenc-test"
launcher= receiver=
cleanup(){
    if [[ -n "$receiver" ]]; then kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; fi
    if [[ -n "$launcher" ]]; then kill "$launcher" 2>/dev/null || :; wait "$launcher" 2>/dev/null || :; fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
# Silent monitor by default to avoid audible diagnostic tones. Original profile
# remains untouched; file import is native and no player inputs are generated.
python3 adapters/linux-display/play_session.py --appimage "$app" --fresh "${launcher_extra[@]}" --seconds "$((seconds+15+arm_seconds))" --import "$d/fixture/probe.osz" --import "$d/fixture/probe.osr" >"$d/launcher.log" 2>&1 &
launcher=$!
session=
for ((i=0;i<220;i++)); do
    session=$(sed -n 's/^SESSION=//p' "$d/launcher.log" | head -1)
    if [[ -n "$session" && -f "$session/endpoint.json" ]] && python3 -c 'import json,sys;sys.exit(json.load(open(sys.argv[1]))["state"]!="ready")' "$session/endpoint.json"; then break; fi
    kill -0 "$launcher" 2>/dev/null || break
    sleep .1
done
[[ -n "$session" && -f "$session/endpoint.json" ]]
read -r serial sink < <(python3 -c 'import json,sys;r=json.load(open(sys.argv[1]));assert r["state"]=="ready";print(r["video_serial"],r["audio_sink"])' "$session/endpoint.json")
echo "SESSION=$session"
if [[ "$interactive" == 1 ]]; then
    echo "Open the imported AppBridge score in the private Play View window. Do not click Watch Replay yet."
    echo "Return to this terminal and press Enter when the score is visible (90 seconds, Ctrl+C cancels)."
    if ! IFS= read -r -t "$arm_seconds" _; then
        echo "Recording not armed; cancelling the private session." >&2
        exit 1
    fi
    kill -0 "$launcher"
    python3 adapters/linux-display/stock_replay_report.py "$session/profile" "$d/arm-check.json" --arm-check
else
    echo "Open the imported score notification and select Watch Replay in the private Play View window. No automated player inputs."
fi
env -u PIPEWIRE_QUANTUM -u APPBRIDGE_DISPLAY_MARKERS -u APPBRIDGE_DISPLAY_FIXED_BUFFER_MS -u APPBRIDGE_DISPLAY_NATIVE_FENCE "${extra[@]}" \
  PIPEWIRE_LATENCY=256/48000 APPBRIDGE_DISPLAY_GAMEPLAY_PROBE=1 APPBRIDGE_DISPLAY_GAMEPLAY_SECONDS="$seconds" \
  APPBRIDGE_TEST_MODULE_CONFIG="$d/module-config" APPBRIDGE_DISPLAY_BENCHMARK=1 APPBRIDGE_DISPLAY_RECORDING="$record" \
  timeout -k 3 "$((seconds+12))" "$d/display-av-test" "$d/display-build/appbridge-virtual-display.so" "$serial" "$d/linux-pipewire-audio.so" "$audio_data" "$sink" >"$d/obs.log" 2>&1 &
receiver=$!
if [[ "$interactive" == 1 ]]; then
    ready=0
    for ((i=0;i<150;i++)); do
        if grep -qx 'RECORDING_READY obs_nvenc_h264_tex' "$d/obs.log"; then ready=1; break; fi
        kill -0 "$receiver" 2>/dev/null || break
        sleep .1
    done
    if [[ "$ready" != 1 ]]; then
        echo "Recorder did not arm; see $d/obs.log" >&2
        exit 1
    fi
    printf '\nRECORDING READY — click Watch Replay now. Recording for %s seconds.\n' "$seconds"
fi
set +e
wait "$receiver"; rr=$?; receiver=
if [[ "$interactive" == 1 ]]; then
    echo "Recording ended. Close the private osu! window to finish validation (or let its bounded session expire)."
fi
wait "$launcher"; gr=$?; launcher=
set -e
printf 'receiver=%s launcher=%s\n' "$rr" "$gr" >"$d/exits.txt"
cp "$session/endpoint.json" "$d/session.json"
sha256sum -c "$d/originals.sha256"
sha256sum -c "$d/modules.sha256"
pw-metadata -n settings >"$d/clock-after.txt"
grep -E '^DISPLAY_OBS|^DISPLAY_AUDIO |^AUDIO_ONSET_SUMMARY|^OBS_BENCH|^RECORDING|stats received=' "$d/obs.log" || :
set +e
python3 stable_audio_evidence.py "$d/obs.log" >"$d/hitsound-cadence.json"
cadence=$?
OPENBLAS_NUM_THREADS=1 python3 adapters/linux-display/native_recording.py "$d" "$seconds" --recording "$record" >"$d/decoded-gameplay-summary.txt"
decoded=$?
python3 adapters/linux-display/stock_replay_report.py "$session/profile" "$d/stock-replay.json"
screen=$?
set -e
cat "$d/hitsound-cadence.json" "$d/decoded-gameplay-summary.txt"
# The cadence gate alone does not establish replay screen or per-hit visual sync.
[[ "$rr" == 0 && "$gr" == 0 && "$cadence" == 0 && "$decoded" == 0 && "$screen" == 0 ]]
