/* pqlink, central side: per peripheral slot, discover the half's key-exchange
 * characteristic, run ML-KEM-768 + X25519 (+ the pair's bond secret), confirm,
 * then seal/open for ZMK's split central (patches/zmk-pqlink.patch).
 * Design and bond rules: PQLINK.md. */

#include <errno.h>
#include <stdio.h>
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

#define SLOTS CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS
#define WIRE1_LEN (PQLINK_MSG1_LEN + PQLINK_ID_LEN)
#define WIRE2_LEN (PQLINK_MSG2_LEN + PQLINK_ID_LEN)

/* ---- bonds, one per half address, in settings ------------------------------
 * "pqlink/c/<addr>" = confirmed (the half acked it): always required.
 * "pqlink/p/<addr>" = pending (sent, ack not seen): used if the half has it,
 * else replaced. Only an unpair or a settings reset clears them. */
#define BONDS 4
struct bond_entry {
    bt_addr_le_t addr;
    bool used;
    bool has_c, has_p;
    uint8_t c[PQLINK_BOND_LEN];
    uint8_t p[PQLINK_BOND_LEN];
};
static struct bond_entry bonds[BONDS];
static K_MUTEX_DEFINE(bonds_lock);

static void addr_key(char *out, size_t n, char kind, const bt_addr_le_t *a) {
    snprintf(out, n, "pqlink/%c/%02x%02x%02x%02x%02x%02x%02x", kind, a->type, a->a.val[5],
             a->a.val[4], a->a.val[3], a->a.val[2], a->a.val[1], a->a.val[0]);
}

static bool parse_addr(const char *hex, bt_addr_le_t *a) {
    unsigned int v[7];
    if (strlen(hex) != 14 || sscanf(hex, "%2x%2x%2x%2x%2x%2x%2x", &v[0], &v[1], &v[2], &v[3],
                                    &v[4], &v[5], &v[6]) != 7) {
        return false;
    }
    a->type = v[0];
    for (int i = 0; i < 6; i++) {
        a->a.val[5 - i] = v[1 + i];
    }
    return true;
}

/* Find (or, with create, make) the entry for an address. Lock held. */
static struct bond_entry *bond_find(const bt_addr_le_t *a, bool create) {
    for (int i = 0; i < BONDS; i++) {
        if (bonds[i].used && bt_addr_le_eq(&bonds[i].addr, a)) {
            return &bonds[i];
        }
    }
    if (!create) {
        return NULL;
    }
    for (int i = 0; i < BONDS; i++) {
        if (!bonds[i].used) {
            memset(&bonds[i], 0, sizeof(bonds[i]));
            bonds[i].used = true;
            bt_addr_le_copy(&bonds[i].addr, a);
            return &bonds[i];
        }
    }
    return NULL;
}

static int bond_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    bt_addr_le_t a;
    if (len != PQLINK_BOND_LEN || strlen(name) < 3 || name[1] != '/' ||
        (name[0] != 'c' && name[0] != 'p') || !parse_addr(&name[2], &a)) {
        return -ENOENT;
    }
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(&a, true);
    int rc = -ENOMEM;
    if (e) {
        uint8_t *dst = name[0] == 'c' ? e->c : e->p;
        rc = read_cb(cb_arg, dst, PQLINK_BOND_LEN) == PQLINK_BOND_LEN ? 0 : -EINVAL;
        if (rc == 0) {
            *(name[0] == 'c' ? &e->has_c : &e->has_p) = true;
        }
    }
    k_mutex_unlock(&bonds_lock);
    return rc;
}
SETTINGS_STATIC_HANDLER_DEFINE(pqlink, "pqlink", NULL, bond_settings_set, NULL, NULL);

static void bond_forget(const bt_addr_le_t *a, const char *why) {
    char key[32];
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(a, false);
    if (e) {
        memset(e, 0, sizeof(*e));
        addr_key(key, sizeof(key), 'c', a);
        settings_delete(key);
        addr_key(key, sizeof(key), 'p', a);
        settings_delete(key);
        LOG_INF("pqlink: bond for a half cleared (%s)", why);
    }
    k_mutex_unlock(&bonds_lock);
}

