# KONICA420 Pixel Format Specification

## Overview
The Intel YC76 camera outputs video in the **KONICA420** format. Despite the
"420" name this is **NOT planar YUV420** — it is a **block-interleaved**
YUV 4:2:0 layout. The frame is the concatenation of 384-byte isochronous
packets, and **each packet carries one 16×16 macroblock**:

```
packet (384 bytes) = 256 × Y  +  64 × U  +  64 × V
                     (16×16)      (8×8)     (8×8)
```

This matches the Linux reference implementations exactly:
- gspca `konica.c` (USB framing, 384 B packets)
- libv4l `v4lconvert_konica_yuv420_to_yuv420()` (de-interleaves
  256 Y / 64 U / 64 V per block)

## Frame Structure (wire format)

```
┌─────────────────────────────────────────────────────────┐
│ block 0:  [256 Y][64 U][64 V]   (384 bytes)             │
│ block 1:  [256 Y][64 U][64 V]   (384 bytes)             │
│  ...                                                   │
│ block N-1: [256 Y][64 U][64 V] (384 bytes)             │
└─────────────────────────────────────────────────────────┘
```

Blocks are in raster order. De-interleaving a frame into planes:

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

## Verified on Hardware
- 160×136 frame: 32,640 bytes = 85 blocks × 384 bytes ✓
- 320×240 frame: 115,200 bytes = 300 blocks × 384 bytes ✓
- De-interleaved planes: Y ≈ 16 (black) and U/V ≈ 128 (neutral) in a
  dark scene ✓ (see "Verified on Hardware" above)
- No header present in USB data stream ✓
