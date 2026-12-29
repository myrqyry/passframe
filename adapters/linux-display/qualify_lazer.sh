#!/usr/bin/env bash
# Only the explicitly supplied original AppImage, fresh profile, offline, no input automation.
set -euo pipefail
cd "$(dirname "$0")/../.."
app=$(realpath "${1:?Pass original osu!lazer AppImage}")
[[ -f "$app" && -x "$app" ]]
: "${DISPLAY:?Active X11 session required}"
: "${XDG_RUNTIME_DIR:?Active PipeWire session required}"
! pgrep -x 'osu!' >/dev/null || { echo "Existing osu! is active; aborting" >&2; exit 2; }
mkdir -p build
exec 9>build/display-timing.lock
flock -n 9
dir=$(mktemp -d "$PWD/build/play-view-original-lazer.XXXXXX")
echo "EVIDENCE=$dir"
python3 adapters/linux-display/gpu_preflight.py "$dir/gpu-preflight.json"
pw-metadata -n settings >"$dir/clock-before.txt"
offset=$("$app" --appimage-offset)
[[ "$offset" =~ ^[0-9]+$ ]]
unsquashfs -processors 2 -quiet -no-progress -o "$offset" -d "$dir/app" "$app" >"$dir/extract.log" 2>&1
mkdir -p "$dir/profile"/{home,config,data/osu,cache}
sha256sum "$app" "$dir/app/usr/bin/osu.Framework.dll" >"$dir/original-hashes.txt"
cp build/linux-display-obs/display-obs-test "$dir/"
cp -- "${APPBRIDGE_DISPLAY_TEST_MODULE:-build/linux-display-obs/appbridge-virtual-display.so}" "$dir/appbridge-virtual-display.so"
sha256sum "$dir/appbridge-virtual-display.so" >"$dir/module-sha256.txt"
audio="${APPBRIDGE_DISPLAY_AUDIO:-0}"
[[ "$audio" == 0 || "$audio" == 1 ]]
record="${APPBRIDGE_DISPLAY_RECORD_GAME:-0}"
[[ "$record" == 0 || ( "$record" == 1 && "$audio" == 1 ) ]]
if [[ "$record" == 1 ]]; then
  ln -s /usr/bin/obs-ffmpeg-mux "$dir/obs-ffmpeg-mux"
  ln -s /usr/bin/obs-nvenc-test "$dir/obs-nvenc-test"
fi
if [[ "$audio" == 1 ]]; then
  cp build/display-av/display-av-test "$dir/"
fi
cat > "$dir/profile/data/osu/framework.ini" <<'CONFIG'
Renderer = Deferred_Vulkan
WindowMode = Windowed
WindowedSize = 1280x720
CONFIG
ulimit -c 0
sink="appbridge_play_view_$$"
module=$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgePlayViewTest)
producer= receiver=
cleanup() {
  if [[ -n "$receiver" ]]; then kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; fi
  if [[ -n "$producer" ]]; then kill "$producer" 2>/dev/null || :; wait "$producer" 2>/dev/null || :; fi
  pactl unload-module "$module" || :
}
trap cleanup EXIT
app_id="org.appbridge.OriginalLazerProbe.$(cat /proc/sys/kernel/random/uuid | tr -d -)"
timeout -k 3 40 flatpak run --unshare=network --socket=x11 --socket=pulseaudio --device=dri --filesystem=xdg-run/pipewire-0 --filesystem="$dir/profile" --filesystem="$dir/app:ro" --filesystem="$dir" --unset-env=LD_PRELOAD --unset-env=VK_INSTANCE_LAYERS --unset-env=VK_ADD_LAYER_PATH --unset-env=VK_LAYER_PATH --unset-env=OBS_VKCAPTURE --unset-env=APPBRIDGE_CAPTURE_SOCKET --env=DISABLE_OBS_VKCAPTURE=1 --env=SDL_APP_ID="$app_id" --env=SDL_VIDEO_X11_WMCLASS="$app_id" --env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json --env=PULSE_SINK="$sink" --command=sh org.freedesktop.Platform//26.08 -c 'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend sdl --prefer-vk-device 1002:164e -w 1280 -h 720 -W 1280 -H 720 -r 144 -o 144 -- sh -c '"'"'export HOME="$1/profile/home" XDG_CONFIG_HOME="$1/profile/config" XDG_DATA_HOME="$1/profile/data" XDG_CACHE_HOME="$1/profile/cache"; export SDL_VIDEODRIVER=x11 __NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only; timeout -k 2 28 "$1/app/AppRun"; rc=$?; printf "%s\n" "$rc" > "$1/child-exit.txt"; exit "$rc"'"'"' app "$1"' compositor "$dir" >"$dir/producer.log" 2>&1 &
producer=$!
node=
for ((i=0;i<100;i++)); do
  node=$(sed -n 's/.*stream available on node ID: \([0-9]*\).*/\1/p' "$dir/producer.log" | tail -1)
  [[ -n "$node" ]] && break
  kill -0 "$producer" || break
  sleep .1
