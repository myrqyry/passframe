#!/usr/bin/env bash
# Both real source-adjacent filter orders, with ordinary downstream FrameCapture.
set -euo pipefail
cd "$(dirname "$0")/../.."
peer=$(realpath "${1:?FrameBridge checkout}")
sight=$(realpath "${2:?Sight checkout}")
hyper=$(realpath "${3:?HyperShader checkout}")
h=$(realpath "${4:?Built HyperShader module}")
s="$sight/build-verified/live-latent-lab-sight.so"
shift 4
orders=("$@")
if (( ${#orders[@]} == 0 )); then orders=(sight-first hyper-first); fi
for order in "${orders[@]}"; do [[ "$order" == sight-first || "$order" == hyper-first ]]; done
cmp adapters/linux-display/gpu_frame_v1.h "$peer/src/gpu_frame_v1.h"
cmp adapters/linux-display/gpu_frame_v1.h "$hyper/src/interop/gpu_frame_v1.h"
cmp adapters/linux-display/gpu_frame_v1.h "$sight/src/common/interop/gpu_frame_v1.h"
q=$(mktemp -d "$PWD/build/gpu-chain.XXXXXX")
echo "SUITE=$q"
python3 adapters/linux-display/build_frame_trace.py --gpu-exchange-test > "$q/build.log" 2>&1
m=$(sed -n 's/^TRACE_MODULE=//p' "$q/build.log")
[[ -f "$m" && -f "$(dirname "$(dirname "$m")")/gpu-exchange-fixture.txt" ]]
sha256sum "$m" "$h" "$s" > "$q/modules.sha256"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -DAPPBRIDGE_TEST_FRAMEBRIDGE \
    -I/usr/local/include/obs -Iinclude -I"$peer/src" \
    adapters/linux-display/display_av_test.cpp "$peer/src/frame-capture.cpp" \
    -L/usr/local/lib -lobs -lX11 -pthread -o "$q/display-av-test"
for order in "${orders[@]}"; do
    mkdir "$q/$order-config"
    env -u LD_PRELOAD LD_LIBRARY_PATH="$sight/build-verified/semantic-test-runtime:$HOME/.config/obs-studio/plugins/hypershader/bin/64bit" \
        APPBRIDGE_TEST_MODULE_CONFIG="$q/$order-config" APPBRIDGE_TEST_HYPER_MODULE="$h" \
        APPBRIDGE_TEST_HYPER_DATA="$hyper/data" APPBRIDGE_TEST_HYPER_SHADER="$hyper/data/shaders/tests/gpu_frame_graph.effect" \
        APPBRIDGE_TEST_SIGHT_MODULE="$s" APPBRIDGE_TEST_SIGHT_DATA="$sight/data" \
        APPBRIDGE_TEST_GPU_CHAIN="$order" APPBRIDGE_DISPLAY_TEST_MODULE="$m" \
        APPBRIDGE_DISPLAY_TEST_RECEIVER="$q/display-av-test" PIPEWIRE_LATENCY=256/48000 \
        bash adapters/linux-display/qualify_timing.sh 0 > "$q/$order.log" 2>&1
    dir=$(sed -n 's/^EVIDENCE=//p' "$q/$order.log" | head -1)
    echo "EVIDENCE=$dir"
    python3 adapters/linux-display/gpu_chain_report.py "$dir" "$order"
    python3 adapters/linux-display/producer_fence_report.py "$dir/receiver.log"
    if [[ -n "${APPBRIDGE_TIMING_RECORD_DIRECTORY:-}" ]]; then
        python3 adapters/linux-display/gpu_chain_recording.py "$dir" "$(cat "$dir/recording-path.txt")" "$order"
    fi
done
