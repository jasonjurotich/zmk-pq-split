#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * USB-MIDI 1.0 interface on ZMK's (legacy Zephyr) USB device stack.
 * Only built with CONFIG_ZMK_USB_MIDI (the dongle). See DONGLE.md.
 */

/* True when MIDI should go out over USB right now: ZMK's selected endpoint is
 * USB and the host has configured the device (so the MIDI interface exists). */
bool zmk_usb_midi_selected(void);

/* Queue one MIDI channel message (status 0x80-0xEF) as a USB-MIDI event packet.
 * Returns 0, -ENODEV (not configured) or -ENOMEM (queue full). */
int zmk_usb_midi_send3(uint8_t status, uint8_t data1, uint8_t data2);

/* Queue one raw 4-byte USB-MIDI event packet (cable 0). Same returns. */
int zmk_usb_midi_send_packet(const uint8_t pkt[4]);

/* battery_sysex.c: feed one host -> device event packet (CONFIG_ZMK_USB_MIDI_BATTERY). */
void zmk_battery_sysex_rx_packet(const uint8_t pkt[4]);
