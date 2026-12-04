/* pqlink, half side: key-exchange GATT service, the per-pair bond secret, and
 * seal/open for ZMK's split service (patches/zmk-pqlink.patch). PQLINK.md. */

#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>

#include <zmk_pqlink.h>
#include "pqlink_proto.h"

LOG_MODULE_REGISTER(pqlink, CONFIG_ZMK_LOG_LEVEL);

void k_panic_pqlink(void) { k_panic(); }

/* For the Rust side: nRF52840 hardware RNG via Zephyr's CSPRNG. */
int pqlink_random(uint8_t *dst, size_t len) { return sys_csrand_get(dst, len); }

#define WIRE1_LEN (PQLINK_MSG1_LEN + PQLINK_ID_LEN)
#define WIRE2_LEN (PQLINK_MSG2_LEN + PQLINK_ID_LEN)

static uint8_t wire1[WIRE1_LEN]; /* MSG1 || central bond id */
static uint8_t wire2[WIRE2_LEN]; /* MSG2 || our bond id */
static uint8_t keys[PQLINK_KEYS_LEN];
static size_t wire1_rx;
static struct bt_conn *peer; /* the central, ref held while connected */
static atomic_t keyed;       /* keys derived, waiting for MSG3 */
static atomic_t ready;       /* MSG3 checked: frames flow */
static uint32_t tx_counter;
static uint32_t rx_last[ZMK_PQLINK_AAD_COUNT];
static bool rx_have[ZMK_PQLINK_AAD_COUNT];
static K_MUTEX_DEFINE(lock);

/* The bond secret shared with our central; all zero = none yet. */
static uint8_t bond[PQLINK_BOND_LEN];

#define TX_KEY (&keys[0])
#define RX_KEY (&keys[PQLINK_KEY_LEN])

static bool bond_set(void) {
    for (size_t i = 0; i < sizeof(bond); i++) {
        if (bond[i]) {
            return true;
        }
    }
    return false;
}

static void wipe(void) {
    k_mutex_lock(&lock, K_FOREVER);
    atomic_clear(&ready);
    atomic_clear(&keyed);
    memset(keys, 0, sizeof(keys));
    memset(wire1, 0, sizeof(wire1));
    memset(wire2, 0, sizeof(wire2));
    wire1_rx = 0;
    tx_counter = 0;
    memset(rx_last, 0, sizeof(rx_last));
    memset(rx_have, 0, sizeof(rx_have));
    k_mutex_unlock(&lock);
}

/* ---- settings: "pqlink/bond" ---- */
static int bond_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (strcmp(name, "bond") == 0 && len == sizeof(bond)) {
        return read_cb(cb_arg, bond, sizeof(bond)) == sizeof(bond) ? 0 : -EINVAL;
    }
    return -ENOENT;
}
SETTINGS_STATIC_HANDLER_DEFINE(pqlink, "pqlink", NULL, bond_settings_set, NULL, NULL);

static void bond_clear(const char *why) {
    if (!bond_set()) {
        return;
    }
    memset(bond, 0, sizeof(bond));
    settings_delete("pqlink/bond");
    LOG_INF("pqlink: bond cleared (%s)", why);
}

static ssize_t kx_write(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags);
static void kx_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value) {}

BT_GATT_SERVICE_DEFINE(pqlink_svc, BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(PQLINK_SERVICE_UUID)),
                       BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(PQLINK_KX_UUID),
                                              BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_NOTIFY,
                                              BT_GATT_PERM_WRITE_ENCRYPT, NULL, kx_write, NULL),
                       BT_GATT_CCC(kx_ccc_changed,
                                   BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT), );

/* The ML-KEM + X25519 work needs a big stack, so it has its own queue. */
K_THREAD_STACK_DEFINE(pq_stack, CONFIG_ZMK_PQLINK_STACK_SIZE);
static struct k_work_q pq_q;

static void ready_cb(struct k_work *w) { zmk_pqlink_p_on_ready(); }
static K_WORK_DEFINE(ready_work, ready_cb);

/* Notify one chunk, retrying while TX buffers are full. */
static int notify(struct bt_conn *conn, const uint8_t *data, size_t len) {
    int err, tries = 0;
    while ((err = bt_gatt_notify(conn, &pqlink_svc.attrs[1], data, len)) == -ENOMEM &&
           tries++ < 200) {
        k_sleep(K_MSEC(5));
    }
    return err;
}

