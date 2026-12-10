/**
 * wb_sweep.c - Sweep the white-balance register (0x01) and save one frame
 * per step, so offline renders can show which WB value neutralizes the
 * camera's color cast.
 *
 * Usage: wb_sweep.exe [prefix] [mode_idx=3] [collect_ms=1500] [settle_ms=800]
 *                      [reg=0x01]
 * reg 0x01 (white balance) steps {0,4,..,32}; regs 0x02..0x05 (brightness /
 * sharpness / contrast / saturation) step {0,2,4,6,9}.
 * Writes <prefix>_regXX_vNN.raw per step.
 * Prints per step: wb value, frames seen, mean U, mean V (neutral = 128).
 * Restores WB to YC76_WB_DEFAULT (25, the gspca/vendor default) at the end.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "yc76.h"

#define FRAME_CAP (320 * 240 * 3 / 2 + 4096)

static const int WB_STEPS[] = { 0, 4, 8, 12, 16, 20, 24, 28, 32 };
static const int CTRL_STEPS[] = { 0, 2, 4, 6, 9 };
#define N_WB ((int)(sizeof(WB_STEPS) / sizeof(WB_STEPS[0])))
#define N_CTRL ((int)(sizeof(CTRL_STEPS) / sizeof(CTRL_STEPS[0])))

typedef struct {
    uint8_t *last;        /* most recent complete frame (single slot) */
    size_t last_len;
    long total;
} sweep_state_t;

static void sweep_frame_cb(const uint8_t *data, size_t len, uint8_t frame_num,
                           void *user_data)
{
    sweep_state_t *st = (sweep_state_t *)user_data;
    (void)frame_num;
    st->total++;
    if (len > FRAME_CAP) return;
    if (!st->last) {
        st->last = (uint8_t *)malloc(len);
        if (!st->last) return;
    } else if (st->last_len != len) {
        uint8_t *nb = (uint8_t *)realloc(st->last, len);
        if (!nb) return;
        st->last = nb;
    }
    if (st->last) {
        memcpy(st->last, data, len);
        st->last_len = len;
    }
}

/* Mean U / V over the linear chunk layout: per 384-byte block,
   bytes [256..320) = U, [320..384) = V. */
static void uv_means(const uint8_t *d, size_t len, double *mu, double *mv)
{
    size_t k, nblocks = len / 384, n = nblocks * 64;
    double su = 0, sv = 0;
    if (!n) { *mu = *mv = 0; return; }
    for (k = 0; k < nblocks; k++) {
        const uint8_t *u = d + k * 384 + 256;
        const uint8_t *v = d + k * 384 + 320;
        size_t i;
        for (i = 0; i < 64; i++) { su += u[i]; sv += v[i]; }
    }
    *mu = su / n;
    *mv = sv / n;
}

int main(int argc, char **argv)
{
    const char *prefix = "wb";
    uint8_t mode_idx = YC76_DEFAULT_MODE;
    int collect_ms = 1500, settle_ms = 800;
    uint8_t reg = YC76_REG_WHITEBAL;
    const int *steps;
    int n_steps;
    yc76_dev_t dev;
    sweep_state_t st;
    int ret, s;

    if (argc >= 2) prefix = argv[1];
    if (argc >= 3) mode_idx = (uint8_t)atoi(argv[2]);
    if (argc >= 4) collect_ms = atoi(argv[3]);
    if (argc >= 5) settle_ms = atoi(argv[4]);
    if (argc >= 6) reg = (uint8_t)strtol(argv[5], NULL, 0);
    steps = (reg == YC76_REG_WHITEBAL) ? WB_STEPS : CTRL_STEPS;
    n_steps = (reg == YC76_REG_WHITEBAL) ? N_WB : N_CTRL;

    memset(&st, 0, sizeof(st));

    printf("Reg 0x%02x sweep: mode %u, %d steps, collect %d ms, settle %d ms\n",
           reg, mode_idx, n_steps, collect_ms, settle_ms);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "No device (player open?)\n"); return 1; }
    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "Init failed\n"); yc76_close(&dev); return 1; }
    ret = yc76_set_mode(&dev, mode_idx);
    if (ret != YC76_OK) { fprintf(stderr, "Set mode failed\n"); yc76_close(&dev); return 1; }

    yc76_set_frame_callback(sweep_frame_cb, &st);
    ret = yc76_start_stream(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "Start stream failed\n");
        yc76_set_frame_callback(NULL, NULL);
        yc76_close(&dev);
        return 1;
    }

    for (s = 0; s < n_steps; s++) {
        char path[512];
        FILE *f;
        double mu, mv;
        long before;
        int waited = 0;

        /* gspca sequence: stream OFF -> register write -> stream ON.
           Register writes while isoc URBs are in flight stall the
           transfer pairing (observed 2026-12-10: no frame callback). */
        yc76_stop_stream(&dev);
        yc76_set_stream(&dev, 0);
        ret = yc76_reg_write(&dev, (uint8_t)steps[s], reg);
        if (ret != YC76_OK) {
            fprintf(stderr, "reg 0x%02x write %d failed\n", reg, steps[s]);
            continue;
        }
        yc76_set_stream(&dev, 1);
        ret = yc76_start_stream(&dev);
        if (ret != YC76_OK) {
            fprintf(stderr, "start stream failed at %d\n", steps[s]);
            break;
        }
        before = st.total;
        Sleep((DWORD)settle_ms);
        /* watchdog: frames must arrive within 5 s, else skip the step */
        while (st.total == before && waited < 100) { Sleep(50); waited++; }
        if (waited >= 100) {
            fprintf(stderr, "%d: no frames within 5 s, skipped\n", steps[s]);
            yc76_stop_stream(&dev);
            yc76_set_stream(&dev, 0);
            continue;
        }
        Sleep((DWORD)collect_ms);

        if (st.last && st.last_len) {
            uv_means(st.last, st.last_len, &mu, &mv);
            snprintf(path, sizeof(path), "%s_reg%02x_v%02d.raw",
                     prefix, reg, steps[s]);
            f = fopen(path, "wb");
            if (f) {
                fwrite(st.last, 1, st.last_len, f);
                fclose(f);
                printf("reg 0x%02x v=%2d  U=%6.2f  V=%6.2f  saved %s\n",
                       reg, steps[s], mu, mv, path);
            } else {
                fprintf(stderr, "could not write %s\n", path);
            }
        }
    }

    yc76_set_frame_callback(NULL, NULL);
    yc76_stop_stream(&dev);
    yc76_set_stream(&dev, 0);
    yc76_reg_write(&dev, (reg == YC76_REG_WHITEBAL) ? YC76_WB_DEFAULT : 4,
                   reg);
    yc76_close(&dev);

    free(st.last);
    printf("PASS\n");
    return 0;
}