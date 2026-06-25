# KONICA420 Pixel Format Specification

## Overview
The Intel YC76 camera outputs video in a proprietary format called **KONICA420**.
This is a YUV 4:2:0 variant with a custom byte layout and a per-frame header.

## Frame Structure

```
┌─────────────────────────────────────────────────────────┐
│  Header (960 bytes)                                     │
│  ┌───────────────────────────────────────────────────┐  │
│  │ Unknown metadata / timing / frame counter         │  │
│  │ (Needs USB sniffing to determine exact contents)  │  │
│  └───────────────────────────────────────────────────┘  │
├─────────────────────────────────────────────────────────┤
│  Y Plane (luminance)                                    │
│  ┌───────────────────────────────────────────────────┐  │
│  │ width * height bytes of Y data                    │  │
│  │ (or width * actual_height for binned modes)      │  │
│  └───────────────────────────────────────────────────┘  │
├─────────────────────────────────────────────────────────┤
│  U Plane (chrominance)                                  │
│  ┌───────────────────────────────────────────────────┐  │
│  │ (width/2) * (height/2) bytes                     │  │
│  └───────────────────────────────────────────────────┘  │
├─────────────────────────────────────────────────────────┤
│  V Plane (chrominance)                                  │
│  ┌───────────────────────────────────────────────────┐  │
│  │ (width/2) * (height/2) bytes                     │  │
│  └───────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────┘
```

## Frame Size Calculation

```
total_size = (width * height * 3 / 2) + 960
```

### Examples:
| Resolution | Y plane | U plane | V plane | Raw YUV | + Header | Total |
|------------|---------|---------|---------|---------|----------|-------|
| 160x120    | 19,200  | 4,800   | 4,800   | 28,800  | 960      | 29,760 |
| 160x136*   | 21,760  | 5,440   | 5,440   | 32,640  | 960      | 33,600 |
| 176x144    | 25,344  | 6,336   | 6,336   | 38,016  | 960      | 38,976 |
| 320x240    | 76,800  | 19,200  | 19,200  | 115,200 | 960      | 116,160 |

* Binned modes use 136 lines instead of 120

## Header Analysis (960 bytes)

The 960-byte header appears at the start of each frame.
Exact contents are unknown and need USB sniffing to determine.

Hypotheses (based on gspca driver behavior):
- Frame counter (1-2 bytes)
- Timestamp (4 bytes)
- Exposure/gain values (2-4 bytes)
- White balance (1-2 bytes)
- Padding/reserved (remaining bytes)

## Pixel Data Layout

### Y Plane
- Planar: all Y values sequentially
- Row-major order, top-to-bottom
- 1 byte per pixel
- For binned modes: actual_height may differ from reported height

### U Plane
- Planar: all U (Cb) values sequentially
- 1 byte per pixel
- width/2 * height/2 bytes

### V Plane
- Planar: all V (Cr) values sequentially
- 1 byte per pixel
- width/2 * height/2 bytes

## Conversion to Standard Formats

### KONICA420 → YUV420P (standard)
```c
// Strip header
u8 *src = frame_buffer + 960;

// Copy Y plane
memcpy(y_dst, src, width * height);
src += width * height;

// Copy U plane
memcpy(u_dst, src, (width/2) * (height/2));
src += (width/2) * (height/2);

// Copy V plane
memcpy(v_dst, src, (width/2) * (height/2));
```

### KONICA420 → RGB24 (via libswscale)
```c
// Use sws_scale with:
//   srcFormat = AV_PIX_FMT_YUV420P (after header strip)
//   dstFormat = AV_PIX_FMT_RGB24
//   srcLinesize = {width, width/2, width/2, 0, 0, 0, 0, 0}
```

### KONICA420 → YV12 (for DirectShow/SDL)
```c
// YV12 = Y plane + V plane + U plane (V before U, unlike YUV420P)
// Same as YUV420P but with U and V swapped
```

## Notes
- The 960-byte header size is constant regardless of resolution
- This suggests it's a fixed-size metadata structure, not proportional to image size
- The header may contain useful information for image processing (exposure, gain)
- For now, stripping the header is the safe approach; contents can be reverse-engineered later
