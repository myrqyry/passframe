#!/usr/bin/env bash
# Private synthetic fault snapshots only; never install these modules.
set -euo pipefail
cd "$(dirname "$0")/../.."
modes=("$@")
if (( ${#modes[@]} == 0 )); then
    modes=(producer-timeout producer-error vk-registration vk-missing vk-error vk-immediate)
fi
for mode in "${modes[@]}"; do
    case "$mode" in producer-timeout|producer-error|vk-registration|vk-missing|vk-error|vk-immediate) ;; *) exit 2;; esac
done
q=$(mktemp -d "$PWD/build/sync-fault-suite.XXXXXX")
echo "SUITE=$q"
python3 adapters/linux-display/build_frame_trace.py --producer-faults > "$q/producer-build.log" 2>&1
python3 adapters/linux-display/build_frame_trace.py --vulkan-hint-fault > "$q/vulkan-build.log" 2>&1
p=$(sed -n 's/^TRACE_MODULE=//p' "$q/producer-build.log")
v=$(sed -n 's/^TRACE_MODULE=//p' "$q/vulkan-build.log")
[[ -f "$p" && -f "$(dirname "$(dirname "$p")")/producer-fault-fixture.txt" ]]
[[ -f "$v" && -f "$(dirname "$(dirname "$v")")/vulkan-hint-fault-fixture.txt" ]]
for mode in "${modes[@]}"; do
    fault=${mode#*-}
    rc=0
    if [[ "$mode" == producer-* ]]; then
        APPBRIDGE_TEST_PRODUCER_FAULT="$fault" APPBRIDGE_DISPLAY_TEST_MODULE="$p" PIPEWIRE_LATENCY=256/48000 timeout -k 5 45 bash adapters/linux-display/qualify_timing.sh 0 > "$q/$mode.log" 2>&1 || rc=$?
    else
        APPBRIDGE_TEST_VULKAN_HINT_FAULT="$fault" APPBRIDGE_DISPLAY_TEST_MODULE="$v" PIPEWIRE_LATENCY=256/48000 timeout -k 5 45 bash adapters/linux-display/qualify_timing.sh 0 > "$q/$mode.log" 2>&1 || rc=$?
    fi
    dir=$(sed -n 's/^EVIDENCE=//p' "$q/$mode.log" | head -1)
    [[ -f "$dir/receiver.log" ]]
    if [[ "$mode" == producer-* ]]; then
        [[ "$rc" == 1 ]]
        python3 adapters/linux-display/producer_fence_report.py "$dir/receiver.log" "$fault"
        python3 -c 'import json,sys; assert json.load(open(sys.argv[1]))=={"producer":0,"receiver":1}' "$dir/exit.json"
    else
        [[ "$rc" == 0 ]]
        grep -Fx "VULKAN_HINT_FAULT $fault" "$dir/receiver.log"
        report=fallback
        [[ "$fault" != immediate ]] || report=native
        python3 adapters/linux-display/vulkan_hint_report.py "$dir/receiver.log" "$report"
    fi
    echo "PASS $mode $dir"
done
