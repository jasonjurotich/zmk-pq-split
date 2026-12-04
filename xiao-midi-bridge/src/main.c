/*
 * XIAO nRF52840 BLE-MIDI -> USB MIDI bridge.
 *
 * The ZMK keyboard (BLE peripheral) connects to this board, which is the
 * BLE central and therefore picks a 7.5 ms connection interval. Every MIDI
 * message notified by the keyboard is forwarded at once to the host as a
 * class-compliant USB MIDI 1.0 device ("XIAO MIDI Bridge").
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "ble_central.h"
#include "led.h"
#include "usb_dev.h"

LOG_MODULE_REGISTER(bridge, LOG_LEVEL_INF);

int main(void)
{
    led_init();

    /* USB first so the host sees the MIDI port as early as possible.
     * Release builds have no logs, so a USB failure is shown on the LED:
     * red blinks N times (N = failing step 1..7, see usb_dev.h). */
    int usb_err = usb_dev_init();
    if (usb_err != 0) {
        LOG_ERR("USB init failed at step %d", usb_err);
        led_error_code(usb_err, 3);
    }

    if (ble_central_start() != 0) {
        LOG_ERR("BLE init failed");
        return -1;
    }

    LOG_INF("XIAO MIDI bridge running");

    /* 3 s after boot: if setup was fine but USB never attached, show why
     * (8 = no VBUS event seen, 9 = usbd_enable failed). */
    if (usb_err == 0) {
        k_msleep(3000);
        int st = usb_dev_status();
        if (st != 0) {
            LOG_ERR("USB not attached: %d", st);
            led_error_code(st, 3);
        }
    }
    return 0;
}
