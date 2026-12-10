/**
 * ep_dump.c - Dump all endpoints from the YC76 device config descriptor
 *
 * Usage: ep_dump.exe
 */
#include <stdio.h>
#include <libusb-1.0/libusb.h>

int main(void)
{
    libusb_context *ctx = NULL;
    libusb_device **list = NULL;
    ssize_t n, i;

    if (libusb_init(&ctx) < 0) { printf("libusb_init failed\n"); return 1; }
    n = libusb_get_device_list(ctx, &list);

    for (i = 0; i < n; i++) {
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(list[i], &dd) < 0) continue;
        if (dd.idVendor != 0x04C8 || dd.idProduct != 0x0720) continue;

        printf("Found device: VID=%04X PID=%04X rev=%04X\n",
               dd.idVendor, dd.idProduct, dd.bcdDevice);

        struct libusb_config_descriptor *config = NULL;
        if (libusb_get_config_descriptor(list[i], 0, &config) < 0) {
            printf("  failed to read config descriptor\n");
            continue;
        }

        for (int k = 0; k < config->bNumInterfaces; k++) {
            const struct libusb_interface *iface = &config->interface[k];
            printf("  Interface %d (%d alt settings)\n", k, iface->num_altsetting);
            for (int a = 0; a < iface->num_altsetting; a++) {
                const struct libusb_interface_descriptor *alt = &iface->altsetting[a];
                printf("    AltSetting %d: class=0x%02X sub=0x%02X proto=0x%02X (%d ep)\n",
                       a, alt->bInterfaceClass, alt->bInterfaceSubClass,
                       alt->bInterfaceProtocol, alt->bNumEndpoints);
                for (int e = 0; e < alt->bNumEndpoints; e++) {
                    const struct libusb_endpoint_descriptor *ep = &alt->endpoint[e];
                    printf("      EP 0x%02x  attr=0x%02x  maxpkt=%u  interval=%u  extra=%d\n",
                           ep->bEndpointAddress, ep->bmAttributes,
                           ep->wMaxPacketSize, ep->bInterval, ep->extra_length);
                }
            }
        }
        libusb_free_config_descriptor(config);
    }

    libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return 0;
}
