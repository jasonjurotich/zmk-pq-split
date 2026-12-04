/* pqlink wire protocol + the Rust library's C ABI (pqlink/src/ffi.rs).
 * Design and threat model: PQLINK.md.
 *
 * Key exchange runs on its own GATT service on each half:
 *   central -> half    op 1 chunks  MSG1 = ML-KEM-768 ek || X25519 pub || bond id
 *   half    -> central op 2 chunks  MSG2 = ML-KEM-768 ct || X25519 pub || bond id
 *   central -> half    op 3         MSG3 = AES-256-GCM("pqlink ok") (confirm)
 * Once per pair (no bond yet), inside the keyed session:
 *   central -> half    op 4         sealed 32-byte bond secret
 *   half    -> central op 5         sealed bond id (stored: ack)
 * Chunk = op (1) || offset (2, LE) || data. Writes without response,
 * notifications back. The half sends no key until MSG3 checks out.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/bluetooth/uuid.h>

/* Own UUIDs (random base), not ZMK's split range. */
#define PQLINK_UUID(n) BT_UUID_128_ENCODE(0x5a3c7e10 + (n), 0x6b2f, 0x4f8e, 0x9d41, 0x8f2c1b7a0e01)
#define PQLINK_SERVICE_UUID PQLINK_UUID(0)
#define PQLINK_KX_UUID PQLINK_UUID(1)

#define PQLINK_MSG1_LEN 1216 /* Rust part; the wire adds the 8-byte bond id */
#define PQLINK_MSG2_LEN 1120
#define PQLINK_BOND_LEN 32
#define PQLINK_ID_LEN 8
#define PQLINK_CTX_LEN 16
#define PQLINK_SECRET_LEN 96
#define PQLINK_KEY_LEN 32
#define PQLINK_KEYS_LEN 64
#define PQLINK_OVERHEAD 20
#define PQLINK_CONFIRM "pqlink ok"
#define PQLINK_CONFIRM_LEN 9

#define PQLINK_OP_MSG1 1
#define PQLINK_OP_MSG2 2
#define PQLINK_OP_MSG3 3
#define PQLINK_OP_BOND 4
#define PQLINK_OP_BOND_ACK 5
#define PQLINK_CHUNK_HDR 3

/* Rust ABI. Keys: [0..32) half -> central, [32..64) central -> half. */
int pqlink_central_start(uint8_t secret[PQLINK_SECRET_LEN], uint8_t msg1[PQLINK_MSG1_LEN]);
int pqlink_peripheral_respond(const uint8_t msg1[PQLINK_MSG1_LEN],
                              const uint8_t bond[PQLINK_BOND_LEN],
                              const uint8_t ctx[PQLINK_CTX_LEN], uint8_t msg2[PQLINK_MSG2_LEN],
                              uint8_t keys[PQLINK_KEYS_LEN]);
int pqlink_central_finish(uint8_t secret[PQLINK_SECRET_LEN], const uint8_t msg1[PQLINK_MSG1_LEN],
                          const uint8_t msg2[PQLINK_MSG2_LEN], const uint8_t bond[PQLINK_BOND_LEN],
                          const uint8_t ctx[PQLINK_CTX_LEN], uint8_t keys[PQLINK_KEYS_LEN]);
int pqlink_bond_new(uint8_t bond[PQLINK_BOND_LEN]);
int pqlink_bond_id(const uint8_t bond[PQLINK_BOND_LEN], uint8_t id[PQLINK_ID_LEN]);
int pqlink_seal(const uint8_t key[PQLINK_KEY_LEN], uint32_t counter, uint8_t aad,
                const uint8_t *plain, size_t len, uint8_t *frame);
int pqlink_open(const uint8_t key[PQLINK_KEY_LEN], uint32_t *last, bool *have_last, uint8_t aad,
                const uint8_t *frame, size_t frame_len, uint8_t *plain);
