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
├── AGENTS.md          # This file - project state and instructions
├── README.md          # Project overview
├── docs/
│   ├── hardware.md    # Hardware specs, register map, protocol
│   ├── format.md      # KONICA420 pixel format specification
│   ├── usb-analysis.md # USB protocol analysis results
│   └── windows-plan.md # Windows driver development plan
├── src/
│   ├── yc76.h         # Constants, types, register definitions
│   ├── yc76_usb.c     # libusb USB communication
│   ├── yc76_stream.c  # Isochronous streaming
│   ├── yc76_video.c   # KONICA420 -> YUV420/RGB conversion
│   ├── yc76_controls.c # Brightness, contrast, etc.
│   └── main.c         # CLI tool (yc76ctl)
├── dshow/              # DirectShow Source Filter (Phase 6)
│   ├── Yc76Filter.h
│   ├── Yc76Filter.cpp
│   ├── Yc76Pin.h
│   ├── Yc76Pin.cpp
│   ├── Yc76Guids.h
│   └── Yc76.def
├── include/
│   └── yc76.h         # Shared header (copy of src/yc76.h)
├── build/              # Build output (gitignored)
├── scripts/
│   ├── build.sh       # Build script
│   └── install-deps.sh # Install dependencies
└── tests/
    └── test_yc76.c    # Unit tests
```

## Development Phases

### Phase 1: USB Enumeration & Register Access (Status: NOT STARTED)
- [ ] Initialize libusb, find device by VID/PID
- [ ] Implement register read/write (USB control transfers)
- [ ] Implement startup sequence (6.5s boot, poll reg 0x10, init reg 0x0D)
- [ ] CLI: yc76ctl list command

### Phase 2: Isochronous Streaming (Status: NOT STARTED)
- [ ] Create URBs for EP 0x82 (data) and EP 0x81 (status)
- [ ] Implement isoc callback with frame assembly
- [ ] Handle status packets (frame start, drop, button)
- [ ] URB resubmit logic

### Phase 3: Video Conversion (Status: NOT STARTED)
- [ ] Document KONICA420 format (960-byte header, YUV planes)
- [ ] Implement KONICA420 -> YUV420 converter
- [ ] Optional: RGB24 conversion via libswscale

### Phase 4: Display (Status: NOT STARTED)
- [ ] SDL2 display (YV12 texture, OpenGL)
- [ ] OpenCV fallback option
- [ ] Frame timing / framerate control

### Phase 5: CLI & Controls (Status: NOT STARTED)
- [ ] yc76ctl stream (live video)
- [ ] yc76ctl capture (single frame to file)
- [ ] yc76ctl set --brightness/--contrast/--etc.
- [ ] yc76ctl info (register dump)

### Phase 6: DirectShow Source Filter (Status: NOT STARTED)
- [ ] AVStream camera driver skeleton
- [ ] Implement IAMStreamConfig, IAMVideoControl
- [ ] UVC-class descriptor for Windows Camera App compatibility
- [ ] Test with Windows Camera, Teams, Zoom
- [ ] Test-signing setup (bcdedit testsigning on)

## Key Technical Details

### USB Control Transfers
```
Write Register: Vendor Request 0x02, OUT
  bmRequestType = 0x40 (Vendor, Device-to-Host=0, Host-to-Device=1, Type=Vendor, Recipient=Device)
  bRequest = 0x02
  wValue = register value
  wIndex = register index

Read Register: Vendor Request 0x03, IN
  bmRequestType = 0xC0 (Vendor, Host-to-Device=0, Device-to-Host=1, Type=Vendor, Recipient=Device)
  bRequest = 0x03
  wValue = 0
  wIndex = register index
  Length = 2 bytes
```

### Startup Sequence
1. Wait 6500ms (chip boot)
2. Poll register 0x10 until value == 3 (max 20 retries, 100ms each)
3. Write 0 to register 0x0D (init)
4. Set resolution mode via register 0x08
5. Write 1 to register 0x0B (stream on)

### Register Map
```
0x01  White Balance        0-33  (default: 25)
0x02  Brightness           0-9   (default: 4)
0x03  Sharpness            0-9   (default: 4)
0x04  Contrast             0-9   (default: 4)
0x05  Saturation           0-9   (default: 4)
0x08  Resolution/Mode      (see mode table)
0x0B  Stream Control       0=off, 1=on
0x0D  Init Register        Write 0
0x10  Boot Status          Read: 1->2->3 (3=ready)
```

### Resolution Modes
```
priv=0x00  176x144  cropped
priv=0x01  176x144  cropped
priv=0x02  176x144  cropped
priv=0x03  176x144  cropped
priv=0x04  176x144  binned
priv=0x05  320x240
priv=0x06  320x240
priv=0x07  160x120  cropped
priv=0x08  160x120  cropped
priv=0x09  160x120  binned (136 lines!)
priv=0x0A  160x120  binned (136 lines!) ← DEFAULT
priv=0x0B  160x120  cropped
```

### KONICA420 Format
- YUV 4:2:0 variant
- Frame size = width * height * 3/2 + 960 (960 = header/metadata)
- Example: 320x240 → 116,160 bytes/frame
- Example: 160x120 → 33,600 bytes/frame (actual height 136 for binned modes)

### Isochronous Endpoints
- EP 0x82: Data (video payload, large packets)
- EP 0x81: Status (1 byte per packet)
  - Bit 7: Frame start (frame number in bits 0-6)
  - Bit 0: 1 = drop packet (padding)
  - Bit 4: Button state (snapshot)

## Build Requirements
- Windows: Visual Studio 2022 or MinGW-w64, libusb-1.0, SDL2
- Linux (for testing): libusb-1.0-dev, v4l2-utils, ffmpeg
- For DirectShow: Windows SDK, WDK

## Signing
- Phase 1-5 (user-mode): No signing needed
- Phase 6 (DirectShow kernel driver): Test-signing via `bcdedit /set testsigning on`
- Future WHQL: Requires EV code signing certificate

## References
- Linux kernel driver: drivers/media/usb/gspca/konica.c
- gspca framework: drivers/media/usb/gspca/
- FCC database: https://fccid.io/EDUYC76
- DriverGuide: https://www.driverguide.com/driver/company/Intel/Camera/
