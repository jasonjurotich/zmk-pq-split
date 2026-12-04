/*
 * USB-MIDI 1.0 device class for ZMK, as a module (no ZMK core changes).
 *
 * ZMK uses Zephyr's legacy USB device stack. That stack collects every class
 * from two linker sections: the descriptors (USBD_CLASS_DESCR_DEFINE) and a
 * usb_cfg_data (USBD_DEFINE_CFG_DATA). So a module can add a class next to
 * ZMK's HID just by defining both; at enumeration Zephyr renumbers the
 * interfaces (interface_config below) and assigns free endpoint addresses
 * (it rewrites midi_ep_cfg[].ep_addr, which is why we never hardcode 0x81).
 *
 * Descriptor layout = the USB-MIDI 1.0 spec Appendix B example (also what
 * TinyUSB sends): one Audio Control interface, one MIDI Streaming interface,
 * embedded + external IN/OUT jacks, one bulk OUT and one bulk IN endpoint.
 * Inspired by ZMK PR #2338 (usb_midi.c, MIT, The ZMK Contributors), with its
 * hardcoded endpoint and AC baInterfaceNr fixed.
 *
 * Send path: zmk_usb_midi_send3() queues a 4-byte event packet; a work item
 * on the system work queue packs up to 16 of them into one 64-byte bulk
 * transfer; the IN-endpoint callback (host read it) starts the next one.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/usb/usb_device.h>
#include <usb_descriptor.h>

#include <zmk/endpoints.h>

#include "usb_midi.h"

LOG_MODULE_REGISTER(zmk_usb_midi, CONFIG_ZMK_LOG_LEVEL);

#define MIDI_EP_MPS 64
#define PKT_SIZE 4
#define PKTS_PER_TRANSFER (MIDI_EP_MPS / PKT_SIZE)

/* Jack IDs (spec Appendix B). Host -> device: OUT endpoint -> embedded IN jack
 * -> external OUT jack. Device -> host: external IN jack -> embedded OUT jack
 * -> IN endpoint. */
#define JACK_EMB_IN 1
#define JACK_EXT_IN 2
#define JACK_EMB_OUT 3
#define JACK_EXT_OUT 4

struct midi_ac_cs_if {
    uint8_t bLength, bDescriptorType, bDescriptorSubtype;
    uint16_t bcdADC, wTotalLength;
    uint8_t bInCollection, baInterfaceNr;
} __packed;

struct midi_ms_cs_if {
    uint8_t bLength, bDescriptorType, bDescriptorSubtype;
    uint16_t bcdMSC, wTotalLength;
} __packed;

struct midi_in_jack {
    uint8_t bLength, bDescriptorType, bDescriptorSubtype, bJackType, bJackID, iJack;
} __packed;

struct midi_out_jack {
    uint8_t bLength, bDescriptorType, bDescriptorSubtype, bJackType, bJackID;
    uint8_t bNrInputPins, baSourceID, baSourcePin, iJack;
} __packed;

/* Standard endpoint descriptor + the two Audio-class bytes (9 bytes). */
struct midi_ep {
    uint8_t bLength, bDescriptorType, bEndpointAddress, bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t bInterval, bRefresh, bSynchAddress;
} __packed;

struct midi_cs_ep {
    uint8_t bLength, bDescriptorType, bDescriptorSubtype, bNumEmbMIDIJack, baAssocJackID;
} __packed;

struct usb_midi_descriptor {
#if IS_ENABLED(CONFIG_USB_COMPOSITE_DEVICE)
    /* ZMK builds a composite device (class EF/02/01): group our 2 interfaces. */
    struct usb_association_descriptor iad;
#endif
    struct usb_if_descriptor ac_if;
    struct midi_ac_cs_if ac_cs;
    struct usb_if_descriptor ms_if;
    struct midi_ms_cs_if ms_cs;
    struct midi_in_jack in_emb, in_ext;
    struct midi_out_jack out_emb, out_ext;
    struct midi_ep out_ep;
    struct midi_cs_ep out_cs_ep;
    struct midi_ep in_ep;
    struct midi_cs_ep in_cs_ep;
} __packed;

