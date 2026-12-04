/*
 * GATT client for the BLE-MIDI service: discover, subscribe, decode.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef GATT_MIDI_H_
#define GATT_MIDI_H_

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/uuid.h>

/* BLE-MIDI spec 1.0: service 03B80E5A-EDE8-4B33-A751-6CE34EC4C700 */
#define BT_UUID_MIDI_SERVICE_VAL \
    BT_UUID_128_ENCODE(0x03B80E5A, 0xEDE8, 0x4B33, 0xA751, 0x6CE34EC4C700)
/* MIDI I/O characteristic 7772E5DB-3868-4112-A1A9-F2669D106BF3 */
#define BT_UUID_MIDI_IO_VAL \
    BT_UUID_128_ENCODE(0x7772E5DB, 0x3868, 0x4112, 0xA1A9, 0xF2669D106BF3)

/* Start discovery + subscription on a secured connection (idempotent). */
void gatt_midi_start(struct bt_conn *conn);

/* Forget per-connection state; call on disconnect. */
void gatt_midi_reset(void);

#endif /* GATT_MIDI_H_ */
