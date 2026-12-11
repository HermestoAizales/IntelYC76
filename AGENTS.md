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

## Current Status (2026-11-22, Windows x64)

### Working (Windows)
- USB device enumeration: camera found at bus 3 device 4 (WinUSB-bound)
- Register access: reg 0x10 poll, mode set (0x08), stream-on (0x0B) all verified
- Isochronous streaming: 4 URBs (2 data EP 0x82 x384 bytes, 2 status EP 0x81 x1 byte)
  - Root-cause fix (2026-11-22): libusb never invokes transfer callbacks on
    its own worker threads; yc76_start_stream() now starts a dedicated event
    thread that pumps libusb_handle_events_timeout_completed() in a loop.
    Without it no callback ever fired and no frames reached the callback.
- hw_test.exe (tests/): PASS - 58 frames @ ~11.6 FPS (mode 3, 160x120b),
  16 frames @ ~3.2 FPS (mode 10, 320x240), clean stream stop (no timeout)
- All CLI commands work: list, info; DirectShow DLL smoke test passes 12/12

### Blocked / Known issues
- WinUSB isochronous streaming remains unstable long-term (libusb issue #909;
  async reads also stop after ~300-400 resubmits; packet resubmission corrupts
  stream data). The dedicated event thread pumps callbacks correctly, but
  Errors remain a watch item; libusbk/libusb0.sys would give more stable
  full-speed isoc and requires driver installation (needs user approval).
- yc76_stop_stream(): stop is bounded at 1500 ms; a timeout path leaves
  transfers allocated (same policy as before) to avoid use-after-free.
- libusb upgraded 1.0.22 -> 1.0.30 (WinUSB isoc submits return success;
  1.0.26+ fixed WinUSB isoc support).

### Update 2026-12-10 (Windows x64)
- Geometry re-validated as LINEAR for BOTH 160x136 and 320x240: on
  back-to-back captures of the same scene, the linear decode has smooth
  vertical coherence (mean |row diff| ~3 vs ~6-8 horizontal), while
  16x16 / 32x8 tiling hypotheses show |row diff| 25-52 (vertical seams).
  The vertical light streaks in renders are genuine CCD smear from bright
  windows - present in the raw data of both modes, not a decode error.
- Chroma order U-then-V confirmed; U/V planes coherent and temporally
  stable (max frame-to-frame delta: Y=12, U/V=6 over 4 consecutive frames).
- 320x240 (mode 10) streams clean: 300 x 384-byte blocks, 0 dropped,
  0 errors, ~3.0 FPS = USB full-speed isoc ceiling (384 B per 1 ms frame
  / 115,200 B per frame). YC76_RESOLUTIONS fps values corrected to the
  bandwidth ceilings (11 / 10 / 3) so FillBuffer sample timestamps match
  real time instead of running ~30-40% fast.
- Default startup format is now 320x240 (YC76_DEFAULT_RES_INDEX) because
  MPC-BE / VLC expose no UI for source-filter resolutions. User override:
  HKCU\Software\YC76Webcam with Resolution (REG_DWORD: 0=160x136,
  1=176x144, 2=320x240) and Format (REG_DWORD: 0=YUY2, 1=YV12).
- hw_test 2026-12-10: mode 3 = 57 frames @ 11.4 FPS, mode 10 = 18 frames
  @ 3.0 FPS, both 0 dropped / 0 errors. smoke_test: 0 failures.
- 320x240 CHROMA BUG FIXED via priv register: player screenshots (VLC/MPC-BE)
  showed vertical hue columns; offline render of raw mode-10 frames matched
  them exactly, so the defect was in the camera data, not the DShow path.
  Brute-force over chroma placements (lin/colmaj/tiles) + edge-corr scoring:
  priv 0x05 (mode idx 10) edge-corr 0.04 (chroma = hue columns), priv 0x06
  (idx 11) edge-corr 0.62 = natural (160x136 ref: 0.61). FindModeForFormat
  now prefers priv 0x06 for 320x240. hw_test mode 11: 17 frames @ 2.8 FPS,
  0 dropped / 0 errors. Remaining 320x240 artifacts are sensor-side: CCD
  smear from bright windows + orange chroma fringing on high-contrast edges.
