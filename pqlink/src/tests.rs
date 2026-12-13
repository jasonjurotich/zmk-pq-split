use super::*;
use std::sync::atomic::{AtomicU64, Ordering};

// Host stand-in for Zephyr's CSPRNG: splitmix64 seeded from the clock and a
// counter. Tests only; the firmware links pqlink_random (C glue).
static STATE: AtomicU64 = AtomicU64::new(0);

#[unsafe(no_mangle)]
extern "C" fn pqlink_random(dst: *mut u8, len: usize) -> i32 {
  let t = std::time::SystemTime::now()
    .duration_since(std::time::UNIX_EPOCH)
    .map(|d| d.as_nanos() as u64)
    .unwrap_or(0);
  // SAFETY: callers pass a valid buffer of len bytes.
  let out = unsafe { core::slice::from_raw_parts_mut(dst, len) };
  for b in out.iter_mut() {
    let mut z = STATE.fetch_add(0x9E37_79B9_7F4A_7C15, Ordering::Relaxed) ^ t;
    z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    *b = (z ^ (z >> 31)) as u8;
  }
  0
}

fn handshake() -> ([u8; KEYS_LEN], [u8; KEYS_LEN]) {
  handshake_with(&[0u8; BOND_LEN], &[0u8; BOND_LEN])
}

fn handshake_with(
  central_bond: &[u8; BOND_LEN],
  half_bond: &[u8; BOND_LEN],
) -> ([u8; KEYS_LEN], [u8; KEYS_LEN]) {
  let mut ctx = [0u8; CTX_LEN];
  ctx[..ID_LEN].copy_from_slice(&bond_id(central_bond));
  ctx[ID_LEN..].copy_from_slice(&bond_id(half_bond));
  let mut secret = [0u8; CENTRAL_SECRET_LEN];
  let mut msg1 = [0u8; MSG1_LEN];
  central_start(&mut secret, &mut msg1).unwrap();
  let mut msg2 = [0u8; MSG2_LEN];
  let mut pk = [0u8; KEYS_LEN];
  peripheral_respond(&msg1, half_bond, &ctx, &mut msg2, &mut pk).unwrap();
  let mut ck = [0u8; KEYS_LEN];
  central_finish(&mut secret, &msg1, &msg2, central_bond, &ctx, &mut ck).unwrap();
  assert_eq!(secret, [0u8; CENTRAL_SECRET_LEN], "secret wiped");
  (pk, ck)
}

fn k(keys: &[u8; KEYS_LEN], i: usize) -> [u8; KEY_LEN] {
  keys[i * KEY_LEN..(i + 1) * KEY_LEN].try_into().unwrap()
}

#[test]
fn both_sides_derive_the_same_keys() {
  let (pk, ck) = handshake();
  assert_eq!(pk, ck);
  assert_ne!(k(&pk, 0), k(&pk, 1), "direction keys differ");
}

#[test]
fn every_handshake_gives_new_keys() {
  assert_ne!(handshake().0, handshake().0);
}

#[test]
fn seal_open_roundtrip_and_replay() {
  let (keys, _) = handshake();
  let key = k(&keys, 0);
  let plain = [0x01, 0x00, 0x80, 0x00, 0x00, 0x04];
  let mut f1 = [0u8; 6 + OVERHEAD];
  seal(&key, 1, 7, &plain, &mut f1).unwrap();
  assert_ne!(&f1[CTR_LEN..CTR_LEN + 6], &plain, "body is encrypted");
  let mut last = None;
  let mut out = [0u8; 6];
  open(&key, &mut last, 7, &f1, &mut out).unwrap();
  assert_eq!(out, plain);
  assert_eq!(last, Some(1));
  assert_eq!(open(&key, &mut last, 7, &f1, &mut out), Err(ERR_REPLAY));
  let mut f2 = [0u8; 6 + OVERHEAD];
  seal(&key, 2, 7, &plain, &mut f2).unwrap();
  assert_eq!(
    open(&key, &mut last, 8, &f2, &mut out),
    Err(ERR_AUTH),
    "aad bound"
  );
  let mut bad = f2;
  bad[CTR_LEN] ^= 1;
  assert_eq!(
    open(&key, &mut last, 7, &bad, &mut out),
    Err(ERR_AUTH),
    "tamper"
  );
  let wrong = k(&keys, 1);
  assert_eq!(
    open(&wrong, &mut last, 7, &f2, &mut out),
    Err(ERR_AUTH),
    "other key"
  );
  open(&key, &mut last, 7, &f2, &mut out).unwrap();
  assert_eq!(last, Some(2));
}

