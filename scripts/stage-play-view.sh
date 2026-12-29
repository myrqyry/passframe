#!/usr/bin/env bash
# Build an inspectable, local candidate bundle. Never install or edit OBS.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
d=$(mktemp -d "$PWD/build/play-view-candidate.XXXXXX")
echo "CANDIDATE=$d"
git rev-parse HEAD >"$d/source-commit.txt"
git status --porcelain -- adapters/linux-display adapters/play-view-obs >"$d/source-status.txt"
if [[ -s "$d/source-status.txt" ]]; then
    echo "Capture/frontend sources have uncommitted changes; refusing candidate." >&2
    exit 1
fi
cmake -S adapters/linux-display -B "$d/display-build" -DAPPBRIDGE_VULKAN_PROBE=ON -DCMAKE_BUILD_TYPE=Release >"$d/build.log" 2>&1
cmake --build "$d/display-build" --target appbridge-virtual-display -j2 >>"$d/build.log" 2>&1
cmake -S adapters/play-view-obs -B "$d/frontend-build" -DCMAKE_BUILD_TYPE=Release >>"$d/build.log" 2>&1
cmake --build "$d/frontend-build" --target appbridge-play-view discovery-test -j2 >>"$d/build.log" 2>&1
ctest --test-dir "$d/frontend-build" --output-on-failure >"$d/tests.log"
for pair in "appbridge-virtual-display:display-build" "appbridge-play-view:frontend-build"; do
    name="${pair%%:*}"; build="${pair#*:}"
    mkdir -p "$d/plugins/$name/bin/64bit" "$d/plugins/$name/data"
    cp "$d/$build/$name.so" "$d/plugins/$name/bin/64bit/$name.so"
    ldd "$d/plugins/$name/bin/64bit/$name.so" >"$d/$name.ldd"
    if grep -q 'not found' "$d/$name.ldd"; then
        echo "Unresolved dependency: $name" >&2
        exit 1
    fi
done
git status --porcelain -- adapters/linux-display adapters/play-view-obs >"$d/source-status.txt"
[[ ! -s "$d/source-status.txt" && "$(git rev-parse HEAD)" == "$(cat "$d/source-commit.txt")" ]]
(cd "$d"; sha256sum plugins/*/bin/64bit/*.so > SHA256SUMS; sha256sum -c SHA256SUMS)
echo "STAGED (not installed): $d/plugins"