/* ---- per connection ---------------------------------------------------- */
struct pq_slot {
    int index;
    struct bt_conn *conn;
    struct bt_gatt_exchange_params mtu_params;
    struct bt_gatt_discover_params disc;
    struct bt_gatt_discover_params ccc_disc;
    struct bt_gatt_subscribe_params sub;
    uint16_t kx_handle;
    bool started; /* handshake begun on this connection */
    uint8_t secret[PQLINK_SECRET_LEN];
    uint8_t wire1[WIRE1_LEN]; /* MSG1 || our bond id */
    uint8_t wire2[WIRE2_LEN]; /* MSG2 || the half's bond id */
    size_t wire2_rx;
    uint8_t bond[PQLINK_BOND_LEN]; /* bond used for this session (zero = none) */
    uint8_t offered[PQLINK_BOND_LEN]; /* bond whose id we sent in MSG1 */
    bool new_bond_needed;
    bool promote; /* half holds our pending bond: confirm it */
    uint8_t keys[PQLINK_KEYS_LEN];
    atomic_t ready;
    int64_t t_start_ms; /* uptime when ZMK handed us the connection */
    int64_t t_ready_ms; /* uptime when the link was keyed */
    uint32_t tx_counter;
    uint32_t rx_last[ZMK_PQLINK_AAD_COUNT];
    bool rx_have[ZMK_PQLINK_AAD_COUNT];
    struct k_mutex lock;
    struct k_work start_work;
    struct k_work finish_work;
    struct k_work ready_work;
    struct k_work ack_work;
    uint8_t ack_id[PQLINK_ID_LEN];
};

static struct pq_slot slots[SLOTS];

#define RX_KEY(s) (&(s)->keys[0])
#define TX_KEY(s) (&(s)->keys[PQLINK_KEY_LEN])

K_THREAD_STACK_DEFINE(pq_stack, CONFIG_ZMK_PQLINK_STACK_SIZE);
static struct k_work_q pq_q;

static bool is_zero(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (b[i]) {
            return false;
        }
    }
    return true;
}

static void wipe(struct pq_slot *s) {
    k_mutex_lock(&s->lock, K_FOREVER);
    atomic_clear(&s->ready);
    memset(s->secret, 0, sizeof(s->secret));
    memset(s->keys, 0, sizeof(s->keys));
    memset(s->wire1, 0, sizeof(s->wire1));
    memset(s->wire2, 0, sizeof(s->wire2));
    memset(s->bond, 0, sizeof(s->bond));
    memset(s->offered, 0, sizeof(s->offered));
    s->new_bond_needed = false;
    s->promote = false;
    s->wire2_rx = 0;
    s->kx_handle = 0;
    s->tx_counter = 0;
    memset(s->rx_last, 0, sizeof(s->rx_last));
    memset(s->rx_have, 0, sizeof(s->rx_have));
    k_mutex_unlock(&s->lock);
}

static struct pq_slot *slot_for_conn(struct bt_conn *conn) {
    for (int i = 0; i < SLOTS; i++) {
        if (slots[i].conn == conn) {
            return &slots[i];
        }
    }
    return NULL;
}

/* Writes without response; retried while the TX buffers are full. */
static int send(struct pq_slot *s, const uint8_t *data, size_t len) {
    int err, tries = 0;
    while ((err = bt_gatt_write_without_response(s->conn, s->kx_handle, data, len, false)) ==
               -ENOMEM &&
           tries++ < 200) {
        k_sleep(K_MSEC(5));
    }
    return err;
}

/* ---- MSG2 chunks and the bond ack arrive as notifications (BT RX thread) */
static uint8_t kx_notify(struct bt_conn *conn, struct bt_gatt_subscribe_params *params,
                         const void *data, uint16_t len) {
    struct pq_slot *s = CONTAINER_OF(params, struct pq_slot, sub);
    if (!data) {
        params->value_handle = 0;
        return BT_GATT_ITER_STOP;
    }
    const uint8_t *b = data;
    if (len < PQLINK_CHUNK_HDR) {
        return BT_GATT_ITER_CONTINUE;
    }
    size_t n = len - PQLINK_CHUNK_HDR;
    if (b[0] == PQLINK_OP_BOND_ACK) {
        uint8_t id[PQLINK_ID_LEN];
        if (n == PQLINK_ID_LEN + PQLINK_OVERHEAD &&
            zmk_pqlink_c_open(s->index, ZMK_PQLINK_AAD_BOND_ACK, &b[PQLINK_CHUNK_HDR], n, id) ==
                PQLINK_ID_LEN) {
            memcpy(s->ack_id, id, sizeof(id));
            k_work_submit(&s->ack_work); /* flash write: not in the BT RX thread */
        }
        return BT_GATT_ITER_CONTINUE;
    }
    /* MSG2 only while it is still arriving: never after it is complete or the
     * link is keyed (a repeat would re-run finish with a wiped secret). */
    if (b[0] != PQLINK_OP_MSG2 || n == 0 || atomic_get(&s->ready) || s->wire2_rx >= WIRE2_LEN) {
        return BT_GATT_ITER_CONTINUE;
    }
    uint16_t off = sys_get_le16(&b[1]);
    if (off != s->wire2_rx || off + n > WIRE2_LEN) {
        LOG_WRN("pqlink[%d]: bad MSG2 chunk at %u", s->index, off);
        return BT_GATT_ITER_CONTINUE;
    }
    memcpy(&s->wire2[off], &b[PQLINK_CHUNK_HDR], n);
    s->wire2_rx += n;
    if (s->wire2_rx == WIRE2_LEN) {
        k_work_submit_to_queue(&pq_q, &s->finish_work);
    }
    return BT_GATT_ITER_CONTINUE;
}

