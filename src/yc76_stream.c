/**
 * yc76_stream.c - Isochronous streaming for Intel YC76 camera
 *
 * Manages isoc URBs for EP 0x82 (video data) and EP 0x81 (status).
 * Assembles frames from isoc packets and invokes the frame callback.
 *
 * Protocol (mirrors the gspca "konica" driver):
 *   - 2 data URBs (EP 0x82) and 2 status URBs (EP 0x81), 32 packets each.
 *     Data URB i (urbs[2i]) pairs with status URB i (urbs[2i+1]); both
 *     cover the same 32-packet (32 ms) window.
 *   - Pairing is symmetric: whichever URB of a pair completes first is
 *     parked in its own pending slot (data or status) and returns WITHOUT
 *     resubmission. When the partner completes, it finds the parked
 *     transfer, assembles the window, and resubmits BOTH URBs. Every
 *     assembly therefore pairs exactly one data window with the matching
 *     status window - no 32-packet offset, no merged/split frames - even
 *     when WinUSB dispatches the two completions out of order.
 *   - Per packet: a data/status packet with a non-zero packet status, or a
 *     status packet whose actual_length != 1, invalidates the frame. Otherwise
 *     the status byte is decoded:
 *       bit 7 set (YC76_STATUS_FRAME_START) -> frame boundary: deliver the
 *                                              previous frame, reset, mark a
 *                                              new frame in progress, and
 *                                              append this packet's data
 *       bit 0 set (YC76_STATUS_DROP)      -> padding/dropped packet: skip
 *       otherwise                         -> keep: append data packet bytes
 */

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <libusb-1.0/libusb.h>
#include "yc76.h"
#include "yc76_compat.h"

#ifdef _WIN32
#include <windows.h>
#define YC76_SLEEP_MS(ms) Sleep((DWORD)(ms))
#define YC76_INTERLOCK_INC(p) InterlockedIncrement((volatile LONG *)(p))
#define YC76_INTERLOCK_DEC(p) InterlockedDecrement((volatile LONG *)(p))
#else
#include <unistd.h>
#define YC76_SLEEP_MS(ms) usleep((useconds_t)(ms) * 1000)
#define YC76_INTERLOCK_INC(p) __sync_add_and_fetch((p), 1)
#define YC76_INTERLOCK_DEC(p) __sync_sub_and_fetch((p), 1)
#endif

/* ========================================================================
 * Frame buffer
 *
 * USB data is pure YUV420 planar - NO per-frame header (the 960-byte
 * "header" in gspca is internal driver metadata, not USB data).
 * ======================================================================== */

#define FRAME_BUF_SIZE  (320 * 240 * 3 / 2)  /* Max frame: pure YUV420 */

#define YC76_STOP_TIMEOUT_MS 1500

/* ---- Debug logging (env YC76_DEBUG=1) -------------------------------------
 * Line-based trace of URB completions, per-packet status bytes and frame
 * boundaries. Purely diagnostic; no-op unless YC76_DEBUG is set. */
#ifdef _WIN32
static unsigned long yc76_now_ms(void) { return (unsigned long)GetTickCount64(); }
#else
static unsigned long yc76_now_ms(void)
{
    struct timespec tv;
    clock_gettime(CLOCK_MONOTONIC, &tv);
    return (unsigned long)(tv.tv_sec * 1000UL + tv.tv_nsec / 1000000UL);
}
#endif

static int yc76_debug_enabled(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *env = getenv("YC76_DEBUG");
        cached = (env && env[0] && env[0] != '0') ? 1 : 0;
    }
    return cached;
}

typedef struct {
    uint8_t *buf;
    size_t   used;
    size_t   capacity;
    int      frame_in_progress;
    int      invalid;          /* assembly error: drop the frame */
    uint8_t  current_frame_num;
} frame_assembler_t;

static frame_assembler_t g_frame = { .buf = NULL, .used = 0, .capacity = 0,
                                    .frame_in_progress = 0, .invalid = 0,
                                    .current_frame_num = 0 };

