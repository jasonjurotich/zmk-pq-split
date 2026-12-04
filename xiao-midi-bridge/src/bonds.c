/*
 * Bond bookkeeping. CONFIG_BT_MAX_PAIRED=1, so there is at most one
 * bonded keyboard; its keys and address persist in the settings (NVS)
 * storage partition and survive power cycles and reflashing the app.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/logging/log.h>

#include "bonds.h"
#include "led.h"

LOG_MODULE_REGISTER(bonds, LOG_LEVEL_INF);

static bt_addr_le_t bond_addr;
static bool have_bond;

static void bond_cb(const struct bt_bond_info *info, void *user_data)
{
    ARG_UNUSED(user_data);
    if (!have_bond) {
        bond_addr = info->addr;
        have_bond = true;
    }
}

void bonds_refresh(void)
{
    char str[BT_ADDR_LE_STR_LEN];

    have_bond = false;
    bt_foreach_bond(BT_ID_DEFAULT, bond_cb, NULL);
    if (have_bond) {
        bt_addr_le_to_str(&bond_addr, str, sizeof(str));
        LOG_INF("bonded keyboard: %s", str);
    } else {
        LOG_INF("no bond: will pair with the first BLE-MIDI keyboard seen");
    }
}

bool bonds_get(bt_addr_le_t *addr)
{
    if (have_bond && addr != NULL) {
        *addr = bond_addr;
    }
    return have_bond;
}

static void pairing_complete(struct bt_conn *c, bool bonded)
{
    ARG_UNUSED(c);
    LOG_INF("pairing complete (%s)", bonded ? "bonded" : "NOT bonded");
    bonds_refresh();
}

static void pairing_failed(struct bt_conn *c, enum bt_security_err reason)
{
    ARG_UNUSED(c);
    LOG_WRN("pairing failed: %d", reason);
}

static struct bt_conn_auth_info_cb auth_info_cb = {
    .pairing_complete = pairing_complete,
    .pairing_failed = pairing_failed,
};

void bonds_init(void)
{
    /* The XIAO has no user button, so forgetting the keyboard is a build
     * option (see README). A keyboard that cleared ITS side is handled at
     * runtime instead: ble_central.c unpairs on "key missing". */
    if (IS_ENABLED(CONFIG_BRIDGE_CLEAR_BONDS_ON_BOOT)) {
        bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
        LOG_WRN("all bonds cleared (CONFIG_BRIDGE_CLEAR_BONDS_ON_BOOT)");
        led_set(LED_CLEARED);
    }

    bt_conn_auth_info_cb_register(&auth_info_cb);
    bonds_refresh();
}