/* wTotalLength of the MS header: itself + everything after it in the MS interface. */
#define MS_TOTAL (sizeof(struct usb_midi_descriptor) - offsetof(struct usb_midi_descriptor, ms_cs))

#define IN_JACK(type, id)                                                                          \
    {.bLength = sizeof(struct midi_in_jack), .bDescriptorType = USB_DESC_CS_INTERFACE,             \
     .bDescriptorSubtype = 0x02, .bJackType = (type), .bJackID = (id), .iJack = 0}

#define OUT_JACK(type, id, source)                                                                 \
    {.bLength = sizeof(struct midi_out_jack), .bDescriptorType = USB_DESC_CS_INTERFACE,            \
     .bDescriptorSubtype = 0x03, .bJackType = (type), .bJackID = (id), .bNrInputPins = 1,          \
     .baSourceID = (source), .baSourcePin = 1, .iJack = 0}

/* Placeholder addresses: Zephyr replaces them with free endpoints at enumeration. */
#define EP_OUT_PLACEHOLDER 0x01
#define EP_IN_PLACEHOLDER 0x81

#define BULK_EP(addr)                                                                              \
    {.bLength = sizeof(struct midi_ep), .bDescriptorType = USB_DESC_ENDPOINT,                      \
     .bEndpointAddress = (addr), .bmAttributes = USB_DC_EP_BULK,                                   \
     .wMaxPacketSize = sys_cpu_to_le16(MIDI_EP_MPS), .bInterval = 0, .bRefresh = 0,                \
     .bSynchAddress = 0}

#define CS_EP(jack)                                                                                \
    {.bLength = sizeof(struct midi_cs_ep), .bDescriptorType = USB_DESC_CS_ENDPOINT,                \
     .bDescriptorSubtype = 0x01, .bNumEmbMIDIJack = 1, .baAssocJackID = (jack)}

/* Instance 1 sorts it after ZMK's HID (instance 0) in the descriptor section. */
USBD_CLASS_DESCR_DEFINE(primary, 1) struct usb_midi_descriptor usb_midi_desc = {
#if IS_ENABLED(CONFIG_USB_COMPOSITE_DEVICE)
    .iad = {.bLength = sizeof(struct usb_association_descriptor),
            .bDescriptorType = USB_DESC_INTERFACE_ASSOC,
            .bFirstInterface = 0, /* fixed in midi_interface_config */
            .bInterfaceCount = 2,
            .bFunctionClass = USB_BCC_AUDIO,
            .bFunctionSubClass = 0x01, /* AUDIOCONTROL, as Arduino MIDIUSB does */
            .bFunctionProtocol = 0,
            .iFunction = 0},
#endif
    .ac_if = {.bLength = sizeof(struct usb_if_descriptor),
              .bDescriptorType = USB_DESC_INTERFACE,
              .bInterfaceNumber = 0, /* renumbered in midi_interface_config */
              .bAlternateSetting = 0,
              .bNumEndpoints = 0,
              .bInterfaceClass = USB_BCC_AUDIO,
              .bInterfaceSubClass = 0x01, /* AUDIOCONTROL */
              .bInterfaceProtocol = 0,
              .iInterface = 0},
    .ac_cs = {.bLength = sizeof(struct midi_ac_cs_if),
              .bDescriptorType = USB_DESC_CS_INTERFACE,
              .bDescriptorSubtype = 0x01, /* HEADER */
              .bcdADC = sys_cpu_to_le16(0x0100),
              .wTotalLength = sys_cpu_to_le16(sizeof(struct midi_ac_cs_if)),
              .bInCollection = 1,
              .baInterfaceNr = 1}, /* = MS interface, fixed in midi_interface_config */
    .ms_if = {.bLength = sizeof(struct usb_if_descriptor),
              .bDescriptorType = USB_DESC_INTERFACE,
              .bInterfaceNumber = 1,
              .bAlternateSetting = 0,
              .bNumEndpoints = 2,
              .bInterfaceClass = USB_BCC_AUDIO,
              .bInterfaceSubClass = 0x03, /* MIDISTREAMING */
              .bInterfaceProtocol = 0,
              .iInterface = 0},
    .ms_cs = {.bLength = sizeof(struct midi_ms_cs_if),
              .bDescriptorType = USB_DESC_CS_INTERFACE,
              .bDescriptorSubtype = 0x01, /* MS_HEADER */
              .bcdMSC = sys_cpu_to_le16(0x0100),
              .wTotalLength = sys_cpu_to_le16(MS_TOTAL)},
    .in_emb = IN_JACK(0x01, JACK_EMB_IN),
    .in_ext = IN_JACK(0x02, JACK_EXT_IN),
    .out_emb = OUT_JACK(0x01, JACK_EMB_OUT, JACK_EXT_IN),
    .out_ext = OUT_JACK(0x02, JACK_EXT_OUT, JACK_EMB_IN),
    .out_ep = BULK_EP(EP_OUT_PLACEHOLDER),
    .out_cs_ep = CS_EP(JACK_EMB_IN),
    .in_ep = BULK_EP(EP_IN_PLACEHOLDER),
    .in_cs_ep = CS_EP(JACK_EMB_OUT),
};

