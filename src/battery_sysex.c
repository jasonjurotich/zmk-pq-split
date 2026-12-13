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
 *
 * Link diagnostics (2026-11-28, battery drain hunt):
 * Request: F0 7D 5A 03 F7
 * Reply:   F0 7D 5A 04 U2 U1 U0 N {side conn level connects reason
 *           A2 A1 A0 I1 I0 L1 L0 T1 T0} x N F7
 *   U  = dongle uptime in seconds (3 x 7 bits, high first)
 *   connects = times this half connected since dongle boot (max 127)
 *   reason   = HCI reason of its last disconnect (0x08 = link timeout, e.g.
 *              the half slept or reset; 0x13 = it disconnected on purpose)
 *   A  = seconds since its last connect or disconnect (3 x 7 bits)
 *   I, L, T = current connection interval (1.25 ms units), peripheral
 *              latency (events) and supervision timeout (10 ms units)
 *   R  = (2026-11-29) RSSI of the link as -dBm (0x45 = -69 dBm), read from the
 *        controller (HCI Read RSSI) when asked; 0x7F = not connected / failed.
 *        Reply per half is 15 bytes since then.
 *   S, K = (2026-12-13) ms after this connect when ZMK started pqlink (its
 *        discovery done) and when pqlink was keyed (keys work); 3 x 7 bits
 *        each, 0x1FFFFF = not reached. Reply per half is 21 bytes since then.
 */

#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <zmk/ble.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/position_state_changed.h>

#include "usb_midi.h"

#if IS_ENABLED(CONFIG_ZMK_PQLINK) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk_pqlink.h>
#define HAVE_PQ_TIMING 1
#endif

LOG_MODULE_DECLARE(zmk_usb_midi, CONFIG_ZMK_LOG_LEVEL);

#define HALVES CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS
#define SX_ID 0x7D
#define SX_PROJECT 0x5A
#define SX_CMD_BATTERY_REQ 0x01
#define SX_CMD_BATTERY_REPLY 0x02
#define SX_CMD_DIAG_REQ 0x03
#define SX_CMD_DIAG_REPLY 0x04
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

/* ---- link diagnostics: connects, last disconnect reason, params ---- */

struct link_diag {
    uint8_t connects;
    uint8_t last_reason;
    uint32_t last_change_s;
    int64_t connect_ms; /* uptime of the last connect, for the setup timings */
    uint16_t interval;
    uint16_t latency;
    uint16_t timeout;
};

static struct link_diag diag[HALVES];

static int half_slot(struct bt_conn *conn) {
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) < 0 || info.role != BT_CONN_ROLE_CENTRAL) {
        return -1;
    }
    int slot = zmk_ble_put_peripheral_addr(bt_conn_get_dst(conn));
    return (slot >= 0 && slot < HALVES) ? slot : -1;
}

static void diag_connected(struct bt_conn *conn, uint8_t err) {
    int slot = half_slot(conn);
    struct bt_conn_info info;
    if (err || slot < 0 || bt_conn_get_info(conn, &info) < 0) {
        return;
    }
    if (diag[slot].connects < 127) {
        diag[slot].connects++;
    }
    diag[slot].connect_ms = k_uptime_get();
    diag[slot].last_change_s = diag[slot].connect_ms / 1000;
    diag[slot].interval = info.le.interval;
    diag[slot].latency = info.le.latency;
    diag[slot].timeout = info.le.timeout;
}

static void diag_disconnected(struct bt_conn *conn, uint8_t reason) {
    int slot = half_slot(conn);
    if (slot < 0) {
        return;
    }
    diag[slot].last_reason = reason;
    diag[slot].last_change_s = k_uptime_get() / 1000;
}

static void diag_param_updated(struct bt_conn *conn, uint16_t interval, uint16_t latency,
                               uint16_t timeout) {
    int slot = half_slot(conn);
    if (slot < 0) {
        return;
    }
    diag[slot].interval = interval;
    diag[slot].latency = latency;
    diag[slot].timeout = timeout;
}

BT_CONN_CB_DEFINE(battery_sysex_diag_cb) = {
    .connected = diag_connected,
    .disconnected = diag_disconnected,
    .le_param_updated = diag_param_updated,
};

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

/* RSSI of one link as -dBm (0..126), or 0x7F if it cannot be read. */
static uint8_t read_rssi(struct bt_conn *conn) {
    uint16_t handle;
    if (bt_hci_get_conn_handle(conn, &handle) < 0) {
        return 0x7F;
    }
    struct net_buf *buf = bt_hci_cmd_create(BT_HCI_OP_READ_RSSI, sizeof(struct bt_hci_cp_read_rssi));
    if (!buf) {
        return 0x7F;
    }
    struct bt_hci_cp_read_rssi *cp = net_buf_add(buf, sizeof(*cp));
    cp->handle = sys_cpu_to_le16(handle);
    struct net_buf *rsp = NULL;
    if (bt_hci_cmd_send_sync(BT_HCI_OP_READ_RSSI, buf, &rsp) < 0 || !rsp) {
        return 0x7F;
    }
    const struct bt_hci_rp_read_rssi *rp = (const void *)rsp->data;
    uint8_t out = (rp->status || rp->rssi > 0 || rp->rssi < -126) ? 0x7F : (uint8_t)(-rp->rssi);
    net_buf_unref(rsp);
    return out;
}

