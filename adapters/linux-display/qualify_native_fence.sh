#!/usr/bin/env bash
# Isolated synthetic native-fence fault qualification; never install snapshot.
set -euo pipefail
cd "$(dirname "$0")/../.."
modes=("$@")
if (( ${#modes[@]} == 0 )); then
    modes=(missing error early export register late none)
fi
for mode in "${modes[@]}"; do
    case "$mode" in
        missing|error|early|export|register|late|none) ;;
        *) echo "Unknown native fence fault: $mode" >&2; exit 2 ;;
    esac
done
mkdir -p build
evidence=$(mktemp -d "$PWD/build/native-fence-suite.XXXXXXXX")
echo "SUITE_EVIDENCE=$evidence"
python3 adapters/linux-display/build_frame_trace.py --native-faults > "$evidence/build.log" 2>&1
module=$(sed -n 's/^TRACE_MODULE=//p' "$evidence/build.log")
[[ -f "$module" && -f "$(dirname "$(dirname "$module")")/native-fault-fixture.txt" ]]
# Match the existing display AV harness, including opt-in source setting.
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I/usr/local/include/obs -Iinclude \
    adapters/linux-display/display_av_test.cpp -L/usr/local/lib -lobs -lX11 -pthread \
    -o "$evidence/display-av-test"
result=0
for i in "${!modes[@]}"; do
    mode=${modes[i]}
    log="$evidence/$i-$mode.log"
    # Do not mutate the shared harness binary while another session might run.
    if APPBRIDGE_TEST_NATIVE_FAULT="$mode" APPBRIDGE_DISPLAY_NATIVE_FENCE=1 \
        APPBRIDGE_DISPLAY_TEST_MODULE="$module" APPBRIDGE_DISPLAY_TEST_RECEIVER="$evidence/display-av-test" \
        PIPEWIRE_LATENCY=256/48000 timeout -k 5 45 bash adapters/linux-display/qualify_timing.sh 0 > "$log" 2>&1; then
        dir=$(sed -n 's/^EVIDENCE=//p' "$log")
        if python3 adapters/linux-display/native_fence_report.py "$dir" "$mode" > "$evidence/$i-$mode.json"; then
            echo "PASS $mode $dir"
            continue
        fi
    fi
    echo "FAIL $mode $log" >&2
    result=1
done
exit "$result"
