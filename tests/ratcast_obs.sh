#!/usr/bin/env bash
set -euo pipefail
work=$(mktemp -d "$PWD/ratcast-obs.XXXXXX")
trap 'rm -f "$work/input.ts" "$work/playout.log"; rmdir "$work"' EXIT
"$3" -nostdin -v error -f lavfi -i testsrc2=size=320x180:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 3 -threads 1 -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac -f mpegts "$work/input.ts"
if [[ ${5:-buffered} == gpu-reconnect ]]; then
    "$1" "$2" "$work/input.ts" gpu-reconnect 2>&1 | tee "$work/playout.log"
    grep 'RATCAST_GPU_RECONNECT' "$work/playout.log"
    grep 'RATCAST_RECONNECT subscribed_ms=' "$work/playout.log"
    grep 'no_redial_after_disable=1' "$work/playout.log"
    grep -E 'NVDEC decoded frames=90 host_transfers=0' "$work/playout.log"
    grep -E 'GPU playout .*published=90 ' "$work/playout.log"
elif [[ ${5:-buffered} == gpu ]]; then
    "$1" "$2" "$work/input.ts" gpu 2>&1 | tee "$work/playout.log"
    grep 'RATCAST_CANCEL restarted' "$work/playout.log"
    grep 'RATCAST_GPU_VISITOR' "$work/playout.log"
    grep -E 'NVDEC decoded frames=90 host_transfers=0' "$work/playout.log"
    grep -E 'GPU playout .*published=90 ' "$work/playout.log"
elif [[ ${5:-buffered} == gap ]]; then
    LIBGL_ALWAYS_SOFTWARE=1 "$4" -a "$1" "$2" "$work/input.ts" gap 2>&1 | tee "$work/playout.log"
    omitted=$(sed -n 's/^RATCAST_GAP omitted=\([0-9]*\) .*/\1/p' "$work/playout.log")
    [[ "$omitted" =~ ^[0-9]+$ ]]
    grep -E "media sequence gap: expected=$omitted received=$((omitted+1)); discarded session" "$work/playout.log"
    grep 'RATCAST_GAP omitted=' "$work/playout.log"
    grep 'RATCAST_RECONNECT subscribed_ms=' "$work/playout.log"
elif [[ ${5:-buffered} == reconnect ]]; then
    LIBGL_ALWAYS_SOFTWARE=1 "$4" -a "$1" "$2" "$work/input.ts" reconnect 2>&1 | tee "$work/playout.log"
    grep 'RATCAST_RECONNECT subscribed_ms=' "$work/playout.log"
elif [[ ${5:-buffered} == cancel ]]; then
    LIBGL_ALWAYS_SOFTWARE=1 "$4" -a "$1" "$2" "$work/input.ts" cancel 2>&1 | tee "$work/playout.log"
    grep -E 'playout cancelled .*pending_video=[1-8] .*blocked=[1-9][0-9]*' "$work/playout.log"
    grep 'RATCAST_CANCEL restarted' "$work/playout.log"
elif [[ ${5:-buffered} == scheduled ]]; then
    LIBGL_ALWAYS_SOFTWARE=1 "$4" -a "$1" "$2" "$work/input.ts" scheduled 2>&1 | tee "$work/playout.log"
    grep -E 'playout drained video=90 audio=1[34][0-9] ' "$work/playout.log"
else
    LIBGL_ALWAYS_SOFTWARE=1 "$4" -a "$1" "$2" "$work/input.ts"
fi
