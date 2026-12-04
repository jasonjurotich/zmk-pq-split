/*
 * BLE central: find the ZMK keyboard, connect at 7.5 ms, secure the link,
 * hand over to gatt_midi.c, and reconnect forever.
 *
 * Who we connect to:
 *  - not bonded yet: the first connectable advertiser with the BLE-MIDI
 *    service UUID in its advertising data (the keyboard's patched AD);
 *  - bonded: only the bonded keyboard's address (undirected or directed
 *    advertising), so a neighbour's MIDI gadget is never picked up.
 *
 * Because WE are the central, we choose the connection interval: the
 * create parameters already ask for CONFIG_BRIDGE_CONN_INTERVAL (6 =
 * 7.5 ms, latency 0), and any later request from the keyboard is rewritten
 * to the same values in le_param_req().
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>

#include "ble_central.h"
#include "bonds.h"
#include "gatt_midi.h"
#include "led.h"
#include "midi_out.h"

LOG_MODULE_REGISTER(ble_central, LOG_LEVEL_INF);

#define CONN_INTERVAL   CONFIG_BRIDGE_CONN_INTERVAL
#define CONN_TIMEOUT    200   /* supervision timeout, 10 ms units = 2 s */
#define SETUP_DEADLINE  K_SECONDS(20)

static const struct bt_le_conn_param conn_param =
    BT_LE_CONN_PARAM_INIT(CONN_INTERVAL, CONN_INTERVAL, 0, CONN_TIMEOUT);

/* Passive scan, 100 % duty cycle: we are USB powered, find it fast */
static const struct bt_le_scan_param scan_param = BT_LE_SCAN_PARAM_INIT(
    BT_LE_SCAN_TYPE_PASSIVE, BT_LE_SCAN_OPT_NONE, BT_GAP_SCAN_FAST_INTERVAL,
    BT_GAP_SCAN_FAST_INTERVAL);

static const struct bt_uuid_128 midi_svc_uuid = BT_UUID_INIT_128(BT_UUID_MIDI_SERVICE_VAL);

static struct bt_conn *conn;
static struct k_work_delayable scan_work;
static struct k_work_delayable deadline_work;

static bool ad_uuid_cb(struct bt_data *data, void *user_data)
{
    bool *found = user_data;

    if (data->type != BT_DATA_UUID128_SOME && data->type != BT_DATA_UUID128_ALL) {
        return true; /* keep parsing */
    }
    for (size_t i = 0; i + BT_UUID_SIZE_128 <= data->data_len; i += BT_UUID_SIZE_128) {
        struct bt_uuid_128 u = {.uuid = {BT_UUID_TYPE_128}};

        memcpy(u.val, &data->data[i], BT_UUID_SIZE_128);
        if (bt_uuid_cmp(&u.uuid, &midi_svc_uuid.uuid) == 0) {
            *found = true;
            return false;
        }
    }
    return true;
}

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
                         struct net_buf_simple *ad)
{
    bt_addr_le_t bonded;
    bool match = false;

    if (conn != NULL) {
        return;
    }
    if (type != BT_GAP_ADV_TYPE_ADV_IND && type != BT_GAP_ADV_TYPE_ADV_DIRECT_IND) {
        return; /* not connectable */
    }

    if (bonds_get(&bonded)) {
        match = bt_addr_le_eq(addr, &bonded);
    } else if (type == BT_GAP_ADV_TYPE_ADV_IND) {
        bt_data_parse(ad, ad_uuid_cb, &match);
    }
    if (!match) {
        return;
    }

    char str[BT_ADDR_LE_STR_LEN];

    bt_addr_le_to_str(addr, str, sizeof(str));
    LOG_INF("keyboard found: %s (rssi %d), connecting", str, rssi);

    if (bt_le_scan_stop() != 0) {
        return;
    }
    int err = bt_conn_le_create(addr, BT_CONN_LE_CREATE_CONN, &conn_param, &conn);

    if (err) {
        LOG_WRN("create conn failed: %d", err);
        conn = NULL;
        k_work_reschedule(&scan_work, K_MSEC(200));
    }
}

static void scan_handler(struct k_work *work)
{
    ARG_UNUSED(work);
    if (conn != NULL) {
        return;
    }

    int err = bt_le_scan_start(&scan_param, device_found);

    if (err && err != -EALREADY) {
        LOG_WRN("scan start failed: %d, retrying", err);
        k_work_reschedule(&scan_work, K_MSEC(500));
        return;
    }
    led_set(LED_SCANNING);
    LOG_INF("scanning (%s)", bonds_get(NULL) ? "bonded keyboard only" : "any BLE-MIDI device");
}

