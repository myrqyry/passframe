#!/usr/bin/env bash
# Private source recreation + deterministic pending native-fence retirement.
set -euo pipefail
cd "$(dirname "$0")/../.."
width=${1:-1280}
height=${2:-720}
cycles=${3:-4}
stage=${4:-native}
[[ "$stage" == native || "$stage" == vulkan ]]
[[ "$width" =~ ^[0-9]+$ && "$height" =~ ^[0-9]+$ && "$cycles" =~ ^[1-8]$ ]]
(( width >= 320 && width <= 1920 && height >= 180 && height <= 1080 ))
: "${DISPLAY:?Active X11 required}"
: "${XDG_RUNTIME_DIR:?Active PipeWire required}"
mkdir -p build
exec 9>build/display-timing.lock
flock -n 9
dir=$(mktemp -d "$PWD/build/display-lifecycle.XXXXXXXX")
echo "EVIDENCE=$dir"
python3 adapters/linux-display/gpu_preflight.py "$dir/gpu-preflight.json"
python3 adapters/linux-display/build_frame_trace.py "--$stage-drain" > "$dir/build.log" 2>&1
module_path=$(sed -n 's/^TRACE_MODULE=//p' "$dir/build.log")
[[ -f "$module_path" && -f "$(dirname "$(dirname "$module_path")")/$stage-drain-fixture.txt" ]]
cp -- "$module_path" "$dir/appbridge-virtual-display.so"
cp build/display-av/marker-fixture build/libappbridge-sender.so "$dir/"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I/usr/local/include/obs \
    adapters/linux-display/native_lifecycle_test.cpp -L/usr/local/lib -lobs -lX11 -pthread \
    -o "$dir/native-lifecycle-test"
sha256sum "$dir/appbridge-virtual-display.so" > "$dir/module-sha256.txt"
sink="appbridge_play_view_lifecycle_$$"
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description="$sink")
producer= receiver=
cleanup(){
  [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
  [[ -z "$producer" ]] || { kill "$producer" 2>/dev/null || :; wait "$producer" 2>/dev/null || :; }
  pactl unload-module "$module" || :
}
trap cleanup EXIT
ulimit -c 0
timeout -k 3 29 flatpak run --unshare=network --socket=x11 --socket=pulseaudio --device=dri --filesystem=xdg-run/pipewire-0 --filesystem="$dir" --unset-env=LD_PRELOAD --unset-env=VK_INSTANCE_LAYERS --unset-env=VK_ADD_LAYER_PATH --unset-env=VK_LAYER_PATH --unset-env=OBS_VKCAPTURE --unset-env=APPBRIDGE_CAPTURE_SOCKET --unset-env=APPBRIDGE_PCM_BUS --env=DISABLE_OBS_VKCAPTURE=1 --env=SDL_APP_ID=org.appbridge.TimingProbe --env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json --env=PULSE_SINK="$sink" --env=APPBRIDGE_DISPLAY_AUDIO_DEVICE="$sink" --command=sh org.freedesktop.Platform//26.08 -c 'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend sdl --prefer-vk-device 1002:164e -w "$3" -h "$4" -W "$3" -H "$4" -r 144 -- sh -c '"'"'export SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=pulseaudio APPBRIDGE_DISPLAY_MARKERS=1 APPBRIDGE_TEST_MIXED_MARKERS=1 APPBRIDGE_ENCODED_MARKERS=1; export APPBRIDGE_CALIBRATION_DELAY_MS="$2"; unset __EGL_VENDOR_LIBRARY_FILENAMES; export LD_LIBRARY_PATH="$1:${LD_LIBRARY_PATH:-}"; "$1/marker-fixture"; rc=$?; printf "%s\n" "$rc" > "$1/child-exit.txt"; exit "$rc"'"'"' child "$1" "$2"' compositor "$dir" 0 "$width" "$height" >"$dir/producer.log" 2>&1 9>&- &
producer=$!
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
timeout -k 3 18 "$dir/native-lifecycle-test" "$dir/appbridge-virtual-display.so" "$serial" "$width" "$height" "$cycles" >"$dir/receiver.log" 2>&1 9>&- &
receiver=$!
set +e
wait "$receiver"; rc=$?
receiver=
wait "$producer"; pr=$?
producer=
set -e
printf 'OBS_EXIT=%s\nPRODUCER_EXIT=%s\n' "$rc" "$pr" | tee "$dir/status.txt"
grep -E 'LIFECYCLE_|NATIVE_DRAIN_|VULKAN_DRAIN_|Vulkan (output|command|worker|hints)|native fences armed|stats received|FAIL' "$dir/receiver.log" || :
[[ "$rc" == 0 && "$pr" == 0 && "$(cat "$dir/child-exit.txt")" == 0 ]]
python3 adapters/linux-display/native_lifecycle_report.py "$dir/receiver.log" "$width" "$height" "$cycles" --stage "$stage" | tee "$dir/lifecycle.json"
