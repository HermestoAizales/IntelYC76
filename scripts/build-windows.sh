#!/bin/bash
# build-windows.sh - Cross-compile yc76ctl for Windows
#
# Requires: x86_64-w64-mingw32-gcc, libusb-1.0 for Windows
#
# Install cross-compiler (Debian/Ubuntu):
#   sudo apt-get install gcc-mingw-w64-x86-64
#
# Install libusb for Windows:
#   Download from https://github.com/libusb/libusb/releases
#   Copy headers and .a/.dll.a to $MINGW_PREFIX/lib/
#   Copy dll to build/

set -e

MINGW_PREFIX=${MINGW_PREFIX:-/usr/x86_64-w64-mingw32}
CC=${CC:-x86_64-w64-mingw32-gcc}
WINDRES=${WINDRES:-x86_64-w64-mingw32-windres}

# libusb paths for Windows cross-compile
LIBUSB_INCLUDE="${LIBUSB_WIN_INCLUDE:-/home/hermes/.local/libusb-win32/include}"
LIBUSB_LIB="${LIBUSB_WIN_LIB:-/home/hermes/.local/libusb-win32/lib}"

echo "Building yc76ctl.exe for Windows..."
echo "  CC=$CC"
echo "  MINGW_PREFIX=$MINGW_PREFIX"

$CC -Wall -Wextra -O2 -g \
    -DPLATFORM_WIN32 \
    -I../include \
    -I"$LIBUSB_INCLUDE" \
    ../src/yc76_usb.c \
    ../src/yc76_stream.c \
    ../src/yc76_video.c \
    ../src/main.c \
    -I"$MINGW_PREFIX/include" \
    -L"$LIBUSB_LIB" \
    -L"$MINGW_PREFIX/lib" \
    -lusb-1.0 \
    -o yc76ctl.exe

echo "Build successful: yc76ctl.exe"
echo ""
echo "To run on Windows:"
echo "  1. Copy libusb-1.0.dll to the same directory"
echo "  2. Install WinUSB driver for the device (use Zadig: https://zadig.akeo.ie/)"
echo "  3. Run: yc76ctl.exe list"
