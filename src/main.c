/**
 * main.c - CLI tool for Intel YC76 camera (yc76ctl)
 *
 * Commands:
 *   yc76ctl list          - List connected cameras
 *   yc76ctl info          - Show camera info and register dump
 *   yc76ctl stream [mode] - Start live video stream (requires SDL2)
 *   yc76ctl capture       - Capture single frame to file
 *   yc76ctl set [name=val]- Set control (brightness, contrast, etc.)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <libusb-1.0/libusb.h>
#include "yc76.h"

/* Forward declarations */
int yc76_find_device(yc76_dev_t *dev);
int yc76_init_device(yc76_dev_t *dev);
int yc76_reg_read(yc76_dev_t *dev, uint8_t reg, uint8_t *buf, size_t len);
int yc76_set_brightness(yc76_dev_t *dev, uint8_t val);
int yc76_set_contrast(yc76_dev_t *dev, uint8_t val);
int yc76_set_saturation(yc76_dev_t *dev, uint8_t val);
int yc76_set_sharpness(yc76_dev_t *dev, uint8_t val);
int yc76_set_whitebalance(yc76_dev_t *dev, uint8_t val);
int yc76_set_mode(yc76_dev_t *dev, uint8_t mode_index);
int yc76_set_stream(yc76_dev_t *dev, int on);
int yc76_process_events(yc76_dev_t *dev);
void yc76_close(yc76_dev_t *dev);

/* Flag for clean shutdown on Ctrl+C */
static volatile int g_running = 1;

static void signal_handler(int sig)
{
    (void)sig;
    g_running = 0;
}

/* ========================================================================
 * Command: list
 * ======================================================================== */

static int cmd_list(void)
{
    yc76_dev_t dev;
    int ret;

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No " YC76_NAME " found.\n");
        fprintf(stderr, "Make sure the camera is connected and you have permission.\n");
        return 1;
    }

    printf("Found: " YC76_NAME "\n");
    printf("  USB ID: %04X:%04X\n", YC76_VID, YC76_PID);

    yc76_close(&dev);
    return 0;
}

/* ========================================================================
 * Command: info (register dump)
 * ======================================================================== */

