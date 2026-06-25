/**
 * yc76_video.c - Video conversion and display for Intel YC76 camera
 *
 * KONICA420 → YUV420P → RGB24 conversion
 * SDL2 display (or OpenCV fallback)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "yc76.h"

/* ========================================================================
 * KONICA420 Decoder
 * ======================================================================== */

/**
 * Convert KONICA420 frame to separate YUV planes.
 *
 * Input: frame_data (960-byte header + YUV data)
 * Output: y_dst, u_dst, v_dst (pre-allocated planes)
 *
 * Returns: 0 on success, -1 on error
 */
int yc76_konica420_to_yuv420p(
    const uint8_t *frame_data, size_t frame_len,
    uint8_t *y_dst, uint8_t *u_dst, uint8_t *v_dst,
    uint16_t width, uint16_t height)
{
    const uint8_t *src;
    uint32_t y_size, uv_size;

    if (!frame_data || !y_dst || !u_dst || !v_dst)
        return -1;

    if (frame_len < YC76_HEADER_SIZE)
        return -1;

    /* Strip 960-byte header */
    src = frame_data + YC76_HEADER_SIZE;
    frame_len -= YC76_HEADER_SIZE;

    y_size = width * height;
    uv_size = (width / 2) * (height / 2);

    /* Verify we have enough data */
    if (frame_len < y_size + 2 * uv_size)
        return -1;

    /* Copy Y plane */
    memcpy(y_dst, src, y_size);
    src += y_size;

    /* Copy U plane */
    memcpy(u_dst, src, uv_size);
    src += uv_size;

    /* Copy V plane */
    memcpy(v_dst, src, uv_size);

    return 0;
}

/**
 * Convert KONICA420 to interleaved YV12 (for DirectShow/SDL)
 * YV12 = Y + V + U (note: V before U, unlike YUV420P which is Y + U + V)
 */
int yc76_konica420_to_yv12(
    const uint8_t *frame_data, size_t frame_len,
    uint8_t *dst, uint16_t width, uint16_t height)
{
    const uint8_t *src;
    uint8_t *y_dst, *v_dst, *u_dst;
    uint32_t y_size, uv_size;

    if (!frame_data || !dst)
        return -1;

    if (frame_len < YC76_HEADER_SIZE)
        return -1;

    src = frame_data + YC76_HEADER_SIZE;
    frame_len -= YC76_HEADER_SIZE;

    y_size = width * height;
    uv_size = (width / 2) * (height / 2);

    if (frame_len < y_size + 2 * uv_size)
        return -1;

    y_dst = dst;
    v_dst = dst + y_size;
    u_dst = dst + y_size + uv_size;

    /* Y plane */
    memcpy(y_dst, src, y_size);
    src += y_size;

    /* U → V plane (swap for YV12) */
    memcpy(v_dst, src, uv_size);
    src += uv_size;

    /* V → U plane (swap for YV12) */
    memcpy(u_dst, src, uv_size);

    return 0;
}

/* ========================================================================
 * RGB24 Conversion (using lookup table, no libavcodec dependency)
 * ======================================================================== */

/**
 * Fast YUV420P → RGB24 conversion.
 * Standard ITU-R BT.601 conversion, no clipping for speed.
 */
void yc76_yuv420p_to_rgb24(
    const uint8_t *y, const uint8_t *u, const uint8_t *v,
    uint8_t *rgb, uint16_t width, uint16_t height)
{
    uint32_t i, j;
    uint32_t rgb_idx = 0;

    for (j = 0; j < height; j++) {
        for (i = 0; i < width; i++) {
            uint32_t y_idx = j * width + i;
            uint32_t uv_idx = (j / 2) * (width / 2) + (i / 2);

            int yval = y[y_idx];
            int uval = u[uv_idx] - 128;
            int vval = v[uv_idx] - 128;

            int r = yval + ((vval * 1436) >> 10);
            int g = yval - ((uval * 352 + vval * 731) >> 10);
            int b = yval + ((uval * 1814) >> 10);

            /* Clamp */
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;

            rgb[rgb_idx++] = (uint8_t)r;
            rgb[rgb_idx++] = (uint8_t)g;
            rgb[rgb_idx++] = (uint8_t)b;
        }
    }
}

/* ========================================================================
 * File Save (raw frames for debugging)
 * ======================================================================== */

int yc76_save_raw_frame(const uint8_t *data, size_t len, const char *filename)
{
    FILE *f = fopen(filename, "wb");
    if (!f) return -1;
    fwrite(data, 1, len, f);
    fclose(f);
    printf("Saved raw frame to %s (%zu bytes)\n", filename, len);
    return 0;
}

int yc76_save_rgb24_bmp(const uint8_t *rgb, uint16_t width, uint16_t height,
                        const char *filename)
{
    FILE *f;
    uint32_t row_size = (width * 3 + 3) & ~3;
    uint32_t image_size = row_size * height;
    uint32_t file_size = 54 + image_size;
    uint8_t header[54];
    uint8_t *row_pad;
    int i;

    f = fopen(filename, "wb");
    if (!f) return -1;

    /* BMP Header */
    memset(header, 0, 54);
    header[0] = 'B'; header[1] = 'M';
    header[2] = file_size & 0xFF;
    header[3] = (file_size >> 8) & 0xFF;
    header[4] = (file_size >> 16) & 0xFF;
    header[5] = (file_size >> 24) & 0xFF;
    header[10] = 54; /* data offset */
    header[14] = 40; /* DIB header size */
    header[18] = width & 0xFF;
    header[19] = (width >> 8) & 0xFF;
    header[20] = (width >> 16) & 0xFF;
    header[22] = height & 0xFF;
    header[23] = (height >> 8) & 0xFF;
    header[24] = (height >> 16) & 0xFF;
    header[26] = 1;  /* color planes */
    header[28] = 24; /* bits per pixel */

    fwrite(header, 1, 54, f);

    /* Pixel data (bottom-up, padded rows) */
    row_pad = calloc(row_size, 1);
    for (i = height - 1; i >= 0; i--) {
        memcpy(row_pad, rgb + i * width * 3, width * 3);
        fwrite(row_pad, 1, row_size, f);
    }
    free(row_pad);

    fclose(f);
    printf("Saved BMP to %s (%dx%d)\n", filename, width, height);
    return 0;
}
