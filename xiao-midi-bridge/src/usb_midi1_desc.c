/*
 * Descriptor table for the USB MIDI 1.0 class in usb_midi1.c: one Audio
 * Control interface, one MIDIStreaming interface with an External IN jack
 * -> Embedded OUT jack pair and a single bulk IN endpoint (device -> host).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/sys/byteorder.h>
#include <zephyr/usb/usbd.h>

#include "usb_midi1_desc.h"

#define AUDIO_SUBCLASS_AUDIOCONTROL   0x01
#define AUDIO_SUBCLASS_MIDISTREAMING  0x03
#define CS_AC_HEADER                  0x01
#define CS_MS_HEADER                  0x01
#define CS_MS_MIDI_IN_JACK            0x02
#define CS_MS_MIDI_OUT_JACK           0x03
#define CS_EP_MS_GENERAL              0x01
#define JACK_EMBEDDED                 0x01
#define JACK_EXTERNAL                 0x02
#define JACK_ID_EXT_IN                1
#define JACK_ID_EMB_OUT               2

/* MS header wTotalLength counts every class-specific MS descriptor plus the
 * endpoint descriptors that follow it (MIDI 1.0 spec, 6.1.2.1). */
#define MS_TOTAL_LEN (sizeof(struct ms_header_desc) + sizeof(struct ms_in_jack_desc) + \
                      sizeof(struct ms_out_jack_desc) + sizeof(struct usb_ep_descriptor) + \
                      sizeof(struct ms_ep_desc))

/* Interface numbers and the endpoint address below are placeholders: the
 * stack renumbers them when it builds the configuration. */
struct midi1_descs midi1_descs = {
    .iad = {
        .bLength = sizeof(struct usb_association_descriptor),
        .bDescriptorType = USB_DESC_INTERFACE_ASSOC,
        .bFirstInterface = 0,
        .bInterfaceCount = 2,
        .bFunctionClass = USB_BCC_AUDIO,
        .bFunctionSubClass = AUDIO_SUBCLASS_MIDISTREAMING,
    },
    .ac_if = {
        .bLength = sizeof(struct usb_if_descriptor),
        .bDescriptorType = USB_DESC_INTERFACE,
        .bInterfaceNumber = 0,
        .bNumEndpoints = 0,
        .bInterfaceClass = USB_BCC_AUDIO,
        .bInterfaceSubClass = AUDIO_SUBCLASS_AUDIOCONTROL,
    },
    .ac_hdr = {
        .bLength = sizeof(struct ac_header_desc),
        .bDescriptorType = USB_DESC_CS_INTERFACE,
        .bDescriptorSubtype = CS_AC_HEADER,
        .bcdADC = sys_cpu_to_le16(0x0100),
        .wTotalLength = sys_cpu_to_le16(sizeof(struct ac_header_desc)),
        .bInCollection = 1,
        .baInterfaceNr = 1, /* fixed up in midi1_init() */
    },
    .ms_if = {
        .bLength = sizeof(struct usb_if_descriptor),
        .bDescriptorType = USB_DESC_INTERFACE,
        .bInterfaceNumber = 1,
        .bNumEndpoints = 1,
        .bInterfaceClass = USB_BCC_AUDIO,
        .bInterfaceSubClass = AUDIO_SUBCLASS_MIDISTREAMING,
    },
    .ms_hdr = {
        .bLength = sizeof(struct ms_header_desc),
        .bDescriptorType = USB_DESC_CS_INTERFACE,
        .bDescriptorSubtype = CS_MS_HEADER,
        .bcdMSC = sys_cpu_to_le16(0x0100),
        .wTotalLength = sys_cpu_to_le16(MS_TOTAL_LEN),
    },
    /* "External" IN jack = the BLE keyboard feeding the bridge */
    .ext_in = {
        .bLength = sizeof(struct ms_in_jack_desc),
        .bDescriptorType = USB_DESC_CS_INTERFACE,
        .bDescriptorSubtype = CS_MS_MIDI_IN_JACK,
        .bJackType = JACK_EXTERNAL,
        .bJackID = JACK_ID_EXT_IN,
    },
    /* Embedded OUT jack sourced from it; this is what the host reads */
    .emb_out = {
        .bLength = sizeof(struct ms_out_jack_desc),
        .bDescriptorType = USB_DESC_CS_INTERFACE,
        .bDescriptorSubtype = CS_MS_MIDI_OUT_JACK,
        .bJackType = JACK_EMBEDDED,
        .bJackID = JACK_ID_EMB_OUT,
        .bNrInputPins = 1,
        .baSourceID = JACK_ID_EXT_IN,
        .baSourcePin = 1,
    },
    .in_ep = {
        .bLength = sizeof(struct usb_ep_descriptor),
        .bDescriptorType = USB_DESC_ENDPOINT,
        .bEndpointAddress = USB_EP_DIR_IN | 0x01,
        .bmAttributes = USB_EP_TYPE_BULK,
        .wMaxPacketSize = sys_cpu_to_le16(MIDI1_BULK_MPS),
        .bInterval = 0,
    },
    .ms_in_ep = {
        .bLength = sizeof(struct ms_ep_desc),
        .bDescriptorType = USB_DESC_CS_ENDPOINT,
        .bDescriptorSubtype = CS_EP_MS_GENERAL,
        .bNumEmbMIDIJack = 1,
        .baAssocJackID = JACK_ID_EMB_OUT,
    },
    .nil = {.bLength = 0, .bDescriptorType = 0},
};

const struct usb_desc_header *midi1_fs_descs[] = {
    (struct usb_desc_header *)&midi1_descs.iad,
    (struct usb_desc_header *)&midi1_descs.ac_if,
    (struct usb_desc_header *)&midi1_descs.ac_hdr,
    (struct usb_desc_header *)&midi1_descs.ms_if,
    (struct usb_desc_header *)&midi1_descs.ms_hdr,
    (struct usb_desc_header *)&midi1_descs.ext_in,
    (struct usb_desc_header *)&midi1_descs.emb_out,
    (struct usb_desc_header *)&midi1_descs.in_ep,
    (struct usb_desc_header *)&midi1_descs.ms_in_ep,
    (struct usb_desc_header *)&midi1_descs.nil,
};
