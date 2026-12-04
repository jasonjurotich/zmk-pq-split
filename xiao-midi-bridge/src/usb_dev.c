/*
 * USB device setup on Zephyr's device_next stack.
 *
 * Release build: one function, the USB MIDI 1.0 class (usb_midi1.c).
 * CONFIG_BRIDGE_LOG build: MIDI + a CDC-ACM serial port for logs (the CDC
 * class instance comes from the board's zephyr,cdc-acm-uart node).
 * usbd_register_all_classes() picks up whatever classes are compiled in.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/logging/log.h>

#include "usb_dev.h"

LOG_MODULE_REGISTER(usb_dev, LOG_LEVEL_INF);

USBD_DEVICE_DEFINE(bridge_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   CONFIG_BRIDGE_USB_VID, CONFIG_BRIDGE_USB_PID);

USBD_DESC_LANG_DEFINE(bridge_lang);
USBD_DESC_MANUFACTURER_DEFINE(bridge_mfr, CONFIG_BRIDGE_USB_MANUFACTURER);
/* macOS names the MIDI device after this product string */
USBD_DESC_PRODUCT_DEFINE(bridge_product, CONFIG_BRIDGE_USB_PRODUCT);
/* Serial number from the nRF FICR device ID (via hwinfo) */
USBD_DESC_SERIAL_NUMBER_DEFINE(bridge_sn);
USBD_DESC_CONFIG_DEFINE(bridge_fs_cfg_desc, "MIDI");

/* Bus powered, 100 mA (bMaxPower is in 2 mA units) */
USBD_CONFIGURATION_DEFINE(bridge_fs_config, 0, 50, &bridge_fs_cfg_desc);

/* Diagnostics for main (LED codes): VBUS seen / usbd_enable result. */
static atomic_t vbus_seen;
static atomic_t enable_failed;

int usb_dev_status(void)
{
    if (atomic_get(&enable_failed)) {
        return 9;
    }
    return atomic_get(&vbus_seen) ? 0 : 8;
}

static void usb_msg_cb(struct usbd_context *const ctx, const struct usbd_msg *msg)
{
    /* The nRF52840 USBD sees VBUS: attach only while a host supplies it */
    if (!usbd_can_detect_vbus(ctx)) {
        return;
    }

    if (msg->type == USBD_MSG_VBUS_READY) {
        atomic_set(&vbus_seen, 1);
        if (usbd_enable(ctx) != 0) {
            atomic_set(&enable_failed, 1);
            LOG_ERR("usbd_enable failed");
        }
    } else if (msg->type == USBD_MSG_VBUS_REMOVED) {
        if (usbd_disable(ctx) != 0) {
            LOG_ERR("usbd_disable failed");
        }
    }
}

int usb_dev_init(void)
{
    struct usbd_context *ctx = &bridge_usbd;
    int err;

    err = usbd_add_descriptor(ctx, &bridge_lang);
    err = err ? err : usbd_add_descriptor(ctx, &bridge_mfr);
    err = err ? err : usbd_add_descriptor(ctx, &bridge_product);
    err = err ? err : usbd_add_descriptor(ctx, &bridge_sn);
    if (err) {
        LOG_ERR("string descriptors: %d", err);
        return 1;
    }

    err = usbd_add_configuration(ctx, USBD_SPEED_FS, &bridge_fs_config);
    if (err) {
        LOG_ERR("add configuration: %d", err);
        return 2;
    }

    err = usbd_register_all_classes(ctx, USBD_SPEED_FS, 1, NULL);
    if (err) {
        LOG_ERR("register classes: %d", err);
        return 3;
    }

    /* Our MIDI function (and CDC-ACM) carry an Interface Association
     * Descriptor, so the device descriptor must say "Misc / IAD". */
    err = usbd_device_set_code_triple(ctx, USBD_SPEED_FS, USB_BCC_MISCELLANEOUS, 0x02, 0x01);
    if (err) {
        LOG_ERR("code triple: %d", err);
        return 4;
    }

    err = usbd_msg_register_cb(ctx, usb_msg_cb);
    if (err) {
        LOG_ERR("msg callback: %d", err);
        return 5;
    }

    err = usbd_init(ctx);
    if (err) {
        LOG_ERR("usbd_init: %d", err);
        return 6;
    }

    /* Without VBUS detection, attach right away */
    if (!usbd_can_detect_vbus(ctx)) {
        atomic_set(&vbus_seen, 1);
        err = usbd_enable(ctx);
        if (err) {
            LOG_ERR("usbd_enable: %d", err);
            return 7;
        }
    }

    return 0;
}
