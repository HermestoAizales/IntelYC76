/**
 * dbg_stream.c - Dump isoc transfer events with timing.
 *
 * Logs each URB completion (data/status, num packets, bytes) and each
 * status byte decoded, with microsecond timestamps.
 *
 * Usage: dbg_stream.exe [seconds=6] [mode_index=3]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <libusb-1.0/libusb.h>

#include "yc76.h"

static unsigned long ts_us(void) { return (unsigned long)(GetTickCount64() * 1000ULL); }

static volatile long g_data_urbs = 0;
static volatile long g_status_urbs = 0;

static void CALLBACK data_cb(struct libusb_transfer *tr)
{
    (void)tr;
    /* Real callback lives in yc76_stream.c; this probe hooks the same
     * yc76 API but can't clone its callback. Instead we demonstrate
     * the event stream via our own direct URB setup, mirroring
     * yc76_start_stream but with logging. */
}

static void CALLBACK probe_data_cb(struct libusb_transfer *tr);
static void probe_data_cb(struct libusb_transfer *tr);

static uint8_t *probe_alloc(struct libusb_transfer *tr, int npackets, uint32_t pktsize);

/* ---- we cannot use yc76_start_stream here because its callback is
 * private. Instead replicate a minimal isoc pipeline. ---- */

static volatile int g_running = 1;

static uint32_t packet_size = 384;
static int g_mode = 3;

static void CALLBACK probe_data_cb_(struct libusb_transfer *tr)
{
    int i;
    long bytes = 0;
    unsigned long start = ts_us();
    for (i = 0; i < (int)tr->num_iso_packets; i++) {
        struct libusb_iso_packet_descriptor *p = &tr->iso_packet_desc[i];
        if (p->status == 0 && p->actual_length > 0) bytes += p->actual_length;
    }
    g_data_urbs++;
    printf("[%10lu] DATA   pkt=%u bytes=%ld actual=%u status=%d\n",
           start / 1000ULL, (unsigned int)tr->num_iso_packets, bytes,
           (unsigned int)tr->actual_length, (int)tr->status);
    fflush(stdout);

    if (g_running) libusb_submit_transfer(tr);
}

static void CALLBACK probe_status_cb(struct libusb_transfer *tr)
{
    int i;
    for (i = 0; i < (int)tr->num_iso_packets; i++) {
        struct libusb_iso_packet_descriptor *p = &tr->iso_packet_desc[i];
        if (p->status != 0 || p->actual_length != 1) continue;
        const uint8_t *buf = libusb_get_iso_packet_buffer_simple(tr, i);
        uint8_t status = buf ? buf[0] : 0xFF;
        printf("[%10lu] STATUS  pkt=%d status=0x%02x frame#=%u drop=%d btn=%d\n",
               ts_us() / 1000ULL, i, status, status & 0x7F,
               (status & 0x01) ? 1 : 0, (status & 0x40) ? 1 : 0);
    }
    /* no fflush here - lots of output */
    printf("\n");
    g_status_urbs++;
    if (g_running) libusb_submit_transfer(tr);
}

static void CALLBACK probe_status_pad_cb(struct libusb_transfer *tr)
{
    if (g_running) libusb_submit_transfer(tr);
}

static void CALLBACK probe_noop(struct libusb_transfer *tr)
{
    (void)tr;
}

int main(int argc, char **argv)
{
    int seconds = 6;
    int ret;
    yc76_dev_t dev;
    struct libusb_transfer *data_urb, *status_urb;
    uint8_t *data_buf, *status_buf;
    int i;
    struct timeval tv;

    if (argc >= 2) seconds = atoi(argv[1]);
    if (argc >= 3) g_mode = atoi(argv[2]);

    /* Zero-size pad so -Wunused doesn't complain about unused helpers */
    (void)probe_alloc;
    (void)probe_noop;
    (void)probe_status_pad_cb;

    ret = yc76_find_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "No device\n"); return 1; }
    ret = yc76_init_device(&dev);
    if (ret != YC76_OK) { fprintf(stderr, "Init failed\n"); return 1; }
    ret = yc76_set_mode(&dev, (uint8_t)g_mode);
    if (ret != YC76_OK) { fprintf(stderr, "Set mode failed\n"); return 1; }
    ret = yc76_set_stream(&dev, 1);
    if (ret != YC76_OK) { fprintf(stderr, "Set stream failed\n"); return 1; }

    printf("Mode %d (%s), dumping for %d s ...\n", g_mode,
           yc76_modes[g_mode].name, seconds);

    /* Build URBs ourselves */
    data_urb = libusb_alloc_transfer(YC76_PACKETS_PER_URB);
    data_buf = malloc(packet_size * YC76_PACKETS_PER_URB);
    libusb_fill_bulk_transfer(data_urb, dev.handle, YC76_EP_DATA,
                              data_buf, (uint32_t)packet_size * YC76_PACKETS_PER_URB,
                              probe_data_cb_, NULL, 1000);
    libusb_fill_iso_request(data_urb,
                            data_buf, (uint32_t)packet_size * YC76_PACKETS_PER_URB,
                            packet_size, YC76_PACKETS_PER_URB,
                            probe_data_cb_, NULL, 1000);
    data_urb->num_iso_packets = YC76_PACKETS_PER_URB;
    for (i = 0; i < YC76_PACKETS_PER_URB; i++) {
        data_urb->iso_packet_desc[i].offset = (uint32_t)(i * packet_size);
        data_urb->iso_packet_desc[i].length = packet_size;
    }

    status_urb = libusb_alloc_transfer(YC76_PACKETS_PER_URB);
    status_buf = malloc((size_t)YC76_PACKETS_PER_URB);
    libusb_fill_iso_request(status_urb, status_buf, (uint32_t)YC76_PACKETS_PER_URB,
                            1, YC76_PACKETS_PER_URB, probe_status_cb, NULL, 1000);
    status_urb->num_iso_packets = YC76_PACKETS_PER_URB;
    for (i = 0; i < YC76_PACKETS_PER_URB; i++) {
        status_urb->iso_packet_desc[i].offset = (uint32_t)i;
        status_urb->iso_packet_desc[i].length = 1;
    }

    ret = libusb_submit_transfer(data_urb);
    if (ret < 0) { fprintf(stderr, "data submit failed: %s\n", libusb_error_name(ret)); return 1; }
    ret = libusb_submit_transfer(status_urb);
    if (ret < 0) { fprintf(stderr, "status submit failed: %s\n", libusb_error_name(ret)); return 1; }

    /* Event pump */
    {
        clock_t deadline = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
        while (clock() < deadline) {
            tv.tv_sec = 0; tv.tv_usec = 10000;
            libusb_handle_events_timeout_completed(dev.ctx, &tv, NULL);
            if (g_running == 0) break;
        }
    }

    g_running = 0;
    libusb_cancel_transfer(data_urb);
    libusb_cancel_transfer(status_urb);

    printf("\nSummary: %ld data URBs, %ld status URBs\n", g_data_urbs, g_status_urbs);

    yc76_set_stream(&dev, 0);
    yc76_close(&dev);

    libusb_free_transfer(data_urb);
    libusb_free_transfer(status_urb);
    free(data_buf);
    free(status_buf);

    return 0;
}
