# Intel YC76 Webcam Driver Project

## Project Goal
Develop a Windows 11 driver for the Intel YC76 / Konica Minolta Digital Color Camera
(USB VID_04C8, PID_0720) that provides:
1. A working video capture application (Phase 1-5)
2. A DirectShow Source Filter so the camera appears as a standard webcam in all Windows apps (Phase 6)

## Hardware Info
- USB: VID_04C8 (Konica Corp / Chicony), PID_0720, REV_0103
- FCC ID: EDUYC76 (Konica Minolta, 1997-08-14)
- Sensor: CCD
- Interface: USB 1.1 Full-Speed (12 Mbps)
- Linux driver: gspca_konica (drivers/media/usb/gspca/konica.c USB mainline)

## Project Structure

```
/home/hermes/IntelYC76/
├── AGENTS.md              # This file
├── README.md
├── docs/
│   ├── hardware.md        # Hardware specs, register map, USB protocol
│   ├── format.md          # KONICA420 pixel format specification
│   ├── usb-analysis.md    # USB protocol analysis results COMPLETE
│   ├── windows-plan.md    # DirectShow filter architecture
│   └── windows-build-guide.md
├── src/
│   ├── yc76.h             # Constants, types, register definitions
│   ├── yc76_usb.c         # libusb USB communication
│   ├── yc76_stream.c      # Isochronous streaming
│   ├── yc76_video.c       # KONICA420 → YUV420/RGB conversion
│   └── main.c             # CLI tool (yc76ctl)
├── include/
│   ├── yc76.h             # Shared header
│   └── yc76_compat.h      # Cross-platform compatibility layer
├── dshow/                  # DirectShow Source Filter (Phase 6)
│   ├── Yc76Guids.h
│   ├── Yc76Filter.h
│   ├── Yc76Filter.cpp
│   └── Yc76.def
├── build/                  # Build output (gitignored)
├── scripts/
│   ├── build.sh           # Linux build script
│   └── build-windows.sh     # Windows cross-compile script
└── tests/
    └── yc76_sniff.c       # USB protocol sniffer (works)
```

## Current Status (2026-06-25)

### Working
- Linux build: yc76ctl compiles cleanly on ARM64
- USB device enumeration: finds camera at bus 2 device 16
- USB sniffer: directly read registers via libusb (all 8 regs verified)
- V4L2 driver: gspca_konica works, camera outputs 320x240 YUV420
- Raw capture: obtained 115200-byte YUV420 frames via V4L2

### Blocked
- yc76ctl `info` command fails with ret=-4 (LIBUSB_ERROR_NO_DEVICE)
  - Workaround: direct libusb test programs work fine
  - Issue: yc76_init_device() does not read reg 0x10 successfully despite
    identical code working in standalone test programs
  - Possible cause: gspca kernel driver reloading and reclaiming the device
    between yc76_find_device() and yc76_init_device()
  - Needed: strace analysis of the exact failure path

### Phase 1-5: User-Mode Application
- ✓ Code compiles on Linux ARM64
- ✓ USB sniffer reads all registers correctly
- ◻ yc76ctl info command (debugging ret=-4 issue)
- ◻ Video streaming test
- ◻ Video display (SDL2)

### Phase 6: DirectShow Source Filter
- ◻ Code skeleton created
- ◻ Needs Windows SDK + Visual Studio to build
- ◻ USB integration not yet implemented

## Build Status

| Target        | Status | Notes |
|---------------|--------|-------|
| Linux ARM64   | ✓ OK   | gcc src/*.c -lusb-1.0 -o build/yc76ctl |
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
sudo ./build/yc76ctl list
sudo ./build/yc76ctl info
```

## Key Technical Details

### USB Protocol (VERIFIED)
```
EP0 Control (Register R/W):
  Read:  bmRequestType=0xC0 bRequest=0x03 wValue=0 wIndex=reg len=2
  Write: bmRequestType=0x40 bRequest=0x02 wValue=val wIndex=reg

EP 0x81 Isochronous IN: 1 byte/packet (status: frame sync, button, drop)
EP 0x82 Isochronous IN: 384 bytes/packet (video YUV420 planar data)
```

### Register Map (VERIFIED via USB sniffer)
```
0x01 White Balance  : 0x10 (20)  range 0-33
0x02 Brightness    : 0x04 (4)   range 0-9
0x03 Sharpness     : 0x04 (4)   range 0-9
0x04 Contrast      : 0x04 (4)   range 0-9
0x05 Saturation    : 0x04 (4)   range 0-9
0x08 Mode          : 0x05      (320x240)
0x0B Stream Control: 0x00/0x01 (off/on)
0x0D Init          : write 0
0x10 Boot Status   : 0x03 = READY
```

### Video Format (VERIFIED)
- YUV420 Planar: Y plane + U plane + V plane
- NO per-frame header in USB data
- Frame size: width × height × 3/2 (e.g. 320×240×1.5 = 115,200 bytes)
- ~10 USB microframes per video frame (USB Full Speed, 384 bytes/packet)
- Expected FPS: 10-30

### Startup Sequence (VERIFIED)
1. No USB reset needed (kernel detach is sufficient)
2. Wait 6500ms (chip boot)
3. Poll reg 0x10 until == 0x03 (READY)
4. Write 0 to reg 0x0D (init)
5. Write mode to reg 0x08 (resolution)
6. Write 1 to reg 0x0B (stream on)
7. Receive isoc data on EP 0x82

## Signing
- Phase 1-5 (user-mode): No signing needed
- Phase 6 (DirectShow): Test-signing via `bcdedit /set testsigning on`

## References
- Linux kernel driver: drivers/media/usb/gspca/konica.c
- FCC database: https://fccid.io/EDUYC76
- DirectShow docs: https://learn.microsoft.com/en-us/windows/win32/directshow/
