/**
 * probe_stream.c - Probe both data and status URBs like hw_test does
 *
 * Usage: probe_stream.exe [wait_ms] [mode=3]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
static int ts_ms(void) { return (int)GetTickCount64(); }
#include <libusb-1.0/libusb.h>
#include "yc76.h"

static volatile int g_data_calls = 0;
static volatile int g_status_calls = 0;
static volatile int g_data_packets = 0;
static volatile int g_status_packets = 0;
static volatile int g_status_frames = 0;

static void CALLBACK data_cb(struct libusb_transfer *tr)
{
    int i;
    g_data_calls++;
    printf("[cb %d] DATA status=%d (%s) n=%d\n", ts_ms(), tr->status,
           libusb_error_name(tr->status), (int)tr->num_iso_packets);
    fflush(stdout);
    for (i = 0; i < (int)tr->num_iso_packets; i++) {
        struct libusb_iso_packet_descriptor *p = &tr->iso_packet_desc[i];
        if (p->status == 0 && p->actual_length > 0) {
            g_data_packets++;
        }
    }
}

static void CALLBACK status_cb(struct libusb_transfer *tr)
{
    int i;
    g_status_calls++;
    printf("[cb %d] STATUS status=%d (%s) n=%d\n", ts_ms(), tr->status,
           libusb_error_name(tr->status), (int)tr->num_iso_packets);
    fflush(stdout);
    for (i = 0; i < (int)tr->num_iso_packets; i++) {
        struct libusb_iso_packet_descriptor *p = &tr->iso_packet_desc[i];
        if (p->status == 0 && p->actual_length == 1) {
            const uint8_t *buf = libusb_get_iso_packet_buffer_simple(tr, i);
            if (buf) {
                uint8_t s = buf[0];
                g_status_packets++;
                printf("[cb %d] STATUS pkt %d: 0x%02x (FRAME_START=%d DROP=%d)\n",
                       ts_ms(), i, s, !!(s & 0x80), !!(s & 0x40));
                fflush(stdout);
                if (s & 0x80) g_status_frames++;
            }
        }
    }
}

int main(int argc, char **argv)
{
    int wait_ms = 6000;
    if (argc >= 2) wait_ms = atoi(argv[1]);
    uint8_t mode_idx = (argc >= 3) ? (uint8_t)atoi(argv[2]) : YC76_DEFAULT_MODE;

    yc76_dev_t dev;
    int ret;
    int i;

    printf("== YC76 URB probe (data + status) ==\n");
    fflush(stdout);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "find failed: %d\n", ret); return 1; }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "init failed: %d\n", ret); yc76_close(&dev); return 1; }

    ret = yc76_set_mode(&dev, mode_idx);
    if (ret != YC76_OK) { fprintf(stderr, "set_mode failed: %d\n", ret); }

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) { fprintf(stderr, "set_stream failed: %d\n", ret); }

    /* find data EP descriptor */
    struct libusb_config_descriptor *config = NULL;
    const struct libusb_endpoint_descriptor *data_ep = NULL;
    ret = libusb_get_config_descriptor(libusb_get_device(dev.handle), 0, &config);
    if (ret == 0) {
        for (int k = 0; k < (int)config->bNumInterfaces; k++) {
            const struct libusb_interface *iface = &config->interface[k];
            const struct libusb_interface_descriptor *alt = &iface->altsetting[0];
            for (int e = 0; e < alt->bNumEndpoints; e++) {
                const struct libusb_endpoint_descriptor *y = &alt->endpoint[e];
                if ((y->bEndpointAddress & 0x7F) == (YC76_EP_DATA & 0x7F)) data_ep = y;
            }
        }
    }
    if (!data_ep) { fprintf(stderr, "no data EP\n"); return 1; }
    printf("EP 0x%02x maxpkt=%u\n", data_ep->bEndpointAddress, data_ep->wMaxPacketSize);
    fflush(stdout);

    int packet_size = (int)data_ep->wMaxPacketSize;
    int num_packets = 32;

    /* data URB */
    struct libusb_transfer *tr_data = libusb_alloc_transfer(num_packets);
    tr_data->dev_handle = dev.handle;
    tr_data->endpoint = YC76_EP_DATA;
    tr_data->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
    tr_data->num_iso_packets = num_packets;
    tr_data->callback = data_cb;
    tr_data->user_data = &dev;
    tr_data->timeout = 1000;
    tr_data->buffer = malloc((size_t)packet_size * num_packets);
    tr_data->length = (unsigned int)packet_size * num_packets;
    for (i = 0; i < num_packets; i++) tr_data->iso_packet_desc[i].length = (unsigned int)packet_size;

    /* status URB */
    struct libusb_transfer *tr_status = libusb_alloc_transfer(num_packets);
    tr_status->dev_handle = dev.handle;
    tr_status->endpoint = YC76_EP_STATUS;
    tr_status->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
    tr_status->num_iso_packets = num_packets;
    tr_status->callback = status_cb;
    tr_status->user_data = &dev;
    tr_status->timeout = 1000;
    tr_status->buffer = malloc((size_t)num_packets);
    tr_status->length = (unsigned int)num_packets;
    for (i = 0; i < num_packets; i++) tr_status->iso_packet_desc[i].length = 1u;

    printf("Submitting data URB (%d x %d bytes)...\n", num_packets, packet_size);
    fflush(stdout);
    ret = libusb_submit_transfer(tr_data);
    printf("data submit ret=%d (%s)\n", ret, libusb_error_name(ret));
    fflush(stdout);

    printf("Submitting status URB (%d x 1 byte)...\n", num_packets);
    fflush(stdout);
    ret = libusb_submit_transfer(tr_status);
    printf("status submit ret=%d (%s)\n", ret, libusb_error_name(ret));
    fflush(stdout);

    printf("Waiting %d ms...\n", wait_ms);
    fflush(stdout);
    Sleep(wait_ms);

    printf("\n[main] data callbacks=%d packets=%d | status callbacks=%d packets=%d frames=%d\n",
           g_data_calls, g_data_packets, g_status_calls, g_status_packets, g_status_frames);
    fflush(stdout);

    libusb_cancel_transfer(tr_data);
    libusb_cancel_transfer(tr_status);
    Sleep(300);

    yc76_set_stream(&dev, 0);
    if (config) libusb_free_config_descriptor(config);
    free(tr_data->buffer);
    free(tr_status->buffer);
    libusb_free_transfer(tr_data);
    libusb_free_transfer(tr_status);
    yc76_close(&dev);
    return 0;
}
