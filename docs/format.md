# KONICA420 Pixel Format Specification

## Overview
The Intel YC76 camera outputs video in **YUV420 planar format** (called KONICA420 by the Linux driver).
This is standard YUV 4:2:0 with planar layout — NO per-frame header.

## Frame Structure

```
┌─────────────────────────────────────────────────────────┐
│  Y Plane (luminance)                                    │
│  width × height bytes                                   │
├─────────────────────────────────────────────────────────┤
│  U Plane (Cb chrominance)                               │
│  (width/2) × (height/2) bytes                          │
├─────────────────────────────────────────────────────────┤
│  V Plane (Cr chrominance)                               │
│  (width/2) × (height/2) bytes                          │
└─────────────────────────────────────────────────────────┘
```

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
The USB data stream contains **pure YUV420 data** — no header bytes.
The 960-byte "header" mentioned in the gspca driver source code is an
internal GSPCA framework metadata structure, NOT data from the camera.

### V4L2 Driver Behavior
The gspca_konica driver reports `sizeimage = 116160` (which is 115200 + 960),
but the actual captured frame data is 115200 bytes (pure YUV420).
The 960 bytes are internal driver overhead, not USB data.

### USB Transfer Structure
- Isochronous packets: 384 bytes each
- ~32 packets per USB microframe (1ms)
- ~10 USB microframes per video frame (at 320×240)
- Frame assembly: accumulate packets until frame_size bytes received

## Pixel Data Layout

### Y Plane
- Planar: all Y values sequentially
- Row-major order, top-to-bottom
- 1 byte per pixel
- Range: 16-235 (limited range video) or 0-255 (full range)

### U Plane
- Planar: all U (Cb) values sequentially
- 1 byte per pixel
- (width/2) × (height/2) bytes

### V Plane
- Planar: all V (Cr) values sequentially
- 1 byte per pixel
- (width/2) × (height/2) bytes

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
- Captured raw frame: 115,200 bytes (320×240 × 1.5) ✓
- First bytes: 0x00 (frame boundary/blanking)
- Image content: Y values 0x10-0x12 (limited range, 16=black)
- U/V values: centered around specific values
- No header present in USB data stream ✓
