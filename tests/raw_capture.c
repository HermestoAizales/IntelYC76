/**
 * raw_capture.c - Capture raw frame bytes verbatim and save as .raw files.
 *
 * Runs for the full duration, stores up to MAX_SAVE frames and reports
 * per-frame zero-block statistics (to detect padding/misalignment).
 *
 * Usage: raw_capture.exe [filename.raw] [mode_index=3] [seconds=30]
 * Saves: filename.raw (frame 1, legacy) + filename.N.raw (frames 1..MAX_SAVE)
 * Exit 0 = at least one frame captured
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <windows.h>

#include "yc76.h"

#define MAX_SAVE 4
#define FRAME_CAP (320 * 240 * 3 / 2 + 4096)

typedef struct {
    const char *filename;
    long total_frames;
    size_t saved_len[MAX_SAVE];
    uint8_t saved_frame_num[MAX_SAVE];
    uint8_t *frames[MAX_SAVE];
    int n_saved;
} capture_state_t;

static void frame_stats(const uint8_t *d, size_t len, uint8_t fnum)
{
    size_t i, nblocks = len / 384;
    size_t zero_blocks = 0, zero_bytes = 0;
    long first_zero = -1;
    /* Per-frame chunk statistics (diagnostic 2026-12-10): mean of the Y
       chunk (bytes 0-255), the first chroma chunk (256-319) and the second
       chroma chunk (320-383) of EVERY 384-byte packet. Frame-to-frame
       alternation of the two chroma means would prove the camera (or our
       assembly) swaps the U/V chunk order per frame - the symptom behind
       "parts of the image blink red/blue" in players. */
    unsigned long ys = 0, c1s = 0, c2s = 0;
    size_t yn = 0, cn = 0;
    for (i = 0; i < nblocks; i++) {
        const uint8_t *b = d + i * 384;
        size_t j, z = 0;
        for (j = 0; j < 256; j++) { ys += b[j]; if (b[j] == 0) z++; }
        for (j = 256; j < 320; j++) { c1s += b[j]; if (b[j] == 0) z++; }
        for (j = 320; j < 384; j++) { c2s += b[j]; if (b[j] == 0) z++; }
        /* each chroma CHUNK is 64 bytes; both chunk means share one count */
        yn += 256; cn += 64;
        zero_bytes += z;
        if (z == 384) {
            zero_blocks++;
            if (first_zero < 0) first_zero = (long)i;
        }
    }
    printf("frame #%u: len=%zu blocks=%zu zero_blocks=%zu first_zero=%ld zero_bytes=%zu "
           "Ymean=%.1f C1mean=%.1f C2mean=%.1f C1-C2=%+.1f\n",
           fnum, len, nblocks, zero_blocks, first_zero, zero_bytes,
           yn ? (double)ys / yn : 0.0,
           cn ? (double)c1s / cn : 0.0,
           cn ? (double)c2s / cn : 0.0,
           cn ? ((double)c1s - c2s) / cn : 0.0);
}

static void raw_frame_cb(const uint8_t *data, size_t len, uint8_t frame_num, void *user_data)
{
    capture_state_t *st = (capture_state_t *)user_data;
    st->total_frames++;
    frame_stats(data, len, frame_num);
    if (st->n_saved < MAX_SAVE && len <= FRAME_CAP) {
        uint8_t *copy = (uint8_t *)malloc(len);
        if (copy) {
            memcpy(copy, data, len);
            st->frames[st->n_saved] = copy;
            st->saved_len[st->n_saved] = len;
            st->saved_frame_num[st->n_saved] = frame_num;
            st->n_saved++;
        }
    }
}

static void on_sigint(int sig) { (void)sig; }

int main(int argc, char **argv)
{
    const char *filename = "raw_frame.raw";
    uint8_t mode_idx = YC76_DEFAULT_MODE;
    int seconds = 30;
    yc76_dev_t dev;
    int ret, i;
    capture_state_t st;
    char path[512];

    if (argc >= 2) filename = argv[1];
    if (argc >= 3) mode_idx = (uint8_t)atoi(argv[2]);
    if (argc >= 4) seconds = atoi(argv[3]);

    st.filename = filename;
    st.total_frames = 0;
    st.n_saved = 0;
    memset(st.frames, 0, sizeof(st.frames));

    signal(SIGINT, on_sigint);

    printf("Raw capture: mode %u -> %s (%d s)\n", mode_idx, filename, seconds);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "No device\n"); return 1; }
    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "Init failed\n"); yc76_close(&dev); return 1; }
    ret = yc76_set_mode(&dev, mode_idx);
    if (ret != YC76_OK) { fprintf(stderr, "Set mode failed\n"); yc76_close(&dev); return 1; }
    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) { fprintf(stderr, "Set stream failed\n"); yc76_close(&dev); return 1; }

    yc76_set_frame_callback(raw_frame_cb, &st);

    ret = yc76_start_stream(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "Start stream failed\n");
        yc76_set_frame_callback(NULL, NULL);
        yc76_close(&dev);
        return 1;
    }

    /* Run for the full duration - do NOT break early. */
    for (i = 0; i < seconds * 10; i++) Sleep(100);

    yc76_set_frame_callback(NULL, NULL);
    yc76_stop_stream(&dev);
    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    printf("Frames: %ld  saved: %d\n", st.total_frames, st.n_saved);

    if (st.total_frames == 0) { fprintf(stderr, "FAIL: no frames\n"); return 1; }

    for (i = 0; i < st.n_saved; i++) {
        FILE *f;
        if (i == 0) {
            f = fopen(filename, "wb");           /* legacy: first frame */
        } else {
            snprintf(path, sizeof(path), "%s.%d.raw", filename, i + 1);
            f = fopen(path, "wb");
        }
        if (!f) { fprintf(stderr, "Could not open %s\n", filename); continue; }
        fwrite(st.frames[i], 1, st.saved_len[i], f);
        fclose(f);
        printf("Saved frame #%u (%zu bytes) to %s\n",
               st.saved_frame_num[i], st.saved_len[i],
               (i == 0) ? filename : path);
    }

    for (i = 0; i < st.n_saved; i++) free(st.frames[i]);

    printf("PASS\n");
    return 0;
}
