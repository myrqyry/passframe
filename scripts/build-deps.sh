#!/usr/bin/env bash
# Build pinned upstream transports locally; no root or OBS profile modification.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD/.deps"
prefix="$root/prefix"
mkdir -p "$root"
fetch() {
    local url="$1" name="$2" rev="$3"
    if [[ ! -d "$root/$name/.git" ]]; then
        git init -q "$root/$name"
        git -C "$root/$name" remote add origin "$url"
    fi
    if ! git -C "$root/$name" cat-file -e "$rev^{commit}" 2>/dev/null; then
        git -C "$root/$name" fetch --depth=1 origin "$rev"
    fi
    git -C "$root/$name" checkout --detach "$rev"
}
fetch https://github.com/nowrep/obs-vkcapture.git vkcapture 8a2c43295fae2ede8ffd382a1581281ceb6153c0
fetch https://github.com/dimtpap/obs-pipewire-audio-capture.git pipewire-audio cc5a661e2f1037341cf92d6c990b6088876810b0
cmake -S "$root/vkcapture" -B "$root/vkcapture/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$root/vkcapture/build" -j2
cmake --install "$root/vkcapture/build"
ln -sfn obs_glcapture/libobs_glcapture.so "$prefix/lib/libobs_glcapture.so"
cmake -S "$root/pipewire-audio" -B "$root/pipewire-audio/build" -DLEGACY=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$root/pipewire-audio/build" -j2
cmake --install "$root/pipewire-audio/build"
