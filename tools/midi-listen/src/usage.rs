//! What each half used its battery for, counted by the Rust firmware since the
//! half was switched on (`midi/src/usage.rs` there). Never which key. ZMK does
//! not answer.
//!
//! `zmk-battery-log` adds a row per half to `keyboard-usage.csv` when something
//! changed.

use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::Path;

use crate::dongle_query::{self, QueryError};

const HEADER: &str = "time,half,now_mv,before_sleep_mv,after_sleep_mv,wakes,\
resets,awake_s,alone_s,key_down_ms,presses,sends,busy,answers,strong,\
sending_ms,receiving_ms,processor_ms,sleeps_mv";
const FIELDS: usize = 17;
/// The first version, of 2027-01-01: without the processor and the sum of sleeps.
const FIELDS_BEFORE: usize = 15;
const HALVES: [(&str, u8); 2] = [("left", 0x36), ("right", 0x38)];

/// Half by the kind of the answer, and its numbers; none before it reported.
type Answer = (u8, Vec<u32>);

fn parse(msg: &[u8]) -> Option<Answer> {
  let body = msg
    .strip_prefix(&[0xF0, 0x7D, 0x5A])?
    .strip_suffix(&[0xF7])?;
  let (&kind, body) = body.split_first()?;
  let (numbers, rest) = body.as_chunks::<5>();
  let fits = [0, FIELDS_BEFORE, FIELDS].contains(&numbers.len());
  if !HALVES.iter().any(|h| h.1 + 1 == kind) || !rest.is_empty() || !fits {
    return None;
  }
  let number = |b: &[u8; 5]| b.iter().fold(0, |n, b| n << 7 | u32::from(*b));
  Some((kind, numbers.iter().map(number).collect()))
}

fn row(half: &str, numbers: &[u32]) -> String {
  let numbers: Vec<_> = numbers
    .iter()
    .map(|n| n.cast_signed().to_string())
    .collect();
  format!("{half},{}", numbers.join(","))
}

/// The last row of this half says the same.
fn is_known(text: &str, half: &str, row: &str) -> bool {
  let rows = text.lines().rev().filter_map(|l| l.split_once(','));
  let mut mine = rows.filter(|(_, r)| r.split(',').next() == Some(half));
  mine.next().is_some_and(|(_, r)| r == row)
}

pub fn save(port: &str, path: &Path, now: &str) -> Result<(), String> {
  let text = fs::read_to_string(path).unwrap_or_default();
  let mut out = String::new();
  for (half, ask) in HALVES {
    let request = [0xF0, 0x7D, 0x5A, ask, 0xF7];
    let numbers = match dongle_query::query(port, &request, parse) {
      Ok((kind, numbers)) if kind == ask + 1 => numbers,
      Ok(_) => continue,
      // ZMK, or our firmware before this was added.
      Err(QueryError::NoPort | QueryError::NoReply) => break,
      Err(QueryError::Other(e)) => return Err(e),
    };
    let row = row(half, &numbers);
    if !numbers.is_empty() && !is_known(&text, half, &row) {
      out += &format!("{now},{row}\n");
    }
  }
  if out.is_empty() {
    return Ok(());
  }
  if text.is_empty() {
    out.insert_str(0, &format!("{HEADER}\n"));
  }
  let mut file = OpenOptions::new()
    .create(true)
    .append(true)
    .open(path)
    .map_err(|e| e.to_string())?;
  file.write_all(out.as_bytes()).map_err(|e| e.to_string())
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn an_answer_becomes_a_row_once() {
    let mut msg = vec![0xF0, 0x7D, 0x5A, 0x39];
    msg.extend([0, 0, 0, 30, 60]);
    msg.extend([0; 5 * (FIELDS - 1)]);
    msg.push(0xF7);
    let (kind, numbers) = parse(&msg).unwrap();
    assert_eq!((kind, numbers.len(), numbers[0]), (0x39, FIELDS, 3900));
    let row = row("right", &numbers);
    assert_eq!(row, format!("right,3900{}", ",0".repeat(FIELDS - 1)));
    assert_eq!(HEADER.split(',').count(), FIELDS + 2);
    let text = format!("{HEADER}\n2027-01-01 12:00:00,{row}\nx,left,1\n");
    assert!(is_known(&text, "right", &row));
    assert!(!is_known(&text, "left", &row));
    assert_eq!(parse(&[0xF0, 0x7D, 0x5A, 0x37, 0xF7]), Some((0x37, vec![])));
    let old = [
      &[0xF0, 0x7D, 0x5A, 0x37][..],
      &[0; 5 * FIELDS_BEFORE],
      &[0xF7],
    ];
    let (_, numbers) = parse(&old.concat()).unwrap();
    assert_eq!(numbers.len(), FIELDS_BEFORE);
    msg[3] = 0x35;
    assert!(parse(&msg).is_none(), "an answer to something else");
  }
}
