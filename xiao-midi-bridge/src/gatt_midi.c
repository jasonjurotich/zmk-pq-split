/*
 * GATT client side of BLE-MIDI: find the MIDI I/O characteristic, enable
 * notifications, and decode every notification straight into USB-MIDI
 * packets (no buffering, the USB transfer starts inside the callback).
 *
 * Discovery chain: primary service (MIDI UUID) -> characteristic (MIDI I/O
 * UUID) inside that service -> its CCC descriptor -> subscribe.
 *
 * Decoding uses the BLE-MIDI packet parser of perarnia/zephyr-ble-midi
 * (ble_midi_packet.c, MIT): header byte, timestamp bytes, running status,
 * several messages per packet, SysEx spanning packets.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/logging/log.h>

#include "ble_midi_packet.h"
#include "ble_central.h"
#include "gatt_midi.h"
#include "midi_out.h"

LOG_MODULE_REGISTER(gatt_midi, LOG_LEVEL_INF);

static const struct bt_uuid_128 svc_uuid = BT_UUID_INIT_128(BT_UUID_MIDI_SERVICE_VAL);
static const struct bt_uuid_128 io_uuid = BT_UUID_INIT_128(BT_UUID_MIDI_IO_VAL);
/* Static (not the BT_UUID_GATT_CCC compound literal): discovery is async */
static const struct bt_uuid_16 ccc_uuid = BT_UUID_INIT_16(BT_UUID_GATT_CCC_VAL);

static struct bt_gatt_discover_params disc;
static struct bt_gatt_subscribe_params sub;
static uint16_t svc_end;
static bool started; /* discovery already running on this connection */

/* --- BLE-MIDI parser callbacks -> USB --- */

static void on_message(uint8_t *bytes, uint8_t num_bytes, uint16_t timestamp)
{
    ARG_UNUSED(timestamp); /* forwarded immediately; USB has no timestamps */
    midi_out_message(bytes, num_bytes);
}

static void on_sysex_start(uint16_t timestamp)
{
    ARG_UNUSED(timestamp);
    midi_out_sysex_start();
}

static void on_sysex_end(uint16_t timestamp)
{
    ARG_UNUSED(timestamp);
    midi_out_sysex_end();
}

static struct ble_midi_parse_cb_t parse_cb = {
    .midi_message_cb = on_message,
    .sysex_data_cb = midi_out_sysex_byte,
    .sysex_start_cb = on_sysex_start,
    .sysex_end_cb = on_sysex_end,
};

static uint8_t on_notify(struct bt_conn *conn, struct bt_gatt_subscribe_params *params,
                         const void *data, uint16_t length)
{
    ARG_UNUSED(conn);

    if (data == NULL) {
        /* Subscription removed (disconnect or unsubscribe) */
        params->value_handle = 0;
        return BT_GATT_ITER_STOP;
    }

    /* The parser only reads the buffer; its API is just not const */
    int err = ble_midi_parse_packet((uint8_t *)data, length, &parse_cb);

    if (err != BLE_MIDI_PACKET_SUCCESS) {
        LOG_WRN("bad BLE-MIDI packet (%d), len %u", err, length);
    }
    return BT_GATT_ITER_CONTINUE;
}

static void on_subscribed(struct bt_conn *conn, uint8_t err,
                          struct bt_gatt_subscribe_params *params)
{
    ARG_UNUSED(params);
    if (err) {
        LOG_ERR("subscribe failed: 0x%02x", err);
        bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        return;
    }
    LOG_INF("subscribed to MIDI notifications: streaming");
    ble_central_streaming();
}

static void fail(struct bt_conn *conn, const char *what, int err)
{
    LOG_ERR("%s (%d), disconnecting", what, err);
    bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

static uint8_t on_discover(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                           struct bt_gatt_discover_params *params)
{
    int err = 0;

    if (attr == NULL) {
        fail(conn, "BLE-MIDI attribute not found", params->type);
        return BT_GATT_ITER_STOP;
    }

    switch (params->type) {
    case BT_GATT_DISCOVER_PRIMARY: {
        const struct bt_gatt_service_val *svc = attr->user_data;

        svc_end = svc->end_handle;
        disc.uuid = &io_uuid.uuid;
        disc.start_handle = attr->handle + 1;
        disc.end_handle = svc_end;
        disc.type = BT_GATT_DISCOVER_CHARACTERISTIC;
        err = bt_gatt_discover(conn, &disc);
        break;
    }
    case BT_GATT_DISCOVER_CHARACTERISTIC: {
        const struct bt_gatt_chrc *chrc = attr->user_data;

        sub.value_handle = chrc->value_handle;
        disc.uuid = &ccc_uuid.uuid;
        disc.start_handle = chrc->value_handle + 1;
        disc.end_handle = svc_end;
        disc.type = BT_GATT_DISCOVER_DESCRIPTOR;
        err = bt_gatt_discover(conn, &disc);
        break;
    }
    case BT_GATT_DISCOVER_DESCRIPTOR:
        sub.ccc_handle = attr->handle;
        sub.notify = on_notify;
        sub.subscribe = on_subscribed;
        sub.value = BT_GATT_CCC_NOTIFY;
        /* Volatile: dropped on disconnect, so every connection subscribes
         * afresh and our params struct is never left in the stack's list */
        atomic_set_bit(sub.flags, BT_GATT_SUBSCRIBE_FLAG_VOLATILE);
        err = bt_gatt_subscribe(conn, &sub);
        break;
    default:
        break;
    }

    if (err) {
        fail(conn, "GATT discover/subscribe", err);
    }
    return BT_GATT_ITER_STOP;
}

void gatt_midi_start(struct bt_conn *conn)
{
    /* security_changed can fire more than once per link (re-encryption) */
    if (started) {
        return;
    }
    started = true;

    memset(&sub, 0, sizeof(sub));
    memset(&disc, 0, sizeof(disc));
    disc.uuid = &svc_uuid.uuid;
    disc.func = on_discover;
    disc.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
    disc.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
    disc.type = BT_GATT_DISCOVER_PRIMARY;

    int err = bt_gatt_discover(conn, &disc);

    if (err) {
        fail(conn, "start discovery", err);
    }
}

void gatt_midi_reset(void)
{
    started = false;
}