/* A link that never reaches "streaming" (pairing stuck, service missing)
 * is dropped so the reconnect loop can try again. */
static void deadline_handler(struct k_work *work)
{
    ARG_UNUSED(work);
    if (conn != NULL) {
        LOG_WRN("setup did not finish in time, disconnecting");
        bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    }
}

static void log_params(const char *what, uint16_t interval, uint16_t latency, uint16_t timeout)
{
    uint32_t us = interval * 1250U;

    LOG_INF("%s: interval %u (%u.%02u ms), latency %u, timeout %u ms", what, interval,
            us / 1000U, (us % 1000U) / 10U, latency, timeout * 10U);
}

static void connected(struct bt_conn *c, uint8_t err)
{
    if (c != conn) {
        return;
    }
    if (err) {
        LOG_WRN("connection failed: 0x%02x", err);
        bt_conn_unref(conn);
        conn = NULL;
        k_work_reschedule(&scan_work, K_MSEC(100));
        return;
    }

    struct bt_conn_info info;

    if (bt_conn_get_info(c, &info) == 0) {
        log_params("connected", info.le.interval, info.le.latency, info.le.timeout);
    }

    led_set(LED_PAIRING);
    k_work_reschedule(&deadline_work, SETUP_DEADLINE);

    /* The keyboard's MIDI characteristic needs an encrypted link. With a
     * bond this just re-encrypts; otherwise it runs Just Works pairing. */
    int ret = bt_conn_set_security(c, BT_SECURITY_L2);

    if (ret) {
        LOG_WRN("set_security: %d", ret);
    }
}

static void disconnected(struct bt_conn *c, uint8_t reason)
{
    if (c != conn) {
        return;
    }
    LOG_INF("disconnected: 0x%02x", reason);

    bt_conn_unref(conn);
    conn = NULL;
    k_work_cancel_delayable(&deadline_work);
    gatt_midi_reset();
    midi_out_all_notes_off();
    bonds_refresh(); /* pairing or unpairing may have changed it */
    k_work_reschedule(&scan_work, K_MSEC(50));
}

static void security_changed(struct bt_conn *c, bt_security_t level, enum bt_security_err err)
{
    if (c != conn) {
        return;
    }
    if (err) {
        LOG_WRN("security failed: level %d err %d", level, err);
        if (err == BT_SECURITY_ERR_PIN_OR_KEY_MISSING) {
            /* The keyboard forgot us (its profile was cleared): drop our
             * stale keys; bt_unpair also disconnects. The next scan pairs
             * fresh with whatever advertises the MIDI service. */
            LOG_WRN("keyboard lost the bond, re-pairing");
            bt_unpair(BT_ID_DEFAULT, bt_conn_get_dst(c));
        } else {
            bt_conn_disconnect(c, BT_HCI_ERR_AUTH_FAIL);
        }
        return;
    }

    LOG_INF("link secured (level %d)", level);
    if (level >= BT_SECURITY_L2) {
        gatt_midi_start(c);
    }
}

/* The keyboard asked for new parameters: answer with ours instead. The
 * stack applies the (modified) values through an LL connection update. */
static bool le_param_req(struct bt_conn *c, struct bt_le_conn_param *param)
{
    ARG_UNUSED(c);
    log_params("keyboard requested", param->interval_max, param->latency, param->timeout);
    param->interval_min = CONN_INTERVAL;
    param->interval_max = CONN_INTERVAL;
    param->latency = 0;
    param->timeout = CONN_TIMEOUT;
    return true;
}

static void le_param_updated(struct bt_conn *c, uint16_t interval, uint16_t latency,
                             uint16_t timeout)
{
    ARG_UNUSED(c);
    log_params("params in effect", interval, latency, timeout);
}

BT_CONN_CB_DEFINE(conn_callbacks) = {
    .connected = connected,
    .disconnected = disconnected,
    .security_changed = security_changed,
    .le_param_req = le_param_req,
    .le_param_updated = le_param_updated,
};

void ble_central_streaming(void)
{
    k_work_cancel_delayable(&deadline_work);
    led_set(LED_STREAMING);
}

int ble_central_start(void)
{
    int err = bt_enable(NULL);

    if (err) {
        LOG_ERR("bt_enable: %d", err);
        return err;
    }

    /* Loads the bond (keys + address) from the storage partition */
    settings_load();

    bonds_init();

    k_work_init_delayable(&scan_work, scan_handler);
    k_work_init_delayable(&deadline_work, deadline_handler);
    k_work_reschedule(&scan_work, K_NO_WAIT);
    return 0;
}
