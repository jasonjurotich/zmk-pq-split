/*
 * USB device (MIDI 1.0, plus CDC-ACM logging when CONFIG_BRIDGE_LOG=y).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_DEV_H_
#define USB_DEV_H_

/* Register descriptors and classes, then attach to the host. */
/* 0 = ok, 1..7 = the setup step that failed (LED code). */
int usb_dev_init(void);
/* After init: 0 = VBUS seen and enabled, 8 = no VBUS seen yet, 9 = usbd_enable failed. */
int usb_dev_status(void);

#endif /* USB_DEV_H_ */
