/**
 * yc76_usb.c - USB communication layer for Intel YC76 camera
 *
 * Implements register read/write, device enumeration, and startup sequence.
 * Uses libusb for cross-platform USB access.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libusb-1.0/libusb.h>
#include "yc76.h"

/* ========================================================================
 * Register Access
 * ======================================================================== */

int yc76_reg_write(yc76_dev_t *dev, uint8_t value, uint8_t reg)
{
    int ret;

    if (!dev || !dev->handle)
        return YC76_ERR_NO_DEVICE;

    ret = libusb_control_transfer(
        dev->handle,
        YC76_REQTYPE_WRITE,
        YC76_REQ_REG_WRITE,
        value,          /* wValue = register value */
        reg,            /* wIndex = register index */
        NULL, 0,
        YC76_TIMEOUT_MS
    );

    if (ret < 0) {
        fprintf(stderr, "yc76_reg_write(0x%02x=0x%02x) failed: %s\n",
                reg, value, libusb_error_name(ret));
        return YC76_ERR_USB;
    }

    return YC76_OK;
}

int yc76_reg_read(yc76_dev_t *dev, uint8_t reg, uint8_t *buf, size_t len)
{
    int ret;

    if (!dev || !dev->handle)
        return YC76_ERR_NO_DEVICE;

    if (len < 2)
        return YC76_ERR_INVALID_PARAM;

    ret = libusb_control_transfer(
        dev->handle,
        YC76_REQTYPE_READ,
        YC76_REQ_REG_READ,
        0,              /* wValue = 0 */
        reg,            /* wIndex = register index */
        buf, 2,
        YC76_TIMEOUT_MS
    );

    if (ret < 0) {
        fprintf(stderr, "yc76_reg_read(0x%02x) failed: %s\n",
                reg, libusb_error_name(ret));
        return YC76_ERR_USB;
    }

    return YC76_OK;
}

/* ========================================================================
 * Convenience: Control Functions
 * ======================================================================== */

int yc76_set_whitebalance(yc76_dev_t *dev, uint8_t val)
{
    if (val > YC76_WB_MAX) val = YC76_WB_MAX;
    return yc76_reg_write(dev, val, YC76_REG_WHITEBAL);
}

int yc76_set_brightness(yc76_dev_t *dev, uint8_t val)
{
    if (val > YC76_BRIGHT_MAX) val = YC76_BRIGHT_MAX;
    return yc76_reg_write(dev, val, YC76_REG_BRIGHTNESS);
}

int yc76_set_contrast(yc76_dev_t *dev, uint8_t val)
{
    if (val > YC76_CONTRAST_MAX) val = YC76_CONTRAST_MAX;
    return yc76_reg_write(dev, val, YC76_REG_CONTRAST);
}

int yc76_set_saturation(yc76_dev_t *dev, uint8_t val)
{
    if (val > YC76_SAT_MAX) val = YC76_SAT_MAX;
    return yc76_reg_write(dev, val, YC76_REG_SATURATION);
}

int yc76_set_sharpness(yc76_dev_t *dev, uint8_t val)
{
    if (val > YC76_SHARP_MAX) val = YC76_SHARP_MAX;
    return yc76_reg_write(dev, val, YC76_REG_SHARPNESS);
}

int yc76_set_stream(yc76_dev_t *dev, int on)
{
    return yc76_reg_write(dev, on ? YC76_STREAM_ON : YC76_STREAM_OFF,
                          YC76_REG_STREAM);
}

int yc76_set_mode(yc76_dev_t *dev, uint8_t mode_index)
{
    if (mode_index >= YC76_NUM_MODES)
        return YC76_ERR_INVALID_PARAM;

    return yc76_reg_write(dev, yc76_modes[mode_index].priv,
                          YC76_REG_MODE);
}

/* ========================================================================
 * Device Enumeration
 * ======================================================================== */