- Default resolution revised to 160x136 (YC76_DEFAULT_RES_INDEX 0): the
  priv-0x06 fix made 320x240 structurally correct (edge-corr 0.62, log
  confirms "mode 11 set" in both players), but user re-test still called the
  image distorted - at 320x240 the sensor's chroma fringing hits 4x the pixel
  count on top of the 3 fps isoc ceiling. Offline renders prove the fringe/
  smear are sensor-side in ALL modes (160x136 edge-corr 0.61, 176x144 0.62,
  same complementary orange/teal edge fringe). 160x136 @ 11 fps is the
  webcam-like default; 320x240 stays one registry value away
  (HKCU\Software\YC76Webcam\Resolution = 2).
- Register sweeps 2026-12-10 (tests/wb_sweep.c, gspca off->write->on per
  step): white-balance reg 0x01 has almost NO chroma effect (U 124.5-125.2,
  V 127.2-129.1 across 0-32) - it is NOT the color-cast lever. Brightness
  reg 0x02 is luma gain only (v9: meanY 88.5 vs ~50 at v0-6). Saturation
  reg 0x05 IS the chroma-amplitude knob (v0 ~neutral U 127.3/V 127.9, v9
  max chroma); renders show the orange/teal edge fringing scales with it,
  so YC76_SAT_DEFAULT lowered 4 -> 2 (halves fringe; VPA can raise it).
- Register writes WHILE isoc URBs are in flight stall frame assembly (first
  wb_sweep run hung: isoc callback fired, no frame callback ever) - confirms
  the off->write->on sequence requirement (gspca sd_s_ctrl, filter VpaSet).
- OnThreadCreate step 3b now writes all five VPA defaults into the chip at
  init ("OTC 4b: VPA defaults applied"): players only QUERY ProcAmp defaults
  (GetRange/Get), they never write them, so hardware kept stale experiment
  values and contradicted the documented defaults.
- Full configuration surface (2026-12-10, user request: MPC-BE/VLC show no
  ProcAmp UI): HKCU\Software\YC76Webcam now carries ALL five ProcAmp controls
  (Brightness/Contrast/Saturation/Sharpness/WhiteBalance, REG_DWORD, native
  0..9 / 0..33 ranges) next to Resolution/Format. Filter reads them at OTC 4b,
  VpaGet falls back to them while the device is closed, and VpaSet persists
  app-side changes back - cfg tool and ProcAmp-aware apps stay in sync.
