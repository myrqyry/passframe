#!/usr/bin/env bash
# Exercise actual libobs source callbacks over a private datagram endpoint.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake --build build -j2
runtime=$(mktemp -d /tmp/apb-recovery-test.XXXXXX)
trap 'rm -f "$runtime/appbridge-recovery-test.sock" "$runtime/appbridge-recovery-test.sock.lock"; rmdir "$runtime"' EXIT
XDG_RUNTIME_DIR="$runtime" build/pcm-recovery-obs-test
