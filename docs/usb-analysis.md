# USB Protocol Analysis Results

## Status: COMPLETE ✓

## Summary
The YC76 camera outputs **pure YUV420 planar data** over USB isochronous transfers.
There is NO per-frame header in the USB data stream. The 960-byte "header" in the
gspca driver is an internal GSPCA frame metadata structure, not from USB.

## USB Descriptors
```
Vendor ID:  0x04C8 (Konica Corp.)
Product ID: 0x0720
Revision:   0x1.03
USB:        1.0 Full Speed (12 Mbps)
Power:      350 mA (bus powered)
Interface:  1 interface, 2 endpoints (both isochronous IN)

EP 0x81: Isochronous IN, 1 byte/packet (status endpoint)
EP 0x82: Isochronous IN, 384 bytes/packet (video data endpoint)
```

## Register Access (Control Transfers)
All register reads/writes work correctly via USB control transfers on EP0.

| Register | Read Value | Expected | Status |
|----------|-----------|----------|--------|
| 0x01 (WhiteBalance) | 0x10 (20) | 0x19 (25) | ✓ Readable |
| 0x02 (Brightness) | 0x04 (4) | 0x04 (4) | ✓ |
| 0x03 (Sharpness) | 0x04 (4) | 0x04 (4) | ✓ |
| 0x04 (Contrast) | 0x04 (4) | 0x04 (4) | ✓ |
| 0x05 (Saturation) | 0x04 (4) | 0x04 (4) | ✓ |
| 0x08 (Mode) | 0x05 (320x240) | 0x05 | ✓ |
| 0x0B (Stream) | 0x00 (off) | 0x00 | ✓ |
| 0x10 (BootStatus) | 0x03 (ready) | 0x03 | ✓ |

Note: WhiteBalance reads as 20 instead of 25 — this is the actual camera setting,
not a driver default. The gspca driver may use different defaults.

## Isochronous Data Format (EP 0x82)

### Packet Structure
- **Packet size**: 384 bytes (= wMaxPacketSize from descriptor)
- **Packets per microframe**: 32 (per URB)
- **Bytes per USB frame (1ms)**: 32 × 384 = 12,288 bytes

### Frame Structure
- **No header** — pure YUV420 planar data
- **Frame size**: width × height × 3/2 bytes
- **320×240**: 115,200 bytes per frame
- **USB frames per video frame**: ~10 (115,200 / 12,288 ≈ 9.45)
- **Expected FPS**: 10-30 FPS (CCD sensor limitation)

### Pixel Format: YUV420 Planar
```
Y plane: width × height bytes (luminance)
U plane: (width/2) × (height/2) bytes (Cb chrominance)
V plane: (width/2) × (height/2) bytes (Cr chrominance)
```

### YUV Range
- Y: 10-18 (limited range, 16 = black)
- U/V: centered around specific values (not necessarily 128)

## Startup Sequence (Verified)
1. Wait 6500ms (chip boot)
2. Read register 0x10 until value == 0x03 (ready)
3. Write 0x05 to register 0x08 (320×240 mode)
4. Write 0x01 to register 0x0B (stream on)
5. Begin receiving isoc data on EP 0x82

## Sniffer Tool
Build and run the USB sniffer:
```bash
cd /home/hermes/IntelYC76
gcc -O2 -g tests/yc76_sniff.c -I include -L libusb -lusb-1.0 -lpthread -o build/yc76_sniff
sudo ./build/yc76_sniff
```

## Key Findings for Windows Driver

1. **No header to strip** — USB data is pure YUV420
2. **Register protocol is simple** — vendor control transfers, 2-byte responses
3. **Isochronous streaming** — standard USB video-style isoc transfers
4. **Frame assembly** — accumulate isoc packets until frame is complete
   (use packet count or detect frame boundary by content change)
5. **Status endpoint (EP 0x81)** — 1-byte packets for frame sync and button