static void respond_cb(struct k_work *w) {
    struct bt_conn *conn = peer;
    if (!conn) {
        wipe();
        return;
    }
    /* A half that holds a bond never talks to a central without it:
     * otherwise a relay could just claim "no bond". */
    uint8_t ctx[PQLINK_CTX_LEN];
    memcpy(ctx, &wire1[PQLINK_MSG1_LEN], PQLINK_ID_LEN);
    pqlink_bond_id(bond, &ctx[PQLINK_ID_LEN]);
    if (bond_set() && memcmp(ctx, &ctx[PQLINK_ID_LEN], PQLINK_ID_LEN) != 0) {
        LOG_ERR("pqlink: central does not hold our bond: refused (re-pair = settings reset)");
        wipe();
        return;
    }
    int64_t t0 = k_uptime_get();
    int err = pqlink_peripheral_respond(wire1, bond, ctx, wire2, keys);
    if (err) {
        LOG_ERR("pqlink: respond failed (%d)", err);
        wipe();
        return;
    }
    memcpy(&wire2[PQLINK_MSG2_LEN], &ctx[PQLINK_ID_LEN], PQLINK_ID_LEN);
    atomic_set(&keyed, 1);
    LOG_INF("pqlink: keyed in %lld ms", k_uptime_get() - t0);

    for (size_t off = 0; off < WIRE2_LEN;) {
        uint8_t chunk[64];
        size_t room = MIN(sizeof(chunk), (size_t)bt_gatt_get_mtu(conn) - 3) - PQLINK_CHUNK_HDR;
        size_t n = MIN(room, WIRE2_LEN - off);
        chunk[0] = PQLINK_OP_MSG2;
        sys_put_le16(off, &chunk[1]);
        memcpy(&chunk[PQLINK_CHUNK_HDR], &wire2[off], n);
        err = notify(conn, chunk, n + PQLINK_CHUNK_HDR);
        if (err) {
            LOG_ERR("pqlink: MSG2 notify failed at %u (%d)", off, err);
            wipe();
            return;
        }
        off += n;
    }
}
static K_WORK_DEFINE(respond_work, respond_cb);

/* op 4: store the bond our central sent, then ack with its id. */
static uint8_t bond_rx[PQLINK_BOND_LEN];
static void bond_store_cb(struct k_work *w) {
    memcpy(bond, bond_rx, sizeof(bond));
    memset(bond_rx, 0, sizeof(bond_rx));
    int err = settings_save_one("pqlink/bond", bond, sizeof(bond));
    if (err) {
        LOG_ERR("pqlink: bond save failed (%d)", err);
        memset(bond, 0, sizeof(bond));
        return;
    }
    uint8_t id[PQLINK_ID_LEN];
    pqlink_bond_id(bond, id);
    uint8_t m[PQLINK_CHUNK_HDR + PQLINK_ID_LEN + PQLINK_OVERHEAD];
    m[0] = PQLINK_OP_BOND_ACK;
    sys_put_le16(0, &m[1]);
    if (peer &&
        zmk_pqlink_p_seal(ZMK_PQLINK_AAD_BOND_ACK, id, sizeof(id), &m[PQLINK_CHUNK_HDR]) == 0) {
        notify(peer, m, sizeof(m));
    }
    LOG_INF("pqlink: bond stored");
}
static K_WORK_DEFINE(bond_store_work, bond_store_cb);

