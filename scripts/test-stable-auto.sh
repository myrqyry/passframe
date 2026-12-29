#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(realpath "${1:?Pass the isolated prepared Winello test directory}")
[[ "$w" == /dev/shm/appbridge-winello.* || "$w" == "$PWD"/build/stable-fixture.* ]] || { echo "Refusing a non-test prefix" >&2; exit 2; }
[[ -f "$w/.appbridge-stable-fixture" ]] || { echo "Missing isolated fixture marker" >&2; exit 2; }
pattern="${2:-dense}"
[[ "$pattern" == basic || "$pattern" == dense || "$pattern" == sliders || "$pattern" == holds || "$pattern" == rolls ]] || exit 2
mode=sink
export APPBRIDGE_TEST_STABLE_REPLAY=1
export APPBRIDGE_TEST_SECONDS="${APPBRIDGE_TEST_SECONDS:-120}"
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
# Evidence is portable; native helper remains on Linux. Never use a live game prefix.
evidence_root=$(realpath "${APPBRIDGE_STABLE_EVIDENCE_ROOT:-build}")
[[ -d "$evidence_root" && -w "$evidence_root" ]]
out=$(mktemp -d "$evidence_root/stable-auto-$pattern.XXXXXX")
export APPBRIDGE_STABLE_EVIDENCE="$out"
if [[ "${APPBRIDGE_STABLE_RECORDING:-0}" == 1 ]]; then
    [[ "$pattern" != rolls ]] || { echo "Encoded marker cadence not defined for rolls" >&2; exit 2; }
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
    export APPBRIDGE_TEST_RECORDING="$out/capture.mkv" APPBRIDGE_TEST_RECORDING_720P=1
fi
export APPBRIDGE_TEST_STABLE_WAVEFORM="$out/mixed-waveform.abw"
export APPBRIDGE_STABLE_HELPER="$PWD/build/stable-start-auto"
g++ -O2 tests/stable/start-auto.cpp -o "$APPBRIDGE_STABLE_HELPER" -lX11 -lXtst 9>&-
python3 tests/stable/fixture.py "$out/fixture" --pattern "$pattern" 9>&-
g="$w/osu-prefix/drive_c/AppBridgeOsu"
export APPBRIDGE_STABLE_ARCHIVE="AppBridgeStable-${pattern}-$(md5sum "$out/fixture/probe.osu" | cut -c1-12).osz"
song="$g/Songs/${APPBRIDGE_STABLE_ARCHIVE%.osz}"
[[ -d "$g/Songs" && ! -L "$g/Songs" && ! -L "$song" && ! -L "$g/$APPBRIDGE_STABLE_ARCHIVE" ]]
# Stable scans at startup. Stage only the original fixture assets in the
# private song directory before launching, then use native archive opening
# for song selection. Identity differs between basic and dense.
mkdir -p "$song"
assets=(probe.osu tone.mp3 normal-hitnormal.wav soft-hitnormal.wav marker.wav)
[[ "$pattern" != rolls ]] || assets+=(taiko-normal-hitnormal.wav)
for n in "${assets[@]}"; do
    [[ ! -L "$song/$n" ]]
    if [[ -e "$song/$n" ]]; then cmp "$out/fixture/$n" "$song/$n"; else cp "$out/fixture/$n" "$song/$n"; fi
done
cp "$out/fixture/probe.osz" "$g/$APPBRIDGE_STABLE_ARCHIVE"
printf "Evidence: %s\n" "$out"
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
build/capture-test "$PWD/.deps/private-prefix" "${selector[@]}" >"$APPBRIDGE_STABLE_EVIDENCE/receiver.log" 2>&1 9>&- & receiver=$!
for i in $(seq 1 100); do [[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]] && break; kill -0 "$receiver" || exit 1; sleep .05; done
[[ -S "$APPBRIDGE_CAPTURE_SOCKET" ]]
if [[ "${APPBRIDGE_STABLE_RECORDING:-0}" == 1 ]]; then
    for i in $(seq 1 100); do
        kill -0 "$receiver" || exit 1
        grep -q '^RECORDING_READY$' "$out/receiver.log" && break
        sleep .05
    done
    grep -q '^RECORDING_READY$' "$out/receiver.log"
