// pqlink: post-quantum encryption for the ZMK split link (halves <-> central).
//
// Owner rule 2026-12-04: nothing with encryption ships without post-quantum
// crypto. Bluetooth LE pairing is P-256 ECDH (broken by a future quantum
// computer: record now, decrypt later), so every split message gets a second
// layer, keyed fresh on every connection:
//
//   central -> peripheral  MSG1 = ML-KEM-768 encapsulation key || X25519 pub
//   peripheral -> central  MSG2 = ML-KEM-768 ciphertext        || X25519 pub
//   both: keys = HKDF-SHA-384(ML-KEM secret || X25519 secret || bond,
//                             info = SHA-384(bond ids || MSG1 || MSG2))
//         -> two AES-256-GCM keys, one per direction
//   central -> peripheral  MSG3 = AES-256-GCM("pqlink ok") (key confirmation)
//
// Bond: a fresh exchange alone does not prove WHO is on the other end; only
// the Bluetooth bond (quantum-weak) does. So each central/half pair also
// shares a random 32-byte bond secret, sent once inside the first keyed
// session (so it is ML-KEM-protected) and stored on both. Mixed into every
// later key derivation, it makes a relay without it derive different keys:
// MSG3 then fails. (Suggested by the jjir-website session, 2026-12-04.)
//
// Same suite as the JJIR services (hybrid X25519MLKEM768, HKDF-SHA-384,
// AES-256 only), RustCrypto crates, no_std, no heap. Bluetooth's own AES-128
// stays underneath as a second layer.
//
// Frame on the wire: counter (u32 LE) || ciphertext || tag (16).
// Nonce = counter as u64 LE || 4 zero bytes; keys are per connection and per
// direction, so a (key, nonce) pair never repeats. The receiver accepts only a
// counter above the last one it accepted (no replay).
#![no_std]

#[cfg(test)]
extern crate std;

use aes_gcm::aead::{AeadInOut, KeyInit};
use aes_gcm::{Aes256Gcm, Nonce, Tag};
use hkdf::Hkdf;
use ml_kem::kem::{Decapsulate, Encapsulate, KeyExport};
use ml_kem::{DecapsulationKey768, EncapsulationKey768, Seed};
use sha2::{Digest, Sha384};
use x25519_dalek::{PublicKey, StaticSecret};
use zeroize::Zeroize;

pub const EK_LEN: usize = 1184;
pub const CT_LEN: usize = 1088;
pub const X_LEN: usize = 32;
pub const MSG1_LEN: usize = EK_LEN + X_LEN;
pub const MSG2_LEN: usize = CT_LEN + X_LEN;
pub const SEED_LEN: usize = 64;
pub const KEY_LEN: usize = 32;
/// Both direction keys: peripheral->central, then central->peripheral.
pub const KEYS_LEN: usize = 2 * KEY_LEN;
pub const TAG_LEN: usize = 16;
pub const CTR_LEN: usize = 4;
/// Bytes a frame adds to the plaintext.
pub const OVERHEAD: usize = CTR_LEN + TAG_LEN;
/// Central state kept between MSG1 and MSG2.
pub const CENTRAL_SECRET_LEN: usize = SEED_LEN + X_LEN;
/// Per-pair secret (see the header): all zero = none yet.
pub const BOND_LEN: usize = 32;
pub const ID_LEN: usize = 8;
/// Handshake context: central bond id || half bond id.
pub const CTX_LEN: usize = 2 * ID_LEN;

const SALT: &[u8] = b"zmk-pqlink v2 hybrid ML-KEM-768 + X25519 + bond";
pub const CONFIRM: &[u8] = b"pqlink ok";

pub const OK: i32 = 0;
pub const ERR_ARG: i32 = -1;
pub const ERR_KEY: i32 = -2;
pub const ERR_AUTH: i32 = -3;
pub const ERR_REPLAY: i32 = -4;
pub const ERR_RNG: i32 = -5;

// ---- randomness: Zephyr's CSPRNG (nRF52840 hardware RNG) ----------------

unsafe extern "C" {
  /// C glue: Zephyr `sys_csrand_get` (an inline syscall, so wrapped).
  fn pqlink_random(dst: *mut u8, len: usize) -> i32;
}

fn random(buf: &mut [u8]) -> Result<(), i32> {
  // SAFETY: buf is a valid writable slice of buf.len() bytes.
  if unsafe { pqlink_random(buf.as_mut_ptr(), buf.len()) } == 0 {
    Ok(())
  } else {
    Err(ERR_RNG)
  }
}

/// rand_core adapter over `pqlink_random`. A failing RNG must never yield
/// predictable bytes, so it aborts (panic = abort) instead.
struct ZephyrRng;

