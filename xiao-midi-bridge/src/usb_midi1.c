/*
 * Minimal class-compliant USB MIDI 1.0 device for Zephyr's device_next
 * USB stack. Descriptors live in usb_midi1_desc.c.
 *
 * Why our own class: Zephyr 4.1 only ships usbd_midi2, whose MIDI 1.0
 * alternate setting is an empty stub ("not implemented"), so a host that
 * picks MIDI 1.0 would see no ports. Plain MIDI 1.0 is loaded by the
 * built-in driver of macOS, iOS, Windows and Linux.
 *
 * Data path: callers push 4-byte USB-MIDI event packets into a ring buffer
 * from any thread and kick the transmitter directly (no work queue hop, to
 * keep latency minimal). One bulk IN transfer is in flight at a time; its
 * completion starts the next, so packets keep their order. Everything that
 * piles up while a transfer is in flight leaves together in the next one.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/drivers/usb/udc.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/logging/log.h>

#include "usb_midi1.h"
#include "usb_midi1_desc.h"

LOG_MODULE_REGISTER(usb_midi1, LOG_LEVEL_INF);

#define TX_RING_SIZE 512U

/* Two buffers: the completion callback frees one after kicking the next */
UDC_BUF_POOL_DEFINE(midi1_pool, 2, MIDI1_BULK_MPS, sizeof(struct udc_buf_info), NULL);

static uint8_t ring_mem[TX_RING_SIZE];
static struct ring_buf tx_ring;
static struct k_spinlock ring_lock;
static atomic_t ready;   /* host configured us and the bus is not suspended */
static atomic_t tx_busy; /* one bulk IN transfer in flight */
static struct usbd_class_data *midi1_cdata;

/* Start a bulk IN transfer if none is running and data is queued.
 * Safe from any thread: tx_busy is the single-transmitter token. */
static void tx_kick(void)
{
    if (!atomic_get(&ready) || !atomic_cas(&tx_busy, 0, 1)) {
        return;
    }

    struct net_buf *buf = net_buf_alloc(&midi1_pool, K_NO_WAIT);

    if (buf == NULL) {
        atomic_clear(&tx_busy);
        return;
    }

    udc_get_buf_info(buf)->ep = midi1_descs.in_ep.bEndpointAddress;

    k_spinlock_key_t key = k_spin_lock(&ring_lock);
    /* Only whole 4-byte packets are ever queued and 64 is a multiple of 4 */
    uint32_t len = ring_buf_get(&tx_ring, buf->data, MIDI1_BULK_MPS);

    k_spin_unlock(&ring_lock, key);

    if (len == 0U) {
        net_buf_unref(buf);
        atomic_clear(&tx_busy);
        return;
    }

    net_buf_add(buf, len);
    if (usbd_ep_enqueue(midi1_cdata, buf) != 0) {
        net_buf_unref(buf);
        atomic_clear(&tx_busy);
    }
}

static int midi1_request(struct usbd_class_data *const c_data, struct net_buf *buf, int err)
{
    struct usbd_context *ctx = usbd_class_get_ctx(c_data);

    /* -ECONNABORTED = transfer cancelled because the host deconfigured us */
    if (err != 0 && err != -ECONNABORTED) {
        LOG_WRN("bulk IN error %d", err);
    }

    int ret = usbd_ep_buf_free(ctx, buf);

    atomic_clear(&tx_busy);
    tx_kick();
    return ret;
}

static void ring_flush(void)
{
    k_spinlock_key_t key = k_spin_lock(&ring_lock);

    ring_buf_reset(&tx_ring);
    k_spin_unlock(&ring_lock, key);
}

static void midi1_enable(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    ring_flush(); /* never deliver stale notes from before enumeration */
    atomic_set(&ready, 1);
    LOG_INF("USB MIDI configured by host");
}

static void midi1_disable(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    atomic_set(&ready, 0);
    ring_flush();
    LOG_INF("USB MIDI disabled");
}

static void midi1_suspended(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    atomic_set(&ready, 0);
    ring_flush();
}

static void midi1_resumed(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    atomic_set(&ready, 1);
}

static int midi1_init(struct usbd_class_data *const c_data)
{
    /* The stack assigns interface numbers before calling init (and they
     * shift when CDC-ACM is also present); the AC header must point at the
     * streaming interface that directly follows the control interface. */
    midi1_descs.ac_hdr.baInterfaceNr = midi1_descs.ac_if.bInterfaceNumber + 1;
    midi1_cdata = c_data;
    return 0;
}

static void *midi1_get_desc(struct usbd_class_data *const c_data, const enum usbd_speed speed)
{
    ARG_UNUSED(c_data);
    ARG_UNUSED(speed); /* nRF52840 is full speed only */
    return midi1_fs_descs;
}

static struct usbd_class_api midi1_api = {
    .request = midi1_request,
    .enable = midi1_enable,
    .disable = midi1_disable,
    .suspended = midi1_suspended,
    .resumed = midi1_resumed,
    .init = midi1_init,
    .get_desc = midi1_get_desc,
};

USBD_DEFINE_CLASS(midi1_0, &midi1_api, NULL, NULL);

static int midi1_preinit(void)
{
    ring_buf_init(&tx_ring, sizeof(ring_mem), ring_mem);
    return 0;
}

SYS_INIT(midi1_preinit, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);

bool usb_midi1_ready(void)
{
    return atomic_get(&ready) != 0;
}

int usb_midi1_send_packet(const uint8_t pkt[4])
{
    if (!atomic_get(&ready)) {
        return -EAGAIN; /* host not listening: caller drops silently */
    }

    k_spinlock_key_t key = k_spin_lock(&ring_lock);
    int ret = -ENOBUFS;

    if (ring_buf_space_get(&tx_ring) >= 4U) {
        ring_buf_put(&tx_ring, pkt, 4);
        ret = 0;
    }
    k_spin_unlock(&ring_lock, key);

    if (ret == 0) {
        tx_kick();
    }
    return ret;
}
