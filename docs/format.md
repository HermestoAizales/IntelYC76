# KONICA420 Pixel Format Specification

## Overview
The Intel YC76 camera outputs video in the **KONICA420** format. Despite the
"420" name this is **NOT planar YUV420** — it is a **block-interleaved**
YUV 4:2:0 layout. The frame is the concatenation of 384-byte isochronous
packets, and **each packet carries the NEXT linear run of each plane**:

```
packet k (384 bytes) = next 256 bytes of Y + next 64 bytes of U + next 64 bytes of V
                       (linear raster run,   (linear run of 64     (linear run of 64
                        NOT a 16×16 tile)     chroma samples)       chroma samples)
```

**Correction 2026-12-10:** this document used to describe each packet as one
16×16 macroblock. That is WRONG, disproven two ways:
1. The authoritative decoders treat the chunks as plain linear runs. The
   original konicawc driver (Simon Evans, 2002) appends each packet's 256 Y
   bytes linearly to the Y plane (`frame->data + curline*256`,
   `maxline = yplanesz/256`) and the 64/64 chroma chunks to the U/V planes;
   libv4l's `v4lconvert_konica_yuv420_to_yuv420()` memcpy()s 256/64/64 per
   block into the planes — no macroblock geometry anywhere.
2. Hardware per-position statistics (160×136 raw capture): in EVERY 384 B
   packet, bytes 0-255 behave as Y (≈15, dark scene) and bytes 256-383 as
   chroma (≈127) — a pure 384 B period. Note 160×136: Y plane = 85 chunks
   of 256 B = 1.6 rows of 160 px per chunk, so chunks cannot align with
   rows or 16×16 tiles anyway.

This matches the Linux reference implementations exactly:
- gspca `konica.c` (USB framing, 384 B packets)
- libv4l `v4lconvert_konica_yuv420_to_yuv420()` (de-interleaves
  256 Y / 64 U / 64 V per block, linear)
- konicawc (original driver) — linear append per plane

## Frame Structure (wire format)

```
┌─────────────────────────────────────────────────────────┐
│ block 0:  [256 Y][64 U][64 V]   (384 bytes)             │
│ block 1:  [256 Y][64 U][64 V]   (384 bytes)             │
│  ...                                                   │
│ block N-1: [256 Y][64 U][64 V] (384 bytes)             │
└─────────────────────────────────────────────────────────┘
```

Blocks are in stream order; the per-plane chunks concatenate to the exact
planar rasters (Y plane = all Y chunks in order, etc.). De-interleaving a
frame into planes:

```c
no_blocks = width * height / 256;
for (i = 0; i < no_blocks; i++) {
    memcpy(ydst, src, 256);  src += 256; ydst += 256;
    memcpy(udest, src,  64); src +=  64; udest += 64;
    memcpy(vdest, src,  64); src +=  64; vdest += 64;
}
```

Resulting plane sizes (unchanged vs. planar YUV420):
- Y: `width × height`
- U: `(width/2) × (height/2)`
- V: `(width/2) × (height/2)`

## Frame Size Calculation

```
total_size = width * height * 3 / 2
```

### Examples:
| Resolution | Y plane | U plane | V plane | Total |
|------------|---------|---------|---------|-------|
| 160x120    | 19,200  | 4,800   | 4,800   | 28,800 |
| 160x136*   | 21,760  | 5,440   | 5,440   | 32,640 |
| 176x144    | 25,344  | 6,336   | 6,336   | 38,016 |
| 320x240    | 76,800  | 19,200  | 19,200  | 115,200 |

* Binned modes use 136 lines instead of 120

## Important Notes

### No Header
The USB data stream contains **pure KONICA420 data** (block-interleaved
YUV, see above) — no header bytes.
The 960-byte extra in the gspca driver's `sizeimage` is buffer headroom in
the GSPCA framework, NOT data from the camera.

### V4L2 Driver Behavior
The gspca_konica driver reports `sizeimage = 116160` (which is 115200 + 960),
but the actual captured frame data is 115200 bytes (pure YUV420).
The 960 bytes are internal driver overhead, not USB data.

### USB Transfer Structure
- Isochronous packets: 384 bytes each
- ~32 packets per USB microframe (1ms)
- ~10 USB microframes per video frame (at 320×240)
- Frame assembly: accumulate packets until frame_size bytes received

## Pixel Data Layout (after de-interleaving)

### Y Plane
- 1 byte per pixel, row-major, top-to-bottom
- Range: 16-235 (limited range video) or 0-255 (full range)

### U Plane
- 1 byte per pixel (Cb)
- (width/2) × (height/2) bytes

### V Plane
- 1 byte per pixel (Cr)
- (width/2) × (height/2) bytes

### Verified on Hardware (2026-11-23)
A de-interleaved 160×136 frame in a dark scene shows:
- Y: mean 15.0, range 10–58 (limited-range black ≈ 16)
- U: mean 127.1, std 0.4 (neutral)
- V: mean 126.9, std 0.8 (neutral)

Decoding the same stream as planar YUV420 produces a visibly corrupted
image (green/olive horizontal streaks) because the U/V planes are filled
with bytes from the wrong part of the stream.

## Conversion to Standard Formats

### YUV420P → RGB24 (BT.601)
```c
// Standard conversion, no header stripping needed
int y_idx = row * width + col;
int uv_idx = (row / 2) * (width / 2) + (col / 2);

int Y = y_plane[y_idx];
int U = u_plane[uv_idx] - 128;
int V = v_plane[uv_idx] - 128;

int R = Y + ((V * 1436) >> 10);
int G = Y - ((U * 352 + V * 731) >> 10);
int B = Y + ((U * 1814) >> 10);
```

### YUV420P → YUY2 (for DirectShow)
```
YUY2 interleaved: [Y0][Cb][Y1][Cr] [Y2][Cb][Y3][Cr] ...
Each macro-pixel covers 2 horizontal pixels
```

### YUV420P → YV12 (for DirectShow/SDL)
```
YV12 = Y plane + V plane + U plane (note: V before U, unlike YUV420P)
```

The camera's chunk order inside a packet is U-then-V (first 64 bytes = Cb/U,
second 64 = Cr/V — konicawc/libv4l). YV12 conversion therefore only reorders
PLANES; it must NOT swap the two chroma chunks. (Fixed 2026-12-10 in
`yc76_yuv420p_to_yv12`, which used to swap them.) libv4l's `yvu` parameter
selects the DESTINATION plane order (YVU vs YUV), not the source chunk order.

## Verified on Hardware
- 160×136 frame: 32,640 bytes = 85 blocks × 384 bytes ✓
- 320×240 frame: 115,200 bytes = 300 blocks × 384 bytes ✓
- De-interleaved planes: Y ≈ 16 (black) and U/V ≈ 128 (neutral) in a
  dark scene ✓ (see "Verified on Hardware" above)
- No header present in USB data stream ✓

## Mode / priv register (register 0x08), verified 2026-12-10

320x240 has two priv variants in gspca_konica.c: 0x05 and 0x06. Raw-capture
comparison of the same scene (chroma-edge vs downsampled luma-edge
correlation):

| priv | mode idx | edge-corr | verdict |
|------|----------|-----------|---------|
| 0x05 | 10       | 0.04      | chroma delivered as vertical hue columns |
| 0x06 | 11       | 0.62      | natural chroma (160x136 reference: 0.61) |

The DShow pin (FindModeForFormat) therefore selects priv 0x06 for 320x240.
Linear chunk geometry is correct for BOTH priv variants and for 160x136;
the priv 0x05 defect is in the camera's chroma path, not in the decode.