static int cmd_info(void)
{
    yc76_dev_t dev;
    int ret;
    uint8_t val_buf[2];
    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No " YC76_NAME " found.\n");
        return 1;
    }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to initialize device\n");
        yc76_close(&dev);
        return 1;
    }

    printf("\n=== Register Dump ===\n\n");
    ret = yc76_reg_read(&dev, YC76_REG_WHITEBAL, val_buf, 2);
    printf("  White Balance  (0x01): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_BRIGHTNESS, val_buf, 2);
    printf("  Brightness     (0x02): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_SHARPNESS, val_buf, 2);
    printf("  Sharpness      (0x03): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_CONTRAST, val_buf, 2);
    printf("  Contrast       (0x04): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_SATURATION, val_buf, 2);
    printf("  Saturation     (0x05): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_MODE, val_buf, 2);
    printf("  Mode           (0x08): 0x%02x\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_STREAM, val_buf, 2);
    printf("  Stream         (0x0B): %u\n", val_buf[0]);

    ret = yc76_reg_read(&dev, YC76_REG_BOOT_STATUS, val_buf, 2);
    printf("  Boot Status    (0x10): %u (%s)\n", val_buf[0],
           val_buf[0] == 3 ? "READY" : "NOT READY");

    printf("\n=== Available Modes ===\n\n");
    for (int i = 0; i < (int)YC76_NUM_MODES; i++) {
        printf("  [%d] %s (%ux%u, actual_height=%u, priv=0x%02x)\n",
               i,
               yc76_modes[i].name,
               yc76_modes[i].width,
               yc76_modes[i].height,
               yc76_modes[i].actual_height,
               yc76_modes[i].priv);
    }

    yc76_close(&dev);
    return 0;
}

/* ========================================================================
 * Command: set
 * ======================================================================== */

static int cmd_set(int argc, char **argv)
{
    yc76_dev_t dev;
    int ret;
    char *name, *val_str;
    int val;
    if (argc < 1) {
        fprintf(stderr, "Usage: yc76ctl set <name=value>\n");
        fprintf(stderr, "Controls: brightness, contrast, saturation, sharpness, whitebalance, mode\n");
        return 1;
    }

    name = argv[0];
    val_str = strchr(name, '=');
    if (!val_str) {
        fprintf(stderr, "Error: expected name=value format\n");
        return 1;
    }
    *val_str++ = '\0';
    val = atoi(val_str);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No " YC76_NAME " found.\n");
        return 1;
    }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        yc76_close(&dev);
        return 1;
    }

    if (strcmp(name, "brightness") == 0) {
        yc76_set_brightness(&dev, (uint8_t)val);
        printf("Brightness set to %d\n", val);
    } else if (strcmp(name, "contrast") == 0) {
        yc76_set_contrast(&dev, (uint8_t)val);
        printf("Contrast set to %d\n", val);
    } else if (strcmp(name, "saturation") == 0) {
        yc76_set_saturation(&dev, (uint8_t)val);
        printf("Saturation set to %d\n", val);
    } else if (strcmp(name, "sharpness") == 0) {
        yc76_set_sharpness(&dev, (uint8_t)val);
        printf("Sharpness set to %d\n", val);
    } else if (strcmp(name, "whitebalance") == 0) {
        yc76_set_whitebalance(&dev, (uint8_t)val);
        printf("White Balance set to %d\n", val);
    } else if (strcmp(name, "mode") == 0) {
        yc76_set_mode(&dev, (uint8_t)val);
        printf("Mode set to %d\n", val);
    } else {
        fprintf(stderr, "Unknown control: %s\n", name);
        yc76_close(&dev);
        return 1;
    }

    yc76_close(&dev);
    return 0;
}

/* ========================================================================
 * Command: capture (single frame to file, no display needed)
 * ======================================================================== */

static int cmd_capture(int argc, char **argv)
{
    yc76_dev_t dev;
    int ret;
    const char *filename = "capture.raw";
    if (argc > 0) filename = argv[0];

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No " YC76_NAME " found.\n");
        return 1;
    }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_set_mode(&dev, YC76_DEFAULT_MODE);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to set mode\n");
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to start stream\n");
        yc76_close(&dev);
        return 1;
    }

    printf("Capturing frame to %s...\n", filename);

    /* In production: wait for first complete frame from stream callback */
    /* For now, this is a placeholder */

    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    return 0;
}

/* ========================================================================
 * Command: stream (live video with SDL2)
 * ======================================================================== */

static int cmd_stream(int argc, char **argv)
{
    yc76_dev_t dev;
    int ret;
    int mode_idx = YC76_DEFAULT_MODE;

    if (argc > 0) mode_idx = atoi(argv[0]);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) {
        fprintf(stderr, "No " YC76_NAME " found.\n");
        return 1;
    }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) {
        yc76_close(&dev);
        return 1;
    }

    ret = yc76_set_mode(&dev, (uint8_t)mode_idx);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to set mode %d\n", mode_idx);
        yc76_close(&dev);
        return 1;
    }

    printf("Starting stream in mode %s (%ux%u)...\n",
           yc76_modes[mode_idx].name,
           yc76_modes[mode_idx].width,
           yc76_modes[mode_idx].actual_height);
    printf("Press Ctrl+C to stop.\n");

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) {
        fprintf(stderr, "Failed to start stream\n");
        yc76_close(&dev);
        return 1;
    }

    /* Main loop — process USB events */
    signal(SIGINT, signal_handler);
    while (g_running) {
        yc76_process_events(&dev);
    }

    printf("\nShutting down...\n");
    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    return 0;
}

/* ========================================================================
 * Usage
 * ======================================================================== */

static void print_usage(void)
{
    printf("yc76ctl - Intel YC76 Camera Control Tool\n\n");
    printf("Usage: yc76ctl <command> [options]\n\n");
    printf("Commands:\n");
    printf("  list                     List connected cameras\n");
    printf("  info                     Show camera info and register dump\n");
    printf("  stream [mode_index]      Start live video stream\n");
    printf("  capture [filename.raw]   Capture single frame\n");
    printf("  set <name=value>         Set control value\n\n");
    printf("Control names for 'set':\n");
    printf("  brightness    0-9   (default: 4)\n");
    printf("  contrast      0-9   (default: 4)\n");
    printf("  saturation    0-9   (default: 4)\n");
    printf("  sharpness     0-9   (default: 4)\n");
    printf("  whitebalance  0-33  (default: 25)\n");
    printf("  mode          0-%ld  (see 'info' command)\n", (long)YC76_NUM_MODES - 1);
}

/* ========================================================================
 * Main
 * ======================================================================== */

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage();
        return 0;
    }

    signal(SIGINT, signal_handler);

    if (strcmp(argv[1], "list") == 0) {
        return cmd_list();
    } else if (strcmp(argv[1], "info") == 0) {
        return cmd_info();
    } else if (strcmp(argv[1], "stream") == 0) {
        return cmd_stream(argc - 2, argv + 2);
    } else if (strcmp(argv[1], "capture") == 0) {
        return cmd_capture(argc - 2, argv + 2);
    } else if (strcmp(argv[1], "set") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: yc76ctl set <name=value>\n");
            return 1;
        }
        return cmd_set(argc - 2, argv + 2);
    } else {
        fprintf(stderr, "Unknown command: %s\n", argv[1]);
        print_usage();
        return 1;
    }
}
