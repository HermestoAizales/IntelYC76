#!/bin/bash
# build.sh - Build yc76ctl for Linux (development/test)
# For Windows build, use Visual Studio or cross-compile with MinGW

set -e

CC=${CC:-gcc}
CFLAGS="-Wall -Wextra -O2 -g"
LDFLAGS="-lusb-1.0"

# Check for optional libraries
pkg-config --exists sdl2 2>/dev/null && {
    CFLAGS="$CFLAGS $(pkg-config --cflags sdl2)"
    LDFLAGS="$LDFLAGS $(pkg-config --libs sdl2)"
    echo "SDL2 found — enabling display support"
} || {
    echo "SDL2 not found — building without display"
}

echo "Building yc76ctl..."
$CC $CFLAGS \
    src/yc76_usb.c \
    src/yc76_stream.c \
    src/yc76_video.c \
    src/main.c \
    -o build/yc76ctl \
    $LDFLAGS

echo "Build successful: build/yc76ctl"
