#!/usr/bin/env bash
# Private i386 toolchain and upstream producers. No sudo or package installation.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD/.deps"
src="$root/vkcapture"
rev=8a2c43295fae2ede8ffd382a1581281ceb6153c0
[[ "$(git -C "$src" rev-parse HEAD)" == "$rev" ]] || { echo "Run scripts/build-deps.sh first" >&2; exit 2; }
# This path targets Debian/Ubuntu amd64 with already installed i386 graphics runtime.
[[ "$(dpkg --print-architecture)" == amd64 ]] || exit 2
for lib in libGL.so.1 libvulkan.so.1 libX11.so.6 libc.so.6; do
    test -f "/usr/lib/i386-linux-gnu/$lib"
done
tool="$root/i386-toolchain"
s="$tool/root"
mkdir -p "$tool/debs" "$s"
libc="$(dpkg-query -W -f='${Version}' libc6:i386)"
gccver="$(dpkg-query -W -f='${Version}' gcc-13)"
(
    cd "$tool/debs"
    apt-get download "libc6-dev:i386=$libc" "libgcc-13-dev:i386=$gccver" linux-libc-dev:i386
    for pkg in *.deb; do dpkg-deb -x "$pkg" "$s"; done
)
# Only the private linker script is changed; the runtime stays the system i386 libc.
sed -i "s|/usr/lib/i386-linux-gnu/libc_nonshared.a|$s/usr/lib/i386-linux-gnu/libc_nonshared.a|" "$s/usr/lib/i386-linux-gnu/libc.so"
flags="-m32 -isystem $s/usr/include/i386-linux-gnu -B$s/usr/lib/i386-linux-gnu/ -B$s/usr/lib/gcc/i686-linux-gnu/13/"
cmake -S "$src" -B "$src/build32" -DBUILD_PLUGIN=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$flags" -DCMAKE_INSTALL_PREFIX="$root/prefix" -DCMAKE_INSTALL_LIBDIR=lib32 -DOPENGL_gl_LIBRARY=/usr/lib/i386-linux-gnu/libGL.so.1 -DVulkan_LIBRARY=/usr/lib/i386-linux-gnu/libvulkan.so.1
cmake --build "$src/build32" -j2
# Install only producer libraries and 32-bit manifest. Upstream install also
# rewrites the 64-bit wrapper; avoid doing so.
install -d "$root/prefix/lib32/obs_glcapture" "$root/prefix/share/vulkan/implicit_layer.d"
install -m755 "$src/build32/libobs_glcapture.so" "$root/prefix/lib32/obs_glcapture/libobs_glcapture.so"
install -m755 "$src/build32/libVkLayer_obs_vkcapture.so" "$root/prefix/lib32/libVkLayer_obs_vkcapture.so"
install -m644 "$src/build32/obs_vkcapture_32.json" "$root/prefix/share/vulkan/implicit_layer.d/obs_vkcapture_32.json"
ln -sfn obs_glcapture/libobs_glcapture.so "$root/prefix/lib32/libobs_glcapture.so"
file -L "$root/prefix/lib32/libobs_glcapture.so" "$root/prefix/lib32/libVkLayer_obs_vkcapture.so"
