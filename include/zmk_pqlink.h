/* pqlink: post-quantum layer on the ZMK split link (see PQLINK.md).
 * Called from ZMK's split code (patches/zmk-pqlink.patch). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/bluetooth/conn.h>

/* Bytes a sealed frame adds: counter (4) + GCM tag (16). */
#define ZMK_PQLINK_OVERHEAD 20

/* AAD = which characteristic a frame belongs to (one cannot pass as another). */
enum zmk_pqlink_aad {
    ZMK_PQLINK_AAD_POSITION = 1,
    ZMK_PQLINK_AAD_RUN_BEHAVIOR = 2,
    ZMK_PQLINK_AAD_HID_INDICATORS = 3,
    ZMK_PQLINK_AAD_PHYS_LAYOUT = 4,
    ZMK_PQLINK_AAD_CONFIRM = 5,
    ZMK_PQLINK_AAD_BOND = 6,
    ZMK_PQLINK_AAD_BOND_ACK = 7,
    ZMK_PQLINK_AAD_COUNT = 8,
};

/* ---- peripheral (half) ---- */
bool zmk_pqlink_p_ready(void);
/* frame must hold len + ZMK_PQLINK_OVERHEAD bytes. 0 or -errno. */
int zmk_pqlink_p_seal(uint8_t aad, const void *plain, size_t len, uint8_t *frame);
/* plain must hold frame_len - ZMK_PQLINK_OVERHEAD bytes. Plain length or -errno. */
int zmk_pqlink_p_open(uint8_t aad, const void *frame, size_t frame_len, void *plain);
/* Called (system work queue) once the link is keyed; ZMK resends its state. */
void zmk_pqlink_p_on_ready(void);

/* ---- central ---- */
/* ZMK finished discovering the split service of this peripheral slot. */
void zmk_pqlink_c_start(int slot, struct bt_conn *conn);
bool zmk_pqlink_c_ready(int slot);
int zmk_pqlink_c_seal(int slot, uint8_t aad, const void *plain, size_t len, uint8_t *frame);
int zmk_pqlink_c_open(int slot, uint8_t aad, const void *frame, size_t frame_len, void *plain);
/* Called (system work queue) once that slot is keyed. */
void zmk_pqlink_c_on_ready(int slot);
/* Diagnostics: uptime (ms) when the handshake started on this connection and
 * when it was keyed (0 = not keyed yet). False = no pqlink slot for it. */
bool zmk_pqlink_c_timing(struct bt_conn *conn, int64_t *start_ms, int64_t *ready_ms);