- cfg/Yc76Cfg.cs + cfg/build_cfg.bat: WinForms config tool (compiled with the
  in-box .NET Framework csc.exe, no SDK), sliders for the five controls plus
  resolution/format combos; "Von Kamera lesen" and live "Anwenden" go through
  libusb P/Invoke with the gspca off->write->on sequence and only work while
  no player holds the camera, otherwise registry-only ("gilt ab nächstem
  Player-Start"). yc76cfg.exe verified to launch (GUI up, no crash).
- NOTE: rebuilding yc76filter.dll needs MPC-BE closed - Windows locks the
  loaded image (LNK1104). The registered DLL on disk lags the source until
  the player is restarted once with it closed.
- Negotiation policy v1 (2026-12-10, VLC-320x240@3fps fix; both halves
  since SUPERSEDED - the format half by policy v2, the resolution-
  is-the-contract half by policy v3 below - the logging/trace
  findings stand): the full
  negotiation logging (commit 9292112, formerly 4054f19 before the
  2026-12-11 author-identity rewrite to HermestoAizales) + the VLC session trace (pid
  39588) proved the root cause: the 2026 quartz enumerates via
  GetStreamCaps, commits the enumerated types through SetFormat IN
  ORDER and keeps the LAST commit (VLC sweep: 160x136 YUY2 ->
  160x136 YV12 -> 176x144 YV12 -> 320x240 YV12 -> pin ended on
  mode 11 @ 3 fps), while MPC-BE simply takes index 0. The filter
  now treats the CONFIGURED format (registry HKCU\Software\YC76Webcam
  Resolution/Format, else compiled default) as a fixed contract,
  like a regular webcam driver:
  - GetStreamCaps enumeration ROTATION (both faces): index 0 =
    configured format, rest follows in table order (identity with
    the default cfg - players see the same order as before).
  - SetFormat / videocontrol SetMode / pin SelectFormat /
    iamvideodevice SetCaptureFormat / ipin SetMediaType: requests
    not matching the configured format are acknowledged with S_OK
    but NOT applied (logged "-> IGNORED"); S_OK keeps the caller's
    all-S_OK sweep flow intact. Matching requests apply with the
    TABLE fps (caller AvgTimePerFrame is advisory).
  - GetMediaType/GetFormat/CheckMediaType unchanged: they already
    mirror the current mode, which the policy now pins to the
    configured format. Resolution stays registry-only.
  - Build green (only known warnings), smoke_test 0 failures,
    default still 160x136 YUY2 (sz=43520). Awaiting user VLC
    re-test; the new trace logs every IGNORED decision.
- Negotiation policy v2 (2026-12-10, OBS black-video fix): OBS showed
  a black image while VLC/MPC-BE worked. Root-cause chain (OBS log
  2026-12-10 21-43-43 + libdshowcapture master source + yc76.log
  traces pids 40616/41700): libdshowcapture's ClosestVideoMTCallback
  scores planar formats ABOVE packed ones (GetFormatRating: I420/
  NV12/YV12 group = 0, YVYU/YUY2/UYVY group = 5), so OBS' default
  config (useDefaultConfig -> internalFormat = Any) picks 160x136
  YV12 from our enumeration, commits it via IAMStreamConfig::SetFormat
  (device.cpp:337) and then locks its CapturePin to
  expectedSubType = YV12 (device.cpp:363). Policy v1 answered
  S_OK-but-IGNORED (configured = YUY2); libdshowcapture trusted the
  S_OK and never re-read the type, ConnectDirect offered our YUY2 pin
  -> CapturePin::IsValidMediaType rejected the subtype (capture-
  filter.cpp:328) -> VFW_E_NO_ACCEPTABLE_TYPES (0x80040207) /
  VFW_E_CANNOT_CONNECT (0x80040217) -> Run never happened -> no OTC
  -> black video. OBS' error text "owner SID on a per-user
  subscription doesn't exist" is a bogus FormatMessage collision
  (EVENT_E_INVALID_PER_USER_SID) - red herring. The bare-type
  CheckMediaType probes seen only in OBS sessions (maj=Video,
  sub/formattype/cbFmt=0) come from CapturePin::connectedMediaType
  (capture-filter.cpp:38); rejecting them is NOT fatal - Quartz keeps
  offering the pin's real type. Fix - policy v2 "the RESOLUTION is
  the contract, the FORMAT is negotiable within it": streamconfig
  SetFormat / ipin SetMediaType / pin SelectFormat (also reached via
  iamvideodevice SetCaptureFormat) now APPLY a format change when the
  requested resolution equals the configured one (table fps; caller
  AvgTimePerFrame stays advisory); resolution mismatches remain
  S_OK+IGNORED. videocontrol SetMode keeps the CURRENT format
  (m_formatIndex) on a same-resolution no-op so a negotiated format
  is not reset. m_cfgResIndex/m_cfgFmtIndex stay the immutable
  registry contract (EnumEntry rotation index 0). Effect: OBS gets
  its YV12 160x136 applied -> CapturePin matches -> connect + OTC +
  frames. VLC's sweep now ends on 160x136 YV12 (last applied commit
  at the configured resolution) instead of YUY2 - same image content
  (plane order only, converter audited); MPC-BE unchanged (index 0 =
  configured YUY2). Built STAGED (OBS pid 41700 held the registered
  DLL, LNK1104): build green (only known warnings), smoke_test 0
  failures, default media type still YUY2 160x136 (sz=43520).
  Staged DLL: %TEMP%\opencode\yc76-stage\ - copy to
  dshow\build\Release\ once OBS is closed, then re-test OBS + VLC
  regression.