static ssize_t kx_write(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                        uint16_t len, uint16_t offset, uint8_t flags) {
    const uint8_t *b = buf;
    if (offset != 0 || len < PQLINK_CHUNK_HDR) {
        return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    }
    uint8_t op = b[0];
    uint16_t off = sys_get_le16(&b[1]);
    size_t n = len - PQLINK_CHUNK_HDR;
    const uint8_t *data = &b[PQLINK_CHUNK_HDR];

    if (op == PQLINK_OP_MSG1) {
        if (off == 0) {
            wipe(); /* a new handshake replaces the old keys */
            if (peer != conn) {
                if (peer) {
                    bt_conn_unref(peer);
                }
                peer = bt_conn_ref(conn);
            }
        }
        if (off != wire1_rx || off + n > WIRE1_LEN || atomic_get(&keyed)) {
            LOG_WRN("pqlink: bad MSG1 chunk at %u", off);
            return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
        }
        memcpy(&wire1[off], data, n);
        wire1_rx += n;
        if (wire1_rx == WIRE1_LEN) {
            k_work_submit_to_queue(&pq_q, &respond_work);
        }
        return len;
    }

    if (op == PQLINK_OP_MSG3 && atomic_get(&keyed) && !atomic_get(&ready)) {
        uint8_t plain[PQLINK_CONFIRM_LEN];
        if (n != PQLINK_CONFIRM_LEN + PQLINK_OVERHEAD) {
            return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
        }
        k_mutex_lock(&lock, K_FOREVER);
        int err = pqlink_open(RX_KEY, &rx_last[ZMK_PQLINK_AAD_CONFIRM],
                              &rx_have[ZMK_PQLINK_AAD_CONFIRM], ZMK_PQLINK_AAD_CONFIRM, data, n,
                              plain);
        k_mutex_unlock(&lock);
        if (err || memcmp(plain, PQLINK_CONFIRM, PQLINK_CONFIRM_LEN) != 0) {
            LOG_ERR("pqlink: confirm failed (%d): keys differ", err);
            wipe();
            return BT_GATT_ERR(BT_ATT_ERR_AUTHENTICATION);
        }
        atomic_set(&ready, 1);
        LOG_INF("pqlink: link ready (ML-KEM-768 + X25519 + bond, AES-256-GCM)");
        k_work_submit(&ready_work);
        return len;
    }

    if (op == PQLINK_OP_BOND && atomic_get(&ready) && !bond_set()) {
        if (n != PQLINK_BOND_LEN + PQLINK_OVERHEAD ||
            zmk_pqlink_p_open(ZMK_PQLINK_AAD_BOND, data, n, bond_rx) != PQLINK_BOND_LEN) {
            return BT_GATT_ERR(BT_ATT_ERR_AUTHENTICATION);
        }
        k_work_submit(&bond_store_work); /* flash write: not in the BT RX thread */
        return len;
    }
    return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
}

bool zmk_pqlink_p_ready(void) { return atomic_get(&ready); }

int zmk_pqlink_p_seal(uint8_t aad, const void *plain, size_t len, uint8_t *frame) {
    if (!atomic_get(&ready)) {
        return -EAGAIN;
    }
    k_mutex_lock(&lock, K_FOREVER);
    int err = pqlink_seal(TX_KEY, ++tx_counter, aad, plain, len, frame);
    k_mutex_unlock(&lock);
    return err ? -EINVAL : 0;
}

int zmk_pqlink_p_open(uint8_t aad, const void *frame, size_t frame_len, void *plain) {
    if (!atomic_get(&ready)) {
        return -EAGAIN;
    }
    if (aad >= ZMK_PQLINK_AAD_COUNT || frame_len < PQLINK_OVERHEAD) {
        return -EINVAL;
    }
    k_mutex_lock(&lock, K_FOREVER);
    int err = pqlink_open(RX_KEY, &rx_last[aad], &rx_have[aad], aad, frame, frame_len, plain);
    k_mutex_unlock(&lock);
    if (err) {
        LOG_WRN("pqlink: rejected frame aad %u (%d)", aad, err);
        return -EACCES;
    }
    return frame_len - PQLINK_OVERHEAD;
}

static void disconnected(struct bt_conn *conn, uint8_t reason) {
    if (peer == conn) {
        bt_conn_unref(peer);
        peer = NULL;
    }
    wipe();
}

BT_CONN_CB_DEFINE(pqlink_conn_cb) = {
    .disconnected = disconnected,
};

/* Only a deliberate unpair (or a settings reset, which erases everything)
 * forgets the bond secret. NOT a new pairing: a re-pair alone must never
 * reopen trust-on-first-use (security review 2026-12-04). */
static void bond_deleted(uint8_t id, const bt_addr_le_t *peer_addr) { bond_clear("bond deleted"); }

static struct bt_conn_auth_info_cb auth_info_cb = {
    .bond_deleted = bond_deleted,
};

static int pqlink_p_init(void) {
    k_work_queue_start(&pq_q, pq_stack, K_THREAD_STACK_SIZEOF(pq_stack),
                       K_LOWEST_APPLICATION_THREAD_PRIO, NULL);
    k_thread_name_set(&pq_q.thread, "pqlink");
    bt_conn_auth_info_cb_register(&auth_info_cb);
    return 0;
}

SYS_INIT(pqlink_p_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
