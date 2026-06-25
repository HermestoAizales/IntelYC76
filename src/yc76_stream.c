/**
 * yc76_stream.c - Isochronous streaming for Intel YC76 camera
 *
 * Manages URBs for EP 0x82 (video data) and EP 0x81 (status).
 * Assembles frames from isoc packets and invokes callback.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libusb-1.0/libusb.h>
#include "yc76.h"

/* ========================================================================
 * Frame Buffer
 *
 * USB data is pure YUV420 planar — NO per-frame header.
 * The 960-byte "header" in gspca is internal driver metadata, not USB data.
 * ======================================================================== */

#define FRAME_BUF_SIZE  (320 * 240 * 3 / 2)  /* Max frame: pure YUV420, no header */

typedef struct {
    uint8_t  *buf;
    size_t    used;
    size_t    capacity;
    int       frame_in_progress;
    uint8_t   current_frame_num;
} frame_assembler_t;

static frame_assembler_t g_frame = { .buf = NULL, .used = 0, .capacity = 0, .frame_in_progress = 0, .current_frame_num = 0 };

int yc76_frame_init(void)
{
    if (!g_frame.buf) {
        g_frame.buf = calloc(1, FRAME_BUF_SIZE);
        if (!g_frame.buf) return -1;
    }
    g_frame.capacity = FRAME_BUF_SIZE;
    g_frame.used = 0;
    g_frame.frame_in_progress = 0;
    g_frame.current_frame_num = 0;
    return 0;
}

void yc76_frame_reset(void)
{
    g_frame.used = 0;
    g_frame.frame_in_progress = 0;
}

void yc76_frame_release(void)
{
    free(g_frame.buf);
    g_frame.buf = NULL;
    g_frame.capacity = 0;
}

/* ========================================================================
 * Frame completion callback
 * ======================================================================== */

typedef void (*yc76_frame_cb)(const uint8_t *data, size_t len,
                              uint8_t frame_num, void *user_data);

static yc76_frame_cb g_frame_cb = NULL;
static void *g_frame_cb_data = NULL;

void yc76_set_frame_callback(yc76_frame_cb cb, void *user_data)
{
    g_frame_cb = cb;
    g_frame_cb_data = user_data;
}

/* ========================================================================
 * URB Callback
 * ======================================================================== */

static void LIBUSB_CALL isoc_callback(struct libusb_transfer *transfer)
{
    yc76_dev_t *dev = (yc76_dev_t *)transfer->user_data;
    int i;

    if (transfer->status != LIBUSB_TRANSFER_COMPLETED) {
        if (transfer->status == LIBUSB_TRANSFER_NO_DEVICE) {
            fprintf(stderr, "Device disconnected\n");
            return;
        }
        goto resubmit;
    }

    if (transfer->actual_length > 32) {
        /* Data URB (EP 0x82) — pure YUV420 planar data, no header */
        if (g_frame.buf && g_frame.used + transfer->actual_length <= g_frame.capacity) {
            uint8_t *dst = g_frame.buf + g_frame.used;

            for (i = 0; i < (int)transfer->num_iso_packets; i++) {
                struct libusb_iso_packet_descriptor *pkt = &transfer->iso_packet_desc[i];
                if (pkt->status == 0 && pkt->actual_length > 0) {
                    uint8_t *src = libusb_get_iso_packet_buffer_simple(transfer, i);
                    if (src) {
                        memcpy(dst, src, pkt->actual_length);
                        dst += pkt->actual_length;
                        g_frame.used += pkt->actual_length;
                    }
                }
            }
        }
        dev->frames_received++;
    } else {
        /* Status URB (EP 0x81) */
        for (i = 0; i < (int)transfer->num_iso_packets; i++) {
            struct libusb_iso_packet_descriptor *pkt = &transfer->iso_packet_desc[i];

            if (pkt->status != 0 || pkt->actual_length != 1) {
                dev->frames_error++;
                continue;
            }

            uint8_t status = transfer->buffer[i];

            if (status & YC76_STATUS_FRAME_START) {
                /* New frame starts — deliver previous frame if any */
                if (g_frame.frame_in_progress && g_frame.used > 0 && g_frame_cb) {
                    g_frame_cb(g_frame.buf, g_frame.used,
                               status & 0x7F, g_frame_cb_data);
                }
                g_frame.used = 0;
                g_frame.frame_in_progress = 1;
                g_frame.current_frame_num = status & 0x7F;
            } else if (status & YC76_STATUS_DROP) {
                continue;
            }
            /* else: continuation — data already appended in data URB handler */
        }
    }

resubmit:
    {
        int ret = libusb_submit_transfer(transfer);
        if (ret < 0) {
            fprintf(stderr, "Failed to resubmit URB: %s\n",
                    libusb_error_name(ret));
        }
    }
}