/* Startup transient: the first frame assembled after stream-on may carry
 * zero-filled padding blocks (observed intermittently in raw captures).
 * It is assembled but never delivered. Re-armed by yc76_frame_init() on
 * every stream start. */
static int g_drop_first_frame = 1;

/* Completed transfers awaiting their pair partner (slot = pair index).
 * Whichever side of a pair completes first parks here; the partner's
 * callback triggers the assembly when it lands (see isoc_callback). */
static struct libusb_transfer *g_pending_data[2] = { NULL, NULL };
static struct libusb_transfer *g_pending_status[2] = { NULL, NULL };

int yc76_frame_init(void)
{
    if (!g_frame.buf) {
        g_frame.buf = calloc(1, FRAME_BUF_SIZE);
        if (!g_frame.buf) return -1;
    }
    g_frame.capacity = FRAME_BUF_SIZE;
    g_frame.used = 0;
    g_frame.frame_in_progress = 0;
    g_frame.invalid = 0;
    g_frame.current_frame_num = 0;
    g_drop_first_frame = 1;
    return 0;
}

void yc76_frame_reset(void)
{
    g_frame.used = 0;
    g_frame.frame_in_progress = 0;
    g_frame.invalid = 0;
}

void yc76_frame_release(void)
{
    free(g_frame.buf);
    g_frame.buf = NULL;
    g_frame.capacity = 0;
    g_frame.used = 0;
    g_frame.frame_in_progress = 0;
    g_frame.invalid = 0;
}

/* Drop any completed transfers sitting in the pending slots. */
static void yc76_pending_clear(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        g_pending_data[i] = NULL;
        g_pending_status[i] = NULL;
    }
}

/* ========================================================================
 * Frame completion callback
 * ======================================================================== */

static yc76_frame_cb g_frame_cb = NULL;
static void *g_frame_cb_data = NULL;

void yc76_set_frame_callback(yc76_frame_cb cb, void *user_data)
{
    g_frame_cb = cb;
    g_frame_cb_data = user_data;
}

/* ========================================================================
 * Stop-synchronization helpers
 *
 * dev->stop_pending counts IN-FLIGHT URBs. It is armed at submit time and
 * incremented again on every resubmission; every callback decrements it.
 * On stop, streaming=0 first (so callbacks never resubmit), then all URBs
 * are cancelled and the counter drains to zero. The event thread is then
 * joined before any buffer/transfer is freed.
 * ======================================================================== */

#define YC76_PENDING_INC(p) YC76_INTERLOCK_INC(p)
#define YC76_PENDING_DEC(p) YC76_INTERLOCK_DEC(p)

/* Which URB slot index (in dev->urbs[]) does this transfer belong to?
 * Returns -1 if not found. Data URBs live at 0 and 2, status at 1 and 3. */
static int yc76_urb_index(yc76_dev_t *dev, struct libusb_transfer *transfer)
{
    int i;
    for (i = 0; i < YC76_NUM_URBS; i++) {
        if (dev->urbs[i] == transfer) return i;
    }
    return -1;
}

/* Resubmit a transfer (data or status) and, on success, arm the stop counter. */
static void yc76_resubmit_urb(yc76_dev_t *dev, struct libusb_transfer *tr)
{
    int ret;
    if (!tr) return;
    ret = libusb_submit_transfer(tr);
    if (yc76_debug_enabled())
        fprintf(stderr, "[dbg %5lu ms] RESUBMIT %p -> %d\n",
                yc76_now_ms(), (void *)tr, ret);
    if (ret < 0) {
        fprintf(stderr, "Failed to resubmit URB: %s\n",
                libusb_error_name(ret));
        dev->streaming = 0;
    } else {
        YC76_PENDING_INC(&dev->stop_pending);
    }
}