#[test]
fn tampered_msg2_gives_different_keys() {
  let mut secret = [0u8; CENTRAL_SECRET_LEN];
  let mut msg1 = [0u8; MSG1_LEN];
  central_start(&mut secret, &mut msg1).unwrap();
  let mut msg2 = [0u8; MSG2_LEN];
  let mut pk = [0u8; KEYS_LEN];
  let z = [0u8; BOND_LEN];
  let ctx = [0u8; CTX_LEN];
  peripheral_respond(&msg1, &z, &ctx, &mut msg2, &mut pk).unwrap();
  msg2[10] ^= 1;
  let mut ck = [0u8; KEYS_LEN];
  central_finish(&mut secret, &msg1, &msg2, &z, &ctx, &mut ck).unwrap();
  assert_ne!(pk, ck);
}

/// Host stack the handshake needs (both sides plus buffers): 20 KB with
/// ml-kem 0.3.4 (2026-12-04), 40 KB with ml-kem 0.3.8 (2026-12-13, 36 KB
/// overflows). This fails first if a crate update grows it again; the
/// board size (CONFIG_ZMK_PQLINK_STACK_SIZE) comes only from THREAD_ANALYZER
/// on the test pair, never from this number (see PQLINK.md).
#[test]
fn handshake_fits_in_small_stack() {
  std::thread::Builder::new()
    .stack_size(40 * 1024)
    .spawn(|| {
      handshake();
    })
    .unwrap()
    .join()
    .unwrap();
}

#[test]
fn shared_bond_agrees_and_differs_from_no_bond() {
  let mut b = [0u8; BOND_LEN];
  bond_new(&mut b).unwrap();
  let (pk, ck) = handshake_with(&b, &b);
  assert_eq!(pk, ck);
  assert_ne!(bond_id(&b), [0u8; ID_LEN]);
  assert_eq!(
    bond_id(&[0u8; BOND_LEN]),
    [0u8; ID_LEN],
    "no bond = zero id"
  );
}

/// A relay that runs the exchange with each side but lacks the bond (or has
/// another one) derives different keys, so MSG3 fails.
#[test]
fn wrong_or_missing_bond_gives_different_keys() {
  let mut real = [0u8; BOND_LEN];
  let mut other = [0u8; BOND_LEN];
  bond_new(&mut real).unwrap();
  bond_new(&mut other).unwrap();
  let (pk, ck) = handshake_with(&real, &other);
  assert_ne!(pk, ck);
  let (pk, ck) = handshake_with(&real, &[0u8; BOND_LEN]);
  assert_ne!(pk, ck);
}

/// Probe: smallest host stack that seal + open fit in.
#[test]
#[ignore]
fn probe_seal_open_stack() {
  let (keys, _) = handshake();
  for kb in [1usize, 2, 3, 4, 6, 8] {
    let ok = std::thread::Builder::new()
      .stack_size(kb * 1024)
      .spawn(move || {
        let key = k(&keys, 0);
        let mut f = [0u8; 16 + OVERHEAD];
        seal(&key, 1, 1, &[7u8; 16], &mut f).unwrap();
        let mut last = None;
        let mut p = [0u8; 16];
        open(&key, &mut last, 1, &f, &mut p).unwrap();
      })
      .unwrap()
      .join()
      .is_ok();
    std::println!("{kb} KB ok={ok}");
  }
}

/// finish must refuse a wiped secret (a repeated MSG2 after the first
/// finish already wiped it).
#[test]
fn finish_refuses_wiped_secret() {
  let mut secret = [0u8; CENTRAL_SECRET_LEN];
  let mut msg1 = [0u8; MSG1_LEN];
  central_start(&mut secret, &mut msg1).unwrap();
  let z = [0u8; BOND_LEN];
  let ctx = [0u8; CTX_LEN];
  let mut msg2 = [0u8; MSG2_LEN];
  let mut pk = [0u8; KEYS_LEN];
  peripheral_respond(&msg1, &z, &ctx, &mut msg2, &mut pk).unwrap();
  let mut ck = [0u8; KEYS_LEN];
  central_finish(&mut secret, &msg1, &msg2, &z, &ctx, &mut ck).unwrap();
  let mut again = [0u8; KEYS_LEN];
  assert_eq!(
    central_finish(&mut secret, &msg1, &msg2, &z, &ctx, &mut again),
    Err(ERR_KEY)
  );
  assert_eq!(again, [0u8; KEYS_LEN]);
}

/// Probe: does the full handshake fit in PQ_STACK_KB of host stack? An
/// overflow aborts the process, so run once per size from the shell:
/// `PQ_STACK_KB=28 cargo test --release probe_handshake_stack -- --ignored`.
#[test]
#[ignore]
fn probe_handshake_stack() {
  let kb: usize = std::env::var("PQ_STACK_KB")
    .ok()
    .and_then(|v| v.parse().ok())
    .unwrap_or(24);
  std::thread::Builder::new()
    .stack_size(kb * 1024)
    .spawn(|| {
      handshake();
    })
    .unwrap()
    .join()
    .unwrap();
}