/* ========================================================================
 * Streaming Start/Stop
 * ======================================================================== */

int yc76_start_stream(yc76_dev_t *dev)
{
    struct libusb_transfer *urbs[YC76_NUM_URBS];
    int i, n, ret;
    int packet_size = 0;

    if (dev->streaming) return YC76_OK;

    /* Get packet size from endpoint descriptor */
    {
        struct libusb_config_descriptor *config;
        const struct libusb_interface *intf;
        const struct libusb_interface_descriptor *alt;
        const struct libusb_endpoint_descriptor *ep;

        ret = libusb_get_config_descriptor(libusb_get_device(dev->handle), 0, &config);
        if (ret < 0) return YC76_ERR_USB;

        intf = &config->interface[0];
        alt = &intf->altsetting[0];

        /* Find data endpoint (EP 0x82) */
        for (i = 0; i < alt->bNumEndpoints; i++) {
            ep = &alt->endpoint[i];
            if ((ep->bEndpointAddress & 0x7F) == (YC76_EP_DATA & 0x7F)) {
                packet_size = ep->wMaxPacketSize;
                break;
            }
        }

        libusb_free_config_descriptor(config);

        if (!packet_size) {
            fprintf(stderr, "Could not find data endpoint\n");
            return YC76_ERR_USB;
        }
    }

    printf("Starting isoc stream (packet_size=%d)...\n", packet_size);

    /* Create URBs */
    for (n = 0; n < YC76_NUM_URBS; n++) {
        int is_data_ep = (n < YC76_URBS_PER_EP) ? 1 : 0;
        uint8_t ep_addr = is_data_ep ? YC76_EP_DATA : YC76_EP_STATUS;

        urbs[n] = libusb_alloc_transfer(YC76_PACKETS_PER_URB);
        if (!urbs[n]) {
            fprintf(stderr, "Failed to alloc transfer %d\n", n);
            for (i = 0; i < n; i++) libusb_free_transfer(urbs[i]);
            return YC76_ERR_USB;
        }

        {
            size_t buf_size = is_data_ep
                ? (size_t)packet_size * YC76_PACKETS_PER_URB
                : (size_t)32 * YC76_PACKETS_PER_URB;

            urbs[n]->dev_handle = dev->handle;
            urbs[n]->endpoint = ep_addr;
            urbs[n]->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
            urbs[n]->num_iso_packets = YC76_PACKETS_PER_URB;
            urbs[n]->callback = isoc_callback;
            urbs[n]->user_data = dev;
            urbs[n]->timeout = YC76_TIMEOUT_MS;
            urbs[n]->buffer = malloc(buf_size);
            urbs[n]->length = (unsigned int)buf_size;

            if (!urbs[n]->buffer) {
                fprintf(stderr, "Failed to alloc URB buffer %d\n", n);
                for (i = 0; i <= n; i++) {
                    if (urbs[i]) {
                        if (urbs[i]->buffer) free(urbs[i]->buffer);
                        libusb_free_transfer(urbs[i]);
                    }
                }
                return YC76_ERR_USB;
            }

            for (i = 0; i < YC76_PACKETS_PER_URB; i++) {
                urbs[n]->iso_packet_desc[i].length = is_data_ep ? packet_size : 32;
            }
        }
    }

    /* Submit all URBs */
    for (n = 0; n < YC76_NUM_URBS; n++) {
        ret = libusb_submit_transfer(urbs[n]);
        if (ret < 0) {
            fprintf(stderr, "Failed to submit URB %d: %s\n",
                    n, libusb_error_name(ret));
            for (i = 0; i < (int)YC76_NUM_URBS; i++) {
                if (urbs[i]) {
                    libusb_cancel_transfer(urbs[i]);
                    if (urbs[i]->buffer) free(urbs[i]->buffer);
                    libusb_free_transfer(urbs[i]);
                }
            }
            return YC76_ERR_USB;
        }
    }

    /* Store URBs in device struct for later cleanup */
    /* (In production, store in yc76_dev_t) */
    dev->streaming = 1;
    printf("Stream started with %d URBs\n", YC76_NUM_URBS);

    return YC76_OK;
}

int yc76_stop_stream(yc76_dev_t *dev)
{
    if (!dev->streaming) return YC76_OK;

    printf("Stopping stream...\n");
    /* In production: cancel and free all URBs */
    dev->streaming = 0;
    printf("Stream stopped\n");
    return YC76_OK;
}

/* ========================================================================
 * Event Processing
 * ======================================================================== */

int yc76_process_events(yc76_dev_t *dev)
{
    (void)dev;
    struct timeval tv = {0, 0};
    return libusb_handle_events_timeout_completed(dev->ctx, &tv, NULL);
}