impl rand_core::TryRng for ZephyrRng {
  type Error = core::convert::Infallible;
  fn try_next_u32(&mut self) -> Result<u32, Self::Error> {
    let mut b = [0u8; 4];
    self.try_fill_bytes(&mut b)?;
    Ok(u32::from_le_bytes(b))
  }
  fn try_next_u64(&mut self) -> Result<u64, Self::Error> {
    let mut b = [0u8; 8];
    self.try_fill_bytes(&mut b)?;
    Ok(u64::from_le_bytes(b))
  }
  fn try_fill_bytes(&mut self, dst: &mut [u8]) -> Result<(), Self::Error> {
    if random(dst).is_err() {
      panic!("csprng failed");
    }
    Ok(())
  }
}

impl rand_core::TryCryptoRng for ZephyrRng {}

// ---- bond ------------------------------------------------------------------

/// A new random bond secret (never all zero).
pub fn bond_new(bond: &mut [u8; BOND_LEN]) -> Result<(), i32> {
  loop {
    random(bond)?;
    if bond.iter().any(|b| *b != 0) {
      return Ok(());
    }
  }
}

/// Bond id: the first 8 bytes of SHA-384(label || bond), all zero for "no
/// bond" (an all-zero bond). Sent in clear so both sides can tell which bond
/// the other holds; it reveals nothing about the bond itself.
pub fn bond_id(bond: &[u8; BOND_LEN]) -> [u8; ID_LEN] {
  let mut id = [0u8; ID_LEN];
  if bond.iter().any(|b| *b != 0) {
    let h = Sha384::new()
      .chain_update(b"pqlink bond id")
      .chain_update(bond)
      .finalize();
    id.copy_from_slice(&h[..ID_LEN]);
  }
  id
}

// ---- handshake -------------------------------------------------------------

/// keys = HKDF-SHA-384(salt, ML-KEM secret || X25519 secret || bond,
///                     info = SHA-384(ctx || MSG1 || MSG2)).
fn derive(
  ss_kem: &[u8],
  ss_x: &[u8],
  bond: &[u8; BOND_LEN],
  ctx: &[u8; CTX_LEN],
  msg1: &[u8],
  msg2: &[u8],
  keys: &mut [u8; KEYS_LEN],
) {
  let mut ikm = [0u8; 2 * KEY_LEN + BOND_LEN];
  ikm[..KEY_LEN].copy_from_slice(ss_kem);
  ikm[KEY_LEN..2 * KEY_LEN].copy_from_slice(ss_x);
  ikm[2 * KEY_LEN..].copy_from_slice(bond);
  let transcript = Sha384::new()
    .chain_update(ctx)
    .chain_update(msg1)
    .chain_update(msg2)
    .finalize();
  let hk = Hkdf::<Sha384>::new(Some(SALT), &ikm);
  // 64 bytes is far below HKDF-SHA-384's limit (255 * 48), so this cannot fail.
  let _ = hk.expand(&transcript, keys);
  ikm.zeroize();
}

/// Central, step 1: fresh ML-KEM-768 + X25519 keys. Writes MSG1 (send it to
/// the peripheral) and the secret state needed for step 2.
pub fn central_start(
  secret: &mut [u8; CENTRAL_SECRET_LEN],
  msg1: &mut [u8; MSG1_LEN],
) -> Result<(), i32> {
  random(&mut secret[..])?;
  let mut seed = Seed::default();
  seed.copy_from_slice(&secret[..SEED_LEN]);
  let dk = DecapsulationKey768::from_seed(seed);
  seed.zeroize();
  let ek = dk.encapsulation_key().to_bytes();
  let mut xs = [0u8; X_LEN];
  xs.copy_from_slice(&secret[SEED_LEN..]);
  let xpub = PublicKey::from(&StaticSecret::from(xs));
  xs.zeroize();
  msg1[..EK_LEN].copy_from_slice(&ek);
  msg1[EK_LEN..].copy_from_slice(xpub.as_bytes());
  Ok(())
}

/// Peripheral: answer MSG1 with MSG2 and derive both direction keys.
pub fn peripheral_respond(
  msg1: &[u8; MSG1_LEN],
  bond: &[u8; BOND_LEN],
  ctx: &[u8; CTX_LEN],
  msg2: &mut [u8; MSG2_LEN],
  keys: &mut [u8; KEYS_LEN],
) -> Result<(), i32> {
  let ek_bytes = ml_kem::array::Array::try_from(&msg1[..EK_LEN]).map_err(|_| ERR_ARG)?;
  let ek = EncapsulationKey768::new(&ek_bytes).map_err(|_| ERR_KEY)?;
  let (ct, mut ss_kem) = ek.encapsulate_with_rng(&mut ZephyrRng);
  let mut theirs = [0u8; X_LEN];
  theirs.copy_from_slice(&msg1[EK_LEN..]);
  let mut xs = [0u8; X_LEN];
  random(&mut xs)?;
  let mine = StaticSecret::from(xs);
  xs.zeroize();
  let ss_x = mine.diffie_hellman(&PublicKey::from(theirs));
  if !ss_x.was_contributory() {
    ss_kem.zeroize();
    return Err(ERR_KEY);
  }
  msg2[..CT_LEN].copy_from_slice(&ct);
  msg2[CT_LEN..].copy_from_slice(PublicKey::from(&mine).as_bytes());
  derive(&ss_kem, ss_x.as_bytes(), bond, ctx, msg1, msg2, keys);
  ss_kem.zeroize();
  Ok(())
}

