#!/usr/bin/env bash
# A 32-bit GL producer and a Vulkan layer load probe; not a stable game test.
set -euo pipefail
cd "$(dirname "$0")/.."
s="$PWD/.deps/i386-toolchain/root"
flags=(-m32 -isystem "$s/usr/include/i386-linux-gnu" "-B$s/usr/lib/i386-linux-gnu/" "-B$s/usr/lib/gcc/i686-linux-gnu/13/")
gcc "${flags[@]}" tests/gl32_fixture.c /usr/lib/i386-linux-gnu/libX11.so.6 /usr/lib/i386-linux-gnu/libGL.so.1 -o build/gl32-fixture
gcc "${flags[@]}" tests/vk32_probe.c /usr/lib/i386-linux-gnu/libvulkan.so.1 -o build/vk32-probe
file build/{gl32-fixture,vk32-probe}
# No collision with the active OBS capture socket.
unshare -Urn bash -eu -c '
build/capture-test "$PWD/.deps/prefix" --video-only gl32-fixture >build/gl32-receiver.log 2>&1 & receiver=$!
fixture=
cleanup() {
    [[ -z "$fixture" ]] || { kill "$fixture" 2>/dev/null || :; wait "$fixture" 2>/dev/null || :; }
    kill "$receiver" 2>/dev/null || :; wait "$receiver" 2>/dev/null || :
}
trap cleanup EXIT
sleep 1
./appbridge.py launch --backend gl --arch 32 -- "$PWD/build/gl32-fixture" >build/gl32-fixture.log 2>&1 & fixture=$!
wait "$receiver"
'
grep -E 'CAPTURE|VIDEO|dmabuf|Client' build/gl32-receiver.log
cat build/gl32-fixture.log
VK_LOADER_DEBUG=layer ./appbridge.py launch --backend vulkan --arch 32 -- "$PWD/build/vk32-probe" >build/vk32-probe.log 2>&1
grep -E 'Insert instance layer.*VK_LAYER_OBS_vkcapture_32|Loading layer library.*lib32/.*vkcapture|Vulkan instance created' build/vk32-probe.log
grep -q 'Insert instance layer.*VK_LAYER_OBS_vkcapture_32' build/vk32-probe.log
