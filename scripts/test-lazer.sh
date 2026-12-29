#!/usr/bin/env bash
# Isolated, logged-out compatibility test; no changes to the installed client or profile.
set -euo pipefail
cd "$(dirname "$0")/.."
app="$(realpath "${1:?Pass the osu!lazer AppImage}")"
backend="${2:-gl}"
[[ -x "$app" ]] || exit 2
if pgrep -x 'osu!' >/dev/null; then echo "Close the existing osu! instance before the test" >&2; exit 2; fi
if ss -xl | grep -qF '/com/obsproject/vkcapture'; then echo "Another GPU capture receiver is active" >&2; exit 2; fi
cmake --build build -j2
profile="$(mktemp -d "$PWD/build/lazer-profile.XXXXXX")"
sink="appbridge_lazer_$$"
module="$(pactl load-module module-null-sink sink_name="$sink" sink_properties=device.description=AppBridgeLazerTest)"
receiver= game=
cleanup() {
    if [[ -n "$game" ]]; then kill "$game" 2>/dev/null || :; wait "$game" 2>/dev/null || :; fi
    if [[ -n "$receiver" ]]; then kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; fi
    pactl unload-module "$module" || :
    echo "Isolated profile retained: $profile"
}
trap cleanup EXIT
build/capture-test "$PWD/.deps/prefix" --application 'osu!' 'osu!' >build/lazer-receiver.log 2>&1 & receiver=$!
sleep 1
mkdir -p "$profile"/{home,config,data,cache}
HOME="$profile/home" XDG_CONFIG_HOME="$profile/config" XDG_DATA_HOME="$profile/data" XDG_CACHE_HOME="$profile/cache" PULSE_SINK="$sink" timeout --signal=TERM --kill-after=3s 25s ./appbridge.py launch --backend "$backend" -- "$app" >build/lazer-game.log 2>&1 & game=$!
set +e
wait "$receiver"; ret=$?; receiver=
set -e
tail -35 build/lazer-receiver.log
tail -25 build/lazer-game.log
exit "$ret"