- Option C - enumeration limited to the configured resolution
  (2026-12-10, OBS resolution-dropdown trap, user decision; the
  enumeration half is SUPERSEDED by Policy v3 below - the trap
  analysis stands): the
  policy-v2 fix made 160x136 work in OBS, but the black-video trap
  at OTHER resolutions remained: libdshowcapture builds OBS'
  resolution dropdown from our GetStreamCaps enumeration, so
  176x144 / 320x240 were selectable; picking one got SetFormat
  S_OK-but-IGNORED (policy v2: resolution is the registry
  contract), libdshowcapture trusted the S_OK (device.cpp only
  checks FAILED(hr), never re-reads the type) and locked its
  CapturePin to the requested subtype -> subtype mismatch ->
  0x80040207 / 0x80040217 -> black video (verified: yc76.log
  trace pid 36508 22:30-22:32 + OBS log 22-30-23). Fix (option C,
  user's choice): GetStreamCaps / EnumEntry list ONLY the
  configured resolution - index 0 = configured format, index 1 =
  the other pixel format (both faces: 2026 GetStreamCaps + 1999
  GetStreamCaps1999); GetNumberOfCapabilities (both faces) reports
  YC76_NUM_FORMATS (2); index >= 2 -> E_INVALIDARG. The old
  rotation through all 3 resolutions is gone. Effect: OBS'
  dropdown can only offer the configured resolution (default
  160x136) -> no trap entry -> no black video; a foreign
  resolution hardcoded by a caller degrades gracefully (closest
  = configured resolution -> SetFormat applies -> image). Other
  resolutions stay one registry value away
  (HKCU\Software\YC76Webcam\Resolution = 0/1/2, yc76cfg tool) +
  app restart - webcam-driver-like. The legacy IAMVideoDevice
  surface (GetNumberOfCaptureFormats/GetCaptureFormat) is
  unchanged: OBS/MPC-BE/VLC do not use it and SetCaptureFormat
  at non-configured resolutions is still policy-guarded. The
  policy-v2 resolution guard in SetFormat / SelectFormat /
  SetMediaType remains as the safety net. Built IN PLACE (no
  player held the DLL): build green (only known warnings),
  smoke_policy 21/21 PASS (new P5 checks: count == 2, index 0/1
  at configured resolution, index 2 -> E_INVALIDARG), smoke_test
  0 failures. Deployed to the registered path
  dshow\build\Release\yc76filter.dll (236544 B, 22:53). Awaiting
  user OBS re-test (dropdown: only 160x136) + VLC/MPC-BE
  regression. User re-test passed 2026-12-10 23:0x ("es wird nun
  nur noch 160x136 angeboten") - trap gone - but asked for the
  other resolutions to come back: Policy v3 below.
- Policy v3 - dynamic resolutions (2026-12-10, user request:
  176x144 / 320x240 wieder verfügbar machen, OHNE die
  Schwarzbild-Falle). Key insight that makes this safe: the
  hardware mode register (0x08) is written ONLY at stream start
  (OnThreadCreate step 3 derives it from the current software
  state via FindModeForFormat), so a resolution change while the
  stream is STOPPED is a pure software update - no register
  write, no isoc race (off->write->on requirement untouched).
  Changes:
  - EnumEntry / GetStreamCaps enumerate the FULL table again
    (3 res x 2 formats = 6, both faces); order: index 0 =
    configured (MPC-BE takes index 0), LAST index = configured
    resolution / other format (the 2026 quartz sweep commits
    every enumerated type IN ORDER and keeps the LAST commit -
    VLC therefore still lands on the fast default, not
    320x240@3fps), middle slots = the other resolutions in
    table order, both formats each.
  - SetFormat / videocontrol SetMode / pin SelectFormat / ipin
    SetMediaType APPLY a table resolution change now, like a
    regular webcam driver - with two safety rails: unknown
    resolution -> S_OK+IGNORED (sweep-safe), resolution change
    WHILE the stream runs (m_bUsbStarted) -> S_OK+IGNORED
    (hardware safety; OBS/libdshowcapture runs SetupVideoCapture
    before Run, so its SetFormat arrives stopped). Format-only
    changes stay applicable at any time (pure software
    conversion, policy v2's OBS path unchanged). Table fps
    applies; caller AvgTimePerFrame stays advisory.
    m_cfgResIndex/m_cfgFmtIndex remain the registry contract =
    the two enumeration anchors, never rewritten by callers.
  - Effect: OBS' dropdown offers 160x136 / 176x144 / 320x240
    again, every entry deliverable -> no trap entry left.
    Known 320x240 tradeoffs stay (user's own finding): 3 fps
    isoc ceiling + sensor-side CCD smear / orange chroma
    fringing; 176x144 = mode 5 @ ~10 fps, edge-corr 0.62
    (structurally ok). SetMode keeps the CURRENT pixel format
    on a resolution switch (a negotiated format is not reset).
  - Built IN PLACE (no player held the DLL): build green (only
    known warnings), smoke_policy 24/24 PASS (P3 flipped: table
    resolution change APPLIED; new P3b: unknown 640x480 ->
    S_OK+IGNORED, state unchanged via SameType; P5: 6 entries,
    index 0 = configured, last = configured/other format, every
    entry a table resolution, index 6 -> E_INVALIDARG),
    smoke_test 0 failures. Deployed to the registered path
    dshow\build\Release\yc76filter.dll (236544 B, 22:59).
    Awaiting user re-test: OBS (dropdown = 3 resolutions,
    switching works) + VLC/MPC-BE regression.
- Policy-v3 regression test (tests/smoke_policy.cpp, 2026-12-10):
  COM-level gate without camera/OBS/graph. Builds against the project's
  ds99.h (/I..\dshow) with locally defined media GUIDs (reduced SDK has
  no strmiids.h; the DLL's IID_IAMStreamConfig resolves to C6E13340,
  proven by strmiids.lib byte-search + live trace) and a verbatim
  VIDEOINFOHEADER copy from um\amvideo.h. Checks: basics (exports,
  DllGetClassObject, CreateInstance, EnumPins, pin QI C6E13340),
  P1 GetFormat reference, P2 SetFormat(other format, same res) MUST be
  APPLIED (the OBS path), P3 (policy v3) SetFormat(other TABLE
  resolution) is APPLIED (dynamic switch; the stream is not running,
  so the hardware mode - written only at stream start - picks up the
  new shape), P3b SetFormat(unknown 640x480) stays S_OK + IGNORED
  (before/after SameType compare - state-independent), P4 reference
  resolution+format restored, P5 (policy v3) 6 x VIDEO_STREAM_CONFIG_
  CAPS - the FULL table is enumerated - + index 0 = configured
  reference + last index = configured resolution / other format (the
  sweep lands on the default) + every entry carries a table
  resolution + index count -> E_INVALIDARG.
  Build: cl /EHsc /MD /O2 /W3
  /I..\dshow smoke_policy.cpp /link ole32.lib /OUT:smoke_policy.exe;
  run: smoke_policy.exe [dll-path]. Verified 2026-12-10: staged v2 DLL
  = 19/19 PASS (exit 0); negative control against the still-registered
  v1 DLL = exactly 1 FAIL (P2 format change APPLIED, exit 1) - the test
  discriminates v1 from v2 precisely. Allocation note: the test's
  AM_MEDIA_TYPE structs live on the stack; only pbFormat blocks are
  CoTaskMemAlloc'd (free those, never the struct itself).

- Hang fix + frame-death fix (2026-12-10, OBS AppHangB1 session
  23-01-32): the OBS shutdown hang ("Shutting down" 23:02:53 ->
  AppHangB1 kill 23:03:21) and the frames dying mid-session before
  it were traced to TWO code-verified bugs:
  (1) FRAME DEATH: the frame callback is GLOBAL in yc76_stream.c
  (g_frame_cb) and Yc76Pin::Teardown cleared it UNCONDITIONALLY.
  Every throw-away enumeration instance (~Yc76Pin -> Teardown,
  usb_started=0, OTC never ran - e.g. the OBS UI device-enumeration
  bursts) killed the callback of the actively streaming instance.
  Timeline proof (yc76.log + OBS log): the enumeration burst at
  23:02:00.8 coincides to the millisecond with the last frame of
  the 176x144 session, 23:02:00.833. The earlier 160->176 switch
  survived only because frames were still flowing when the new
  OTC re-registered the callback.
  (2) HANG: FillBuffer waited for frames in an endless 100 ms-chunk
  loop checking only m_bUsbStarted - which only Teardown clears,
  and Teardown runs in OnThreadDestroy AFTER the command loop that
  the wedged worker never reaches (circular). CheckRequest runs
  BETWEEN FillBuffer calls, never inside one, so
  CSourceStream::Inactive -> Stop -> CallWorker(CMD_STOP) waited on
  a worker stuck in FillBuffer forever -> EVERY graph close hung
  (this is also why the 320x240 attempt "delivered nothing": the
  previous 176x144 instance's graph close never finished).
  Fixes: (a) m_bCallbackSet ownership flag - OTC step 6 sets it,
  Teardown clears the global callback ONLY if THIS instance
  registered it; throw-away instances leave it alone. Teardown now
  logs "callback_set=%d" so the log shows the decision.
  (b) FillBuffer stall guard YC76_FILL_STALL_TIMEOUT_MS (5000 ms):
  no frame for 5 s -> log "FillBuffer: STALL" + S_FALSE (EOS);
  DoBufferProcessingLoop then unwinds to the command loop and
  Stop/Exit/Close complete. The window dwarfs the slowest mode's
  frame interval (320x240 @ 3 fps = 333 ms) plus the post-stream-on
  warm-up transient, so it never fires on a live stream. Worst-case
  graph close is now bounded (~5 s stall + ~1.5 s yc76_stop_stream)
  instead of infinite. The documented WinUSB isoc long-run
  instability (transfers stopping after ~300-400 resubmits) stays a
  watch item - the guard converts it from a hang into a bounded EOS.
  Built IN PLACE (no player held the DLL; registered path = build
  output), build green (only known warnings), smoke_test 0
  failures, smoke_policy 0 failures. User re-test PASSED
  2026-12-10 ("schein ok - commit!"): stable live video, clean
  shutdown, no AppHangB1. FINAL commit follows.

### Historical (2026-06-25)
See git log for the Linux-era items: V4L2 capture (115,200-byte YUV420 frames),
ctinfo/enumeration on Linux ARM64.

## Build Status

| Target        | Status | Notes |
|---------------|--------|-------|
| Linux ARM64   | ✓ OK   | gcc src/*.c -lusb-1.0 -o build/yc76ctl |
| Windows x64   | ✓ OK   | MSBuild yc76filter.sln /p:Configuration=Release (VS BuildTools) |
| DirectShow DLL| ✓ OK   | builds; smoke test 12/12 PASS (tests/smoke_test.exe) |
| Hardware stream| ✓ OK  | hw_test.exe (2026-12-10): mode 3 = 57 @ ~11.4 FPS, mode 10 = 18 @ ~3.0 FPS (USB isoc ceiling), 0 dropped / 0 errors |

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

### Windows x64 (DirectShow DLL)
```batch
cd dshow
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" yc76filter.sln /p:Configuration=Release /p:Platform=x64 /m
```
Produces `dshow\build\Release\yc76filter.dll` (plus `libusb-1.0.dll`).

### Smoke test (DLL loads + COM registration path)
Compile tests/smoke_dll.cpp with cl.exe (VS BuildTools x64 env):
```batch
cl.exe /EHsc /nologo /MD /O2 smoke_dll.cpp /link /SUBSYSTEM:CONSOLE /OUT:smoke_test.exe
```
Then run: `smoke_test.exe ..\dshow\build\Release\yc76filter.dll`
Expected: all checks PASS (LoadLibrary, DllGetClassObject, CreateInstance, AddRef/Release, DllCanUnloadNow). Exit code 0.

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
EP 0x82 Isochronous IN: 384 bytes/packet (KONICA420: next 256 Y + next 64 U + next 64 V - linear chunks, NOT 16x16 macroblocks)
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

### Video Format (VERIFIED 2026-11-23, corrected 2026-12-10, see docs/format.md)
- KONICA420: NOT planar! Block-interleaved: each 384-byte packet carries
  the NEXT linear run of each plane: next 256 Y + next 64 U + next 64 V
  (matches libv4l's v4lconvert_konica_yuv420_to_yuv420 and the original
  konicawc driver). NO 16x16 macroblock geometry - chunks are linear.
- Decode: de-interleave per block into Y/U/V planes
  (src/yc76_video.c: yc76_yuv420p_to_planes / yc76_yuv420p_to_yv12)
- NO per-frame header in USB data
- Frame size: width × height × 3/2 = (width×height/256) × 384 bytes
  (e.g. 320×240: 300 blocks × 384 = 115,200 bytes; 160×136: 85 × 384 = 32,640)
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
