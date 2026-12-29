#!/usr/bin/env bash
# Matched two independent FrameCapture instances, private producer and receiver.
set -euo pipefail
cd "$(dirname "$0")/../.."
peer=$(realpath "${1:?Pass local peer checkout}")
shift
modes=("$@")
if (( ${#modes[@]} == 0 )); then modes=(fallback shared shared fallback); fi
for mode in "${modes[@]}"; do [[ "$mode" == shared || "$mode" == fallback ]]; done
cmp adapters/linux-display/gpu_frame_v1.h "$peer/src/gpu_frame_v1.h"
q=$(mktemp -d "$PWD/build/gpu-fanout.XXXXXX")
echo "SUITE=$q"
python3 adapters/linux-display/build_frame_trace.py --gpu-fanout > "$q/build.log" 2>&1
m=$(sed -n 's/^TRACE_MODULE=//p' "$q/build.log")
[[ -f "$m" && -f "$(dirname "$(dirname "$m")")/gpu-fanout-fixture.txt" ]]
consumer="$peer/src/frame-capture.cpp"
if [[ "${APPBRIDGE_PROFILE_FRAMEBRIDGE:-0}" == 1 ]]; then
    python3 adapters/linux-display/profile_framebridge.py "$consumer" "$q/frame-capture-profile.cpp"
    consumer="$q/frame-capture-profile.cpp"
fi
c++ -std=c++17 -O2 -Wall -Wextra -Werror -DAPPBRIDGE_TEST_FRAMEBRIDGE \
    -I/usr/local/include/obs -Iinclude -I"$peer/src" \
    adapters/linux-display/display_av_test.cpp "$consumer" \
    -L/usr/local/lib -lobs -lX11 -pthread -o "$q/display-av-test"
sha256sum "$m" "$q/display-av-test" > "$q/binaries.sha256"
i=0
for mode in "${modes[@]}"; do
    i=$((i+1))
    APPBRIDGE_TEST_GPU_FANOUT="$mode" APPBRIDGE_DISPLAY_TEST_MODULE="$m" \
        APPBRIDGE_DISPLAY_TEST_RECEIVER="$q/display-av-test" PIPEWIRE_LATENCY=256/48000 \
        bash adapters/linux-display/qualify_timing.sh 0 > "$q/$i-$mode.log" 2>&1
    dir=$(sed -n 's/^EVIDENCE=//p' "$q/$i-$mode.log" | head -1)
    echo "EVIDENCE=$dir"
    python3 adapters/linux-display/gpu_fanout_report.py "$dir"
    python3 adapters/linux-display/producer_fence_report.py "$dir/receiver.log"
    if [[ -n "${APPBRIDGE_PROFILE_READERS:-}" ]]; then
        grep -E '^GPU_FANOUT_READERS a=[0-9]+ b=[0-9]+ invalid=0 wall_ns=[0-9]+$' "$dir/receiver.log"
    fi
    if [[ "${APPBRIDGE_PROFILE_FRAMEBRIDGE:-0}" == 1 ]]; then
        python3 adapters/linux-display/framebridge_profile_report.py "$dir"
    fi
done
