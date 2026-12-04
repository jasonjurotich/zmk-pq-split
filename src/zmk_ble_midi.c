/*
 * BLE-MIDI glue for ZMK.
 *
 * The GATT service (UUID 03B80E5A-...) is defined statically by the
 * zephyr-ble-midi library, so it already exists next to ZMK's HID service.
 * This file initialises the library, tracks whether a host has subscribed
 * to MIDI notifications, and (optionally) measures latency:
 *   key event -> notification to the ACTIVE profile host handed to the radio.
 * Sending is done here (not ble_midi_tx_msg, which notifies EVERY subscribed
 * host) so MIDI follows the active BT profile like ZMK HID does.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <ble_midi/ble_midi.h>
#include <zmk/ble.h>

#include "zmk_ble_midi.h"
#if IS_ENABLED(CONFIG_ZMK_USB_MIDI)
#include "usb_midi.h"
#endif

LOG_MODULE_REGISTER(zmk_ble_midi, CONFIG_ZMK_LOG_LEVEL);

/* MIDI I/O characteristic value attribute (found once at init, by UUID). */
static const struct bt_gatt_attr *midi_chrc_attr;

#if IS_ENABLED(CONFIG_ZMK_BLE_MIDI_TIMING_LOG)
/* Cycle count of the most recent key event whose note is still in flight.
 * SINGLE_MSG mode sends one note per packet, so one slot is enough for a test. */
static volatile uint32_t pending_event_cycles;
static volatile uint8_t pending_status, pending_note;
#endif

/* The library keeps ONE global state for ALL connections: any disconnect (e.g.
 * a split half going away) drops it to NOT_CONNECTED, and it never returns to
 * READY while the host stays subscribed. So it is only logged here; readiness
 * is computed per connection in zmk_ble_midi_ready(). */
static void on_ready(ble_midi_ready_state_t state) { LOG_INF("BLE-MIDI library state %d", state); }

static void on_midi_in(uint8_t *bytes, uint8_t num_bytes, uint16_t timestamp) {
    /* Incoming MIDI from the host is ignored for now (could drive LEDs later). */
    LOG_DBG("MIDI in: %d bytes, ts %u", num_bytes, timestamp);
}

static void on_tx_done(void) {
#if IS_ENABLED(CONFIG_ZMK_BLE_MIDI_TIMING_LOG)
    uint32_t start = pending_event_cycles;
    if (start) {
        uint32_t us = k_cyc_to_us_floor32(k_cycle_get_32() - start);
        LOG_INF("TIMING %s %d: key->radio %u us", (pending_status & 0xF0) == 0x90 ? "on " : "off",
                pending_note, us);
        pending_event_cycles = 0;
    }
#endif
}

/*
 * MIDI goes to ONE host: the active BT profile's host first (like ZMK HID).
 * ZMK keeps inactive profiles connected (zmk_ble_prof_select does not
 * disconnect them), and the library notifies EVERY subscribed connection
 * (bt_gatt_notify_cb with conn = NULL): with the Mac on one profile and the
 * XIAO bridge or the iPhone on another, every note would arrive twice.
 * Returns a referenced conn (caller unrefs) or NULL.
 */
static bool is_midi_host(struct bt_conn *conn) {
    struct bt_conn_info info;
    /* Host links only (we are the BLE peripheral there); split links to the
     * halves (we are central) never subscribe to MIDI. */
    return bt_conn_get_info(conn, &info) == 0 && info.role == BT_CONN_ROLE_PERIPHERAL &&
           info.state == BT_CONN_STATE_CONNECTED &&
           bt_gatt_is_subscribed(conn, midi_chrc_attr, BT_GATT_CCC_NOTIFY);
}

static void first_midi_host(struct bt_conn *conn, void *data) {
    struct bt_conn **found = data;
    if (!*found && is_midi_host(conn)) {
        *found = bt_conn_ref(conn);
    }
}

/* Rule: (1) the active profile's host if it subscribed to MIDI, else (2) ONE
 * other subscribed host, e.g. the XIAO bridge kept connected in the background
 * while the active profile (the Mac, HID only) gets the typing. Never more
 * than one host, so a note never arrives twice. */
static struct bt_conn *active_midi_host(void) {
    if (!midi_chrc_attr) {
        return NULL;
    }
    struct bt_conn *conn = zmk_ble_active_profile_conn();
    if (conn) {
        if (is_midi_host(conn)) {
            return conn;
        }
        bt_conn_unref(conn);
    }
    struct bt_conn *other = NULL;
    bt_conn_foreach(BT_CONN_TYPE_LE, first_midi_host, &other);
    return other;
}

bool zmk_ble_midi_ready(void) {
    struct bt_conn *conn = active_midi_host();
    if (!conn) {
        return false;
    }
    bt_conn_unref(conn);
    return true;
}

static void on_notify_sent(struct bt_conn *conn, void *user_data) { on_tx_done(); }

/* One BLE-MIDI packet with one 3-byte message (BLE-MIDI spec): header byte
 * 0b10hhhhhh (timestamp bits 12..7), timestamp byte 0b1lllllll (bits 6..0),
 * then the MIDI message. Sent to the active host only. */