/* Deliver one assembled frame via the registered callback, if any. */
static void yc76_deliver_frame(yc76_dev_t *dev, uint8_t frame_num)
{
    if (!g_frame.frame_in_progress || g_frame.used == 0)
        return;

    if (g_frame.invalid) {
        dev->frames_dropped++;
        return;
    }

    if (g_drop_first_frame) {
        /* Start transient: never hand the first frame to the consumer. */
        g_drop_first_frame = 0;
        if (yc76_debug_enabled()) {
            fprintf(stderr, "[dbg %5lu ms] first frame dropped (start transient)\n",
                    yc76_now_ms());
        }
        return;
    }

    {
        /* Local copies: Teardown() may NULL the globals concurrently;
         * check-then-call on the globals themselves could deref NULL. */
        yc76_frame_cb cb = g_frame_cb;
        void *cb_data = g_frame_cb_data;
        if (cb) {
            if (yc76_debug_enabled()) {
                fprintf(stderr, "[dbg %5lu ms] FRAME delivered len=%zu frame#=%u\n",
                        yc76_now_ms(), g_frame.used, frame_num);
            }
            cb(g_frame.buf, g_frame.used, frame_num, cb_data);
            dev->frames_received++;
        }
    }
}

/* ========================================================================
 * Pair-window assembly
 *
 * Consumes one data/status transfer pair (both belonging to the same
 * 32-packet window) into the frame buffer. The caller resubmits both
 * transfers afterwards.
 * ======================================================================== */

static void yc76_assemble_pair(yc76_dev_t *dev,
                               struct libusb_transfer *data_tr,
                               struct libusb_transfer *st_tr)
{
    int num_packets = (int)st_tr->num_iso_packets;
    int i;

    if ((int)data_tr->num_iso_packets < num_packets) {
        num_packets = (int)data_tr->num_iso_packets;
    }

    for (i = 0; i < num_packets; i++) {
        uint8_t status;
        const struct libusb_iso_packet_descriptor *st_pkt;
        const struct libusb_iso_packet_descriptor *d_pkt;
        const uint8_t *st_buf;
        const uint8_t *d_buf;

        st_pkt = &st_tr->iso_packet_desc[i];
        d_pkt  = &data_tr->iso_packet_desc[i];

        /* Packet sanity: mirrors the gspca DISCARD_PACKET rule. */
        if (d_pkt->status != 0 || st_pkt->status != 0) {
            if (yc76_debug_enabled()) {
                fprintf(stderr, "[dbg %5lu ms] pkt %d error (data=%d status=%d) -> drop frame\n",
                        yc76_now_ms(), i, d_pkt->status, st_pkt->status);
            }
            g_frame.invalid = 1;
            dev->frames_error++;
            continue;
        }

        if (st_pkt->actual_length != 1) {
            if (yc76_debug_enabled()) {
                fprintf(stderr, "[dbg %5lu ms] pkt %d bad status length %u -> drop frame\n",
                        yc76_now_ms(), i, st_pkt->actual_length);
            }
            g_frame.invalid = 1;
            dev->frames_error++;
            continue;
        }

        st_buf = libusb_get_iso_packet_buffer_simple(st_tr, i);
        d_buf  = libusb_get_iso_packet_buffer_simple(data_tr, i);

        if (!st_buf || !d_buf) {
            g_frame.invalid = 1;
            dev->frames_error++;
            continue;
        }

        status = st_buf[0];

        if (yc76_debug_enabled()) {
            fprintf(stderr, "[dbg %5lu ms] STATUS pkt=%d byte=0x%02x frame#=%u used=%zu\n",
                    yc76_now_ms(), i, status, status & 0x7F, g_frame.used);
        }

        if (status & YC76_STATUS_FRAME_START) {
            /* Frame boundary: deliver the previous frame, then reset.
             * The frame-start marker carries data for the new frame;
             * fall through so it is appended (gspca semantics). */
            yc76_deliver_frame(dev, g_frame.current_frame_num);
            g_frame.used = 0;
            g_frame.frame_in_progress = 1;
            g_frame.invalid = 0;
            g_frame.current_frame_num = status & 0x7F;
        } else if (status & YC76_STATUS_DROP) {
            /* Padding / dropped packet: not appended. */
            continue;
        }

        if (d_pkt->actual_length == 0) {
            /* Empty data packet: skip silently (gspca semantics). */
            continue;
        }

        if (g_frame.buf && g_frame.used + (size_t)d_pkt->actual_length <= g_frame.capacity) {
            memcpy(g_frame.buf + g_frame.used, d_buf, (size_t)d_pkt->actual_length);
            g_frame.used += (size_t)d_pkt->actual_length;
        } else {
            /* Frame overflows the buffer: discard it. */
            g_frame.invalid = 1;
            dev->frames_error++;
        }
    }
}

