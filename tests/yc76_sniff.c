/**
 * yc76_sniff.c - USB protocol sniffer for YC76 camera
 *
 * Captures raw USB frames directly via libusb (bypassing V4L2 driver).
 * This lets us see the exact USB packet structure including the
 * 960-byte header that gspca strips.
 *
 * Build: gcc -O2 -g tests/yc76_sniff.c -I include -L libusb -lusb-1.0 -lpthread -o build/sniff
 * Run: sudo ./build/sniff
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <libusb-1.0/libusb.h>

#define YC76_VID 0x04C8
#define YC76_PID 0x0720
#define EP_DATA   0x82
#define EP_STATUS 0x81

#define NUM_PKTS  32
#define BUF_SIZE  384

static volatile int g_run = 1;

static void sigint(int s) { (void)s; g_run = 0; }

/* Simple: submit URBs, process events, print minimal info */

struct transfer_ctx {
    struct libusb_transfer *xfer;
    uint8_t *buf;
    int id;
};

int main(void)
{
    libusb_context *ctx = NULL;
    libusb_device_handle *handle = NULL;
    struct libusb_device **dev_list;
    struct transfer_ctx xfers[8];
    ssize_t dev_count;
    int ret, i, j, frame_count = 0;

    signal(SIGINT, sigint);

    printf("=== YC76 USB Protocol Sniffer ===\n");
    printf("Capturing raw isoc data from EP 0x82 and EP 0x81\n\n");

    libusb_init(&ctx);

    /* Find device */
    dev_count = libusb_get_device_list(ctx, &dev_list);
    for (i = 0; i < dev_count; i++) {
        struct libusb_device_descriptor desc;
        libusb_get_device_descriptor(dev_list[i], &desc);
        if (desc.idVendor == YC76_VID && desc.idProduct == YC76_PID) {
            if (libusb_open(dev_list[i], &handle) == 0)
                break;
        }
    }
    libusb_free_device_list(dev_list, 1);

    if (!handle) {
        fprintf(stderr, "YC76 not found\n");
        libusb_exit(ctx);
        return 1;
    }

    printf("Device found\n");

    /* Unload kernel driver */
    libusb_set_auto_detach_kernel_driver(handle, 1);
    libusb_claim_interface(handle, 0);

    /* --- Startup Sequence --- */
    printf("\n--- Startup Sequence ---\n");

    uint8_t buf[2] = {0,0};

    /* Read boot status (reg 0x10) */
    ret = libusb_control_transfer(handle, 0xC0, 0x03, 0, 0x10, buf, 2, 5000);
    printf("Read reg 0x10 (boot status): ret=%d, val=0x%02x 0x%02x\n", ret, buf[0], buf[1]);

    /* Check current mode (reg 0x08) */
    ret = libusb_control_transfer(handle, 0xC0, 0x03, 0, 0x08, buf, 2, 5000);
    printf("Read reg 0x08 (mode): ret=%d, val=0x%02x 0x%02x\n", ret, buf[0], buf[1]);

    /* Read all registers */
    printf("\n--- Register Dump ---\n");
    uint8_t regs[] = {0x01,0x02,0x03,0x04,0x05,0x08,0x0B,0x10};
    char *regnames[] = {"WhiteBalance","Brightness","Sharpness","Contrast",
                        "Saturation","Mode","Stream","BootStatus"};
    for (j = 0; j < 8; j++) {
        ret = libusb_control_transfer(handle, 0xC0, 0x03, 0, regs[j], buf, 2, 1000);
        printf("  Reg 0x%02x (%s): 0x%02x 0x%02x\n", regs[j], regnames[j], buf[0], buf[1]);
    }

    /* Set mode 320x240 */
    printf("\n--- Setting mode 320x240 (priv=0x05) ---\n");
    ret = libusb_control_transfer(handle, 0x40, 0x02, 0x05, 0x08, NULL, 0, 1000);
    printf("Write reg 0x08=0x05: ret=%d\n", ret);

    /* Stream ON */
    ret = libusb_control_transfer(handle, 0x40, 0x02, 1, 0x0B, NULL, 0, 1000);
    printf("Write reg 0x0B=1 (stream on): ret=%d\n", ret);

    /* --- Capture some data --- */
    printf("\n--- Capturing 50 isoc transfers from EP 0x82 (DATA) ---\n");

    /* Create a single URB for data EP */
    for (j = 0; j < 8; j++) {
        xfers[j].id = j;
        xfers[j].buf = malloc(BUF_SIZE * NUM_PKTS);
        xfers[j].xfer = libusb_alloc_transfer(NUM_PKTS);

        libusb_fill_iso_transfer(xfers[j].xfer, handle, EP_DATA,
                                  xfers[j].buf, BUF_SIZE * NUM_PKTS,
                                  NUM_PKTS, NULL, NULL, 5000);
        libusb_set_iso_packet_lengths(xfers[j].xfer, BUF_SIZE);
    }

    /* Submit all */
    for (j = 0; j < 8; j++) {
        libusb_submit_transfer(xfers[j].xfer);
    }

    /* Process events for a short time */
    printf("Receiving...\n");
    frame_count = 0;
    while (g_run && frame_count < 50) {
        struct timeval tv = {0, 100000};
        libusb_handle_events_timeout(ctx, &tv);
        frame_count++;
    }

    /* Check what we got */
    printf("\n--- Results (%d event loops) ---\n", frame_count);

    /* Check first packet content */
    for (j = 0; j < 4; j++) {
        struct libusb_transfer *x = xfers[j].xfer;
        printf("Transfer %d: status=%d\n", j, x->status);
        for (i = 0; i < 3 && i < (int)x->num_iso_packets; i++) {
            struct libusb_iso_packet_descriptor *pkt = &x->iso_packet_desc[i];
            printf("  Pkt %d: len=%d status=%d\n", i, pkt->actual_length, pkt->status);
            if (pkt->actual_length > 0 && pkt->actual_length <= 384) {
                uint8_t *data = libusb_get_iso_packet_buffer_simple(x, i);
                if (data) {
                    printf("    Data (hex): ");
                    int k;
                    int print_len = pkt->actual_length < 32 ? pkt->actual_length : 32;
                    for (k = 0; k < print_len; k++)
                        printf("%02x ", data[k]);
                    printf("\n");
                }
            }
        }
    }

    /* Cleanup */
    printf("\n--- Cleanup ---\n");
    for (j = 0; j < 8; j++) {
        libusb_cancel_transfer(xfers[j].xfer);
        libusb_free_transfer(xfers[j].xfer);
        free(xfers[j].buf);
    }

    /* Stream OFF */
    libusb_control_transfer(handle, 0x40, 0x02, 0, 0x0B, NULL, 0, 1000);
    printf("Stream OFF\n");

    libusb_release_interface(handle, 0);
    libusb_close(handle);
    libusb_exit(ctx);

    printf("Done.\n");
    return 0;
}
