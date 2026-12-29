#!/usr/bin/env bash
# Private real AppBridge provider + production FrameBridge capture implementation.
set -euo pipefail
cd "$(dirname "$0")/../.."
peer=$(realpath "${1:?Pass local peer checkout}")
cmp adapters/linux-display/gpu_frame_v1.h "$peer/src/gpu_frame_v1.h"
q=$(mktemp -d "$PWD/build/gpu-exchange-test.XXXXXX")
echo "SUITE=$q"
python3 adapters/linux-display/build_frame_trace.py --gpu-exchange-test > "$q/build.log" 2>&1
m=$(sed -n 's/^TRACE_MODULE=//p' "$q/build.log")
[[ -f "$m" && -f "$(dirname "$(dirname "$m")")/gpu-exchange-fixture.txt" ]]
c++ -std=c++17 -O2 -Wall -Wextra -Werror -DAPPBRIDGE_TEST_FRAMEBRIDGE \
    -I/usr/local/include/obs -Iinclude -I"$peer/src" \
    adapters/linux-display/display_av_test.cpp "$peer/src/frame-capture.cpp" \
    -L/usr/local/lib -lobs -lX11 -pthread -o "$q/display-av-test"
APPBRIDGE_DISPLAY_GPU_EXCHANGE_TEST=1 APPBRIDGE_DISPLAY_TEST_MODULE="$m" \
    APPBRIDGE_DISPLAY_TEST_RECEIVER="$q/display-av-test" PIPEWIRE_LATENCY=256/48000 \
    bash adapters/linux-display/qualify_timing.sh 0 > "$q/timing.log" 2>&1
dir=$(sed -n 's/^EVIDENCE=//p' "$q/timing.log" | head -1)
echo "EVIDENCE=$dir"
python3 - "$dir" <<'PY'
import re,sys
from pathlib import Path
d=Path(sys.argv[1]);s=(d/"receiver.log").read_text()
assert re.search(r"^GPU_EXCHANGE exact_rgba_frames=4 last_sequence=[1-9]\d*$",s,re.M)
_,native=s.split("GPU_EXCHANGE_FRAMEBRIDGE_BEGIN\n")
native,resized=native.split("GPU_EXCHANGE_FRAMEBRIDGE_NATIVE_END\n")
resized,_=resized.split("GPU_EXCHANGE_FRAMEBRIDGE_RESIZED_END\n")
assert len(re.findall(r"^GPU_EXCHANGE_VISIT [1-9]\d*$",native,re.M))==4
assert "GPU_EXCHANGE_VISIT" not in resized
print("GPU_EXCHANGE PASS: exact 720p RGBA; four real consumer visits; resized fallback")
PY
python3 adapters/linux-display/producer_fence_report.py "$dir/receiver.log"