/* ========================================================================
 * URB callback
 *
 * Symmetric pairing (see file header): the first completed URB of a pair
 * parks in its pending slot; the partner's completion triggers assembly
 * and resubmits both URBs. Callbacks are dispatched serially by the event
 * thread, so the pending slots need no locking.
 * ======================================================================== */

static int g_isoc_cb_fired = 0;

static void LIBUSB_CALL isoc_callback(struct libusb_transfer *transfer)
{
    yc76_dev_t *dev = (yc76_dev_t *)transfer->user_data;
    int urb_index;

    if (!dev) return;
    if (!g_isoc_cb_fired) {
        g_isoc_cb_fired = 1;
        fprintf(stderr, "[yc76] isoc callback fired (first)\n");
    }

    /* Every callback consumes one flight: decrement first so the stop path
     * always observes the true number of in-flight URBs. */
    YC76_PENDING_DEC(&dev->stop_pending);

    urb_index = yc76_urb_index(dev, transfer);
    if (urb_index < 0) return;   /* unknown transfer: nothing to do */

    if (yc76_debug_enabled()) {
        fprintf(stderr, "[dbg %5lu ms] CB idx=%d ptr=%p tstat=%d\n",
                yc76_now_ms(), urb_index, (void *)transfer,
                (int)transfer->status);
    }

    /*
     * Stop phase: the stream is being torn down. Acknowledge and never
     * resubmit or process, even if more transfers complete.
     */
    if (!dev->streaming) {
        int k = urb_index / 2;
        if (urb_index % 2 == 0) g_pending_data[k] = NULL;
        else                    g_pending_status[k] = NULL;
        return;
    }

    /* ---- Data URB (EP 0x82) ---- */
    if (urb_index % 2 == 0) {
        int k = urb_index / 2;   /* pair index 0 or 1 */
        struct libusb_transfer *st_tr;

        if (transfer->status != LIBUSB_TRANSFER_COMPLETED) {
            if (transfer->status == LIBUSB_TRANSFER_NO_DEVICE) {
                fprintf(stderr, "Device disconnected\n");
            }
            dev->frames_error++;
            /* This window's data is lost. If the paired status transfer
             * already parked, its bytes describe the lost window: drop
             * them so both URBs restart on the same fresh window. */
            st_tr = g_pending_status[k];
            if (st_tr) {
                g_pending_status[k] = NULL;
                yc76_resubmit_urb(dev, st_tr);
            }
            yc76_resubmit_urb(dev, transfer);
            return;
        }

        g_pending_data[k] = transfer;   /* park; do NOT resubmit here */

        if (yc76_debug_enabled())
            fprintf(stderr, "[dbg %5lu ms] PARK-D k=%d ptr=%p\n",
                    yc76_now_ms(), k, (void *)transfer);

        st_tr = g_pending_status[k];
        if (st_tr) {
            /* Status already completed for this window: assemble now. */
            g_pending_status[k] = NULL;
            /* This data URB also LEAVES the parked state - clear its slot
             * too. Otherwise the next status completion reads a stale
             * (in-flight) pointer here and resubmits it ->
             * LIBUSB_ERROR_BUSY, which kills dev->streaming and the whole
             * stream (dec-2026 pairing regression). */
            g_pending_data[k] = NULL;
            if (yc76_debug_enabled())
                fprintf(stderr, "[dbg %5lu ms] ASMB-D d=%p s=%p\n",
                        yc76_now_ms(), (void *)transfer, (void *)st_tr);
            yc76_assemble_pair(dev, transfer, st_tr);
            yc76_resubmit_urb(dev, transfer);
            yc76_resubmit_urb(dev, st_tr);
        }
        /* else: wait for the paired status URB to complete */
        return;
    }

    /* ---- Status URB (EP 0x81) ---- */
    {
        int k = urb_index / 2;   /* pair index 0 or 1 */
        struct libusb_transfer *data_tr;

        if (transfer->status != LIBUSB_TRANSFER_COMPLETED) {
            /*
             * Timeout / error: this window's status is lost. If the
             * paired data transfer already parked, its bytes describe
             * the lost window: drop them so both URBs restart on the
             * same fresh window.
             */
            if (transfer->status == LIBUSB_TRANSFER_NO_DEVICE) {
                fprintf(stderr, "Device disconnected\n");
            }
            dev->frames_error++;
            data_tr = g_pending_data[k];
            if (data_tr) {
                g_pending_data[k] = NULL;
                yc76_resubmit_urb(dev, data_tr);
            }
            yc76_resubmit_urb(dev, transfer);
            return;
        }

        g_pending_status[k] = transfer;   /* park; do NOT resubmit here */

        if (yc76_debug_enabled())
            fprintf(stderr, "[dbg %5lu ms] PARK-S k=%d ptr=%p\n",
                    yc76_now_ms(), k, (void *)transfer);

        data_tr = g_pending_data[k];
        if (data_tr) {
            /* Data already completed for this window: assemble now. */
            g_pending_data[k] = NULL;
            if (yc76_debug_enabled())
                fprintf(stderr, "[dbg %5lu ms] ASMB-S d=%p s=%p\n",
                        yc76_now_ms(), (void *)data_tr, (void *)transfer);
            yc76_assemble_pair(dev, data_tr, transfer);
            yc76_resubmit_urb(dev, data_tr);
            yc76_resubmit_urb(dev, transfer);
            /* Mirror of the data path: this status URB LEAVES the parked
             * state - clear its slot, or the next data completion reads a
             * stale in-flight pointer and resubmits it -> BUSY. */
            g_pending_status[k] = NULL;
        }
        /* else: wait for the paired data URB to complete */
    }
}

