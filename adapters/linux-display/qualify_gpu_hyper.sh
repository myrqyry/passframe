#!/usr/bin/env bash
# Real AppBridge + loaded HyperShader graph + FrameCapture; private receiver only.
set -euo pipefail
cd "$(dirname "$0")/../.."
peer=$(realpath "${1:?FrameBridge checkout}")
hyper=$(realpath "${2:?HyperShader checkout}")
h=$(realpath "${3:?Built HyperShader module}")
cmp adapters/linux-display/gpu_frame_v1.h "$peer/src/gpu_frame_v1.h"
cmp adapters/linux-display/gpu_frame_v1.h "$hyper/src/interop/gpu_frame_v1.h"
q=$(mktemp -d "$PWD/build/gpu-hyper-pair.XXXXXX")
echo "SUITE=$q"
mkdir "$q/module-config"
python3 adapters/linux-display/build_frame_trace.py --gpu-exchange-test > "$q/build.log" 2>&1
m=$(sed -n 's/^TRACE_MODULE=//p' "$q/build.log")
[[ -f "$m" && -f "$(dirname "$(dirname "$m")")/gpu-exchange-fixture.txt" ]]
sha256sum "$m" "$h" > "$q/modules.sha256"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -DAPPBRIDGE_TEST_FRAMEBRIDGE \
    -I/usr/local/include/obs -Iinclude -I"$peer/src" \
    adapters/linux-display/display_av_test.cpp "$peer/src/frame-capture.cpp" \
    -L/usr/local/lib -lobs -lX11 -pthread -o "$q/display-av-test"
env -u LD_PRELOAD LD_LIBRARY_PATH="$HOME/.config/obs-studio/plugins/hypershader/bin/64bit" \
    APPBRIDGE_TEST_MODULE_CONFIG="$q/module-config" APPBRIDGE_TEST_HYPER_MODULE="$h" \
    APPBRIDGE_TEST_HYPER_DATA="$hyper/data" APPBRIDGE_TEST_HYPER_SHADER="$hyper/data/shaders/tests/gpu_frame_graph.effect" \
    APPBRIDGE_DISPLAY_TEST_MODULE="$m" APPBRIDGE_DISPLAY_TEST_RECEIVER="$q/display-av-test" PIPEWIRE_LATENCY=256/48000 \
    bash adapters/linux-display/qualify_timing.sh 0 > "$q/timing.log" 2>&1
dir=$(sed -n 's/^EVIDENCE=//p' "$q/timing.log" | head -1)
echo "EVIDENCE=$dir"
python3 adapters/linux-display/gpu_hyper_report.py "$dir"
python3 adapters/linux-display/producer_fence_report.py "$dir/receiver.log"
