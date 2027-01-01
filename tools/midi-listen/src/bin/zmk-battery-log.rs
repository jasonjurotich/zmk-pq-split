//! zmk-battery-log: append ONE row of battery + link diagnostics to a CSV.
//! Run every 5 min by launchd (tools/launchd/com.jasonjurotich.zmk-battery-log.plist),
//! so logging survives Mac sleep (launchd runs it once right after wake) and
//! does not depend on any Claude/terminal session.
//!
//! Default file: ~/Documents/zmk-workspace/battery-diag.csv (or argv[1]).
//! Columns: time, xiao_uptime_s, then per half (left, right):
//!   level_pct, connected, connects, last_drop_reason_hex, since_change_s,
//!   interval_ms, latency, timeout_ms; then L_rssi_dbm, R_rssi_dbm (since
//!   2026-11-29; a file header written before that lacks these two names)
//! A row with `no-dongle` = the XIAO was not on USB (or the Mac had no USB).
//! With the Rust firmware also `keyboard-journal.csv` next to it (../journal.rs)
//! and `keyboard-usage.csv` (../usage.rs).
//! Battery-drain investigation: BATTERY_INVESTIGATION.md.

#[path = "../diag.rs"]
#[allow(dead_code)] // the printing half is used by zmk-battery only
mod diag;
#[path = "../dongle_query.rs"]
mod dongle_query;
#[path = "../journal.rs"]
mod journal;
#[path = "../usage.rs"]
mod usage;

use std::fs::OpenOptions;
use std::io::Write;
use std::path::PathBuf;

const HEADER: &str = "time,xiao_uptime_s,\
L_level,L_conn,L_connects,L_last_drop,L_since_change_s,L_interval_ms,L_latency,L_timeout_ms,\
R_level,R_conn,R_connects,R_last_drop,R_since_change_s,R_interval_ms,R_latency,R_timeout_ms,\
L_rssi_dbm,R_rssi_dbm";

fn half_cols(h: Option<&diag::HalfDiag>) -> String {
  let Some(h) = h else {
    return ",,,,,,,".to_string();
  };
  let level = if h.level == 0x7F {
    String::new()
  } else {
    h.level.to_string()
  };
  format!(
    "{level},{},{},0x{:02X},{},{:.2},{},{}",
    u8::from(h.connected),
    h.connects,
    h.last_reason,
    h.since_change_s,
    f32::from(h.interval) * 1.25,
    h.latency,
    u32::from(h.timeout) * 10
  )
}

fn main() {
  let path = std::env::args()
    .nth(1)
    .map(PathBuf::from)
    .unwrap_or_else(|| {
      let home = std::env::var("HOME").unwrap_or_default();
      PathBuf::from(home).join("Documents/zmk-workspace/battery-diag.csv")
    });
  let now = jiff::ZonedDateTime::now()
    .strftime("%Y-%m-%d %H:%M:%S")
    .to_string();
  // The Rust firmware calls its port "Corne MIDI" and answers the same.
  let ask = |port| dongle_query::query(port, &diag::REQUEST, diag::parse);
  let answer = match ask("ZMK MIDI") {
    Err(dongle_query::QueryError::NoPort) => ask("Corne MIDI"),
    other => other,
  };
  let row = match answer {
    Ok(d) => {
      let left = d.halves.iter().find(|h| h.side == 1);
      let right = d.halves.iter().find(|h| h.side == 2);
      let rssi = |h: Option<&diag::HalfDiag>| {
        h.and_then(|h| h.rssi)
          .map_or(String::new(), |r| r.to_string())
      };
      format!(
        "{now},{},{},{},{},{}",
        d.uptime_s,
        half_cols(left),
        half_cols(right),
        rssi(left),
        rssi(right)
      )
    }
    Err(dongle_query::QueryError::NoPort) => format!("{now},no-dongle"),
    Err(dongle_query::QueryError::NoReply) => format!("{now},no-reply"),
    Err(dongle_query::QueryError::Other(e)) => format!("{now},error {}", e.replace(',', ";")),
  };
  let new_file = !path.exists();
  let mut f = match OpenOptions::new().create(true).append(true).open(&path) {
    Ok(f) => f,
    Err(e) => {
      eprintln!("zmk-battery-log: cannot open {}: {e}", path.display());
      std::process::exit(1);
    }
  };
  if new_file {
    let _ = writeln!(f, "{HEADER}");
  }
  if let Err(e) = writeln!(f, "{row}") {
    eprintln!("zmk-battery-log: write failed: {e}");
    std::process::exit(1);
  }
  let journal = path.with_file_name("keyboard-journal.csv");
  if let Err(e) = journal::save("Corne MIDI", &journal) {
    eprintln!("zmk-battery-log: journal: {e}");
  }
  let used = path.with_file_name("keyboard-usage.csv");
  if let Err(e) = usage::save("Corne MIDI", &used, &now) {
    eprintln!("zmk-battery-log: usage: {e}");
  }
}
