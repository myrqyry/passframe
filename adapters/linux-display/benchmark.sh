#!/usr/bin/env bash
# Matched synthetic GPU/OBS benchmark, never launch or alter the real game.
set -euo pipefail
cd "$(dirname "$0")/../.."
mode="${1:?native|nested|capture|record}"
case "$mode" in native|nested|capture|record) ;; *) exit 2;; esac
: "${DISPLAY:?Active X11 required}" "${XDG_RUNTIME_DIR:?PipeWire required}"
exec 9>build/display-timing.lock
flock -n 9
dir=$(mktemp -d "$PWD/build/display-benchmark-$mode.XXXXXX")
echo "EVIDENCE=$dir"
# A broken or mid-update host driver is not a capture regression.
python3 adapters/linux-display/gpu_preflight.py "$dir/gpu-preflight.json"
cp build/display-av/{marker-fixture,display-av-test} build/libappbridge-sender.so build/linux-display-obs/appbridge-virtual-display.so "$dir/"
ln -s /usr/bin/obs-ffmpeg-mux "$dir/obs-ffmpeg-mux"
ln -s /usr/bin/obs-nvenc-test "$dir/obs-nvenc-test"
sink="appbridge_play_view_bench_$$"
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description="$sink")
producer= receiver= monitor=
cleanup(){
  for pid in "$receiver" "$producer" "$monitor"; do
    [[ -z "$pid" ]] || { kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; }
  done
  pactl unload-module "$module" || :
}
trap cleanup EXIT
ulimit -c 0
nvidia-smi --query-gpu=timestamp,utilization.gpu,utilization.encoder,clocks.gr,memory.used --format=csv,noheader,nounits -lms 500 >"$dir/gpu.csv" 2>&1 9>&- &
monitor=$!
common=(flatpak run --unshare=network --socket=x11 --socket=pulseaudio --device=dri --filesystem=xdg-run/pipewire-0 --filesystem="$dir" --unset-env=LD_PRELOAD --unset-env=VK_INSTANCE_LAYERS --unset-env=VK_ADD_LAYER_PATH --unset-env=VK_LAYER_PATH --unset-env=OBS_VKCAPTURE --unset-env=APPBRIDGE_CAPTURE_SOCKET --unset-env=APPBRIDGE_PCM_BUS --env=APPBRIDGE_DISPLAY_AUDIO_SAMPLES="${APPBRIDGE_DISPLAY_AUDIO_SAMPLES:-256}" --env=APPBRIDGE_DISPLAY_GAP_CHALLENGE="${APPBRIDGE_DISPLAY_GAP_CHALLENGE:-}" --env=APPBRIDGE_DISPLAY_AUDIO_TRACE="${APPBRIDGE_DISPLAY_AUDIO_TRACE:-}" --env=DISABLE_OBS_VKCAPTURE=1 --env=PULSE_SINK="$sink" --env=APPBRIDGE_DISPLAY_AUDIO_DEVICE="$sink" --env=SDL_APP_ID=org.appbridge.Benchmark --env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json --command=sh org.freedesktop.Platform//26.08)
child='if [ -z "$APPBRIDGE_DISPLAY_AUDIO_TRACE" ]; then unset APPBRIDGE_DISPLAY_AUDIO_TRACE; fi; if [ -z "$APPBRIDGE_DISPLAY_GAP_CHALLENGE" ]; then unset APPBRIDGE_DISPLAY_GAP_CHALLENGE; fi; export SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=pulseaudio APPBRIDGE_DISPLAY_MARKERS=1 APPBRIDGE_DISPLAY_BENCHMARK=1 APPBRIDGE_TEST_MIXED_MARKERS=1 APPBRIDGE_ENCODED_MARKERS=1 APPBRIDGE_CALIBRATION_DELAY_MS=0; unset __EGL_VENDOR_LIBRARY_FILENAMES; export __NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia; export LD_LIBRARY_PATH="$1:${LD_LIBRARY_PATH:-}"; "$1/marker-fixture"; rc=$?; printf "%s\n" "$rc" > "$1/child-exit.txt"; exit "$rc"'
if [[ "$mode" == native ]]; then
  timeout -k 3 29 "${common[@]}" -c "$child" child "$dir" >"$dir/producer.log" 2>&1 9>&- &
else
  timeout -k 3 29 "${common[@]}" -c 'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend sdl --prefer-vk-device 1002:164e -w 1280 -h 720 -W 1280 -H 720 -r 144 -- sh -c "$2" child "$1"' compositor "$dir" "$child" >"$dir/producer.log" 2>&1 9>&- &
fi
producer=$!
rc=0
if [[ "$mode" == capture || "$mode" == record ]]; then
  node=
  for ((i=0;i<100;i++)); do
    node=$(sed -n 's/.*stream available on node ID: \([0-9]*\).*/\1/p' "$dir/producer.log" | tail -1)
    [[ -n "$node" ]] && break
    kill -0 "$producer" || break
    sleep .1
  done
  [[ -n "$node" ]]
  pw-cli info "$node" >"$dir/node.txt"
  serial=$(python3 -c 'import sys; from linux_virtual_display import node_serial; print(node_serial(open(sys.argv[1]).read()))' "$dir/node.txt")
  extra=()
  [[ "$mode" != record ]] || extra=(APPBRIDGE_DISPLAY_RECORDING="$dir/capture.mkv")
  env "${extra[@]}" PIPEWIRE_LATENCY=256/48000 APPBRIDGE_DISPLAY_MARKERS=1 APPBRIDGE_DISPLAY_BENCHMARK=1 timeout -k 3 24 "$dir/display-av-test" "$dir/appbridge-virtual-display.so" "$serial" "$PWD/.deps/prefix/lib/obs-plugins/linux-pipewire-audio.so" "$PWD/.deps/prefix/share/obs/obs-plugins/linux-pipewire-audio" "$sink" >"$dir/receiver.log" 2>&1 9>&- &
  receiver=$!
  set +e
  wait "$receiver"; rc=$?
  set -e
  receiver=
fi
set +e
wait "$producer"; pr=$?
set -e
producer=
kill "$monitor" 2>/dev/null || :
wait "$monitor" 2>/dev/null || :
monitor=
[[ -f "$dir/child-exit.txt" && $(cat "$dir/child-exit.txt") == 0 ]] || pr=125
printf '{"producer":%s,"receiver":%s}\n' "$pr" "$rc" >"$dir/exit.json"
if [[ "$mode" == record && -s "$dir/capture.mkv" ]]; then
  ffprobe -v error -show_streams -show_format -of json "$dir/capture.mkv" >"$dir/recording-probe.json"
fi
grep -E '^BENCH_(RENDERER|AUDIO_SAMPLES)' "$dir/producer.log" || :
if [[ -f "$dir/receiver.log" ]]; then grep -E 'DISPLAY_OBS |DISPLAY_AUDIO |DISPLAY_AUDIO_TRACE |RECORDING|OBS_BENCH|stats received=' "$dir/receiver.log" || :; fi
python3 adapters/linux-display/display_benchmark.py "$dir"
