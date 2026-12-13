//! `zmk-battery --diag`: link diagnostics of both halves from the dongle
//! (firmware: src/battery_sysex.c, request F0 7D 5A 03 F7).
//!
//! Reply: F0 7D 5A 04 U2 U1 U0 N {side conn level connects reason
//!        A2 A1 A0 I1 I0 L1 L0 T1 T0 [R]} x N F7
//! R (XIAO firmware since 2026-11-29) = link RSSI as -dBm, 0x7F = unknown;
//! older firmware sends 14 bytes per half (no R).
//! S, K (since 2026-12-13, 21 bytes per half) = ms after the half connected
//! when pqlink started and when it was keyed (keys work); 0x1FFFFF = not yet.

pub const REQUEST: [u8; 5] = [0xF0, 0x7D, 0x5A, 0x03, 0xF7];
const REPLY_HEAD: [u8; 4] = [0xF0, 0x7D, 0x5A, 0x04];
const PER_HALF_OLD: usize = 14;
const PER_HALF_RSSI: usize = 15;
const PER_HALF: usize = 21;
const NOT_YET: u32 = 0x1F_FFFF;

pub struct HalfDiag {
  pub side: u8,
  pub connected: bool,
  pub level: u8,
  pub connects: u8,
  pub last_reason: u8,
  pub since_change_s: u32,
  pub interval: u16,
  pub latency: u16,
  pub timeout: u16,
  /// Link RSSI in dBm (negative); None = unknown or old firmware.
  pub rssi: Option<i16>,
  /// ms after connect when pqlink started; None = not yet or old firmware.
  pub pq_start_ms: Option<u32>,
  /// ms after connect when the link was keyed (keys work); None = not yet.
  pub pq_ready_ms: Option<u32>,
}

pub struct Diag {
  pub uptime_s: u32,
  pub halves: Vec<HalfDiag>,
}

fn u21(b: &[u8]) -> u32 {
  (u32::from(b[0]) << 14) | (u32::from(b[1]) << 7) | u32::from(b[2])
}

fn u14(b: &[u8]) -> u16 {
  (u16::from(b[0]) << 7) | u16::from(b[1])
}

pub fn parse(msg: &[u8]) -> Option<Diag> {
  let body = msg.strip_prefix(&REPLY_HEAD)?.strip_suffix(&[0xF7])?;
  if body.len() < 4 {
    return None;
  }
  let uptime_s = u21(&body[0..3]);
  let count = body[3] as usize;
  let rest = &body[4..];
  if count == 0 {
    return Some(Diag {
      uptime_s,
      halves: Vec::new(),
    });
  }
  let per = rest.len() / count;
  if rest.len() % count != 0 || ![PER_HALF, PER_HALF_RSSI, PER_HALF_OLD].contains(&per) {
    return None;
  }
  let halves = rest
    .chunks_exact(per)
    .map(|h| HalfDiag {
      side: h[0],
      connected: h[1] == 1,
      level: h[2],
      connects: h[3],
      last_reason: h[4],
      since_change_s: u21(&h[5..8]),
      interval: u14(&h[8..10]),
      latency: u14(&h[10..12]),
      timeout: u14(&h[12..14]),
      rssi: h.get(14).filter(|&&r| r != 0x7F).map(|&r| -i16::from(r)),
      pq_start_ms: h.get(15..18).map(u21).filter(|&v| v != NOT_YET),
      pq_ready_ms: h.get(18..21).map(u21).filter(|&v| v != NOT_YET),
    })
    .collect();
  Some(Diag { uptime_s, halves })
}

fn hms(s: u32) -> String {
  format!("{}h{:02}m{:02}s", s / 3600, (s / 60) % 60, s % 60)
}

fn reason(r: u8) -> &'static str {
  match r {
    0x00 => "none yet",
    0x08 => "link timeout (half slept, reset or out of range)",
    0x13 => "half disconnected on purpose",
    0x16 => "dongle disconnected",
    0x3E => "failed to establish",
    _ => "other",
  }
}

/// "  pq start=+Nms keys=+Nms" after connect; empty for firmware without it.
fn setup(h: &HalfDiag) -> String {
  let ms = |v: Option<u32>| v.map_or("not yet".to_string(), |v| format!("+{v}ms"));
  if h.pq_start_ms.is_none() && h.pq_ready_ms.is_none() && !h.connected {
    return String::new();
  }
  format!(
    "  pq start={} keys={}",
    ms(h.pq_start_ms),
    ms(h.pq_ready_ms)
  )
}

pub fn print(d: &Diag) {
  println!("XIAO uptime {}", hms(d.uptime_s));
  let mut rows: Vec<&HalfDiag> = d.halves.iter().collect();
  rows.sort_by_key(|h| if h.side == 0 { 3 } else { h.side });
  for h in rows {
    let side = match h.side {
      1 => "Left half ",
      2 => "Right half",
      _ => "Half ?    ",
    };
    let level = if h.level == 0x7F {
      "  ?".to_string()
    } else {
      format!("{:>3}%", h.level)
    };
    println!(
      "{side}  {level}  {}  connects={}  last_drop=0x{:02X} {}  last_change={} ago  \
       interval={:.2}ms latency={} timeout={}ms  signal={}{}",
      if h.connected {
        "connected"
      } else {
        "NOT connected"
      },
      h.connects,
      h.last_reason,
      reason(h.last_reason),
      hms(h.since_change_s),
      f32::from(h.interval) * 1.25,
      h.latency,
      u32::from(h.timeout) * 10,
      h.rssi.map_or("?".to_string(), |r| format!("{r} dBm")),
      setup(h),
    );
  }
}
