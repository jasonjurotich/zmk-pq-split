/*
 * The one bonded keyboard: lookup, clearing, pairing callbacks.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BONDS_H_
#define BONDS_H_

#include <stdbool.h>
#include <zephyr/bluetooth/addr.h>

/* After settings_load(): optional clear-on-boot, register pairing logs. */
void bonds_init(void);

/* Re-read the bond list (after pairing or unpairing). */
void bonds_refresh(void);

/* Copy the bonded keyboard's address (addr may be NULL); false if none. */
bool bonds_get(bt_addr_le_t *addr);

#endif /* BONDS_H_ */
