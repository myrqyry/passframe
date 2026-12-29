#!/usr/bin/env bash
# Build an isolated optional capture endpoint, never change the installed OBS plugin.
set -euo pipefail
cd "$(dirname "$0")/.."
rev=8a2c43295fae2ede8ffd382a1581281ceb6153c0
[[ "$(git -C .deps/vkcapture rev-parse HEAD)" == "$rev" ]]
src="$PWD/.deps/vkcapture-private-src"
mkdir -p "$src"
git -C .deps/vkcapture archive "$rev" | tar -x -C "$src"
cp adapters/vkcapture/capture_socket.h "$src/src/"
python3 - "$src/src" <<'PY'
from pathlib import Path
import sys
root=Path(sys.argv[1])
for name in ('capture.c','vkcapture.c'):
 p=root/name;s=p.read_text()
 s=s.replace('#include <sys/un.h>','#include <sys/un.h>\n#include "capture_socket.h"',1)
 s=s.replace('    const char sockname[] = "/com/obsproject/vkcapture";\n','',1)
 a=s.index('    addr.sun_family = PF_LOCAL;')
 b=s.index('\n\n',a)
 fail='return false;' if name=='capture.c' else 'return NULL;'
 s=s[:a]+'    const socklen_t addrlen = appbridge_capture_address(&addr, getenv("APPBRIDGE_CAPTURE_SOCKET"));\n    if (!addrlen) '+fail+s[b:]
 s=s.replace('sizeof(addr.sun_family) + sizeof(sockname)','addrlen',1)
 p.write_text(s)
PY
prefix="$PWD/.deps/private-prefix"
cmake -S "$src" -B "$src/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$src/build" -j2
cmake --install "$src/build"
ln -sfn obs_glcapture/libobs_glcapture.so "$prefix/lib/libobs_glcapture.so"
ln -sfn "$PWD/.deps/prefix/lib/obs-plugins/linux-pipewire-audio.so" "$prefix/lib/obs-plugins/linux-pipewire-audio.so"
ln -sfn "$PWD/.deps/prefix/share/obs/obs-plugins/linux-pipewire-audio" "$prefix/share/obs/obs-plugins/linux-pipewire-audio"

printf "%s\n" "$rev" > "$prefix/appbridge-private-endpoint"