static int notify_active_host(const uint8_t msg[3]) {
    struct bt_conn *conn = active_midi_host();
    if (!conn) {
        return -ENOTCONN;
    }
    uint16_t ts = (uint16_t)(k_uptime_get_32() & 0x1FFF);
    uint8_t pkt[5] = {0x80 | ((ts >> 7) & 0x3F), 0x80 | (ts & 0x7F), msg[0], msg[1], msg[2]};
    struct bt_gatt_notify_params params = {
        .attr = midi_chrc_attr,
        .data = pkt,
        .len = sizeof(pkt),
        .func = on_notify_sent,
    };
    int err = bt_gatt_notify_cb(conn, &params);
    bt_conn_unref(conn);
    return err;
}

int zmk_ble_midi_send3_timed(uint8_t status, uint8_t data1, uint8_t data2,
                             uint32_t event_cycles) {
#if IS_ENABLED(CONFIG_ZMK_USB_MIDI)
    /* Dongle on USB: when USB is the selected output, MIDI goes over USB-MIDI
     * (1 ms frames) instead of BLE-MIDI. */
    if (zmk_usb_midi_selected()) {
        return zmk_usb_midi_send3(status, data1, data2);
    }
#endif
    if (!zmk_ble_midi_ready()) {
        LOG_DBG("MIDI not ready, dropping %02x %02x %02x", status, data1, data2);
        return -ENOTCONN;
    }
#if IS_ENABLED(CONFIG_ZMK_BLE_MIDI_TIMING_LOG)
    pending_event_cycles = event_cycles ? event_cycles : k_cycle_get_32();
    pending_status = status;
    pending_note = data1;
#endif
    uint8_t msg[3] = {status, data1, data2};
    int err = notify_active_host(msg);
    if (err) {
        LOG_WRN("BLE-MIDI notify failed: %d", err);
        return -EIO;
    }
    return 0;
}

/* Cycle counter value at the time ZMK raised the key position event
 * (event.timestamp is k_uptime in ms), so timing includes keymap processing. */
uint32_t zmk_ble_midi_event_cycles(int64_t event_timestamp) {
    int64_t age_ms = k_uptime_get() - event_timestamp;
    if (age_ms < 0) {
        age_ms = 0;
    }
    return k_cycle_get_32() - (uint32_t)k_ms_to_cyc_floor32((uint32_t)age_ms);
}

int zmk_ble_midi_send3(uint8_t status, uint8_t data1, uint8_t data2) {
    return zmk_ble_midi_send3_timed(status, data1, data2, 0);
}

#if IS_ENABLED(CONFIG_ZMK_BLE_MIDI_TIMING_LOG)
/* Central (Mac) asks to change params: log what it wants, then accept. */
static bool on_le_param_req(struct bt_conn *conn, struct bt_le_conn_param *p) {
#if IS_ENABLED(CONFIG_ZMK_BLE_MIDI_REJECT_SLOW_PARAMS)
    /* Experiment: refuse any host request slower than our preferred max.
     * The host may still impose params with a connection update (no refusal possible). */
    if (p->interval_min > CONFIG_BT_PERIPHERAL_PREF_MAX_INT) {
        LOG_INF("PARAM REQ from host: interval %u-%u latency %u -> REJECTED", p->interval_min,
                p->interval_max, p->latency);
        return false;
    }
#endif
    LOG_INF("PARAM REQ from host: interval %u-%u (x1.25ms) latency %u timeout %u", p->interval_min,
            p->interval_max, p->latency, p->timeout);
    return true;
}

static void on_le_param_updated(struct bt_conn *conn, uint16_t interval, uint16_t latency,
                                uint16_t timeout) {
    LOG_INF("PARAM NOW: interval %u.%02u ms latency %u (uptime %lld ms)", (interval * 125) / 100,
            (interval * 125) % 100, latency, k_uptime_get());
}

BT_CONN_CB_DEFINE(zmk_ble_midi_timing_conn_cb) = {
    .le_param_req = on_le_param_req,
    .le_param_updated = on_le_param_updated,
};
#endif

static int zmk_ble_midi_init(void) {
    static struct ble_midi_callbacks callbacks = {
        .ready_cb = on_ready,
        .tx_done_cb = on_tx_done,
        .midi_message_cb = on_midi_in,
    };
    enum ble_midi_error_t err = ble_midi_init(&callbacks);
    if (err != BLE_MIDI_SUCCESS) {
        LOG_ERR("ble_midi_init failed: %d", err);
        return -EIO;
    }
    midi_chrc_attr = bt_gatt_find_by_uuid(NULL, 0, BT_UUID_DECLARE_128(BLE_MIDI_CHAR_UUID));
    if (!midi_chrc_attr) {
        LOG_ERR("BLE-MIDI characteristic not found in the GATT table");
    }
    LOG_INF("BLE-MIDI initialised");
    return 0;
}

SYS_INIT(zmk_ble_midi_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
