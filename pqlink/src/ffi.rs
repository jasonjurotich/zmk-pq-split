// C ABI for the ZMK glue (pqlink.h). Every buffer has a fixed length given in
// pqlink.h; null pointers return PQLINK_ERR_ARG. Returns 0 or a negative
// PQLINK_ERR_* code.

use crate::*;

/// # Safety
/// Pointers must be valid for their fixed lengths (pqlink.h).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_central_start(secret: *mut u8, msg1: *mut u8) -> i32 {
  if secret.is_null() || msg1.is_null() {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths.
  let (secret, msg1) = unsafe {
    (
      &mut *secret.cast::<[u8; CENTRAL_SECRET_LEN]>(),
      &mut *msg1.cast::<[u8; MSG1_LEN]>(),
    )
  };
  code(central_start(secret, msg1))
}

/// # Safety
/// Pointers must be valid for their fixed lengths (pqlink.h).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_peripheral_respond(
  msg1: *const u8,
  bond: *const u8,
  ctx: *const u8,
  msg2: *mut u8,
  keys: *mut u8,
) -> i32 {
  if msg1.is_null() || bond.is_null() || ctx.is_null() || msg2.is_null() || keys.is_null() {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths.
  let (msg1, bond, ctx, msg2, keys) = unsafe {
    (
      &*msg1.cast::<[u8; MSG1_LEN]>(),
      &*bond.cast::<[u8; BOND_LEN]>(),
      &*ctx.cast::<[u8; CTX_LEN]>(),
      &mut *msg2.cast::<[u8; MSG2_LEN]>(),
      &mut *keys.cast::<[u8; KEYS_LEN]>(),
    )
  };
  code(peripheral_respond(msg1, bond, ctx, msg2, keys))
}

/// # Safety
/// Pointers must be valid for their fixed lengths (pqlink.h).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_central_finish(
  secret: *mut u8,
  msg1: *const u8,
  msg2: *const u8,
  bond: *const u8,
  ctx: *const u8,
  keys: *mut u8,
) -> i32 {
  if secret.is_null()
    || msg1.is_null()
    || msg2.is_null()
    || bond.is_null()
    || ctx.is_null()
    || keys.is_null()
  {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths.
  let (secret, msg1, msg2, bond, ctx, keys) = unsafe {
    (
      &mut *secret.cast::<[u8; CENTRAL_SECRET_LEN]>(),
      &*msg1.cast::<[u8; MSG1_LEN]>(),
      &*msg2.cast::<[u8; MSG2_LEN]>(),
      &*bond.cast::<[u8; BOND_LEN]>(),
      &*ctx.cast::<[u8; CTX_LEN]>(),
      &mut *keys.cast::<[u8; KEYS_LEN]>(),
    )
  };
  code(central_finish(secret, msg1, msg2, bond, ctx, keys))
}

/// # Safety
/// `key` is 32 bytes, `plain` is `len` bytes, `frame` is `len + 20` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_seal(
  key: *const u8,
  counter: u32,
  aad: u8,
  plain: *const u8,
  len: usize,
  frame: *mut u8,
) -> i32 {
  if key.is_null() || plain.is_null() || frame.is_null() {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths.
  let (key, plain, frame) = unsafe {
    (
      &*key.cast::<[u8; KEY_LEN]>(),
      core::slice::from_raw_parts(plain, len),
      core::slice::from_raw_parts_mut(frame, len + OVERHEAD),
    )
  };
  code(seal(key, counter, aad, plain, frame))
}

/// `*last` is the last accepted counter; `*have_last` = 0 before the first.
///
/// # Safety
/// `key` is 32 bytes, `frame` is `frame_len` bytes, `plain` is
/// `frame_len - 20` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_open(
  key: *const u8,
  last: *mut u32,
  have_last: *mut bool,
  aad: u8,
  frame: *const u8,
  frame_len: usize,
  plain: *mut u8,
) -> i32 {
  if key.is_null() || last.is_null() || have_last.is_null() || frame.is_null() || plain.is_null() {
    return ERR_ARG;
  }
  if frame_len < OVERHEAD {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths and valid pointers.
  let (key, last, have_last, frame, plain) = unsafe {
    (
      &*key.cast::<[u8; KEY_LEN]>(),
      &mut *last,
      &mut *have_last,
      core::slice::from_raw_parts(frame, frame_len),
      core::slice::from_raw_parts_mut(plain, frame_len - OVERHEAD),
    )
  };
  let mut l = have_last.then_some(*last);
  let r = open(key, &mut l, aad, frame, plain);
  if let Some(v) = l {
    *last = v;
    *have_last = true;
  }
  code(r)
}

fn code(r: Result<(), i32>) -> i32 {
  match r {
    Ok(()) => OK,
    Err(e) => e,
  }
}

/// New random bond secret (32 bytes, never all zero).
///
/// # Safety
/// `bond` is 32 writable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_bond_new(bond: *mut u8) -> i32 {
  if bond.is_null() {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the length.
  code(bond_new(unsafe { &mut *bond.cast::<[u8; BOND_LEN]>() }))
}

/// Bond id (8 bytes) of a bond secret (32 bytes); all zero for no bond.
///
/// # Safety
/// `bond` is 32 readable bytes, `id` 8 writable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pqlink_bond_id(bond: *const u8, id: *mut u8) -> i32 {
  if bond.is_null() || id.is_null() {
    return ERR_ARG;
  }
  // SAFETY: caller guarantees the lengths.
  let (bond, id) = unsafe {
    (
      &*bond.cast::<[u8; BOND_LEN]>(),
      &mut *id.cast::<[u8; ID_LEN]>(),
    )
  };
  *id = bond_id(bond);
  OK
}
