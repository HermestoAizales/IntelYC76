/**
 * yc76.h - Intel YC76 / Konica Minolta Digital Color Camera driver
 *
 * Hardware specs, register definitions, USB protocol constants.
 * Shared between user-mode application and DirectShow filter.
 */

#ifndef YC76_H
#define YC76_H

#include <stdint.h>
#include <stddef.h>

/* USB Identification */
#define YC76_VID             0x04C8
#define YC76_PID             0x0720
#define YC76_REV             0x0103
#define YC76_NAME            "Intel YC76 Digital Color Camera"
#define YC76_DRIVER_NAME     "yc76"

/* USB Endpoints */
#define YC76_EP_DATA         0x82    /* Isochronous video data (IN) */
#define YC76_EP_STATUS       0x81    /* Isochronous status (IN) */

/* Register Definitions */
#define YC76_REG_WHITEBAL    0x01
#define YC76_REG_BRIGHTNESS  0x02
#define YC76_REG_SHARPNESS   0x03
#define YC76_REG_CONTRAST    0x04
#define YC76_REG_SATURATION  0x05
#define YC76_REG_MODE        0x08
#define YC76_REG_STREAM      0x0B
#define YC76_REG_INIT        0x0D
#define YC76_REG_BOOT_STATUS 0x10

/* Register Ranges */
#define YC76_WB_MIN          0
#define YC76_WB_MAX          33
#define YC76_WB_DEFAULT      25

#define YC76_BRIGHT_MIN      0
#define YC76_BRIGHT_MAX      9
#define YC76_BRIGHT_DEFAULT  4

#define YC76_CONTRAST_MIN    0
#define YC76_CONTRAST_MAX    9
#define YC76_CONTRAST_DEFAULT 4

#define YC76_SAT_MIN         0
#define YC76_SAT_MAX         9
/* Saturation default lowered 4 -> 2 (2026-12-10 register sweep):
   the CCD's chroma sits off-register on high-contrast edges, so the
   orange/teal fringing in every player screenshot scales with the
   saturation register (measured: reg 0x05 v0 ~neutral, v9 max chroma;
   renders at v2 show roughly half the fringe amplitude of v4).
   Players can still raise it via IAMVideoProcAmp saturation. */
#define YC76_SAT_DEFAULT     2

#define YC76_SHARP_MIN       0
#define YC76_SHARP_MAX       9
#define YC76_SHARP_DEFAULT   4

/* Stream Control Values */
#define YC76_STREAM_OFF      0
#define YC76_STREAM_ON       1

/* Boot Status Values */
#define YC76_BOOT_NOT_READY  1
#define YC76_BOOT_WAKING     2
#define YC76_BOOT_READY      3

/* Boot Timing */
#define YC76_BOOT_WAIT_MS    6500    /* Initial chip boot time */
#define YC76_BOOT_POLL_MS    100     /* Poll interval during boot */
#define YC76_BOOT_MAX_POLL   20      /* Max boot poll attempts */

/* USB Control Transfer Request Codes */
#define YC76_REQ_REG_WRITE   0x02
#define YC76_REQ_REG_READ    0x03

/* Request Type */
#define YC76_REQTYPE_WRITE   0x40    /* Vendor, Host-to-Device */
#define YC76_REQTYPE_READ    0xC0    /* Vendor, Device-to-Host */
#define YC76_TIMEOUT_MS      1000

/* Isochronous Streaming */
#define YC76_NUM_URBS        4
#define YC76_URBS_PER_EP     2
#define YC76_PACKETS_PER_URB 32

/* KONICA420 Format Constants */
#define YC76_HEADER_SIZE     960     /* Per-frame header size */

/* Resolution Mode Configuration */
typedef struct {
    const char *name;
    uint16_t width;
    uint16_t height;
    uint16_t actual_height;  /* May differ for binned modes */
    uint8_t  priv;           /* Value for register 0x08 */
    uint32_t sizeimage;      /* Expected frame size (without header) */
} yc76_mode_t;