static void read_half_rssi(struct bt_conn *conn, void *data) {
    uint8_t *rssi = data;
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) < 0 || info.role != BT_CONN_ROLE_CENTRAL ||
        info.state != BT_CONN_STATE_CONNECTED) {
        return;
    }
    int slot = zmk_ble_put_peripheral_addr(bt_conn_get_dst(conn));
    if (slot >= 0 && slot < HALVES) {
        rssi[slot] = read_rssi(conn);
    }
}

/* Setup timings of each half's current connection, in ms after its connect:
 * when ZMK finished its discovery and started pqlink, and when pqlink was
 * keyed (= keys work). PQ_NONE = not reached (yet). */
#define PQ_NONE 0x1FFFFF
#define PER_HALF 21

struct pq_timing {
    uint32_t start_ms;
    uint32_t ready_ms;
};

static uint32_t ms_after_connect(int64_t t, int64_t connect_ms) {
    return (t <= 0 || t < connect_ms) ? PQ_NONE : (uint32_t)MIN(t - connect_ms, PQ_NONE - 1);
}

static void read_pq_timing(struct bt_conn *conn, void *data) {
    struct pq_timing *pq = data;
    int slot = half_slot(conn);
    if (slot < 0) {
        return;
    }
    pq[slot].start_ms = PQ_NONE;
    pq[slot].ready_ms = PQ_NONE;
#ifdef HAVE_PQ_TIMING
    int64_t start, ready;
    if (zmk_pqlink_c_timing(conn, &start, &ready)) {
        pq[slot].start_ms = ms_after_connect(start, diag[slot].connect_ms);
        pq[slot].ready_ms = ms_after_connect(ready, diag[slot].connect_ms);
    }
#endif
}

static size_t put7x3(uint8_t *p, uint32_t v) {
    v = MIN(v, 0x1FFFFF);
    p[0] = (v >> 14) & 0x7F;
    p[1] = (v >> 7) & 0x7F;
    p[2] = v & 0x7F;
    return 3;
}

static size_t put7x2(uint8_t *p, uint16_t v) {
    v = MIN(v, 0x3FFF);
    p[0] = (v >> 7) & 0x7F;
    p[1] = v & 0x7F;
    return 2;
}

static void diag_work_handler(struct k_work *work) {
    uint8_t conn_flags[HALVES] = {0};
    bt_conn_foreach(BT_CONN_TYPE_LE, mark_connected, conn_flags);
    uint8_t rssi[HALVES];
    memset(rssi, 0x7F, sizeof(rssi));
    bt_conn_foreach(BT_CONN_TYPE_LE, read_half_rssi, rssi);

    struct pq_timing pq[HALVES];
    for (int i = 0; i < HALVES; i++) {
        pq[i].start_ms = PQ_NONE;
        pq[i].ready_ms = PQ_NONE;
    }
    bt_conn_foreach(BT_CONN_TYPE_LE, read_pq_timing, pq);

    uint32_t now_s = k_uptime_get() / 1000;
    uint8_t msg[9 + PER_HALF * HALVES];
    size_t n = 0;
    msg[n++] = 0xF0;
    msg[n++] = SX_ID;
    msg[n++] = SX_PROJECT;
    msg[n++] = SX_CMD_DIAG_REPLY;
    n += put7x3(&msg[n], now_s);
    msg[n++] = HALVES;
    for (int i = 0; i < HALVES; i++) {
        msg[n++] = sides[i];
        msg[n++] = conn_flags[i];
        msg[n++] = levels[i];
        msg[n++] = diag[i].connects;
        msg[n++] = diag[i].last_reason & 0x7F;
        n += put7x3(&msg[n], now_s - diag[i].last_change_s);
        n += put7x2(&msg[n], diag[i].interval);
        n += put7x2(&msg[n], diag[i].latency);
        n += put7x2(&msg[n], diag[i].timeout);
        msg[n++] = rssi[i];
        n += put7x3(&msg[n], pq[i].start_ms);
        n += put7x3(&msg[n], pq[i].ready_ms);
    }
    msg[n++] = 0xF7;
    send_sysex(msg, n);
}

static K_WORK_DEFINE(diag_work, diag_work_handler);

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
    static const uint8_t diag_req[] = {0xF0, SX_ID, SX_PROJECT, SX_CMD_DIAG_REQ, 0xF7};
    if (!rx_overflow && rx_len == sizeof(req) && memcmp(rx_buf, req, sizeof(req)) == 0) {
        k_work_submit(&reply_work);
    } else if (!rx_overflow && rx_len == sizeof(diag_req) &&
               memcmp(rx_buf, diag_req, sizeof(diag_req)) == 0) {
        k_work_submit(&diag_work);
    }
    rx_len = 0;
    rx_overflow = false;
}