/* ---- step 1: keygen + send MSG1 (pq work queue) ---- */
static void start_cb(struct k_work *w) {
    struct pq_slot *s = CONTAINER_OF(w, struct pq_slot, start_work);
    /* Offer the confirmed bond, else the pending one, else none. */
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(bt_conn_get_dst(s->conn), false);
    memset(s->offered, 0, sizeof(s->offered));
    if (e && e->has_c) {
        memcpy(s->offered, e->c, sizeof(s->offered));
    } else if (e && e->has_p) {
        memcpy(s->offered, e->p, sizeof(s->offered));
    }
    k_mutex_unlock(&bonds_lock);

    if (pqlink_central_start(s->secret, s->wire1)) {
        LOG_ERR("pqlink[%d]: keygen failed", s->index);
        return;
    }
    pqlink_bond_id(s->offered, &s->wire1[PQLINK_MSG1_LEN]);
    for (size_t off = 0; off < WIRE1_LEN;) {
        uint8_t chunk[64];
        size_t room = MIN(sizeof(chunk), (size_t)bt_gatt_get_mtu(s->conn) - 3) - PQLINK_CHUNK_HDR;
        size_t n = MIN(room, WIRE1_LEN - off);
        chunk[0] = PQLINK_OP_MSG1;
        sys_put_le16(off, &chunk[1]);
        memcpy(&chunk[PQLINK_CHUNK_HDR], &s->wire1[off], n);
        int err = send(s, chunk, n + PQLINK_CHUNK_HDR);
        if (err) {
            LOG_ERR("pqlink[%d]: MSG1 write failed at %u (%d)", s->index, off, err);
            return;
        }
        off += n;
    }
}

/* Pick the session bond from what the half holds (its id in MSG2).
 * Returns false = refuse: a held bond is never given up for "none". */
static bool choose_bond(struct pq_slot *s, const uint8_t *half_id) {
    uint8_t offered_id[PQLINK_ID_LEN];
    pqlink_bond_id(s->offered, offered_id);
    bool half_none = is_zero(half_id, PQLINK_ID_LEN);
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(bt_conn_get_dst(s->conn), false);
    bool ok = false;
    if (e && e->has_c) {
        /* Confirmed: the half must hold exactly it. */
        ok = memcmp(half_id, offered_id, PQLINK_ID_LEN) == 0;
        memcpy(s->bond, e->c, sizeof(s->bond));
    } else if (e && e->has_p && memcmp(half_id, offered_id, PQLINK_ID_LEN) == 0) {
        /* The half stored our pending bond but its ack was lost. */
        memcpy(s->bond, e->p, sizeof(s->bond));
        s->promote = true;
        ok = true;
    } else if (half_none) {
        memset(s->bond, 0, sizeof(s->bond));
        s->new_bond_needed = true;
        ok = true;
    }
    k_mutex_unlock(&bonds_lock);
    return ok;
}

static void bond_save(const bt_addr_le_t *a, char kind, const uint8_t *b) {
    char key[32];
    addr_key(key, sizeof(key), kind, a);
    int err = settings_save_one(key, b, PQLINK_BOND_LEN);
    if (err) {
        LOG_ERR("pqlink: bond save failed (%d)", err);
    }
}

