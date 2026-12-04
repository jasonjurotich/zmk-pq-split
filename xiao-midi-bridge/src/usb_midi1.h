/*
 * Minimal USB MIDI 1.0 device class (device -> host only).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_MIDI1_H_
#define USB_MIDI1_H_

#include <stdbool.h>
#include <stdint.h>

/* True while the host has configured the MIDI interface. */
bool usb_midi1_ready(void);

/*
 * Queue one 4-byte USB-MIDI event packet (cable/CIN byte + 3 MIDI bytes)
 * and start transmitting at once. Returns -EAGAIN if the host is not
 * listening and -ENOBUFS if the queue is full; the packet is dropped.
 */
int usb_midi1_send_packet(const uint8_t pkt[4]);

#endif /* USB_MIDI1_H_ */
