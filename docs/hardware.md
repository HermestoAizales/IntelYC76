# Intel YC76 Hardware Specification

## USB Device Descriptor
```
Vendor ID:  0x04C8 (Konica Corporation / Chicony Electronics)
Product ID: 0x0720
Revision:   0x0103
Device Name: "Digital Color Camera"
FCC ID:     EDUYC76 (Konica Minolta Business Technologies, Inc., 1997-08-14)
```

## Chipset
- Main chip: Konica (Chicony) USB Bridge + ISP
- Sensor: CCD (Charge-Coupled Device)
- No dedicated DSP — image processing on host CPU
- Architecture: "Dumb bridge" — streams raw CCD data over USB

## Pinout / Connector
- USB Type-A connector (USB 1.1 Full-Speed, 12 Mbps)
- Bus-powered (no external power)
- Snapshot button on camera case (wired to EP 0x81 status packets)

## USB Endpoints
| Endpoint | Address | Type        | Direction | Max Packet | Description |
|----------|---------|-------------|-----------|------------|-------------|
| EP0      | 0x00    | Control     | Bidir     | 64         | Register R/W |
| EP1 IN   | 0x81    | Isochronous | IN        | Varies     | Status (1 byte/packet) |
| EP2 OUT  | 0x82    | Isochronous | IN        | Varies     | Video data |

## Register Map

### Control Registers (EP0, Vendor Transfers)

| Register | Index | Access | Range    | Default | Description |
|----------|-------|--------|----------|---------|-------------|
| 0x01     | 0x01  | RW     | 0-33     | 25      | White Balance |
| 0x02     | 0x02  | RW     | 0-9      | 4       | Brightness |
| 0x03     | 0x03  | RW     | 0-9      | 4       | Sharpness |
| 0x04     | 0x04  | RW     | 0-9      | 4       | Contrast |
| 0x05     | 0x05  | RW     | 0-9      | 4       | Saturation |
| 0x08     | 0x08  | RW     | 0x00-0x0B| 0x0A    | Resolution/Mode select |
| 0x0B     | 0x0B  | RW     | 0-1      | 0       | Stream Control (0=off, 1=on) |
| 0x0D     | 0x0D  | W      | 0        | -       | Init (write 0) |
| 0x10     | 0x10  | R      | 1-3      | -       | Boot Status (3=ready) |

### Mode Resolution Table (Register 0x08)

| priv value | Resolution | Scan type | Actual height (notes) |
|------------|------------|-----------|----------------------|
| 0x00       | 176x144    | cropped   | 144 |
| 0x01       | 176x144    | cropped   | 144 |
| 0x02       | 176x144    | cropped   | 144 |
| 0x03       | 176x144    | cropped   | 144 |
| 0x04       | 176x144    | binned    | 144 |
| 0x05       | 320x240    | progressive | 240 |
| 0x06       | 320x240    | progressive | 240 |
| 0x07       | 160x120    | cropped   | 120 |
| 0x08       | 160x120    | cropped   | 120 |
| 0x09       | 160x120    | binned    | 136 (note: not 120!) |
| 0x0A       | 160x120    | binned    | 136 (DEFAULT) |
| 0x0B       | 160x120    | cropped   | 120 |

## USB Protocol Details

### Control Transfer: Register Write
```
bmRequestType: 0x40 (USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_DEVICE)
bRequest:      0x02
wValue:        register value
wIndex:        register index
Data:          none
Timeout:       1000ms
```

### Control Transfer: Register Read
```
bmRequestType: 0xC0 (USB_DIR_IN | USB_TYPE_VENDOR | USB_RECIP_DEVICE)
bRequest:      0x03
wValue:        0
wIndex:        register index
Data:          2 bytes (response)
Timeout:       1000ms
```

### Isochronous Data Format

**Data URBs (EP 0x82):**
- Transfer buffer length > 32 bytes
- Contains raw pixel data for current frame
- Multiple packets per frame (frame assembled from consecutive data URBs)

**Status URBs (EP 0x81):**
- Transfer buffer length = 1 byte per packet
- Packet meanings:
  ```
  Bit 7 = 1: Frame start (frame number in bits 0-6)
  Bit 7 = 0: Continuation
  Bit 0 = 1: Drop packet (padding data, skip)
  Bit 0 = 0: Keep packet
  Bit 4 = 1: Snapshot button pressed
  Bit 4 = 0: Button not pressed
  ```

### Frame Assembly Logic
1. Data URB arrives → store as "pending data URB"
2. Status URB arrives:
   - If bit 7 set → emit LAST_PACKET + FIRST_PACKET (new frame starts)
   - If bit 0 set → skip (padding)
   - Otherwise → emit INTER_PACKET with data from pending data URB
3. Match data/status URBs by frame number (bits 0-6 in status byte)

## Startup Sequence
```
1. Wait 6500ms (chip boot time)
2. Loop up to 20 times:
   a. Read register 0x10
   b. If value == 3 → chip ready, break
   c. Wait 100ms
3. Write 0 to register 0x0D (init)
4. Write mode value to register 0x08 (resolution select)
5. Write 1 to register 0x0B (stream on)
6. Create and submit isoc URBs
```

## References
- Linux kernel source: `drivers/media/usb/gspca/konica.c`
- gspca framework: `drivers/media/usb/gspca/gspca.h`
- Original V4L1 driver: `drivers/media/video/usbvideo/konicawc.c` (by Simon Evans, 2002)
