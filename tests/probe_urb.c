/**
 * probe_urb.c - Submit a single data URB and watch what happens
 *
 * Usage: probe_urb.exe [wait_ms]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
static long long ts_ms(void) { return (long long)GetTickCount64(); }
#include <libusb-1.0/libusb.h>
#include "yc76.h"

static volatile int g_calls = 0;
static volatile int g_packets = 0;

static void CALLBACK on_cb(struct libusb_transfer *tr)
{
    int i;
    g_calls++;
    printf("[cb %d] g_calls=%d status=%d (%s) num_iso_packets=%d\n", (int)ts_ms(),
           g_calls, tr->status, libusb_error_name(tr->status), (int)tr->num_iso_packets);
    fflush(stdout);
    if (tr->status != LIBUSB_TRANSFER_COMPLETED) {
        return;
    }
    for (i = 0; i < (int)tr->num_iso_packets; i++) {
        struct libusb_iso_packet_descriptor *p = &tr->iso_packet_desc[i];
        if (p->status != 0) {
            printf("[cb %d] pkt %d: status=%d actual=%d\n", (int)ts_ms(), i, p->status, (int)p->actual_length);
            fflush(stdout);
            continue;
        }
        g_packets++;
        if (i < 3 || i == (int)tr->num_iso_packets - 1) {
            printf("[cb %d] pkt %d: actual=%d\n", (int)ts_ms(), i, (int)p->actual_length);
            fflush(stdout);
        }
    }
}

int main(int argc, char **argv)
{
    int wait_ms = 3000;
    int num_packets_arg = 32;
    if (argc >= 2) wait_ms = atoi(argv[1]);
    if (argc >= 3) num_packets_arg = atoi(argv[2]);

    yc76_dev_t dev;
    int ret;
    int i;

    printf("== YC76 single data URB probe ==\n");
    fflush(stdout);

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "find failed: %d\n", ret); return 1; }

    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "init failed: %d\n", ret); yc76_close(&dev); return 1; }

    ret = yc76_set_mode(&dev, 3);  /* default mode */
    if (ret != YC76_OK) { fprintf(stderr, "set_mode failed: %d\n", ret); }

    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) { fprintf(stderr, "set_stream failed: %d\n", ret); }

    struct libusb_config_descriptor *config = NULL;
    const struct libusb_endpoint_descriptor *ep = NULL;
    ret = libusb_get_config_descriptor(libusb_get_device(dev.handle), 0, &config);
    if (ret == 0) {
        for (int k = 0; k < (int)config->bNumInterfaces; k++) {
            const struct libusb_interface *iface = &config->interface[k];
            const struct libusb_interface_descriptor *alt = &iface->altsetting[0];
            for (int e = 0; e < alt->bNumEndpoints; e++) {
                const struct libusb_endpoint_descriptor *y = &alt->endpoint[e];
                if ((y->bEndpointAddress & 0x7F) == (YC76_EP_DATA & 0x7F)) {
                    ep = y;
                    break;
                }
            }
        }
    }
    if (!ep) { fprintf(stderr, "no data EP\n"); return 1; }
    printf("EP 0x%02x maxpkt=%u\n", ep->bEndpointAddress, ep->wMaxPacketSize);
    fflush(stdout);

    int packet_size = (int)ep->wMaxPacketSize;
    int num_packets = num_packets_arg;

    struct libusb_transfer *tr;
    tr = libusb_alloc_transfer(num_packets);
    if (!tr) { fprintf(stderr, "alloc failed\n"); return 1; }

    tr->dev_handle = dev.handle;
    tr->endpoint = YC76_EP_DATA;
    tr->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
    tr->num_iso_packets = num_packets;
    tr->callback = on_cb;
    tr->user_data = &dev;
    tr->timeout = 1000;
    tr->buffer = malloc((size_t)packet_size * num_packets);
    if (!tr->buffer) { fprintf(stderr, "buf failed\n"); return 1; }
    tr->length = (unsigned int)packet_size * num_packets;
    for (i = 0; i < num_packets; i++) {
        tr->iso_packet_desc[i].length = (unsigned int)packet_size;
    }

    printf("Submitting data URB (%d packets x %d bytes)...\n", num_packets, packet_size);
    fflush(stdout);
    ret = libusb_submit_transfer(tr);
    printf("[main %d] submit ret=%d (%s)\n", (int)ts_ms(), ret, libusb_error_name(ret));
    fflush(stdout);

    Sleep(wait_ms);

    printf("\n[main] callbacks=%d packets=%d\n", g_calls, g_packets);
    fflush(stdout);

    ret = libusb_cancel_transfer(tr);
    printf("[main %d] cancel ret=%d (%s)\n", (int)ts_ms(), ret, libusb_error_name(ret));
    fflush(stdout);

    Sleep(200);

    yc76_set_stream(&dev, 0);
    if (config) libusb_free_config_descriptor(config);
    free(tr->buffer);
    libusb_free_transfer(tr);
    yc76_close(&dev);
    return 0;
}