/* Half has our pending bond: it is now confirmed. Lock: none held. */
static void bond_confirm(const bt_addr_le_t *a, const uint8_t *b) {
    char key[32];
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(a, true);
    if (e) {
        memcpy(e->c, b, PQLINK_BOND_LEN);
        e->has_c = true;
        e->has_p = false;
        memset(e->p, 0, sizeof(e->p));
        bond_save(a, 'c', b);
        addr_key(key, sizeof(key), 'p', a);
        settings_delete(key);
    }
    k_mutex_unlock(&bonds_lock);
}

/* Send a new bond (saved as pending first) inside the keyed session. */
static void bond_offer_new(struct pq_slot *s) {
    uint8_t b[PQLINK_BOND_LEN];
    if (pqlink_bond_new(b)) {
        return;
    }
    const bt_addr_le_t *a = bt_conn_get_dst(s->conn);
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(a, true);
    if (e) {
        memcpy(e->p, b, sizeof(b));
        e->has_p = true;
        bond_save(a, 'p', b);
    }
    k_mutex_unlock(&bonds_lock);
    uint8_t m[PQLINK_CHUNK_HDR + PQLINK_BOND_LEN + PQLINK_OVERHEAD];
    m[0] = PQLINK_OP_BOND;
    sys_put_le16(0, &m[1]);
    if (e && zmk_pqlink_c_seal(s->index, ZMK_PQLINK_AAD_BOND, b, sizeof(b),
                               &m[PQLINK_CHUNK_HDR]) == 0) {
        send(s, m, sizeof(m));
    }
    memset(b, 0, sizeof(b));
}

/* ---- step 2: decapsulate, derive, confirm (pq work queue) ---- */
static void finish_cb(struct k_work *w) {
    struct pq_slot *s = CONTAINER_OF(w, struct pq_slot, finish_work);
    if (atomic_get(&s->ready) || is_zero(s->secret, sizeof(s->secret))) {
        LOG_ERR("pqlink[%d]: finish without a fresh handshake: refused", s->index);
        wipe(s);
        return;
    }
    const uint8_t *half_id = &s->wire2[PQLINK_MSG2_LEN];
    if (!choose_bond(s, half_id)) {
        memset(s->offered, 0, sizeof(s->offered));
        LOG_ERR("pqlink[%d]: half's bond does not match ours: refused (re-pair = settings reset)",
                s->index);
        wipe(s);
        return;
    }
    uint8_t ctx[PQLINK_CTX_LEN];
    memcpy(ctx, &s->wire1[PQLINK_MSG1_LEN], PQLINK_ID_LEN);
    memcpy(&ctx[PQLINK_ID_LEN], half_id, PQLINK_ID_LEN);

    int64_t t0 = k_uptime_get();
    k_mutex_lock(&s->lock, K_FOREVER);
    int err = pqlink_central_finish(s->secret, s->wire1, s->wire2, s->bond, ctx, s->keys);
    uint8_t m3[PQLINK_CHUNK_HDR + PQLINK_CONFIRM_LEN + PQLINK_OVERHEAD];
    if (!err) {
        m3[0] = PQLINK_OP_MSG3;
        sys_put_le16(0, &m3[1]);
        err = pqlink_seal(TX_KEY(s), 0, ZMK_PQLINK_AAD_CONFIRM, (const uint8_t *)PQLINK_CONFIRM,
                          PQLINK_CONFIRM_LEN, &m3[PQLINK_CHUNK_HDR]);
    }
    k_mutex_unlock(&s->lock);
    if (err) {
        LOG_ERR("pqlink[%d]: finish failed (%d)", s->index, err);
        wipe(s);
        return;
    }
    err = send(s, m3, sizeof(m3));
    if (err) {
        LOG_ERR("pqlink[%d]: MSG3 write failed (%d)", s->index, err);
        wipe(s);
        return;
    }
    atomic_set(&s->ready, 1);
    s->t_ready_ms = k_uptime_get();
    LOG_INF("pqlink[%d]: link ready in %lld ms (ML-KEM-768 + X25519 + bond, AES-256-GCM)",
            s->index, s->t_ready_ms - t0);

    /* The half held our pending bond (ack lost earlier): confirm it now. */
    if (s->promote) {
        bond_confirm(bt_conn_get_dst(s->conn), s->bond);
    }
    if (s->new_bond_needed) {
        bond_offer_new(s);
    }
    /* The session keys are all we need now: no bond copy stays in RAM. */
    memset(s->bond, 0, sizeof(s->bond));
    memset(s->offered, 0, sizeof(s->offered));
    k_work_submit(&s->ready_work);
}

