#!/usr/bin/env bash
# Isolated compositor/bus/settings only, no live desktop configuration calls.
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-cpu}"
[[ "$mode" == cpu || "$mode" == dmabuf || "$mode" == obs || "$mode" == obs-static ]] && [[ $# -le 1 ]]
mkdir -p build
d=$(mktemp -d "$PWD/build/mutter-qualification.XXXXXX")
echo "EVIDENCE=$d"
mkdir -m 700 "$d"/{runtime,home,config,cache,data}
if [[ "$mode" == obs || "$mode" == obs-static ]]; then
 c++ -std=c++17 -O2 -Wall -Wextra -Werror -DAPPBRIDGE_OBS_IMPORT -I/usr/local/include/obs $(pkg-config --cflags libpipewire-0.3 libdrm) adapters/mutter/dmabuf_probe.cpp $(pkg-config --libs libpipewire-0.3) -L/usr/local/lib -lobs -lX11 -lGL -pthread -o "$d/dmabuf-probe"
elif [[ "$mode" == dmabuf ]]; then
 c++ -std=c++17 -O2 -Wall -Wextra -Werror $(pkg-config --cflags libpipewire-0.3) adapters/mutter/dmabuf_probe.cpp $(pkg-config --libs libpipewire-0.3) -o "$d/dmabuf-probe"
fi
export HOST_DISPLAY="${DISPLAY:-}" HOST_XAUTHORITY="${XAUTHORITY:-$HOME/.Xauthority}"
export PROBE_DIR="$d" HOST_RUNTIME="$XDG_RUNTIME_DIR" APPBRIDGE_MUTTER_MODE="$mode" PROBE_SCRIPT="$PWD/adapters/mutter/probe.py"
set +e
timeout -k 4 45 dbus-run-session -- bash -c '
 set -eu
 export HOME="$PROBE_DIR/home" XDG_RUNTIME_DIR="$PROBE_DIR/runtime" XDG_CONFIG_HOME="$PROBE_DIR/config" XDG_CACHE_HOME="$PROBE_DIR/cache" XDG_DATA_HOME="$PROBE_DIR/data" GSETTINGS_BACKEND=memory GIO_USE_VFS=local PIPEWIRE_RUNTIME_DIR="$HOST_RUNTIME" XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=GNOME
 unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER WAYLAND_SOCKET
 gnome-shell --headless --wayland --no-x11 --sm-disable --virtual-monitor 800x600@60 --wayland-display appbridge-mutter >"$PROBE_DIR/shell.log" 2>&1 &
 p=$!
 trap "kill -TERM $p 2>/dev/null || :; wait $p 2>/dev/null || :" EXIT
 for i in $(seq 1 100); do
  kill -0 "$p"
  if gdbus introspect --session --dest org.gnome.Mutter.ScreenCast --object-path /org/gnome/Mutter/ScreenCast >"$PROBE_DIR/screencast.txt" 2>/dev/null; then break; fi
  sleep .1
 done
 export WAYLAND_DISPLAY=appbridge-mutter
 /usr/bin/python3 "$PROBE_SCRIPT" >"$PROBE_DIR/capture.log" 2>&1
' >"$d/runner.log" 2>&1
rc=$?
set -e
cat "$d/capture.log"
if [[ -f "$d/dmabuf.log" ]]; then cat "$d/dmabuf.log"; fi
[[ "$rc" == 0 ]]
if [[ "$mode" == obs-static ]]; then
 grep -q '^MUTTER_STATIC_REJECTED' "$d/capture.log"
 ! grep -q '^MUTTER_VIRTUAL_PASS' "$d/capture.log"
else
 grep -q '^MUTTER_VIRTUAL_PASS' "$d/capture.log"
fi
touch "$d/PASS"
