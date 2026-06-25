# USB Protocol Analysis

## Status: PENDING — needs actual USB sniffing

## Setup
To verify the KONICA420 format and discover unknown protocol details:
1. Install Wireshark + USBCap on Windows, or
2. Use a USB hardware analyzer (USBlyzer, Beagle)

## What to capture
1. Device enumeration (USB descriptors)
2. Register writes during startup (yc76_init_device sequence)
3. Isochronous data stream (EP 0x82 + EP 0x81)

## Expected findings
- Exact contents of 960-byte header
- Actual isoc packet sizes
- Frame boundaries and timing
- Button press events

## Linux reference
```bash
# On Linux with gspca_konica loaded:
lsusb -d 04c8:0720 -v          # Full descriptor
v4l2-ctl --list-formats -d /dev/video0
v4l2-ctl --all -d /dev/video0
dmesg | grep -i konica         # Driver messages
```

## Notes
- The gspca_konica driver is well-documented and the protocol is fully known
- Main unknown: exact contents of 960-byte header (likely frame counter + timing)
- The driver handles all protocol details, so USB sniffing is for verification only
