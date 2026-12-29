#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-stop}" in stop|destroy|repeat|lost|dock) ;; *) exit 2;; esac
mkdir -p build
d=$(mktemp -d "$PWD/build/mutter-source.XXXXXX")
echo "EVIDENCE=$d"
mkdir -m 700 "$d"/{runtime,home,config,cache,data}
export PROBE_DIR="$d" HOST_RUNTIME="$XDG_RUNTIME_DIR" HOST_DISPLAY="${DISPLAY:-}" HOST_XAUTHORITY="${XAUTHORITY:-$HOME/.Xauthority}"
export MUTTER_SOURCE_BUILD="$PWD/build/mutter-source" MUTTER_SOURCE_CASE="${1:-stop}" PROBE_SCRIPT="$PWD/adapters/mutter/source_session_test.py"
set +e
timeout -k 4 60 dbus-run-session -- bash -c '
 set -eu
 ulimit -c 0
 export HOME="$PROBE_DIR/home" XDG_RUNTIME_DIR="$PROBE_DIR/runtime" XDG_CONFIG_HOME="$PROBE_DIR/config" XDG_CACHE_HOME="$PROBE_DIR/cache" XDG_DATA_HOME="$PROBE_DIR/data" GSETTINGS_BACKEND=memory GIO_USE_VFS=local PIPEWIRE_RUNTIME_DIR="$HOST_RUNTIME" XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=GNOME
 unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER WAYLAND_SOCKET
 gnome-shell --headless --wayland --no-x11 --sm-disable --virtual-monitor 800x600@60 --wayland-display appbridge-mutter >"$PROBE_DIR/shell.log" 2>&1 &
 p=$!
 export MUTTER_TEST_SHELL_PID="$p"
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
tail -25 "$d/source.log"
[[ "$rc" == 0 ]]
grep -q '^SOURCE_SESSION_RETIRED_PASS' "$d/capture.log"
touch "$d/PASS"
