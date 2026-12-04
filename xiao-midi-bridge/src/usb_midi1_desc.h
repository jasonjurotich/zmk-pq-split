/*
 * USB MIDI 1.0 descriptor types (USB Device Class Definition for MIDI
 * Devices 1.0, Appendix B). Used by usb_midi1.c / usb_midi1_desc.c.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_MIDI1_DESC_H_
#define USB_MIDI1_DESC_H_

#include <zephyr/usb/usb_ch9.h>

#define MIDI1_BULK_MPS 64U

/* Audio 1.0 class-specific AC header with one streaming interface */
struct ac_header_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bDescriptorSubtype;
    uint16_t bcdADC;
    uint16_t wTotalLength;
    uint8_t bInCollection;
    uint8_t baInterfaceNr;
} __packed;

struct ms_header_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bDescriptorSubtype;
    uint16_t bcdMSC;
    uint16_t wTotalLength;
} __packed;

struct ms_in_jack_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bDescriptorSubtype;
    uint8_t bJackType;
    uint8_t bJackID;
    uint8_t iJack;
} __packed;

struct ms_out_jack_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bDescriptorSubtype;
    uint8_t bJackType;
    uint8_t bJackID;
    uint8_t bNrInputPins;
    uint8_t baSourceID;
    uint8_t baSourcePin;
    uint8_t iJack;
} __packed;

struct ms_ep_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bDescriptorSubtype;
    uint8_t bNumEmbMIDIJack;
    uint8_t baAssocJackID;
} __packed;

struct midi1_descs {
    struct usb_association_descriptor iad;
    struct usb_if_descriptor ac_if;
    struct ac_header_desc ac_hdr;
    struct usb_if_descriptor ms_if;
    struct ms_header_desc ms_hdr;
    struct ms_in_jack_desc ext_in;
    struct ms_out_jack_desc emb_out;
    struct usb_ep_descriptor in_ep;
    struct ms_ep_desc ms_in_ep;
    struct usb_desc_header nil;
} __packed;

extern struct midi1_descs midi1_descs;
extern const struct usb_desc_header *midi1_fs_descs[];

#endif /* USB_MIDI1_DESC_H_ */
