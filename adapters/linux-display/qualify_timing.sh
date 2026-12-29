#!/usr/bin/env bash
# Synthetic event identity qualification only; no game or live OBS changes.
set -euo pipefail
cd "$(dirname "$0")/../.."
delay="${1:-0}"
[[ "$delay" == 0 || "$delay" == 80 || "$delay" == interleaved ]]
: "${DISPLAY:?Active X11 required}"
: "${XDG_RUNTIME_DIR:?Active PipeWire required}"
mkdir -p build
exec 9>build/display-timing.lock
flock -n 9
dir=$(mktemp -d "$PWD/build/display-timing-$delay.XXXXXX")
echo "EVIDENCE=$dir"
# A broken or mid-update host driver is not a capture regression.
python3 adapters/linux-display/gpu_preflight.py "$dir/gpu-preflight.json"
printf "%s\n" "$delay" >"$dir/requested-delay.txt"
printf "%s\n" "${PIPEWIRE_LATENCY:-default}" >"$dir/requested-pipewire-latency.txt"
printf "%s\n" "${APPBRIDGE_DISPLAY_FIXED_BUFFER_MS:-dynamic}" >"$dir/requested-buffering.txt"
printf "%s\n" "${APPBRIDGE_DISPLAY_VULKAN_POLLING:+polling}" >"$dir/requested-vulkan-polling.txt"
pw-metadata -n settings >"$dir/clock-before.txt"
module_path="${APPBRIDGE_DISPLAY_TEST_MODULE:-build/linux-display-obs/appbridge-virtual-display.so}"
cp build/display-av/marker-fixture build/libappbridge-sender.so "$dir/"
cp -- "${APPBRIDGE_DISPLAY_TEST_RECEIVER:-build/display-av/display-av-test}" "$dir/display-av-test"
cp -- "$module_path" "$dir/appbridge-virtual-display.so"
sha256sum "$dir/appbridge-virtual-display.so" | cut -d' ' -f1 >"$dir/module-sha256.txt"
sink="appbridge_play_view_timing_$$"
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description="$sink")
producer= receiver=
cleanup(){
  [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
  [[ -z "$producer" ]] || { kill "$producer" 2>/dev/null || :; wait "$producer" 2>/dev/null || :; }
  pactl unload-module "$module" || :
}
trap cleanup EXIT
ulimit -c 0
timeout -k 3 29 flatpak run --unshare=network --socket=x11 --socket=pulseaudio --device=dri --filesystem=xdg-run/pipewire-0 --filesystem="$dir" --unset-env=LD_PRELOAD --unset-env=VK_INSTANCE_LAYERS --unset-env=VK_ADD_LAYER_PATH --unset-env=VK_LAYER_PATH --unset-env=OBS_VKCAPTURE --unset-env=APPBRIDGE_CAPTURE_SOCKET --unset-env=APPBRIDGE_PCM_BUS --env=DISABLE_OBS_VKCAPTURE=1 --env=SDL_APP_ID=org.appbridge.TimingProbe --env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json --env=PULSE_SINK="$sink" --env=APPBRIDGE_DISPLAY_AUDIO_DEVICE="$sink" --command=sh org.freedesktop.Platform//26.08 -c 'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend sdl --prefer-vk-device 1002:164e -w 1280 -h 720 -W 1280 -H 720 -r 144 -- sh -c '"'"'export SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=pulseaudio APPBRIDGE_DISPLAY_MARKERS=1 APPBRIDGE_TEST_MIXED_MARKERS=1 APPBRIDGE_ENCODED_MARKERS=1; export APPBRIDGE_CALIBRATION_DELAY_MS="$2"; unset __EGL_VENDOR_LIBRARY_FILENAMES; export LD_LIBRARY_PATH="$1:${LD_LIBRARY_PATH:-}"; "$1/marker-fixture"; rc=$?; printf "%s\n" "$rc" > "$1/child-exit.txt"; exit "$rc"'"'"' child "$1" "$2"' compositor "$dir" "$delay" >"$dir/producer.log" 2>&1 9>&- &
producer=$!
node=
for ((i=0;i<100;i++)); do
  node=$(sed -n 's/.*stream available on node ID: \([0-9]*\).*/\1/p' "$dir/producer.log" | tail -1)
  [[ -n "$node" ]] && break
  kill -0 "$producer" || break
  sleep .1
done
rc=125
if [[ -n "$node" ]] && kill -0 "$producer" 2>/dev/null; then
  pw-cli info "$node" >"$dir/node.txt"
  serial=$(python3 -c 'import sys; from linux_virtual_display import node_serial; print(node_serial(open(sys.argv[1]).read()))' "$dir/node.txt")
  extra=()
  if [[ -n "${APPBRIDGE_TIMING_RECORD_DIRECTORY:-}" ]]; then
    record_dir=$(realpath "$APPBRIDGE_TIMING_RECORD_DIRECTORY")
    [[ -d "$record_dir" ]]
    recording="$record_dir/$(basename "$dir").mkv"
    [[ ! -e "$recording" ]]
    printf '%s\n' "$recording" >"$dir/recording-path.txt"
    ln -s /usr/bin/obs-ffmpeg-mux "$dir/obs-ffmpeg-mux"
    ln -s /usr/bin/obs-nvenc-test "$dir/obs-nvenc-test"
    extra=(APPBRIDGE_DISPLAY_BENCHMARK=1 APPBRIDGE_DISPLAY_RECORDING="$recording")
  fi
  env "${extra[@]}" APPBRIDGE_DISPLAY_MARKERS=1 timeout -k 3 23 "$dir/display-av-test" "$dir/appbridge-virtual-display.so" "$serial" "$PWD/.deps/prefix/lib/obs-plugins/linux-pipewire-audio.so" "$PWD/.deps/prefix/share/obs/obs-plugins/linux-pipewire-audio" "$sink" >"$dir/receiver.log" 2>&1 9>&- &
  receiver=$!
  sleep 4
  pactl -f json list sinks >"$dir/sinks.json"
  pactl -f json list sink-inputs >"$dir/sink-inputs.json"
  set +e
  wait "$receiver"; rc=$?
  set -e
  receiver=
fi
set +e
wait "$producer"; pr=$?
set -e
producer=
child=125
[[ ! -f "$dir/child-exit.txt" ]] || child=$(cat "$dir/child-exit.txt")
[[ "$child" == 0 ]] || pr="$child"
printf '{"producer":%s,"receiver":%s}\n' "$pr" "$rc" >"$dir/exit.json"
pw-metadata -n settings >"$dir/clock-after.txt"
grep -E 'SOURCE_EVENT|SOURCE_DELAY|PCM_RECOVERY' "$dir/producer.log" || :
grep -E 'DISPLAY_|AUDIO_BUFFER_CONFIG|ID_VIDEO|ID_AUDIO|stats received=|FRAME_TRACE_END' "$dir/receiver.log" || :
python3 adapters/linux-display/display_timing.py "$dir"