static void ready_cb(struct k_work *w) {
    struct pq_slot *s = CONTAINER_OF(w, struct pq_slot, ready_work);
    zmk_pqlink_c_on_ready(s->index);
#if CONFIG_ZMK_PQLINK_LATENCY_WHEN_READY != CONFIG_ZMK_SPLIT_BLE_PREF_LATENCY
    /* Setup ran with no peripheral latency (every GATT round trip in 7.5 ms
     * instead of up to 31 events); keyed now, so let the half skip idle
     * events again to save its battery (2026-12-13, reconnect took 10-20 s). */
    struct bt_conn *conn = s->conn;
    if (conn && atomic_get(&s->ready)) {
        int err = bt_conn_le_param_update(
            conn, BT_LE_CONN_PARAM(CONFIG_ZMK_SPLIT_BLE_PREF_INT, CONFIG_ZMK_SPLIT_BLE_PREF_INT,
                                   CONFIG_ZMK_PQLINK_LATENCY_WHEN_READY,
                                   CONFIG_ZMK_SPLIT_BLE_PREF_TIMEOUT));
        if (err) {
            LOG_WRN("pqlink[%d]: latency update failed (%d)", s->index, err);
        }
    }
#endif
}

bool zmk_pqlink_c_timing(struct bt_conn *conn, int64_t *start_ms, int64_t *ready_ms) {
    struct pq_slot *s = slot_for_conn(conn);
    if (!s) {
        return false;
    }
    *start_ms = s->t_start_ms;
    *ready_ms = atomic_get(&s->ready) ? s->t_ready_ms : 0;
    return true;
}

/* The half stored the bond: promote pending -> confirmed. */
static void ack_cb(struct k_work *w) {
    struct pq_slot *s = CONTAINER_OF(w, struct pq_slot, ack_work);
    if (!s->conn) {
        return;
    }
    const bt_addr_le_t *a = bt_conn_get_dst(s->conn);
    uint8_t p[PQLINK_BOND_LEN], pid[PQLINK_ID_LEN];
    bool has_p = false;
    k_mutex_lock(&bonds_lock, K_FOREVER);
    struct bond_entry *e = bond_find(a, false);
    if (e && e->has_p) {
        memcpy(p, e->p, sizeof(p));
        has_p = true;
    }
    k_mutex_unlock(&bonds_lock);
    if (!has_p) {
        return;
    }
    pqlink_bond_id(p, pid);
    if (memcmp(pid, s->ack_id, sizeof(pid)) == 0) {
        bond_confirm(a, p);
        LOG_INF("pqlink[%d]: bond confirmed", s->index);
    }
    memset(p, 0, sizeof(p));
}

/* ---- discovery: KX characteristic, then subscribe, then start ---- */
static uint8_t disc_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                       struct bt_gatt_discover_params *params) {
    struct pq_slot *s = CONTAINER_OF(params, struct pq_slot, disc);
    if (!attr) {
        if (!s->kx_handle) {
            /* No fallback to plain frames: a half without pqlink stays mute. */
            LOG_ERR("pqlink[%d]: half has no pqlink service: reflash it", s->index);
        }
        return BT_GATT_ITER_STOP;
    }
    s->kx_handle = bt_gatt_attr_value_handle(attr);
    s->sub.notify = kx_notify;
    s->sub.value = BT_GATT_CCC_NOTIFY;
    s->sub.value_handle = s->kx_handle;
    s->sub.ccc_handle = 0;
    s->sub.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
    s->sub.disc_params = &s->ccc_disc;
    int err = bt_gatt_subscribe(conn, &s->sub);
    if (err && err != -EALREADY) {
        LOG_ERR("pqlink[%d]: subscribe failed (%d)", s->index, err);
        return BT_GATT_ITER_STOP;
    }
    k_work_submit_to_queue(&pq_q, &s->start_work);
    return BT_GATT_ITER_STOP;
}

static void discover(struct pq_slot *s) {
    static const struct bt_uuid_128 kx_uuid = BT_UUID_INIT_128(PQLINK_KX_UUID);
    s->disc.uuid = &kx_uuid.uuid;
    s->disc.func = disc_cb;
    s->disc.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
    s->disc.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
    s->disc.type = BT_GATT_DISCOVER_CHARACTERISTIC;
    int err = bt_gatt_discover(s->conn, &s->disc);
    if (err) {
        LOG_ERR("pqlink[%d]: discover failed (%d)", s->index, err);
    }
}

