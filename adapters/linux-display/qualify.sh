#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
root=$PWD
branch=${APPBRIDGE_FLATPAK_BRANCH:-26.08}
probe=${APPBRIDGE_DISPLAY_PROBE:---probe-linear}
[[ "$probe" == --probe-linear || "$probe" == --probe-vulkan ]] || exit 2
[[ "$branch" =~ ^[0-9]+\.[0-9]+$ ]] || exit 2
: "${DISPLAY:?Run from an active X11 desktop}"
: "${XDG_RUNTIME_DIR:?PipeWire runtime directory required}"
mkdir -p build
dir=$(mktemp -d "$root/build/linux-display-obs-run.XXXXXX")
echo "EVIDENCE=$dir"
cp "$(command -v vkcube)" "$dir/vkcube"
timeout -k 3 26 flatpak run --device=dri --filesystem=xdg-run/pipewire-0 --filesystem="$dir:ro" --unset-env=LD_PRELOAD --unset-env=VK_INSTANCE_LAYERS --unset-env=VK_ADD_LAYER_PATH --unset-env=VK_LAYER_PATH --unset-env=OBS_VKCAPTURE --unset-env=APPBRIDGE_CAPTURE_SOCKET --env=DISABLE_OBS_VKCAPTURE=1 --command=sh "org.freedesktop.Platform//$branch" -c 'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend headless -w 1280 -h 720 -W 1280 -H 720 -r 144 -- "$1/vkcube" --width 1280 --height 720 --c 2100' compositor "$dir" >"$dir/producer.log" 2>&1 &
producer=$!
trap 'kill "$producer" 2>/dev/null || :; wait "$producer" 2>/dev/null || :' EXIT
node=
for ((i=0;i<120;i++)); do
    node=$(sed -n 's/.*stream available on node ID: \([0-9]*\).*/\1/p' "$dir/producer.log" | tail -1)
    [[ -n "$node" ]] && break
    kill -0 "$producer" || break
    sleep .1
done
[[ -n "$node" ]] || { tail -25 "$dir/producer.log"; exit 1; }
pw-cli info "$node" >"$dir/node.txt"
serial=$(python3 -c 'import sys; from linux_virtual_display import node_serial; print(node_serial(open(sys.argv[1]).read()))' "$dir/node.txt")
set +e
timeout -k 3 14 build/linux-display-obs/display-obs-test "$root/build/linux-display-obs/appbridge-virtual-display.so" "$serial" "$probe" >"$dir/obs.log" 2>&1
rc=$?
wait "$producer"
pr=$?
set -e
printf 'OBS_EXIT=%s\nPRODUCER_EXIT=%s\n' "$rc" "$pr" | tee "$dir/status.txt"
tail -35 "$dir/obs.log"
tail -5 "$dir/producer.log"
# The conversion route must prove it actually returned the input lease
# before GL completion, not merely show nonblack output.
if [[ "$probe" == --probe-vulkan ]]; then
    python3 - "$dir/obs.log" <<'PYTHON'
import re, sys
log = open(sys.argv[1]).read()
matches = re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)", log)
if len(matches) != 1:
    raise SystemExit("Missing or ambiguous Vulkan lease diagnostics")
received, dropped, rejected, submitted, published, removed, returned = map(int, matches[0])
if not (submitted > 0 and published > 0 and rejected == 0 and returned == submitted):
    raise SystemExit("Vulkan conversion/early-return gate failed")
print(f"VULKAN_LEASE_GATE PASS returned={returned} published={published}")
PYTHON
fi
[[ "$rc" == 0 && "$pr" == 0 ]]