/* ==========================================================================
 * Event Thread
 *
 * libusb only invokes transfer callbacks when libusb_handle_events*() is
 * called from some thread - it never invokes callbacks on its own worker
 * threads. This dedicated thread pumps the event loop while the stream is
 * active so URB callbacks (and the frames they assemble) are delivered.
 * ========================================================================== */

static void *yc76_event_thread_main(void *arg)
{
    yc76_dev_t *dev = (yc76_dev_t *)arg;

    fprintf(stderr, "[yc76] event thread started\n");
    while (dev->event_running) {
        yc76_process_events(dev);
    }
    fprintf(stderr, "[yc76] event thread exiting\n");

    return NULL;
}

/* ========================================================================
 * Streaming Start/Stop
 * ======================================================================== */

int yc76_start_stream(yc76_dev_t *dev)
{
    int i, n, ret, packet_size = 0;
    int is_data_ep;

    if (!dev) return YC76_ERR_INVALID_PARAM;
    if (dev->streaming) return YC76_OK;

    /* Make sure the frame buffer exists */
    if (yc76_frame_init() != 0) {
        fprintf(stderr, "Failed to allocate frame buffer\n");
        return YC76_ERR_USB;
    }

    /* Get packet size from the data endpoint descriptor */
    {
        struct libusb_config_descriptor *config;
        const struct libusb_interface *intf;
        const struct libusb_interface_descriptor *alt;
        const struct libusb_endpoint_descriptor *ep;

        ret = libusb_get_config_descriptor(libusb_get_device(dev->handle), 0, &config);
        if (ret < 0) {
            fprintf(stderr, "Failed to get config descriptor: %s\n",
                    libusb_error_name(ret));
            return YC76_ERR_USB;
        }

        intf = &config->interface[0];
        alt = &intf->altsetting[0];

        for (i = 0; i < (int)alt->bNumEndpoints; i++) {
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

    /* Reset pending-data state and the stop counter from a previous teardown */
    yc76_pending_clear();
    dev->stop_pending = 0;

    /*
     * Start the event-pumping thread BEFORE submitting any URB: libusb
     * only dispatches callback functions while somebody pumps the event
     * loop, so without this thread no URB callbacks would ever run.
     * If creation fails, no URBs have been allocated or submitted, so the
     * caller can simply treat this as stream failure.
     */
    dev->event_running = 1;
    dev->event_thread = yc76_thread_create(yc76_event_thread_main, dev);
    if (!dev->event_thread) {
        fprintf(stderr, "Failed to create event thread\n");
        dev->event_running = 0;
        return YC76_ERR_USB;
    }

    /* Create and submit all URBs */
    for (n = 0; n < YC76_NUM_URBS; n++) {
        size_t buf_size;

        is_data_ep = (n % 2 == 0);

        dev->urbs[n] = libusb_alloc_transfer(YC76_PACKETS_PER_URB);
        if (!dev->urbs[n]) {
            fprintf(stderr, "Failed to alloc transfer %d\n", n);
            goto cleanup;
        }

        buf_size = is_data_ep
            ? (size_t)packet_size * YC76_PACKETS_PER_URB
            : (size_t)YC76_PACKETS_PER_URB;

        dev->urbs[n]->dev_handle = dev->handle;
        dev->urbs[n]->endpoint = is_data_ep ? YC76_EP_DATA : YC76_EP_STATUS;
        dev->urbs[n]->type = LIBUSB_TRANSFER_TYPE_ISOCHRONOUS;
        dev->urbs[n]->num_iso_packets = YC76_PACKETS_PER_URB;
        dev->urbs[n]->callback = isoc_callback;
        dev->urbs[n]->user_data = dev;
        dev->urbs[n]->timeout = YC76_TIMEOUT_MS;
        dev->urbs[n]->buffer = malloc(buf_size);
        dev->urbs[n]->length = (unsigned int)buf_size;

        if (!dev->urbs[n]->buffer) {
            fprintf(stderr, "Failed to alloc URB buffer %d\n", n);
            libusb_free_transfer(dev->urbs[n]);
            dev->urbs[n] = NULL;
            goto cleanup;
        }

        for (i = 0; i < YC76_PACKETS_PER_URB; i++) {
            dev->urbs[n]->iso_packet_desc[i].length = is_data_ep
                ? (unsigned int)packet_size
                : 1u;
        }
    }

    /* Arm the streaming flag BEFORE the first submit: the event thread is
     * already pumping, and a URB can complete (its callback fire) while the
     * submit loop is still running. With streaming==0 such a callback takes
     * the stop-phase path and silently drops the URB WITHOUT resubmitting -
     * killing its pair window permanently. */
    dev->streaming = 1;

    /* Submit all URBs. Keep the stop counter armed with exactly the number
     * of in-flight URBs so teardown waits for exactly the callbacks that
     * will actually happen. */
    {
        int submitted = 0;
        int n;
        for (n = 0; n < YC76_NUM_URBS; n++) {
            ret = libusb_submit_transfer(dev->urbs[n]);
            if (ret < 0) {
                fprintf(stderr, "Failed to submit URB %d: %s\n",
                        n, libusb_error_name(ret));
                dev->streaming = 0;
                for (i = 0; i < submitted; i++) {
                    libusb_cancel_transfer(dev->urbs[i]);
                }
                goto cleanup;
            }
            submitted++;
            YC76_PENDING_INC(&dev->stop_pending);
        }
        (void)submitted;
    }

    printf("Stream started with %d URBs\n", YC76_NUM_URBS);
    return YC76_OK;

cleanup:
    /*
     * Drain the submitted URBs. The event thread is still alive here, so
     * cancelled transfers fire their callbacks and the stop counter reaches
     * zero. URBs that never reached flight are simply freed. On timeout the
     * resources are kept: freeing an in-flight transfer is use-after-free
     * (same policy as yc76_stop_stream).
     */
    {
        int elapsed = 0;
        int drained = 0;
        while (elapsed < YC76_STOP_TIMEOUT_MS) {
            if (dev->stop_pending <= 0) {
                drained = 1;
                break;
            }
            YC76_SLEEP_MS(5);
            elapsed += 5;
        }

        if (dev->event_thread) {
            dev->event_running = 0;
            yc76_thread_join((yc76_thread_t)dev->event_thread);
            yc76_thread_close((yc76_thread_t)dev->event_thread);
            dev->event_thread = NULL;
        }

        if (drained) {
            for (i = 0; i < YC76_NUM_URBS; i++) {
                if (dev->urbs[i]) {
                    if (dev->urbs[i]->buffer) free(dev->urbs[i]->buffer);
                    libusb_free_transfer(dev->urbs[i]);
                    dev->urbs[i] = NULL;
                }
            }
            yc76_pending_clear();
        } else {
            fprintf(stderr, "Warning: timed out waiting for URB callbacks on "
                            "cleanup; leaving stream resources to avoid "
                            "use-after-free\n");
        }
    }
    dev->stop_pending = 0;
    dev->streaming = 0;
    return YC76_ERR_USB;
}

int yc76_stop_stream(yc76_dev_t *dev)
{
    int i;

    if (!dev) return YC76_ERR_INVALID_PARAM;

    if (!dev->streaming && dev->event_thread == NULL) {
        return YC76_OK;   /* nothing running: never started, already stopped */
    }

    printf("Stopping stream...\n");

    /*
     * streaming=0 first: no new resubmissions from here on. The stop
     * counter (armed at submit time and on every resubmission) then drains
     * as the cancelled transfers fire their callbacks.
     */
    dev->streaming = 0;

    /* Cancel all URBs */
    for (i = 0; i < YC76_NUM_URBS; i++) {
        if (dev->urbs[i]) {
            libusb_cancel_transfer(dev->urbs[i]);
        }
    }

    /* Wait for in-flight callbacks to finish (bounded) */
    {
        int elapsed = 0;
        int drained = 0;
        while (elapsed < YC76_STOP_TIMEOUT_MS) {
            if (dev->stop_pending <= 0) {
                drained = 1;
                break;
            }
            YC76_SLEEP_MS(5);
            elapsed += 5;
        }

        if (dev->event_thread) {
            dev->event_running = 0;
            yc76_thread_join((yc76_thread_t)dev->event_thread);
            yc76_thread_close((yc76_thread_t)dev->event_thread);
            dev->event_thread = NULL;
        }

        yc76_pending_clear();

        if (drained) {
            for (i = 0; i < YC76_NUM_URBS; i++) {
                if (dev->urbs[i]) {
                    if (dev->urbs[i]->buffer) free(dev->urbs[i]->buffer);
                    libusb_free_transfer(dev->urbs[i]);
                    dev->urbs[i] = NULL;
                }
            }
            yc76_frame_release();
        } else {
            fprintf(stderr, "Warning: timed out waiting for URB callbacks; "
                            "leaving stream resources to avoid use-after-free\n");
        }
    }

    dev->stop_pending = 0;
    dev->streaming = 0;
    printf("Stream stopped\n");
    return YC76_OK;
}

/* ========================================================================
 * Event Processing
 *
 * libusb never invokes transfer callbacks on its own worker threads; the
 * callbacks only run while libusb_handle_events*() is called from some
 * thread. yc76_start_stream() creates a dedicated thread that pumps the
 * event loop in a loop (see "Event Thread" above); this function is kept
 * for the CLI utility and for callers that want to pump events explicitly.
 * ======================================================================== */

int yc76_process_events(yc76_dev_t *dev)
{
    struct timeval tv = {0, 10000};  /* 10ms */
    if (!dev || !dev->ctx) return YC76_ERR_INVALID_PARAM;
    return libusb_handle_events_timeout_completed(dev->ctx, &tv, NULL);
}