/* Supported modes (from gspca_konica.c) */
static const yc76_mode_t yc76_modes[] = {
    { "160x120",   160, 120, 120, 0x07, 160 * 120 * 3 / 2 },
    { "160x120",   160, 120, 120, 0x08, 160 * 120 * 3 / 2 },
    { "160x120b",  160, 120, 136, 0x09, 160 * 136 * 3 / 2 },
    { "160x120b",  160, 120, 136, 0x0A, 160 * 136 * 3 / 2 }, /* DEFAULT */
    { "160x120",   160, 120, 120, 0x0B, 160 * 120 * 3 / 2 },
    { "176x144",   176, 144, 144, 0x00, 176 * 144 * 3 / 2 },
    { "176x144",   176, 144, 144, 0x01, 176 * 144 * 3 / 2 },
    { "176x144",   176, 144, 144, 0x02, 176 * 144 * 3 / 2 },
    { "176x144",   176, 144, 144, 0x03, 176 * 144 * 3 / 2 },
    { "176x144b",  176, 144, 144, 0x04, 176 * 144 * 3 / 2 },
    /* 320x240 priv variants, verified 2026-12-10 on raw captures: 0x05
       (idx 10) delivers chroma as vertical hue columns (edge-corr 0.04);
       0x06 (idx 11) delivers natural chroma (edge-corr 0.62). The DShow
       pin selects 0x06 for 320x240 (FindModeForFormat). */
    { "320x240",   320, 240, 240, 0x05, 320 * 240 * 3 / 2 },
    { "320x240",   320, 240, 240, 0x06, 320 * 240 * 3 / 2 }, /* preferred */
};

#define YC76_NUM_MODES (sizeof(yc76_modes) / sizeof(yc76_modes[0]))
#define YC76_DEFAULT_MODE 3  /* 160x120b (priv=0x0A) */

/* Status Byte Bits (EP 0x81) */
#define YC76_STATUS_FRAME_START  0x80
#define YC76_STATUS_DROP        0x01
#define YC76_STATUS_BUTTON      0x40

/* Forward declarations (defined by libusb once libusb.h is included) */
struct libusb_device_handle;
struct libusb_context;
struct libusb_transfer;

/* Device State */
typedef struct {
    struct libusb_device_handle *handle;
    struct libusb_context       *ctx;
    struct libusb_transfer      *urbs[YC76_NUM_URBS];
    volatile int                 stop_pending;  /* internal stop synchronization */
    void                        *event_thread;   /* event-handling thread (opaque handle) */
    volatile int                 event_running;  /* 1 = event thread is looping */
    uint8_t                      curr_mode;
    int                          streaming;
    /* Statistics */
    uint32_t                     frames_received;
    uint32_t                     frames_dropped;
    uint32_t                     frames_error;
} yc76_dev_t;

/* Error Codes */
#define YC76_OK                  0
#define YC76_ERR_NO_DEVICE      -1
#define YC76_ERR_USB            -2
#define YC76_ERR_BOOT_TIMEOUT   -3
#define YC76_ERR_INVALID_PARAM  -4
#define YC76_ERR_STREAMING      -5


#ifdef __cplusplus

extern "C" {

#endif

/* Function prototypes (usb/stream layer) */
typedef void (*yc76_frame_cb)(const uint8_t *data, size_t len,
                              uint8_t frame_num, void *user_data);

int  yc76_frame_init(void);
void yc76_frame_reset(void);
void yc76_frame_release(void);
void yc76_set_frame_callback(yc76_frame_cb cb, void *user_data);

int  yc76_start_stream(yc76_dev_t *dev);
int  yc76_stop_stream(yc76_dev_t *dev);
int  yc76_process_events(yc76_dev_t *dev);

/* USB functions (usb layer) */
int  yc76_find_device(yc76_dev_t *dev);
int  yc76_init_device(yc76_dev_t *dev);
int  yc76_set_stream(yc76_dev_t *dev, int on);
int  yc76_set_mode(yc76_dev_t *dev, uint8_t mode_index);
int  yc76_reg_write(yc76_dev_t *dev, uint8_t value, uint8_t reg);
int  yc76_reg_read(yc76_dev_t *dev, uint8_t reg, uint8_t *buf, size_t len);
void yc76_close(yc76_dev_t *dev);

/* Video functions (video layer) */
int  yc76_yuv420p_to_planes(const uint8_t *frame_data, size_t frame_len,
                           uint8_t *y_dst, uint8_t *u_dst, uint8_t *v_dst,
                           uint16_t width, uint16_t height);
int  yc76_yuv420p_to_yv12(const uint8_t *frame_data, size_t frame_len,
                         uint8_t *dst, uint16_t width, uint16_t height);
int  yc76_yuv420p_to_yuy2(const uint8_t *y_plane, const uint8_t *u_plane,
                         const uint8_t *v_plane, uint8_t *dst,
                         uint16_t width, uint16_t height);

#ifdef __cplusplus

} /* extern "C" */

#endif

#endif /* YC76_H */