/*
 * Battery of both halves over USB MIDI (dongle mode).
 *
 * On USB the Mac sees the dongle as a wired keyboard, so it shows no battery
 * for the halves. The dongle already fetches each half's level over the split
 * link (ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING); this file answers a
 * SysEx request on the USB MIDI port with those levels. Mac side:
 * `tools/midi-listen` binary `zmk-battery`.
 *
 * Request (host -> dongle): F0 7D 5A 01 F7
 * Reply   (dongle -> host): F0 7D 5A 02 N {side conn level} x N F7
 *   7D = SysEx ID for non-commercial use, 5A = 'Z' (this project).
 *   side: 0 unknown, 1 left, 2 right. Learned from the first key press of
 *         each half and saved in settings, so it survives reboots.
 *   conn: 1 if the half is connected to the dongle right now.
 *   level: 0-100 %, 0x7F = no reading received since boot.
 */

#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <zmk/ble.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/position_state_changed.h>

#include "usb_midi.h"

LOG_MODULE_DECLARE(zmk_usb_midi, CONFIG_ZMK_LOG_LEVEL);

#define HALVES CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS
#define SX_ID 0x7D
#define SX_PROJECT 0x5A
#define SX_CMD_BATTERY_REQ 0x01
#define SX_CMD_BATTERY_REPLY 0x02
#define LEVEL_UNKNOWN 0x7F
#define SIDE_UNKNOWN 0
#define SIDE_LEFT 1
#define SIDE_RIGHT 2

static uint8_t levels[HALVES];
static uint8_t sides[HALVES];

/* ---- learn the levels ---- */

static int battery_listener(const zmk_event_t *eh) {
    const struct zmk_peripheral_battery_state_changed *ev =
        as_zmk_peripheral_battery_state_changed(eh);
    if (ev != NULL && ev->source < HALVES) {
        levels[ev->source] = MIN(ev->state_of_charge, 100);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_sysex_battery, battery_listener);
ZMK_SUBSCRIPTION(battery_sysex_battery, zmk_peripheral_battery_state_changed);

/* ---- learn which slot is the left half (corne positions 0-41) ---- */

static void save_sides_work_handler(struct k_work *work) {
    settings_save_one("zmkmidi/sides", sides, sizeof(sides));
}

static K_WORK_DEFINE(save_sides_work, save_sides_work_handler);

static uint8_t side_of_position(uint32_t pos) {
    if (pos >= 36) {
        return pos <= 38 ? SIDE_LEFT : SIDE_RIGHT;
    }
    return (pos % 12) < 6 ? SIDE_LEFT : SIDE_RIGHT;
}

static int position_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL || !ev->state || ev->source >= HALVES) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    uint8_t side = side_of_position(ev->position);
    if (sides[ev->source] != side) {
        sides[ev->source] = side;
        k_work_submit(&save_sides_work); /* flash write off the event path */
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_sysex_position, position_listener);
ZMK_SUBSCRIPTION(battery_sysex_position, zmk_position_state_changed);

static int sides_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                              void *cb_arg) {
    if (strcmp(name, "sides") == 0 && len == sizeof(sides)) {
        return MIN(read_cb(cb_arg, sides, sizeof(sides)), 0);
    }
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(zmkmidi, "zmkmidi", NULL, sides_settings_set, NULL, NULL);

static int battery_sysex_init(void) {
    memset(levels, LEVEL_UNKNOWN, sizeof(levels));
    return 0;
}

SYS_INIT(battery_sysex_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

/* ---- which halves are connected right now ---- */

static void mark_connected(struct bt_conn *conn, void *data) {
    uint8_t *conn_flags = data;
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) < 0 || info.role != BT_CONN_ROLE_CENTRAL ||
        info.state != BT_CONN_STATE_CONNECTED) {
        return; /* host links (we are the peripheral there) are not halves */
    }
    /* The halves' addresses are already stored (ZMK stores them before it
     * connects), so this only looks the slot up; it never adds one. */
    int slot = zmk_ble_put_peripheral_addr(bt_conn_get_dst(conn));
    if (slot >= 0 && slot < HALVES) {
        conn_flags[slot] = 1;
    }
}

/* ---- request / reply ---- */

/* Send a complete SysEx message as USB-MIDI event packets (CIN 4 = start or
 * continue with 3 bytes, CIN 5/6/7 = end with 1/2/3 bytes). */
static void send_sysex(const uint8_t *msg, size_t len) {
    for (size_t i = 0; i < len; i += 3) {
        size_t n = MIN(len - i, 3);
        bool last = i + n == len;
        uint8_t pkt[4] = {last ? (uint8_t)(0x04 + n) : 0x04, 0, 0, 0};
        memcpy(&pkt[1], &msg[i], n);
        if (zmk_usb_midi_send_packet(pkt) < 0) {
            return;
        }
    }
}

static void reply_work_handler(struct k_work *work) {
    uint8_t conn_flags[HALVES] = {0};
    bt_conn_foreach(BT_CONN_TYPE_LE, mark_connected, conn_flags);

    uint8_t msg[6 + 3 * HALVES];
    size_t n = 0;
    msg[n++] = 0xF0;
    msg[n++] = SX_ID;
    msg[n++] = SX_PROJECT;
    msg[n++] = SX_CMD_BATTERY_REPLY;
    msg[n++] = HALVES;
    for (int i = 0; i < HALVES; i++) {
        msg[n++] = sides[i];
        msg[n++] = conn_flags[i];
        msg[n++] = levels[i];
    }
    msg[n++] = 0xF7;
    send_sysex(msg, n);
}

static K_WORK_DEFINE(reply_work, reply_work_handler);

/* Host -> device SysEx assembly. Called from the USB OUT endpoint callback,
 * one event packet at a time; non-SysEx packets reset the buffer. */
static uint8_t rx_buf[8];
static size_t rx_len;
static bool rx_overflow;

void zmk_battery_sysex_rx_packet(const uint8_t pkt[4]) {
    uint8_t cin = pkt[0] & 0x0F;
    size_t n;
    switch (cin) {
    case 0x4:
    case 0x7:
        n = 3;
        break;
    case 0x6:
        n = 2;
        break;
    case 0x5:
        n = 1;
        break;
    default:
        rx_len = 0;
        rx_overflow = false;
        return;
    }
    if (pkt[1] == 0xF0) {
        rx_len = 0;
        rx_overflow = false;
    }
    if (rx_len + n > sizeof(rx_buf)) {
        rx_overflow = true;
    } else {
        memcpy(&rx_buf[rx_len], &pkt[1], n);
        rx_len += n;
    }
    if (cin == 0x4) {
        return;
    }
    static const uint8_t req[] = {0xF0, SX_ID, SX_PROJECT, SX_CMD_BATTERY_REQ, 0xF7};
    if (!rx_overflow && rx_len == sizeof(req) && memcmp(rx_buf, req, sizeof(req)) == 0) {
        k_work_submit(&reply_work);
    }
    rx_len = 0;
    rx_overflow = false;
}
