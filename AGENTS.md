# Intel YC76 Webcam Driver Project

## Project Goal
Develop a Windows 11 user-mode driver for the Intel YC76 / Konica Minolta Digital Color Camera
(USB VID_04C8, PID_0720) that provides:
1. A working video capture application (Phase 1-5)
2. A DirectShow Source Filter so the camera appears as a standard webcam in all Windows apps (Phase 6)

## Hardware Info
- USB: VID_04C8 (Konica Corp / Chicony), PID_0720, REV_0103
- FCC ID: EDUYC76 (Konica Minolta, 1997-08-14)
- Sensor: CCD
- Interface: USB 1.1 Full-Speed (12 Mbps)
- Linux driver: gspca_konica (drivers/media/usb/gspca/konica.c in mainline kernel)

## Project Structure

```
/home/hermes/IntelYC76/
├── AGENTS.md              # This file - project state and instructions
├── README.md              # Project overview
├── docs/
│   ├── hardware.md        # Hardware specs, register map, protocol
│   ├── format.md          # KONICA420 pixel format specification
│   ├── usb-analysis.md    # USB protocol analysis results
│   ├── windows-plan.md    # DirectShow filter architecture and build plan
│   └── windows-build-guide.md  # Step-by-step Windows build guide
├── src/
│   ├── yc76.h             # Constants, types, register definitions
│   ├── yc76_usb.c         # libusb USB communication
│   ├── yc76_stream.c      # Isochronous streaming
│   ├── yc76_video.c       # KONICA420 → YUV420/RGB conversion
│   └── main.c             # CLI tool (yc76ctl) — compiles on Linux!
├── include/
│   ├── yc76.h             # Shared header (copy of src/yc76.h)
│   └── yc76_compat.h      # Cross-platform compatibility layer
├── dshow/                  # DirectShow Source Filter (Phase 6)
│   ├── Yc76Guids.h        # COM GUID definitions
│   ├── Yc76Filter.h       # Filter/pin class declarations
│   ├── Yc76Filter.cpp     # DirectShow filter implementation
│   └── Yc76.def           # DLL export definitions
├── build/                  # Build output (gitignored)
├── scripts/
│   ├── build.sh           # Linux build script (tested ✓)
│   └── build-windows.sh     # Windows cross-compile script
└── tests/
    └── test_yc76.c        # Unit tests
```

## Development Status

### Phase 1-5: User-Mode Application
- ✓ Code compiles successfully on Linux (ARM64)
- ✓ USB enumerator tested (correctly reports "not found" when no camera)
- ◻ USB protocol verification (needs camera connected to Linux)
- ◻ KONICA420 format verification (needs USB sniffing)
- ◻ Video display (SDL2) — not yet tested

### Phase 6: DirectShow Source Filter
- ◻ Code skeleton created
- ◻ Needs Windows SDK + Visual Studio to build
- ◻ USB integration not yet implemented
- ◻ Not yet testable (requires Windows + WDK)

## Build Status

| Target        | Status | Notes |
|---------------|--------|-------|
| Linux ARM64   | ✓ OK   | `gcc src/*.c -lusb-1.0 -o build/yc76ctl` |
| Windows x64   | ◻ TODO | Needs MinGW cross-compiler or Visual Studio |
| DirectShow DLL| ◻ TODO | Needs Visual Studio + WDK |

## How to Build

### Linux (native)
```bash
cd /home/hermes/IntelYC76
gcc -Wall -Wextra -O2 -g \
    -I/home/hermes/.local/include \
    src/yc76_usb.c src/yc76_stream.c src/yc76_video.c src/main.c \
    -L/home/hermes/.local/lib -lusb-1.0 \
    -o build/yc76ctl
```

### Test
```bash
./build/yc76ctl list
./build/yc76ctl info
./build/yc76ctl stream
```

### Windows (cross-compile from Linux)
```bash
# Install cross-compiler: apt-get install gcc-mingw-w64-x86-64
# Install libusb for Windows (download prebuilt or build from source)
./scripts/build-windows.sh
```

### DirectShow DLL (Windows only)
Use Visual Studio 2022 + WDK. See docs/windows-build-guide.md.

## Signing
- Phase 1-5 (user-mode): No signing needed (libusb is signed, app is unsigned)
- Phase 6 (DirectShow kernel driver): Test-signing via `bcdedit /set testsigning on`
- Future WHQL: Requires EV code signing certificate

## Key Technical Details

### KONICA420 Format
- YUV 4:2:0 variant with 960-byte header per frame
- Frame size = width * height * 3/2 + 960
- Example: 320x240 → 116,160 bytes/frame

### Startup Sequence
1. Wait 6500ms
2. Poll reg 0x10 until == 3
3. Write 0 to reg 0x0D
4. Set mode via reg 0x08
5. Write 1 to reg 0x0B (stream on)

### Register Map
```
0x01 White Balance (0-33, default 25)
0x02 Brightness   (0-9, default 4)
0x03 Sharpness    (0-9, default 4)
0x04 Contrast     (0-9, default 4)
0x05 Saturation   (0-9, default 4)
0x08 Resolution  (0x00-0x0B)
0x0B Stream Control (0=off, 1=on)
0x0D Init (write 0)
0x10 Boot Status (read: 3=ready)
```

## References
- Linux kernel driver: drivers/media/usb/gspca/konica.c
- gspca framework: drivers/media/usb/gspca/
- FCC database: https://fccid.io/EDUYC76
- DriverGuide: https://www.driverguide.com/driver/company/Intel/Camera/
- DirectShow docs: https://learn.microsoft.com/en-us/windows/win32/directshow/
- Windows Driver Samples: https://github.com/microsoft/Windows-driver-samples
