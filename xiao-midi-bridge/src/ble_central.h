/*
 * BLE central: scan, connect at 7.5 ms, pair/bond, reconnect forever.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BLE_CENTRAL_H_
#define BLE_CENTRAL_H_

/* Enable Bluetooth, load bonds, start the scan/connect loop. */
int ble_central_start(void);

/* Called by gatt_midi.c once notifications are enabled. */
void ble_central_streaming(void);

#endif /* BLE_CENTRAL_H_ */
