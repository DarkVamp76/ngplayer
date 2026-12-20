#!/bin/sh
# Cross-compiles ngPlayer for Linux ARM64 (OpenGL ES 3) inside a throw-away Docker container.
# Used by "make aarch64"; the result is build/arm64/ngplayer. Runs inside the container as root.
set -e
: "${SRC_LIST:?}" "${HOST_UID:?}" "${HOST_GID:?}"
dpkg --add-architecture arm64
# the Debian sources of the image serve both architectures
sed -i -e '/^Architectures:/d' -e '/^Types:/a Architectures: amd64 arm64' /etc/apt/sources.list.d/debian.sources
apt-get update -qq
apt-get install -y -qq --no-install-recommends gcc-aarch64-linux-gnu libsdl2-dev:arm64 libasound2-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 libvulkan-dev:arm64 libopenxr-dev >/dev/null
cd /src
mkdir -p build/arm64
echo "#define NGPLAYER_VERSION \"${VERSION:-dev}\"" > build/arm64/version.h
aarch64-linux-gnu-gcc -O2 -w -DNG_LINUX_GLES -DNG_XR -Isrc -Isrc/core -Ibuild/arm64 -I/usr/include/SDL2 -D_REENTRANT \
    -o build/arm64/ngplayer $SRC_LIST src/xr.c -lSDL2 -lEGL -lGLESv2 -lm -lasound -lpthread -ldl
# OpenXR tests for the Steam Frame (see tools/xrpanel.c, tools/xrpanel_gl.c)
for t in xrpanel xrpanel_gl; do
    aarch64-linux-gnu-gcc -O2 -w -o build/arm64/$t tools/$t.c $( [ $t = xrpanel ] && echo -lvulkan || echo "-lEGL -lGLESv2" ) -ldl
done
chown -R "$HOST_UID:$HOST_GID" build/arm64
