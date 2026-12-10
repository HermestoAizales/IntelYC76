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
 * Convert a KONICA420 frame to separate YUV planes.
 *
 * KONICA420 is NOT planar. The frame is a sequence of 384-byte blocks;
 * each block carries the NEXT 256 bytes of the Y plane, the NEXT 64
 * bytes of the U (Cb) plane and the NEXT 64 bytes of the V (Cr) plane
 * - i.e. the planar YUV420P buffers chopped into linear chunks and
 * interleaved per block (authoritative: libv4l's
 * v4lconvert_konica_yuv420_to_yuv420, which memcpy()s 256/64/64 per
 * block into the planes; the original konicawc driver does the same).
 * There is NO macroblock geometry - the chunks are plain linear runs,
 * so concatenating them per plane reconstructs the exact raster.
 * Chunk order within a block is U-then-V (first 64 = Cb).
 *
 * Input:  frame_data (KONICA420 block-interleaved, NO header)
 * Output: y_dst, u_dst, v_dst (pre-allocated planes)
 *
 * Returns: 0 on success, -1 on error
 */
int yc76_yuv420p_to_planes(
    const uint8_t *frame_data, size_t frame_len,
    uint8_t *y_dst, uint8_t *u_dst, uint8_t *v_dst,
    uint16_t width, uint16_t height)
{
    const uint8_t *src;
    uint8_t *yd, *ud, *vd;
    uint32_t y_size, uv_size;
    uint32_t no_blocks, i;

    if (!frame_data || !y_dst || !u_dst || !v_dst)
        return -1;

    y_size = (uint32_t)width * height;
    uv_size = (uint32_t)(width / 2) * (height / 2);

    if (frame_len < y_size + 2 * uv_size)
        return -1;

    /* The Y area must consist of whole 16x16 macroblocks */
    if (y_size % 256 != 0)
        return -1;

    no_blocks = y_size / 256;
    src = frame_data;
    yd = y_dst;
    ud = u_dst;
    vd = v_dst;

    for (i = 0; i < no_blocks; i++) {
        /* 256 Y pixels of the macroblock */
        memcpy(yd, src, 256);
        src += 256;
        yd  += 256;

        /* 64 U pixels (8x8) */
        memcpy(ud, src, 64);
        src += 64;
        ud  += 64;

        /* 64 V pixels (8x8) */
        memcpy(vd, src, 64);
        src += 64;
        vd  += 64;
    }

    return 0;
}

/**
 * Convert a KONICA420 frame to YV12 (for DirectShow/SDL).
 *
 * De-interleaves the block layout (next 256 Y + next 64 U + next 64 V
 * per 384-byte block, linear chunks - see yc76_yuv420p_to_planes) into
 * planar YV12 = Y plane + V plane + U plane. YV12 puts V (Cr) FIRST,
 * so the V slot gets the block's SECOND chunk (V/Cr) and the U slot
 * the FIRST chunk (U/Cb).
 *
 * Bug fix 2026-12-10: this function used to swap the two chroma chunks
 * (first chunk -> V slot), inverting red/blue whenever a graph
 * committed YV12. The camera chunk order is U-then-V (libv4l /
 * konicawc), so no data swap is correct - only the plane order.
 */
int yc76_yuv420p_to_yv12(
    const uint8_t *frame_data, size_t frame_len,
    uint8_t *dst, uint16_t width, uint16_t height)
{
    const uint8_t *src;
    uint8_t *y_dst, *v_dst, *u_dst;
    uint32_t y_size, uv_size;
    uint32_t no_blocks, i;

    if (!frame_data || !dst)
        return -1;

    y_size = (uint32_t)width * height;
    uv_size = (uint32_t)(width / 2) * (height / 2);

    if (frame_len < y_size + 2 * uv_size)
        return -1;

    if (y_size % 256 != 0)
        return -1;

    no_blocks = y_size / 256;
    src   = frame_data;
    y_dst = dst;
    v_dst = dst + y_size;       /* YV12: V plane first */
    u_dst = dst + y_size + uv_size;

    for (i = 0; i < no_blocks; i++) {
        /* 256 Y pixels */
        memcpy(y_dst, src, 256);
        src += 256;
        y_dst += 256;

        /* 64 U (Cb) pixels -> U plane slot (3rd plane of YV12) */
        memcpy(u_dst, src, 64);
        src += 64;
        u_dst += 64;

        /* 64 V (Cr) pixels -> V plane slot (2nd plane of YV12) */
        memcpy(v_dst, src, 64);
        src += 64;
        v_dst += 64;
    }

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
 * YUV420P → YUY2 (for DirectShow)
 * ======================================================================== */

/**
 * Convert YUV420 planar to YUY2 interleaved.
 * YUY2: [Y0][Cb][Y1][Cr] per 2-pixel macro-pixel.
 * This is the most widely supported format in Windows DirectShow.
 */
int yc76_yuv420p_to_yuy2(
    const uint8_t *y_plane, const uint8_t *u_plane, const uint8_t *v_plane,
    uint8_t *dst, uint16_t width, uint16_t height)
{
    uint32_t i, j;
    uint32_t dst_idx = 0;

    for (j = 0; j < height; j++) {
        for (i = 0; i < width; i += 2) {
            uint32_t y_idx = j * width + i;
            uint32_t uv_idx = (j / 2) * (width / 2) + (i / 2);

            dst[dst_idx++] = y_plane[y_idx];
            dst[dst_idx++] = u_plane[uv_idx];
            dst[dst_idx++] = y_plane[y_idx + 1];
            dst[dst_idx++] = v_plane[uv_idx];
        }
    }

    return 0;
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
    header[22] = height & 0xFF;
    header[23] = (height >> 8) & 0xFF;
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