/* ---- Send queue (touched only from the system work queue, plus the lock) ---- */

static uint8_t queue[CONFIG_ZMK_USB_MIDI_QUEUE_SIZE][PKT_SIZE];
static uint16_t q_head, q_count;
static struct k_spinlock q_lock;
static uint8_t tx_buf[MIDI_EP_MPS];
static atomic_t tx_busy;
static atomic_t configured;

static void midi_in_ep_cb(uint8_t ep, enum usb_dc_ep_cb_status_code status);
static void midi_out_ep_cb(uint8_t ep, enum usb_dc_ep_cb_status_code status);

/* Index 0 = IN, 1 = OUT. ep_addr is rewritten by Zephyr at enumeration. */
static struct usb_ep_cfg_data midi_ep_cfg[] = {
    {.ep_cb = midi_in_ep_cb, .ep_addr = EP_IN_PLACEHOLDER},
    {.ep_cb = midi_out_ep_cb, .ep_addr = EP_OUT_PLACEHOLDER},
};

static void queue_clear(void) {
    k_spinlock_key_t key = k_spin_lock(&q_lock);
    q_head = 0;
    q_count = 0;
    k_spin_unlock(&q_lock, key);
    atomic_clear(&tx_busy);
}

static void tx_work_handler(struct k_work *work) {
    if (!atomic_get(&configured) || atomic_test_and_set_bit(&tx_busy, 0)) {
        return;
    }

    size_t n = 0;
    k_spinlock_key_t key = k_spin_lock(&q_lock);
    while (q_count > 0 && n < PKTS_PER_TRANSFER) {
        memcpy(&tx_buf[n * PKT_SIZE], queue[q_head], PKT_SIZE);
        q_head = (q_head + 1) % CONFIG_ZMK_USB_MIDI_QUEUE_SIZE;
        q_count--;
        n++;
    }
    k_spin_unlock(&q_lock, key);

    if (n == 0) {
        atomic_clear(&tx_busy);
        return;
    }

    /* usb_write copies into the driver's buffer; completion = midi_in_ep_cb. */
    int err = usb_write(midi_ep_cfg[0].ep_addr, tx_buf, n * PKT_SIZE, NULL);
    if (err < 0) {
        LOG_WRN("usb_write failed: %d (%u packets dropped)", err, n);
        atomic_clear(&tx_busy);
    }
}

static K_WORK_DEFINE(tx_work, tx_work_handler);

static void midi_in_ep_cb(uint8_t ep, enum usb_dc_ep_cb_status_code status) {
    if (status == USB_DC_EP_DATA_IN) {
        /* Host fetched the last transfer: send whatever queued up meanwhile. */
        atomic_clear(&tx_busy);
        k_work_submit(&tx_work);
    }
}