/* Frames are 20 bytes bigger than ZMK's, so the 23-byte default ATT MTU is
 * too small: exchange first (both sides allow 65). */
static void mtu_cb(struct bt_conn *conn, uint8_t err, struct bt_gatt_exchange_params *params) {
    struct pq_slot *s = CONTAINER_OF(params, struct pq_slot, mtu_params);
    LOG_DBG("pqlink[%d]: MTU %u (err %u)", s->index, bt_gatt_get_mtu(conn), err);
    discover(s);
}

void zmk_pqlink_c_start(int slot, struct bt_conn *conn) {
    if (slot < 0 || slot >= SLOTS) {
        return;
    }
    struct pq_slot *s = &slots[slot];
    if (s->conn == conn && s->started) {
        return; /* already running for this connection */
    }
    if (s->conn && s->conn != conn) {
        bt_conn_unref(s->conn);
    }
    wipe(s);
    s->started = true;
    s->t_start_ms = k_uptime_get();
    s->t_ready_ms = 0;
    s->conn = bt_conn_ref(conn);
    s->mtu_params.func = mtu_cb;
    int err = bt_gatt_exchange_mtu(conn, &s->mtu_params);
    if (err) {
        /* -EALREADY: exchanged before; go on with what we have. */
        discover(s);
    }
}

bool zmk_pqlink_c_ready(int slot) {
    return slot >= 0 && slot < SLOTS && atomic_get(&slots[slot].ready);
}

int zmk_pqlink_c_seal(int slot, uint8_t aad, const void *plain, size_t len, uint8_t *frame) {
    if (!zmk_pqlink_c_ready(slot)) {
        return -EAGAIN;
    }
    struct pq_slot *s = &slots[slot];
    k_mutex_lock(&s->lock, K_FOREVER);
    int err = pqlink_seal(TX_KEY(s), ++s->tx_counter, aad, plain, len, frame);
    k_mutex_unlock(&s->lock);
    return err ? -EINVAL : 0;
}

int zmk_pqlink_c_open(int slot, uint8_t aad, const void *frame, size_t frame_len, void *plain) {
    if (!zmk_pqlink_c_ready(slot)) {
        return -EAGAIN;
    }
    if (aad >= ZMK_PQLINK_AAD_COUNT || frame_len < PQLINK_OVERHEAD) {
        return -EINVAL;
    }
    struct pq_slot *s = &slots[slot];
    k_mutex_lock(&s->lock, K_FOREVER);
    int err = pqlink_open(RX_KEY(s), &s->rx_last[aad], &s->rx_have[aad], aad, frame, frame_len,
                          plain);
    k_mutex_unlock(&s->lock);
    if (err) {
        LOG_WRN("pqlink[%d]: rejected frame aad %u (%d)", slot, aad, err);
        return -EACCES;
    }
    return frame_len - PQLINK_OVERHEAD;
}

static void disconnected(struct bt_conn *conn, uint8_t reason) {
    struct pq_slot *s = slot_for_conn(conn);
    if (!s) {
        return;
    }
    wipe(s);
    s->started = false;
    bt_conn_unref(s->conn);
    s->conn = NULL;
}

BT_CONN_CB_DEFINE(pqlink_conn_cb) = {
    .disconnected = disconnected,
};

/* Only a deliberate unpair (or a settings reset) forgets a half's bond
 * secret. NOT a new pairing: a re-pair alone must never reopen
 * trust-on-first-use (security review 2026-12-04). */
static void bond_deleted(uint8_t id, const bt_addr_le_t *peer) {
    bond_forget(peer, "bond deleted");
}

static struct bt_conn_auth_info_cb auth_info_cb = {
    .bond_deleted = bond_deleted,
};

static int pqlink_c_init(void) {
    for (int i = 0; i < SLOTS; i++) {
        slots[i].index = i;
        k_mutex_init(&slots[i].lock);
        k_work_init(&slots[i].start_work, start_cb);
        k_work_init(&slots[i].finish_work, finish_cb);
        k_work_init(&slots[i].ready_work, ready_cb);
        k_work_init(&slots[i].ack_work, ack_cb);
    }
    k_work_queue_start(&pq_q, pq_stack, K_THREAD_STACK_SIZEOF(pq_stack),
                       K_LOWEST_APPLICATION_THREAD_PRIO, NULL);
    k_thread_name_set(&pq_q.thread, "pqlink");
    bt_conn_auth_info_cb_register(&auth_info_cb);
    return 0;
}

SYS_INIT(pqlink_c_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
