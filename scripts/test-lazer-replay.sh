#!/usr/bin/env bash
# Real offline ruleset replay, exact installed gameplay assemblies, separate test profile.
set -euo pipefail
cd "$(dirname "$0")/.."
w=$(realpath "${1:?Pass existing build/coop-lazer.* fixture}")
framework=$(realpath "${2:?Pass pinned source-built framework DLL}")
mode="${3:-standard}"
capture="${4:-on}"
pattern="${5:-basic}"
[[ "$pattern" == basic || "$pattern" == dense ]]
[[ "$capture" == on || "$capture" == off ]]
if [[ "${APPBRIDGE_TEST_VISUAL_TRACE:-}" == 1 ]]; then
    [[ "$mode" == standard && "$capture" == on && "$pattern" == dense && "${APPBRIDGE_TEST_AUDIO_TRACE:-}" == 1 ]] || {
        echo "Visual qualification requires traced dense Standard capture" >&2; exit 2;
    }
fi
case "$mode" in standard) modeid=0;; taiko) modeid=1;; catch) modeid=2;; mania) modeid=3;; *) exit 2;; esac
[[ "$w" == "$PWD"/build/coop-lazer.* && -f "$framework" ]]
for part in app app/usr app/usr/bin home config data data/osu cache; do
    [[ -d "$w/$part" && "$(realpath "$w/$part")" == "$w/$part" ]]