static void midi_out_ep_cb(uint8_t ep, enum usb_dc_ep_cb_status_code status) {
    if (status == USB_DC_EP_DATA_OUT) {
        /* MIDI from the host: only the battery SysEx request is used (see
         * battery_sysex.c); everything else is read and dropped, which also
         * re-arms the endpoint. */
        uint8_t buf[MIDI_EP_MPS];
        uint32_t len = 0;
        usb_read(ep, buf, sizeof(buf), &len);
#if IS_ENABLED(CONFIG_ZMK_USB_MIDI_BATTERY)
        for (uint32_t i = 0; i + PKT_SIZE <= len; i += PKT_SIZE) {
            zmk_battery_sysex_rx_packet(&buf[i]);
        }
#else
        LOG_DBG("USB-MIDI in: %u bytes ignored", len);
#endif
    }
}

static void midi_status_cb(struct usb_cfg_data *cfg, enum usb_dc_status_code status,
                           const uint8_t *param) {
    switch (status) {
    case USB_DC_CONFIGURED:
        LOG_INF("USB-MIDI configured (IN ep 0x%02x, OUT ep 0x%02x)", midi_ep_cfg[0].ep_addr,
                midi_ep_cfg[1].ep_addr);
        queue_clear();
        atomic_set(&configured, 1);
        break;
    case USB_DC_RESUME:
        atomic_set(&configured, 1);
        break;
    case USB_DC_SUSPEND:
    case USB_DC_DISCONNECTED:
    case USB_DC_RESET:
    case USB_DC_ERROR:
        atomic_set(&configured, 0);
        queue_clear();
        break;
    default:
        break;
    }
}

static void midi_interface_config(struct usb_desc_header *head, uint8_t first_interface) {
    struct usb_midi_descriptor *desc = CONTAINER_OF((struct usb_if_descriptor *)head, struct usb_midi_descriptor, ac_if);
    desc->ac_if.bInterfaceNumber = first_interface;
    desc->ms_if.bInterfaceNumber = first_interface + 1;
    desc->ac_cs.baInterfaceNr = first_interface + 1;
#if IS_ENABLED(CONFIG_USB_COMPOSITE_DEVICE)
    desc->iad.bFirstInterface = first_interface;
#endif
}

USBD_DEFINE_CFG_DATA(zmk_usb_midi_cfg) = {
    .usb_device_description = NULL,
    .interface_config = midi_interface_config,
    .interface_descriptor = &usb_midi_desc.ac_if,
    .cb_usb_status = midi_status_cb,
    .interface = {.class_handler = NULL, .custom_handler = NULL, .vendor_handler = NULL},
    .num_endpoints = ARRAY_SIZE(midi_ep_cfg),
    .endpoint = midi_ep_cfg,
};

bool zmk_usb_midi_selected(void) {
    return atomic_get(&configured) && zmk_endpoint_get_selected().transport == ZMK_TRANSPORT_USB;
}

int zmk_usb_midi_send3(uint8_t status, uint8_t data1, uint8_t data2) {
    /* USB-MIDI event packet: cable 0, Code Index Number = status high nibble
     * (valid for channel voice messages 0x8n-0xEn, the only ones we send). */
    const uint8_t pkt[PKT_SIZE] = {status >> 4, status, data1 & 0x7F, data2 & 0x7F};
    return zmk_usb_midi_send_packet(pkt);
}

int zmk_usb_midi_send_packet(const uint8_t pkt[4]) {
    if (!atomic_get(&configured)) {
        return -ENODEV;
    }

    k_spinlock_key_t key = k_spin_lock(&q_lock);
    if (q_count == CONFIG_ZMK_USB_MIDI_QUEUE_SIZE) {
        k_spin_unlock(&q_lock, key);
        LOG_WRN("USB-MIDI queue full, dropping %02x %02x %02x", pkt[1], pkt[2], pkt[3]);
        return -ENOMEM;
    }
    memcpy(queue[(q_head + q_count) % CONFIG_ZMK_USB_MIDI_QUEUE_SIZE], pkt, PKT_SIZE);
    q_count++;
    k_spin_unlock(&q_lock, key);

    k_work_submit(&tx_work);
    return 0;
}
