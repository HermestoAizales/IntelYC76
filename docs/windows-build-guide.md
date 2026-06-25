# YC76 DirectShow Filter - Windows Build Guide

## Prerequisites

1. **Visual Studio 2022** (Community or higher)
   - Workload: "Desktop development with C++"
   - Individual components: Windows SDK, WDK

2. **Windows SDK** (10.0.22621.0 or later)
   - Included with Visual Studio installer

3. **WDK** (matching SDK version)
   - Download from: https://learn.microsoft.com/en-us/windows-hardware/drivers/download-the-wdk

4. **DirectShow BaseClasses**
   - Location: `C:\Program Files (x86)\Windows Kits\10\Samples\win7samples\multimedia\directshow\baseclasses`
   - Or clone: https://github.com/microsoft/Windows-classic-samples
   - Build: Open `baseclasses.sln` in Visual Studio, build for x64 Release

5. **libusb for Windows**
   - Download: https://github.com/libusb/libusb/releases
   - Copy `libusb.h` to include path
   - Copy `libusb-1.0.lib` and `libusb-1.0.dll` to lib path

## Project Setup

### Create new project
1. File → New → Project → Visual C++ → Windows Desktop → Dynamic-Link Library (DLL)
2. Name: `yc76filter`
3. Location: `C:\Projects\IntelYC76\dshow\` (or wherever)
4. Check "Place solution and project in same directory"

### Project properties
```
Configuration: Release
Platform: x64

C/C++ → General → Additional Include Directories:
  $(WindowsSDK_IncludePath)
  C:\path\to\libusb\include
  C:\path\to\baseclasses

C/C++ → Preprocessor → Preprocessor Definitions:
  WIN32;_WINDOWS;_USRDLL;YC76FILTER_EXPORTS

Linker → General → Additional Library Directories:
  $(WindowsSDK_LibraryPath)\x64
  C:\path\to\libusb\lib
  C:\path\to\baseclasses\Release

Linker → Input → Additional Dependencies:
  strmbase.lib
  libusb-1.0.lib
  ole32.lib
  oleaut32.lib
  winmm.lib
  advapi32.lib

Linker → System → SubSystem:
  Windows (/SUBSYSTEM:WINDOWS)

Linker → Advanced → Entry Point:
  DllMainCRTStartup

Build Events → Post-Build Event:
  regsvr32 "$(TargetPath)"
```

### Add files
- Add `Yc76Filter.h`, `Yc76Filter.cpp`, `Yc76Guids.h`, `Yc76.def`
- Add `yc76.h`, `yc76_usb.c`, `yc76_stream.c`, `yc76_video.c` (from ../src/)

## Building

1. Open `yc76filter.sln` in Visual Studio
2. Select Release + x64
3. Build → Build Solution (Ctrl+Shift+B)
4. Output: `yc76filter.dll`

## Installation

### Development (test-signing):
```cmd
bcdedit /set testsigning on
regsvr32 yc76filter.dll
```

### Production (signed):
```cmd
signtool sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 yc76filter.dll
regsvr32 yc76filter.dll
```

## Testing

1. Open Windows Camera app → should see "Intel YC76 Digital Color Camera"
2. Open Device Manager → Cameras → should list the camera
3. Open Teams/Zoom → Camera settings → select "Intel YC76 Digital Color Camera"

## Troubleshooting

- "Class not registered": Run `regsvr32 yc76filter.dll` as Administrator
- "Entry point not found": Make sure BaseClasses are built as Release x64
- "Access denied": Run Visual Studio as Administrator
- Camera not appearing: Check Device Manager for driver issues with WinUSB