done
sleep 7
wmctrl -lx > "$dir/windows.txt"
window=0
if [[ $(awk -v id="$app_id" '$3 == "gamescope-brokey." id && $5 == "osu!" {n++} END {print n+0}' "$dir/windows.txt") == 1 ]]; then window=1; fi
rc=125
if [[ -n "$node" ]] && kill -0 "$producer" 2>/dev/null; then
  pw-cli info "$node" > "$dir/node.txt"
  serial=$(python3 -c 'import sys; from linux_virtual_display import node_serial; print(node_serial(open(sys.argv[1]).read()))' "$dir/node.txt")
  set +e
  if [[ "$audio" == 1 ]]; then
    extra=()
    if [[ "$record" == 1 ]]; then extra=(APPBRIDGE_DISPLAY_BENCHMARK=1 APPBRIDGE_DISPLAY_RECORDING="$dir/capture.mkv"); fi
    env -u APPBRIDGE_DISPLAY_MARKERS -u APPBRIDGE_DISPLAY_FIXED_BUFFER_MS -u APPBRIDGE_DISPLAY_RECORDING -u APPBRIDGE_DISPLAY_BENCHMARK "${extra[@]}" timeout -k 3 19 "$dir/display-av-test" "$dir/appbridge-virtual-display.so" "$serial" "$PWD/.deps/prefix/lib/obs-plugins/linux-pipewire-audio.so" "$PWD/.deps/prefix/share/obs/obs-plugins/linux-pipewire-audio" "$sink" >"$dir/obs.log" 2>&1 &
    receiver=$!
    sleep 3
    pactl -f json list sinks >"$dir/sinks.json"
    pactl -f json list sink-inputs >"$dir/sink-inputs.json"
    wait "$receiver"; rc=$?
    receiver=
  else
    timeout -k 3 14 "$dir/display-obs-test" "$dir/appbridge-virtual-display.so" "$serial" --probe-vulkan >"$dir/obs.log" 2>&1
    rc=$?
  fi
  set -e
fi
set +e
wait "$producer"; pr=$?
set -e
producer=
pw-metadata -n settings >"$dir/clock-after.txt"
hashes=0
if sha256sum -c "$dir/original-hashes.txt" >"$dir/hash-check.txt"; then hashes=1; fi
printf 'OBS_EXIT=%s\nPRODUCER_EXIT=%s\nHASHES_PASS=%s\nWINDOW_PASS=%s\n' "$rc" "$pr" "$hashes" "$window" > "$dir/status.txt"
# Preserve downstream evidence even when the strict upstream gate fails.
result=0
python3 adapters/linux-display/qualify_lazer.py "$dir" || result=1
if [[ "$audio" == 1 ]]; then
  python3 adapters/linux-display/qualify_display_audio.py "$dir" "$sink" || result=1
fi
if [[ "$record" == 1 ]]; then
  OPENBLAS_NUM_THREADS=1 python3 adapters/linux-display/qualify_lazer_recording.py "$dir" || result=1
fi
exit "$result"
