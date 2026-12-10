/**
 * capture_frame.c - Capture one frame from the camera and save as BMP.
 *
 * Exists to validate that the streaming path delivers real image content.
 * Usage: capture_frame.exe [filename.bmp] [mode_index=3] [seconds=12]
 * Exit code 0 = frames captured and BMP saved, 1 = failure
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <windows.h>

#include "yc76.h"

/* Declared in src/yc76_video.c but not in the shared header */
extern void yc76_yuv420p_to_rgb24(const uint8_t *y, const uint8_t *u, const uint8_t *v,
                                  uint8_t *rgb, uint16_t width, uint16_t height);
extern int yc76_save_rgb24_bmp(const uint8_t *rgb, uint16_t width, uint16_t height,
                              const char *filename);

typedef struct {
    const char *filename;
    uint16_t width;
    uint16_t height;
    uint8_t *y_plane;
    uint8_t *u_plane;
    uint8_t *v_plane;
    uint8_t *rgb;
    int done;       /* 1 once the BMP is saved */
    int saved_len;
    int frame_num;
    int err;
} capture_state_t;

static void frame_cb(const uint8_t *data, size_t len, uint8_t frame_num, void *user_data)
{
    capture_state_t *st = (capture_state_t *)user_data;
    size_t expected;
    uint32_t y_sum = 0;
    uint32_t uv_size;

    st->frame_num = (int)frame_num;
    st->saved_len = (int)len;

    expected = (size_t)st->width * st->height * 3 / 2;
    if (len < expected) {
        fprintf(stderr, "Frame too short: %zu < %zu expected\n", len, expected);
        st->err = 1;
        return;
    }

    if (yc76_yuv420p_to_planes(data, len, st->y_plane, st->u_plane, st->v_plane,
                              st->width, st->height) != 0) {
        fprintf(stderr, "Plane split failed (len=%zu)\n", len);
        st->err = 1;
        return;
    }

    /* Cheap sanity check: Y plane must not be all zero */
    /* uv_size unused warning guard */
    uv_size = (size_t)(st->width / 2) * (st->height / 2);
    (void)uv_size;

    {
        uint32_t i;
        for (i = 0; i < (uint32_t)st->width * st->height; i++)
            y_sum += st->y_plane[i];
    }
    if (y_sum == 0) {
        fprintf(stderr, "Frame has all-zero Y plane\n");
        st->err = 1;
        return;
    }

    yc76_yuv420p_to_rgb24(st->y_plane, st->u_plane, st->v_plane,
                         st->rgb, st->width, st->height);
    if (yc76_save_rgb24_bmp(st->rgb, st->width, st->height, st->filename) != 0) {
        fprintf(stderr, "Failed to save BMP %s\n", st->filename);
        st->err = 1;
        return;
    }
    st->done = 1;
}

static volatile int g_running = 1;
static void on_sigint(int sig) { (void)sig; g_running = 0; }

int main(int argc, char **argv)
{
    const char *filename = "frame.bmp";
    uint8_t mode_idx = YC76_DEFAULT_MODE;
    int seconds = 12;
    yc76_dev_t dev;
    int ret;
    uint16_t width, height;
    size_t uv_size;
    capture_state_t st;
    int i;

    if (argc >= 2) filename = argv[1];
    if (argc >= 3) mode_idx = (uint8_t)atoi(argv[2]);
    if (argc >= 4) seconds = atoi(argv[3]);

    signal(SIGINT, on_sigint);

    if (mode_idx >= YC76_NUM_MODES) {
        fprintf(stderr, "Invalid mode %u\n", mode_idx);
        return 1;
    }
    width = yc76_modes[mode_idx].width;
    height = yc76_modes[mode_idx].actual_height; /* raw frame height */

    printf("Capture: mode %u (%s %ux%u, actual_height=%u) -> %s in %d s\n",
           mode_idx, yc76_modes[mode_idx].name, width,
           yc76_modes[mode_idx].height, height, filename, seconds);

    uv_size = (size_t)(width / 2) * (height / 2);
    st.filename = filename;
    st.width = width;
    st.height = height;
    st.done = 0;
    st.saved_len = 0;
    st.frame_num = -1;
    st.err = 0;
    st.y_plane = malloc((size_t)width * height);
    st.u_plane = malloc(uv_size);
    st.v_plane = malloc(uv_size);
    st.rgb = malloc((size_t)width * height * 3);
    if (!st.y_plane || !st.u_plane || !st.v_plane || !st.rgb) {
        fprintf(stderr, "Allocation failed\n");
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No device found\n");
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }
    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "Init failed\n");
        yc76_close(&dev);
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }
    ret = yc76_set_mode(&dev, mode_idx);
    if (ret != YC76_OK) {
        fprintf(stderr, "Set mode failed\n");
        yc76_close(&dev);
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to turn stream on\n");
        yc76_close(&dev);
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }

    g_running = 1;
    yc76_set_frame_callback(frame_cb, &st);

    ret = yc76_start_stream(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to start stream\n");
        yc76_set_frame_callback(NULL, NULL);
        yc76_close(&dev);
        free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);
        return 1;
    }

    /* Wait for the BMP to be written (bounded) */
    {
        int deadline = seconds * 10;  /* 100ms ticks */
        for (i = 0; i < deadline; i++) {
            if (st.done || !g_running) break;
            Sleep(100);
        }
    }

    yc76_set_frame_callback(NULL, NULL);
    yc76_stop_stream(&dev);
    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    free(st.y_plane); free(st.u_plane); free(st.v_plane); free(st.rgb);

    if (st.done) {
        printf("PASS: BMP saved, frame #%d len=%d bytes -> %s\n",
               st.frame_num, st.saved_len, filename);
        return 0;
    }
    if (st.err) {
        fprintf(stderr, "FAIL: frame conversion/save failed\n");
        return 1;
    }
    fprintf(stderr, "FAIL: no frame received within %d s\n", seconds);
    return 1;
}
