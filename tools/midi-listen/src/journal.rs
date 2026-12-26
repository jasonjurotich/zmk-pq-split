//! The journal of the Rust firmware: each time a half connected, how long it
//! was silent before, and how soon its first key came. It never says which
//! key. ZMK does not answer.
//!
//! `zmk-battery-log` keeps it in `keyboard-journal.csv`, because the XIAO
//! forgets it when it loses power.

use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::Path;

use crate::dongle_query::{self, QueryError};

const HEADER: &str = "time,epoch_s,half,silent_ms,ready_ms,first_key_ms,signal_dbm";
const PAGES: u8 = 8;
const PER_PAGE: usize = 3;
const PER_ENTRY: usize = 14;
/// Unknown, never, or longer than fits.
const NEVER: u32 = 0x1F_FFFF;
/// Newer ones may still get their first key.
const SETTLED_S: u32 = 120;
/// Both clocks count whole seconds, so the same event may move a little.
const SAME_S: i64 = 3;

struct Entry {
  half: u8,
  age_s: u32,
  times: [u32; 3],
  strength: u8,
}

fn u21(b: &[u8]) -> u32 {
  b.iter().fold(0, |n, b| n << 7 | u32::from(*b))
}

fn parse(msg: &[u8]) -> Option<Vec<Entry>> {
  let body = msg
    .strip_prefix(&[0xF0, 0x7D, 0x5A])?
    .strip_suffix(&[0xF7])?;
  // Pages answer with odd numbers from 0x21 on.
  let (&kind, body) = body.split_first()?;
  if kind < 0x21 || kind % 2 == 0 || body.len() < 4 {
    return None;
  }
  let now = u21(&body[..3]);
  let (entries, rest) = body[4..].as_chunks::<PER_ENTRY>();
  if !rest.is_empty() || entries.len() != usize::from(body[3]) {
    return None;
  }
  let entry = |e: &[u8; PER_ENTRY]| Entry {
    half: e[0],
    age_s: now.saturating_sub(u21(&e[1..4])),
    times: [u21(&e[4..7]), u21(&e[7..10]), u21(&e[10..13])],
    strength: e[13],
  };
  Some(entries.iter().map(entry).collect())
}

/// Half and time of the rows that are there already.
fn known(text: &str) -> Vec<(u8, i64)> {
  let row = |line: &str| {
    let mut parts = line.split(',').skip(1);
    let time = parts.next()?.parse().ok()?;
    let half = match parts.next()? {
      "left" => 1,
      _ => 2,
    };
    Some((half, time))
  };
  text.lines().filter_map(row).collect()
}

fn row(entry: &Entry, time: i64) -> Option<String> {
  let shown = jiff::Timestamp::from_second(time)
    .ok()?
    .to_zoned_datetime(jiff::tz::TimeZone::system())
    .strftime("%Y-%m-%d %H:%M:%S")
    .to_string();
  let half = if entry.half == 1 { "left" } else { "right" };
  let [silent, ready, first] = entry.times.map(|t| match t {
    NEVER => String::new(),
    t => t.to_string(),
  });
  let signal = match entry.strength {
    0x7F => String::new(),
    s => format!("-{s}"),
  };
  Some(format!(
    "{shown},{time},{half},{silent},{ready},{first},{signal}"
  ))
}

/// Adds what is new to the file, the oldest first.
pub fn save(port: &str, path: &Path) -> Result<(), String> {
  let text = fs::read_to_string(path).unwrap_or_default();
  let known = known(&text);
  let is_known = |half: u8, time: i64| {
    known
      .iter()
      .any(|k| k.0 == half && (k.1 - time).abs() <= SAME_S)
  };
  let mut rows = vec![];
  'pages: for page in 0..PAGES {
    let ask = [0xF0, 0x7D, 0x5A, 0x20 + 2 * page, 0xF7];
    let entries = match dongle_query::query(port, &ask, parse) {
      Ok(entries) => entries,
      // ZMK, or our firmware before this was added.
      Err(QueryError::NoPort | QueryError::NoReply) => break,
      Err(QueryError::Other(e)) => return Err(e),
    };
    let now = jiff::Timestamp::now().as_second();
    for entry in &entries {
      let time = now - i64::from(entry.age_s);
      if is_known(entry.half, time) {
        break 'pages;
      }
      if entry.age_s >= SETTLED_S {
        rows.extend(row(entry, time));
      }
    }
    if entries.len() < PER_PAGE {
      break;
    }
  }
  if rows.is_empty() {
    return Ok(());
  }
  let mut file = OpenOptions::new()
    .create(true)
    .append(true)
    .open(path)
    .map_err(|e| e.to_string())?;
  if text.is_empty() {
    rows.push(HEADER.to_string());
  }
  rows.reverse();
  writeln!(file, "{}", rows.join("\n")).map_err(|e| e.to_string())
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn a_page_becomes_rows() {
    let mut msg = vec![0xF0, 0x7D, 0x5A, 0x21, 0, 9, 48, 2];
    msg.extend([2, 0, 7, 104, 0, 31, 0, 0, 4, 0, 0, 0, 12, 71]);
    msg.extend([1, 0, 7, 104]);
    msg.extend([0x7F; 10]);
    msg.push(0xF7);
    let entries = parse(&msg).unwrap();
    assert_eq!((entries.len(), entries[0].age_s), (2, 200));
    let rows: Vec<_> = entries
      .iter()
      .map(|e| row(e, 1_798_300_000).unwrap())
      .collect();
    assert!(rows[0].ends_with(",1798300000,right,3968,512,12,-71"));
    assert!(rows[1].ends_with(",1798300000,left,,,,"));
    let text = format!("{HEADER}\n{}\n", rows.join("\n"));
    assert_eq!(known(&text), [(2, 1_798_300_000), (1, 1_798_300_000)]);
    msg[3] = 4;
    assert!(parse(&msg).is_none(), "an answer to something else");
  }
}
