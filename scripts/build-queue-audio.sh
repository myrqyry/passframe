#!/usr/bin/env bash
# Experimental adapter only. Never overwrite installed OBS or pinned baseline.
set -euo pipefail
cd "$(dirname "$0")/.."
rev=cc5a661e2f1037341cf92d6c990b6088876810b0
pkg-config --atleast-version=1.0.5 libpipewire-0.3
[[ "$(git -C .deps/pipewire-audio rev-parse HEAD)" == "$rev" ]]
work=$(mktemp -d "$PWD/build/queue-audio.XXXXXX")
git -C .deps/pipewire-audio archive "$rev" | tar -x -C "$work"
cp include/appbridge/queue_clock.h "$work/src/appbridge-queue-clock.h"
patch --directory="$work" -p1 < adapters/pipewire/queue-clock.patch
cp include/appbridge/gap_recovery.h "$work/src/appbridge-gap-recovery.h"
patch --directory="$work" -p1 < adapters/pipewire/gap-recovery.patch
cmake -S "$work" -B "$work/build" -DLEGACY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/build" -j2
test -s "$work/build/linux-pipewire-audio.so"
printf '%s\n' "$work/build/linux-pipewire-audio.so" >build/queue-audio-module-path
