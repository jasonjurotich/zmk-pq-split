# pqlink: post-quantum encryption on the split link

**Status 2026-12-04: on the keyboard and working** (real XIAO + both halves,
owner confirmed both halves type).

Owner rule 2026-12-04: nothing with encryption ships without post-quantum
crypto. Bluetooth LE pairing is P-256 ECDH: someone who records the pairing
today could decrypt everything later with a quantum computer. pqlink adds a
second, post-quantum layer on every message between the halves and the
central (the XIAO on `dongle`, the left half on `main`). Bluetooth's own
AES-128 stays underneath.

## Design

Same suite as the JJIR services: hybrid X25519 + ML-KEM-768, HKDF-SHA-384,
AES-256 only. Crypto = the Rust crate `pqlink/` (RustCrypto ml-kem 0.3,
x25519-dalek 3, aes-gcm 0.11, hkdf, sha2; `no_std`, no heap), built by
CMake as a static library for the Cortex-M4F and linked into ZMK.

Per connection, on its own GATT service on each half (`src/pqlink_proto.h`):

| step | direction | content |
|---|---|---|
| MSG1 | central -> half | ML-KEM-768 encapsulation key, X25519 public key, bond id |
| MSG2 | half -> central | ML-KEM-768 ciphertext, X25519 public key, bond id |
| keys | both | HKDF-SHA-384(ML-KEM secret, X25519 secret, bond; info = SHA-384(ids, MSG1, MSG2)) -> 2 AES-256-GCM keys, one per direction |
| MSG3 | central -> half | AES-256-GCM("pqlink ok"): key confirmation; the half sends no key before it |

- **Frames**: counter (4) + ciphertext + GCM tag (16). Counter nonces, keys
  new every connection, receiver accepts only a higher counter (no replay),
  AAD = which characteristic (no frame passes as another).
- **Wrapped**: key positions, behavior runs, physical layout. Plain reads of
  position and layout are refused. Sensors, input split and HID indicators
  are not wrapped, so the build refuses them (none are used).
- **No fallback**: a central ignores a half without pqlink (the half stays
  mute), never plain frames.
- **Bond secret** (jjir-website review): a fresh exchange alone does not prove
  who is on the other end; only the (quantum-weak) Bluetooth bond does. So
  each central/half pair shares a random 32-byte secret, sent once inside the
  first ML-KEM-keyed session and stored in Zephyr settings on both (never in
  the repo). It is mixed into every key derivation: a relay without it gets
  different keys and MSG3 fails. Two-phase save (central: pending; half:
  stores + sealed ack; central: confirmed), so a lost ack cannot desync. A
  side holding a bond refuses a peer that claims none. Only a settings reset
  (the normal re-pair procedure resets ALL boards) or a deliberate unpair
  clears it; a new pairing alone does not (security review). So: re-pair =
  settings_reset on the XIAO AND both halves, never just one.
- Secrets are wiped after use (ml-kem `zeroize`, x25519 `zeroize`, explicit
  wipes of seeds, shared secrets, IKM and session bond copies).

Not wrapped: the battery % of each half (standard Bluetooth battery service,
BLE encryption only).

## Measured on hardware (2026-12-04, test pair, THREAD_ANALYZER)

| | |
|---|---|
| half: encapsulate + derive | 201 ms |
| central: decapsulate + derive + confirm | 262 ms |
| link ready after a half boots (incl. boot, connect, discovery) | 3.1 s |
| pqlink thread stack, central / half | 38,040 / 33,272 B (set: 48 KB) |
| ZMK threads that now run AES (BT RX WQ, sysworkq, split queues) | up to 2.7 KB (set: 4 KB) |

Typing itself is not slowed: one AES-256-GCM per key event.

**2026-12-13, ml-kem 0.3.4 -> 0.3.8:** the handshake needs twice the host stack
(20 -> 40 KB, test `probe_handshake_stack`), so `ZMK_PQLINK_STACK_SIZE` went to
96 KB (RAM: XIAO 71 %, halves 58 %). Flashed straight to the keyboard at the
owner's request (no test pair) and it works; the final board size still needs
THREAD_ANALYZER on the test pair.

**2026-12-13, reconnect after a XIAO replug (dongle):** keys worked only after
10-15 s (right) and 15-20 s (left), although the radio link was up in 2-3 s.
Cause: split latency 30 from the first connect, so every setup round trip (ZMK
discovery, MTU, pqlink discovery + handshake) waited up to 31 events. Fix: the
dongle connects with `ZMK_SPLIT_BLE_PREF_LATENCY=0` and pqlink sets 30
(`ZMK_PQLINK_LATENCY_WHEN_READY`) once a half is keyed. Measured with
`zmk-battery --diag` (new `pq start=` / `keys=` fields, ms after connect): keys
work 0.9-1.5 s after the link, 4-5 s from plugging in (Mac and iPhone).

## 2026-12-04 crash (first flash) and why

The first flash hung the XIAO: USB stayed up, the halves never typed, no
log. Cause: stack overflows everywhere I had guessed sizes.
- ML-KEM-768 needs 33-38 KB on the board; I gave it 32 KB. The Mac test said
  20 KB: host numbers mean nothing for Cortex-M stack use.
- AES-256-GCM (about 1.1 KB frame + key schedule) runs inside ZMK threads with
  stock stacks of 512 B (central split run queue), 756 B (half notify
  queue), 2048 B (system work queue) and 2200 B (BT RX).

Fix: sizes from THREAD_ANALYZER on real boards; ZMK thread stacks to 4 KB in
`corne5-config/corne.conf` (Kconfig `configdefault` only works for
`BT_RX_STACK_SIZE`, ZMK's own defaults win for the rest).

**Rule: never flash crypto changes to the owner's keyboard before the test
pair passes.**

## Test pair (never touches the real keyboard)

Spare XIAO = central, spare nice!nano (old left half, no PCB) = half, both
on Mac USB. Build with `-S zmk-usb-logging` and
`-DCONFIG_ZMK_PQLINK_TEST_ISOLATED=y -DCONFIG_THREAD_ANALYZER=y
-DCONFIG_THREAD_ANALYZER_AUTO=y -DCONFIG_THREAD_ANALYZER_USE_LOG=y
-DCONFIG_THREAD_NAME=y`:
- `TEST_ISOLATED` = own split service UUID (…482b): never pairs with the
  real keyboard (…482a).
- `src/pqlink_test_boot.c`: send `B` on the USB log port = restart into the
  UF2 bootloader (reflash from the Mac, no buttons); `K` on the half = fake
  key tap at position 0 (`&none`).
- Logs: `cat /dev/cu.usbmodemNNNN`. After wiping pairings on one side
  (`ZMK_SETTINGS_RESET_ON_START`), restart BOTH or Bluetooth security fails
  (err 2).

## Files

- `pqlink/` Rust crypto (7 host tests: agreement, fresh keys, roundtrip,
  replay, tamper, AAD, wrong/missing bond).
- `src/pqlink_central.c`, `src/pqlink_peripheral.c`, `src/pqlink_proto.h`,
  `include/zmk_pqlink.h`: glue.
- `patches/zmk-pqlink.patch`: ZMK split service/central (seal/open) + test
  UUID. Apply to `zmk/` with `git apply`.
- `Kconfig` (`ZMK_PQLINK`, default on), `CMakeLists.txt` (cargo build).
