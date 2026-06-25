# Windows Driver Development Plan

## Overview
Two approaches for Windows 11 support:

### Approach A: User-Mode Application (Phase 1-5)
- Uses libusb for USB communication
- No kernel driver, no signing required
- CLI tool + optional SDL2 display
- Works immediately on Windows 11

### Approach B: DirectShow Source Filter (Phase 6)
- Kernel-mode filter driver (AVStream)
- Camera appears as standard Windows webcam
- Compatible with Camera app, Teams, Zoom, etc.
- Requires test-signing or WHQL

## DirectShow Filter Architecture

```
┌──────────────────────────────────────────────────────────────────┐
│                        Windows Application                       │
│                    (Camera, Teams, Zoom, etc.)                    │
└──────────────────────────────┬───────────────────────────────────┘
                               │ DirectShow Graph
┌──────────────────────────────▼───────────────────────────────────┐
│                    Yc76SourceFilter                              │
│  ┌─────────────────────────────────────────────────────────────┐ │
│  │  Yc76Pin (Output)                                           │ │
│  │  - IAMStreamConfig (format negotiation)                     │ │
│  │  - IAMVideoControl (frame rate, etc.)                       │ │
│  │  - ThreadProc (frame delivery loop)                         │ │
│  └──────────────────────────┬──────────────────────────────────┘ │
└─────────────────────────────┼────────────────────────────────────┘
                              │ Internal callback
┌─────────────────────────────▼────────────────────────────────────┐
│                    USB Communication Layer                        │
│  ┌─────────────────────────────────────────────────────────────┐ │
│  │  libusb (WinUSB backend)                                    │ │
│  │  - Device enumeration                                       │ │
│  │  - Control transfers (register R/W)                         │ │
│  │  - Isochronous streaming (video data)                       │ │
│  └──────────────────────────┬──────────────────────────────────┘ │
└─────────────────────────────┼────────────────────────────────────┘
                              │ USB
┌─────────────────────────────▼────────────────────────────────────┐
│                    Intel YC76 Camera (Hardware)                   │
└──────────────────────────────────────────────────────────────────┘
```

## Supported Output Formats (DirectShow)

| Format     | FourCC | Bits/Pixel | Description |
|------------|--------|------------|-------------|
| YUY2       | YUY2   | 16         | YUV 4:2:2 interleaved (most compatible) |
| YV12       | YV12   | 12         | YUV 4:2:0 planar (better quality) |

## Supported Resolutions

| Resolution | FPS (est.) | YUY2 buffer | YV12 buffer |
|------------|------------|-------------|-------------|
| 160x120    | 15-30      | 38,400      | 28,800      |
| 176x144    | 15-30      | 50,688      | 38,016      |
| 320x240    | 10-15      | 153,600     | 115,200     |

Note: Actual FPS depends on USB 1.1 bandwidth and sensor capabilities.

## DirectShow Integration Details

### Filter Merit
```cpp
MERIT_NORMAL  // Appears in device list, not forced
```

### Pin Categories
```cpp
PIN_CATEGORY_CAPTURE    // Not preview (separate capture pin)
PIN_CATEGORY_PREVIEW    // Optional preview pin
```

### UVC Compatibility Layer
For full Windows Camera App compatibility, the filter should:
1. Implement `IAMCameraControl` (optional, for exposure control)
2. Implement `IAMVideoProcAmp` (for brightness/contrast via DirectShow)
3. Expose UVC-style property sets (optional, for Windows 10+ Camera App)

### Media Types
```cpp
// Major: MEDIATYPE_Video
// Subtype: MEDIASUBTYPE_YUY2 or MEDIASUBTYPE_YV12
// Format: VIDEOINFOHEADER
// bmiHeader.biCompression = MAKEFOURCC('Y','U','Y','2')
// bmiHeader.biBitCount = 16 (YUY2) or 12 (YV12)
```

## Build Requirements

### Windows SDK + WDK
- Windows 11 SDK (10.0.22621.0+)
- WDK for Windows 11 (matching SDK version)
- Visual Studio 2022 (Community or higher)

### Libraries
- DirectShow BaseClasses (from Windows SDK or GitHub: microsoft/Windows-classic-samples)
- libusb-1.0 (built for Windows or via vcpkg)

### Build Steps
1. Install Visual Studio 2022 with "Desktop development with C++"
2. Install Windows SDK + WDK
3. Build DirectShow BaseClasses (strmbase.lib)
4. Build libusb for Windows
5. Build yc76filter.dll
6. Register: `regsvr32 yc76filter.dll`

## Installation

### Test-Signing (Development)
```cmd
bcdedit /set testsigning on
```
Then the filter DLL can be registered without WHQL.

### Production (Distribution)
1. Obtain EV code signing certificate
2. Sign the DLL: `signtool sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 yc76filter.dll`
3. Submit to Microsoft WHQL portal for attestation signing
4. Or: Use WHQL signing service

## Testing Checklist
- [ ] Device appears in Device Manager under "Cameras"
- [ ] Windows Camera app shows video
- [ ] Teams/Zoom detects the camera
- [ ] Frame rate is stable
- [ ] No USB disconnects after 1 hour
- [ ] Brightness/contrast controls work
- [ ] Multiple resolution modes available
- [ ] Clean shutdown (no crashes on unplug)

## References
- Microsoft DirectShow docs: https://learn.microsoft.com/en-us/windows/win32/directshow/
- AVStream Sample: https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/avstream-sample-drivers
- Windows Driver Samples: https://github.com/microsoft/Windows-driver-samples
- DirectShow BaseClasses: https://github.com/microsoft/Windows-classic-samples/tree/main/Samples/Win7Samples/multimedia/directshow/baseclasses