fi
unshare -Urn bash -eu -c '
w="$APPBRIDGE_TEST_WORK"; p="$w/wine-osu"
Xvfb :481 -screen 0 1280x720x24 -nolisten tcp >"$APPBRIDGE_STABLE_EVIDENCE/xvfb.log" 2>&1 & xv=$!
trap '"'"'WINEPREFIX="$w/osu-prefix" "$p/bin/wineserver" -k 2>/dev/null || :; kill "$xv" 2>/dev/null || :; wait "$xv" 2>/dev/null || :'"'"' EXIT
export DISPLAY=:481; unset XAUTHORITY
for i in $(seq 1 100); do kill -0 "$xv" || exit 1; xdpyinfo >/dev/null 2>&1 && break; sleep .05; done
kill -0 "$xv"; xdpyinfo >/dev/null
export HOME="$w/home" XDG_CONFIG_HOME="$w/config" XDG_DATA_HOME="$w/data" XDG_CACHE_HOME="$w/cache" XDG_RUNTIME_DIR="$w/runtime"
export WINEPREFIX="$w/osu-prefix" WINELOADER="$p/bin/wine" WINESERVER="$p/bin/wineserver" WINEDEBUG=-all
export PATH="$p/bin:$PATH" LD_LIBRARY_PATH="$p/lib/wine/x86_64-unix" OBS_VKCAPTURE_NAME=appbridge-stable
export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json DXVK_LOG_LEVEL=info DXVK_LOG_PATH="$w/client"
# Passive snapshots, only of this isolated Xvfb server.
( for sec in 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5 5; do sleep "$sec"; import -window root -resize 640x360 -quality 80 "$APPBRIDGE_STABLE_EVIDENCE/screen-$(date +%s).jpg" || :; done ) 9>&- &
(
 sleep 12
 echo "NATIVE_IMPORT_OSZ $(date -Ins)"
 timeout 12s "$p/bin/wine" "C:\\AppBridgeOsu\\osu!.exe" "C:\\AppBridgeOsu\\$APPBRIDGE_STABLE_ARCHIVE" || :
 # Wait for explicit confirmation of the selected synthetic beatmap in private screenshot.
 for i in $(seq 1 140); do
  if [[ -f "$APPBRIDGE_STABLE_EVIDENCE/start-auto.confirmed" && -f "$APPBRIDGE_STABLE_EVIDENCE/selection-confirmed.json" ]]; then
   echo "NATIVE_AUTO_START $(date -Ins)"
   "$APPBRIDGE_STABLE_HELPER"
   break
  fi
  sleep .5
 done
) 9>&- &
timeout --signal=TERM --kill-after=3s "${APPBRIDGE_GAME_TIMEOUT}s" "$APPBRIDGE_ROOT/appbridge.py" --prefix "$APPBRIDGE_ROOT/.deps/private-prefix" launch --backend vulkan --arch 64 --name appbridge-stable --socket "$APPBRIDGE_CAPTURE_SOCKET" -- "$p/bin/wine" "C:\\AppBridgeOsu\\osu!.exe"
' >"$APPBRIDGE_STABLE_EVIDENCE/game.log" 2>&1 9>&- & game=$!
sleep 10
pactl -f json list sink-inputs | python3 -c 'import json,sys; print([(x["sink"],{k:v for k,v in x["properties"].items() if k in ("application.name","application.process.binary","media.name")}) for x in json.load(sys.stdin) if x["sink"] == int(sys.argv[1])])' "$(pactl -f json list sinks | python3 -c 'import json,sys; print(next(x["index"] for x in json.load(sys.stdin) if x["name"]==sys.argv[1]))' "$sink")" >"$APPBRIDGE_STABLE_EVIDENCE/audio-stream.txt"
set +e;wait "$receiver";rc=$?;receiver=;set -e
grep -E 'adapter|CAPTURE|VIDEO|dmabuf|Client|Cannot create EGLImage' "$APPBRIDGE_STABLE_EVIDENCE/receiver.log"
cat "$APPBRIDGE_STABLE_EVIDENCE/audio-stream.txt"
tail -12 "$APPBRIDGE_STABLE_EVIDENCE/game.log"
[[ "$rc" == 0 ]] || exit "$rc"
set +e
python3 stable_audio_evidence.py "$out/receiver.log" --pattern "$pattern" >"$out/stable-audio.json"
audio_rc=$?
file_rc=0
if [[ "${APPBRIDGE_STABLE_RECORDING:-0}" == 1 ]]; then
    OPENBLAS_NUM_THREADS=1 python3 game_recording.py "$out/capture.mkv" "$out/receiver.log" --pattern "$pattern" >"$out/game-recording.json"
    file_rc=$?
    cat "$out/game-recording.json"
fi
set -e
cat "$out/stable-audio.json"
[[ "$audio_rc" == 0 && "$file_rc" == 0 ]]
echo "Audio cadence qualified; inspect actual results screenshot separately."
