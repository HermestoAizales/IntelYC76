/**
 * hw_test.c - Hardware test for Intel YC76 camera
 *
 * Finds, initializes, and streams from the camera for N seconds.
 * Counts delivered frames and reports stats, then tears the stream down.
 *
 * Usage: hw_test.exe [seconds=5] [mode_index=3]
 * Exit code 0 = PASS (at least one frame delivered), 1 = FAIL
 *
 * No frame content is saved; this test only verifies the streaming path.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <windows.h>

#include "yc76.h"

static volatile long g_frames = 0;
static volatile size_t g_total_bytes = 0;
static volatile size_t g_last_frame_len = 0;
static volatile int g_running = 1;

static void frame_cb(const uint8_t *data, size_t len, uint8_t frame_num, void *user_data)
{
    (void)data; (void)frame_num; (void)user_data;
    g_frames++;
    g_total_bytes += len;
    g_last_frame_len = len;
}

static void on_sigint(int sig) { (void)sig; g_running = 0; }

static void usage(const char *prog)
{
    printf("Usage: %s [seconds=5] [mode_index=3]\n", prog);
}

int main(int argc, char **argv)
{
    int seconds = 5;
    uint8_t mode_idx = YC76_DEFAULT_MODE;

    if (argc >= 2) seconds = atoi(argv[1]);
    if (argc >= 3) mode_idx = (uint8_t)atoi(argv[2]);
    if (seconds < 1 || seconds > 60) { usage(argv[0]); return 2; }
    if (mode_idx >= YC76_NUM_MODES) { usage(argv[0]); return 2; }

    printf("== Intel YC76 Hardware Test ==\n");
    printf("  Duration: %d s   Mode: %s (index %d, %ux%u, actual_height=%u)\n\n",
           seconds,
           yc76_modes[mode_idx].name,
           mode_idx,
           yc76_modes[mode_idx].width,
           yc76_modes[mode_idx].height,
           yc76_modes[mode_idx].actual_height);

    signal(SIGINT, on_sigint);

    yc76_dev_t dev;
    int ret;

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "FAIL: device not found (ret=%d)\n", ret);
        return 1;
    }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "FAIL: init failed (ret=%d)\n", ret);
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_set_mode(&dev, mode_idx);
    if (ret != YC76_OK) {
        fprintf(stderr, "FAIL: set_mode(%d) failed (ret=%d)\n", mode_idx, ret);
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) {
        fprintf(stderr, "FAIL: set_stream(1) failed (ret=%d)\n", ret);
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_start_stream(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "FAIL: yc76_start_stream failed (ret=%d)\n", ret);
        yc76_set_stream(&dev, 0);
        yc76_close(&dev);
        return 1;
    }

    yc76_set_frame_callback(frame_cb, NULL);

    printf("Streaming started. Capturing for %d s (Ctrl+C to stop early)...\n", seconds);

    {
        clock_t deadline = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
        while (g_running && clock() < deadline) {
            Sleep(100);
        }
    }

    /* Shutdown: mirror the DirectShow filter's order */
    yc76_stop_stream(&dev);
    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    long frames = g_frames;
    size_t total_bytes = g_total_bytes;
    size_t last_len = g_last_frame_len;
    double secs = (double)seconds;
    double fps = frames / secs;

    printf("\n== Results ==\n");
    printf("  Frames received:  %ld\n", frames);
    printf("  Total bytes:      %zu\n", total_bytes);
    printf("  Avg frame size:   %zu bytes\n", frames > 0 ? total_bytes / (size_t)frames : 0);
    printf("  Last frame size:  %zu bytes\n", last_len);
    printf("  Approx. FPS:      %.1f\n", fps);
    printf("  USB stats:         received=%u dropped=%u error=%u\n",
           dev.frames_received, dev.frames_dropped, dev.frames_error);

    if (frames > 0 && dev.frames_error == 0) {
        printf("\nPASS: frames are flowing.\n");
        return 0;
    }
    printf("\nFAIL: no frames delivered or USB errors occurred.\n");
    return 1;
}