/// Central, step 2: read MSG2, derive both direction keys, wipe the secret.
pub fn central_finish(
  secret: &mut [u8; CENTRAL_SECRET_LEN],
  msg1: &[u8; MSG1_LEN],
  msg2: &[u8; MSG2_LEN],
  bond: &[u8; BOND_LEN],
  ctx: &[u8; CTX_LEN],
  keys: &mut [u8; KEYS_LEN],
) -> Result<(), i32> {
  // A wiped (all-zero) secret means step 1 did not run for this handshake,
  // or finish already ran: never derive keys from it.
  if secret.iter().all(|b| *b == 0) {
    return Err(ERR_KEY);
  }
  let mut seed = Seed::default();
  seed.copy_from_slice(&secret[..SEED_LEN]);
  let dk = DecapsulationKey768::from_seed(seed);
  seed.zeroize();
  let ct = ml_kem::array::Array::try_from(&msg2[..CT_LEN]).map_err(|_| ERR_ARG)?;
  let mut ss_kem = dk.decapsulate(&ct);
  let mut xs = [0u8; X_LEN];
  xs.copy_from_slice(&secret[SEED_LEN..]);
  let mine = StaticSecret::from(xs);
  xs.zeroize();
  let mut theirs = [0u8; X_LEN];
  theirs.copy_from_slice(&msg2[CT_LEN..]);
  let ss_x = mine.diffie_hellman(&PublicKey::from(theirs));
  secret.zeroize();
  if !ss_x.was_contributory() {
    ss_kem.zeroize();
    return Err(ERR_KEY);
  }
  derive(&ss_kem, ss_x.as_bytes(), bond, ctx, msg1, msg2, keys);
  ss_kem.zeroize();
  Ok(())
}

// ---- frames ----------------------------------------------------------------

fn nonce(counter: u32) -> Nonce<aes_gcm::aead::consts::U12> {
  let mut n = [0u8; 12];
  n[..8].copy_from_slice(&u64::from(counter).to_le_bytes());
  Nonce::from(n)
}

/// Encrypt `plain` into `frame` (len = plain.len() + OVERHEAD). `aad` binds
/// the frame to its characteristic so one cannot be replayed as another.
pub fn seal(
  key: &[u8; KEY_LEN],
  counter: u32,
  aad: u8,
  plain: &[u8],
  frame: &mut [u8],
) -> Result<(), i32> {
  if frame.len() != plain.len() + OVERHEAD {
    return Err(ERR_ARG);
  }
  let cipher = Aes256Gcm::new(key.into());
  let (ctr, rest) = frame.split_at_mut(CTR_LEN);
  let (body, tag_out) = rest.split_at_mut(plain.len());
  ctr.copy_from_slice(&counter.to_le_bytes());
  body.copy_from_slice(plain);
  let tag = cipher
    .encrypt_inout_detached(&nonce(counter), &[aad], body.into())
    .map_err(|_| ERR_ARG)?;
  tag_out.copy_from_slice(&tag);
  Ok(())
}

/// Decrypt `frame` into `plain` (len = frame.len() - OVERHEAD). Accepts only
/// a counter above `*last` (then raises it); `*last` = None before the first.
pub fn open(
  key: &[u8; KEY_LEN],
  last: &mut Option<u32>,
  aad: u8,
  frame: &[u8],
  plain: &mut [u8],
) -> Result<(), i32> {
  if frame.len() < OVERHEAD || plain.len() != frame.len() - OVERHEAD {
    return Err(ERR_ARG);
  }
  let (ctr, rest) = frame.split_at(CTR_LEN);
  let (body, tag) = rest.split_at(plain.len());
  let counter = u32::from_le_bytes([ctr[0], ctr[1], ctr[2], ctr[3]]);
  if last.is_some_and(|l| counter <= l) {
    return Err(ERR_REPLAY);
  }
  let cipher = Aes256Gcm::new(key.into());
  plain.copy_from_slice(body);
  let tag = Tag::try_from(tag).map_err(|_| ERR_ARG)?;
  if cipher
    .decrypt_inout_detached(&nonce(counter), &[aad], plain.into(), &tag)
    .is_err()
  {
    plain.zeroize();
    return Err(ERR_AUTH);
  }
  *last = Some(counter);
  Ok(())
}

mod ffi;

#[cfg(not(test))]
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
  unsafe extern "C" {
    fn k_panic_pqlink() -> !;
  }
  // SAFETY: provided by the C glue; it calls k_panic() and never returns.
  unsafe { k_panic_pqlink() }
}

#[cfg(test)]
mod tests;
