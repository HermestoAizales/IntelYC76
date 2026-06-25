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
 * ======================================================================== */

#define FRAME_BUF_SIZE  (320 * 240 * 3 / 2 + YC76_HEADER_SIZE) /* Max frame */

typedef struct {
    uint8_t  *buf;
    size_t    used;
    size_t    capacity;
    int       frame_in_progress;
    uint8_t   current_frame_num;
} frame_assembler_t;

static frame_assembler_t g_frame;

int yc76_frame_init(void)
{
    g_frame.buf = malloc(FRAME_BUF_SIZE);
    if (!g_frame.buf) return -1;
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
 * URB Callback
 * ======================================================================== */

/* Frame completion callback — user provides this */
typedef void (*yc76_frame_cb)(const uint8_t *data, size_t len,
                              uint8_t frame_num, void *user_data);

static yc76_frame_cb g_frame_cb = NULL;
static void *g_frame_cb_data = NULL;

void yc76_set_frame_callback(yc76_frame_cb cb, void *user_data)
{
    g_frame_cb = cb;
    g_frame_cb_data = user_data;
}

/* Pending data URB storage */
static struct libusb_transfer *g_data_urb = NULL;

static void LIBUSB_CALL isoc_callback(struct libusb_transfer *transfer)
{
    yc76_dev_t *dev = (yc76_dev_t *)transfer->transfer_cb_user_data[0];
    int i;

    if (transfer->status != LIBUSB_TRANSFER_COMPLETED) {
        if (transfer->status == LIBUSB_TRANSFER_NO_DEVICE) {
            fprintf(stderr, "Device disconnected\n");
            return;
        }
        /* Resubmit on transient errors */
        goto resubmit;
    }

    if (transfer->length > 32) {
        /* This is a DATA URB (EP 0x82) — store for later */
        /* We need to find the matching status URB */
        /* For simplicity: copy data to frame buffer */
        if (g_frame.buf && g_frame.used + transfer->actual_length <= g_frame.capacity) {
            /* Note: actual frame assembly requires matching status/data URBs
               by frame number. This is a simplified version. */
            uint8_t *dst = g_frame.buf + g_frame.used;

            for (i = 0; i < transfer->number_of_packets; i++) {
                struct libusb_iso_packet_descriptor *pkt = &transfer->iso_frame_desc[i];
                if (pkt->status == 0 && pkt->actual_length > 0) {
                    uint8_t *src = libusb_get_iso_packet_buffer_simple(transfer, i);
                    memcpy(dst, src, pkt->actual_length);
                    dst += pkt->actual_length;
                    g_frame.used += pkt->actual_length;
                }
            }
        }
        dev->frames_received++;
    } else {
        /* This is a STATUS URB (EP 0x81) */
        for (i = 0; i < transfer->number_of_packets; i++) {
            struct libusb_iso_packet_descriptor *pkt = &transfer->iso_frame_desc[i];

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
                /* Start new frame */
                g_frame.used = 0;
                g_frame.frame_in_progress = 1;
                g_frame.current_frame_num = status & 0x7F;
            } else if (status & YC76_STATUS_DROP) {
                /* Padding packet — skip */
                continue;
            }
            /* else: continuation — data already appended in data URB handler */
        }
    }

resubmit:
    /* Resubmit URB */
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
    int packet_size;
    struct libusb_host_interface *alt;
    struct usb_host_endpoint *ep;

    if (dev->streaming) return YC76_OK;

    /* Get packet size from endpoint descriptor */
    {
        struct libusb_config_descriptor *config;
        libusb_get_config_descriptor(libusb_get_device(dev->handle), 0, &config);
        alt = &config->interface[0].altsetting[0];

        /* Find data endpoint (EP 0x82) */
        ep = &alt->endpoint[0];
        packet_size = ep->wMaxPacketSize;

        libusb_free_config_descriptor(config);
    }

    printf("Starting isoc stream (packet_size=%d)...\n", packet_size);

    /* Create URBs */
    for (n = 0; n < YC76_NUM_URBS; n++) {
        int is_data_ep = (n < YC76_URBS_PER_EP) ? 0 : 1;
        uint8_t ep_addr = is_data_ep ? YC76_EP_DATA : YC76_EP_STATUS;

        urbs[n] = libusb_alloc_urb(YC76_PACKETS_PER_URB);
        if (!urbs[n]) {
            fprintf(stderr, "Failed to alloc URB %d\n", n);
            for (i = 0; i < n; i++) libusb_free_urb(urbs[i]);
            return YC76_ERR_USB;
        }

        if (is_data_ep) {
            /* Data URB */
            urbs[n]->transfer_buffer = malloc(packet_size * YC76_PACKETS_PER_URB);
            urbs[n]->transfer_buffer_length = packet_size * YC76_PACKETS_PER_URB;
        } else {
            /* Status URB — small buffer */
            urbs[n]->transfer_buffer = malloc(32 * YC76_PACKETS_PER_URB);
            urbs[n]->transfer_buffer_length = 32 * YC76_PACKETS_PER_URB;
        }

        urbs[n]->dev_handle = dev->handle;
        urbs[n]->endpoint = ep_addr;
        urbs[n]->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
        urbs[n]->num_iso_packets = YC76_PACKETS_PER_URB;
        urbs[n]->callback = isoc_callback;
        urbs[n]->user_data = dev;
        urbs[n]->timeout = YC76_TIMEOUT_MS;

        for (i = 0; i < YC76_PACKETS_PER_URB; i++) {
            urbs[n]->iso_frame_desc[i].length = packet_size;
            urbs[n]->iso_frame_desc[i].offset = packet_size * i;
        }
    }

    /* Submit all URBs */
    for (n = 0; n < YC76_NUM_URBS; n++) {
        ret = libusb_submit_transfer(urbs[n]);
        if (ret < 0) {
            fprintf(stderr, "Failed to submit URB %d: %s\n",
                    n, libusb_error_name(ret));
            /* Cancel already submitted */
            for (i = 0; i < n; i++)
                libusb_cancel_transfer(urbs[i]);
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
 * Event Processing (call this in your main loop)
 * ======================================================================== */

int yc76_process_events(yc76_dev_t *dev)
{
    (void)dev;
    struct timeval tv = {0, 0};
    return libusb_handle_events_timeout_completed(dev->ctx, &tv, NULL);
}