done
dll="$w/app/usr/bin/osu.Framework.dll"
config="$w/data/osu/framework.ini"
probe="$w/app/usr/bin/AppBridge.GameplayProbe.dll"
[[ ! -e "$probe" && ! -L "$probe" ]]
[[ -f "$dll" && ! -L "$dll" && -f "$config" && ! -L "$config" ]]
exec 9>build/frame-test.lock
flock -n 9 || { echo "Replay fixture lock is held" >&2; exit 2; }
! pgrep -x 'osu!' >/dev/null
[[ ! -e /tmp/.X483-lock && ! -e /tmp/.X11-unix/X483 ]]
if ss -xl | grep -F '/tmp/.X11-unix/X483' >/dev/null; then exit 2; fi
runtime=$(mktemp -d /tmp/apb-combined.XXXXXX)
out=$(mktemp -d "$PWD/build/lazer-replay-$mode-$capture.XXXXXX")
echo "Evidence: $out"
module= receiver= collector= game=
ulimit -c 0
cleanup() {
 [[ -z "$game" ]] || { wait "$game" 2>/dev/null || :; }
 [[ -z "$receiver" ]] || { kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :; }
 [[ -z "$collector" ]] || { kill "$collector" 2>/dev/null || :; wait "$collector" 2>/dev/null || :; }
 [[ -z "$module" ]] || pactl unload-module "$module" || :
 if [[ -f "$runtime/original.dll" ]]; then cp "$runtime/original.dll" "$dll"; fi
 rm -f "$probe"
 rm -f "$runtime"/{original.dll,framework.ini,capture.sock,appbridge-frame-v1.sock,appbridge-music.sock,appbridge-music.sock.lock,appbridge-effects.sock,appbridge-effects.sock.lock}
 rmdir "$runtime"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp "$dll" "$runtime/original.dll"
cp "$framework" "$dll"
mkdir -p "$out/profile"/{home,config,data/osu,cache}
cp "$config" "$out/profile/data/osu/framework.ini"
sed -i 's/^Renderer = .*/Renderer = Deferred_Vulkan/;s/^WindowMode = .*/WindowMode = Windowed/;s/^WindowedSize = .*/WindowedSize = 960x540/' "$out/profile/data/osu/framework.ini"
cp "$w/data/osu/game.ini" "$out/profile/data/osu/game.ini"
sed -i 's/^ShowFirstRunSetup = .*/ShowFirstRunSetup = False/' "$out/profile/data/osu/game.ini"
export APPBRIDGE_DOTNET="$HOME/.dotnet/dotnet"
python3 tests/lazer-gameplay/fixtures.py "$out/fixture" --mode "$mode" --pattern "$pattern"
"$APPBRIDGE_DOTNET" build tests/lazer-gameplay/GameplayProbe.csproj -p:GameBin="$w/app/usr/bin" -o "$PWD/build/gameplay-harness" -p:BaseIntermediateOutputPath="$PWD/build/gameplay-obj/" --disable-build-servers -p:UseSharedCompilation=false -v:q 9>&-
cp "$PWD/build/gameplay-harness/AppBridge.GameplayProbe.dll" "$probe"
export APPBRIDGE_BENCH_CAPTURE="$capture"
export APPBRIDGE_ROOT="$PWD" APPBRIDGE_TEST_WORK="$w" APPBRIDGE_TEST_RUNTIME="$runtime" APPBRIDGE_TEST_OUT="$out"
export APPBRIDGE_CAPTURE_SOCKET="$runtime/capture.sock" PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
sink="appbridge_combined_$$"
module=$(pactl load-module module-null-sink sink_name="$sink")
export PULSE_SINK="$sink"
if [[ "$capture" == on ]]; then
XDG_RUNTIME_DIR="$runtime" APPBRIDGE_GAMEPLAY_TRACE=1 APPBRIDGE_TEST_SECONDS=45 build/capture-test "$PWD/.deps/private-prefix" --cooperative appbridge-lazer osu! >"$out/receiver.log" 2>&1 9>&- & receiver=$!
else
    : >"$out/receiver.log"
fi
XDG_RUNTIME_DIR="$runtime" python3 telemetry.py frames --seconds 49 --raw "$out/frames.aft" >"$out/frames.json" 9>&- & collector=$!
for i in $(seq 1 120); do
 [[ -S "$runtime/appbridge-frame-v1.sock" ]] && { [[ "$capture" == off ]] || [[ -S "$runtime/capture.sock" && -S "$runtime/appbridge-music.sock" && -S "$runtime/appbridge-effects.sock" ]]; } && break
 [[ -z "$receiver" ]] || kill -0 "$receiver"; kill -0 "$collector"; sleep .05
done
[[ -S "$runtime/appbridge-frame-v1.sock" ]]
if [[ "$capture" == on ]]; then [[ -S "$runtime/capture.sock" && -S "$runtime/appbridge-music.sock" && -S "$runtime/appbridge-effects.sock" ]]; fi
unshare -Urn bash -eu -c '
 w="$APPBRIDGE_TEST_WORK"; root="$APPBRIDGE_ROOT"
 export DISPLAY=:483 XDG_RUNTIME_DIR="$APPBRIDGE_TEST_RUNTIME"
 unset XAUTHORITY
 Xvfb :483 -screen 0 1366x768x24 -nolisten tcp >"$APPBRIDGE_TEST_OUT/xvfb.log" 2>&1 & xv=$!
 trap '"'"'kill "$xv" 2>/dev/null || :; wait "$xv" 2>/dev/null || :'"'"' EXIT
 for i in $(seq 1 100); do kill -0 "$xv"; xdpyinfo >/dev/null 2>&1 && break; sleep .05; done
 kill -0 "$xv"; xdpyinfo >/dev/null
 profile="$APPBRIDGE_TEST_OUT/profile"
 export HOME="$profile/home" XDG_CONFIG_HOME="$profile/config" XDG_DATA_HOME="$profile/data" XDG_CACHE_HOME="$profile/cache"
 export APPBRIDGE_FRAME_TIMING=1
 unset APPBRIDGE_BASS_MIXERS
 launcher=()
 if [[ "$APPBRIDGE_BENCH_CAPTURE" == on ]]; then
     export APPBRIDGE_BASS_MIXERS="TrackMixer=music;SampleMixer=effects"
     launcher=("$root/appbridge.py" --prefix "$root/.deps/private-prefix" launch --backend vulkan --arch 64 --name appbridge-lazer --socket "$APPBRIDGE_CAPTURE_SOCKET" --)
 else
     unset OBS_VKCAPTURE VK_INSTANCE_LAYERS VK_ADD_LAYER_PATH APPBRIDGE_CAPTURE_SOCKET
     export DISABLE_OBS_VKCAPTURE=1
 fi
 export APPBRIDGE_OFFLINE_GAMEPLAY=1
 export LD_LIBRARY_PATH="$w/app/usr/bin:$root/build:${LD_LIBRARY_PATH:-}"
 timeout --signal=TERM --kill-after=3s 47s "${launcher[@]}" "$APPBRIDGE_DOTNET" exec --runtimeconfig "$root/build/gameplay-harness/AppBridge.GameplayProbe.runtimeconfig.json" --depsfile "$w/app/usr/bin/osu!.deps.json" "$w/app/usr/bin/AppBridge.GameplayProbe.dll" "$APPBRIDGE_TEST_OUT/fixture/probe.osz" "$APPBRIDGE_TEST_OUT/fixture/probe.osr"
' >"$out/game.log" 2>&1 9>&- & game=$!
set +e
rr=0
if [[ -n "$receiver" ]]; then wait "$receiver"; rr=$?;receiver=; fi
wait "$collector"; cr=$?;collector=
wait "$game"; gr=$?;game=
set -e
echo "receiver=$rr collector=$cr game=$gr"
if [[ "$capture" == on ]]; then grep -E 'adapter|CAPTURE|VIDEO|COOPERATIVE|dmabuf|Client' "$out/receiver.log"; fi
cat "$out/frames.json"
[[ "$rr" == 0 && "$cr" == 0 && ( "$gr" == 0 || "$gr" == 124 ) ]]
flags=()
if [[ "$capture" == off ]]; then flags+=(--capture-off); fi
python3 gameplay_evidence.py "$out/game.log" "$out/receiver.log" --frames "$out/frames.aft" --mode "$modeid" --pattern "$pattern" "${flags[@]}" | tee "$out/gameplay.json"
