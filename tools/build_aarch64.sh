#!/bin/sh
# Cross-compiles ngPlayer for Linux ARM64 (OpenGL ES 3) inside a throw-away Docker container.
# Used by "make aarch64"; the result is build/arm64/ngplayer. Runs inside the container as root.
set -e
: "${SRC_LIST:?}" "${HOST_UID:?}" "${HOST_GID:?}"
dpkg --add-architecture arm64
# the Debian sources of the image serve both architectures
sed -i -e '/^Architectures:/d' -e '/^Types:/a Architectures: amd64 arm64' /etc/apt/sources.list.d/debian.sources
apt-get update -qq
apt-get install -y -qq --no-install-recommends gcc-aarch64-linux-gnu libsdl2-dev:arm64 libasound2-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 >/dev/null
cd /src
mkdir -p build/arm64
echo "#define NGPLAYER_VERSION \"${VERSION:-dev}\"" > build/arm64/version.h
aarch64-linux-gnu-gcc -O2 -w -DNG_LINUX_GLES -Isrc -Isrc/core -Ibuild/arm64 -I/usr/include/SDL2 -D_REENTRANT \
    -o build/arm64/ngplayer $SRC_LIST -lSDL2 -lGLESv2 -lm -lasound -lpthread -ldl
chown -R "$HOST_UID:$HOST_GID" build/arm64