int yc76_find_device(yc76_dev_t *dev)
{
    libusb_device **dev_list;
    ssize_t count;
    int ret = YC76_ERR_NO_DEVICE;
    int i;

    memset(dev, 0, sizeof(*dev));

    ret = libusb_init(&dev->ctx);
    if (ret < 0) {
        fprintf(stderr, "libusb_init failed: %s\n", libusb_error_name(ret));
        return YC76_ERR_USB;
    }

    count = libusb_get_device_list(dev->ctx, &dev_list);
    if (count < 0) {
        fprintf(stderr, "libusb_get_device_list failed: %s\n",
                libusb_error_name((int)count));
        libusb_exit(dev->ctx);
        return YC76_ERR_USB;
    }

    for (i = 0; i < count; i++) {
        struct libusb_device_descriptor desc;
        ret = libusb_get_device_descriptor(dev_list[i], &desc);
        if (ret < 0) continue;

        if (desc.idVendor == YC76_VID && desc.idProduct == YC76_PID) {
            ret = libusb_open(dev_list[i], &dev->handle);
            if (ret == 0) {
                printf("Found " YC76_NAME " at bus %d device %d\n",
                       libusb_get_bus_number(dev_list[i]),
                       libusb_get_device_address(dev_list[i]));
                ret = YC76_OK;
                break;
            }
        }
    }

    libusb_free_device_list(dev_list, 1);

    if (!dev->handle) {
        libusb_exit(dev->ctx);
        return YC76_ERR_NO_DEVICE;
    }

    /* Detach kernel driver if active (manual, not auto) */
    if (libusb_kernel_driver_active(dev->handle, 0)) {
        ret = libusb_detach_kernel_driver(dev->handle, 0);
        if (ret < 0) {
            fprintf(stderr, "Warning: failed to detach kernel driver: %s\n",
                    libusb_error_name(ret));
            /* Continue anyway — might already be detached */
        } else {
            usleep(100000); /* 100ms for driver unload to settle */
        }
    }

    /* Claim interface */
    ret = libusb_claim_interface(dev->handle, 0);
    if (ret < 0) {
        fprintf(stderr, "Failed to claim interface: %s\n",
                libusb_error_name(ret));
        libusb_close(dev->handle);
        dev->handle = NULL;
        libusb_exit(dev->ctx);
        return YC76_ERR_USB;
    }

    return YC76_OK;
}

/* ========================================================================
 * Startup Sequence
 * ======================================================================== */

int yc76_init_device(yc76_dev_t *dev)
{
    uint8_t status;
    int ret;
    int i;

    printf("Initializing " YC76_NAME "...\n");

    /* Note: We do NOT reset the device here because libusb_reset_device
     * invalidates the device handle. The camera should already be in
     * a clean state from the kernel driver being detached.
     * If needed, the caller should reset before calling init.
     */

    printf("Waiting for chip boot (%d ms)...\n", YC76_BOOT_WAIT_MS);
    fflush(stdout);
    usleep((useconds_t)YC76_BOOT_WAIT_MS * 1000);

    /* Poll boot status register */
    for (i = 0; i < YC76_BOOT_MAX_POLL; i++) {
        uint8_t buf[2];
        ret = libusb_control_transfer(dev->handle,
            LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE | LIBUSB_ENDPOINT_IN,
            0x03, 0, YC76_REG_BOOT_STATUS, buf, 2, YC76_TIMEOUT_MS);
        if (ret < 0) {
            fprintf(stderr, "Failed to read boot status (ret=%d = %s)\n",
                    ret, libusb_error_name(ret));
            return YC76_ERR_USB;
        }
        status = buf[0];

        printf("  Poll %d: reg 0x10 = 0x%02x\n", i, status);

        if (status == YC76_BOOT_READY) {
            printf("Chip ready (status=0x%02x)\n", status);
            break;
        }

        usleep(YC76_BOOT_POLL_MS * 1000);
    }

    if (status != YC76_BOOT_READY) {
        fprintf(stderr, "Boot timeout! Last status: 0x%02x\n", status);
        return YC76_ERR_BOOT_TIMEOUT;
    }

    /* Init register */
    ret = yc76_reg_write(dev, 0, YC76_REG_INIT);
    if (ret != YC76_OK) return ret;

    printf("Device initialized successfully\n");
    return YC76_OK;
}

/* ========================================================================
 * Cleanup
 * ======================================================================== */

void yc76_close(yc76_dev_t *dev)
{
    if (!dev) return;

    if (dev->streaming) {
        yc76_set_stream(dev, 0);
        dev->streaming = 0;
    }

    if (dev->handle) {
        libusb_release_interface(dev->handle, 0);
        libusb_close(dev->handle);
        dev->handle = NULL;
    }

    if (dev->ctx) {
        libusb_exit(dev->ctx);
        dev->ctx = NULL;
    }

    printf("YC76 device closed. Stats: %u received, %u dropped, %u errors\n",
           dev->frames_received, dev->frames_dropped, dev->frames_error);
}
