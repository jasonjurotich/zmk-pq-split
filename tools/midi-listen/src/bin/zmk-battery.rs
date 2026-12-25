//! zmk-battery: print the battery of both Corne halves while the XIAO dongle
//! is plugged into this Mac by USB (dongle mode).
//!
//! Over USB the Mac sees a wired keyboard and shows no battery, so we ask the
//! dongle on its USB MIDI port ("ZMK MIDI", or
//! "Corne MIDI" with the Rust firmware): request `F0 7D 5A 01 F7`, reply
//! `F0 7D 5A 02 N {side conn level}xN F7` (firmware: src/battery_sysex.c).
//! Usage: `zmk-battery` (any part of the MIDI port name: `zmk-battery <name>`).
//! `zmk-battery --diag`: link diagnostics per half (connects, last drop
//! reason, connection interval/latency), see src/diag.rs.

use std::{sync::mpsc, time::Duration};

#[path = "../bt_battery.rs"]
mod bt_battery;
#[path = "../diag.rs"]
mod diag;

use midir::{Ignore, MidiInput, MidiOutput};

const REQUEST: [u8; 5] = [0xF0, 0x7D, 0x5A, 0x01, 0xF7];
const REPLY_HEAD: [u8; 4] = [0xF0, 0x7D, 0x5A, 0x02];
const LEVEL_UNKNOWN: u8 = 0x7F;

struct Half {
  side: u8,
  connected: bool,
  level: u8,
}

fn parse(msg: &[u8]) -> Option<Vec<Half>> {
  let body = msg.strip_prefix(&REPLY_HEAD)?.strip_suffix(&[0xF7])?;
  let (&count, rest) = body.split_first()?;
  if rest.len() != count as usize * 3 {
    return None;
  }
  Some(
    rest
      .as_chunks::<3>()
      .0
      .iter()
      .map(|&[side, conn, level]| Half {
        side,
        connected: conn == 1,
        level,
      })
      .collect(),
  )
}

fn label(side: u8, slot: usize) -> String {
  match side {
    1 => "Left half ".to_string(),
    2 => "Right half".to_string(),
    _ => format!("Half #{}    ", slot + 1),
  }
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
  let args: Vec<String> = std::env::args().skip(1).collect();
  let diag_mode = args.iter().any(|a| a == "--diag");
  // The Rust firmware calls its port "Corne MIDI" and answers the same.
  let wanted: Vec<&str> = match args.iter().find(|a| !a.starts_with("--")) {
    Some(name) => vec![name],
    None => vec!["ZMK MIDI", "Corne MIDI"],
  };
  let is_wanted = |name: String| wanted.iter().any(|w| name.contains(w));

  let mut input = MidiInput::new("zmk-battery-in")?;
  input.ignore(Ignore::None); // midir drops SysEx unless told otherwise
  let output = MidiOutput::new("zmk-battery-out")?;

  let in_port = input
    .ports()
    .into_iter()
    .find(|p| input.port_name(p).is_ok_and(is_wanted));
  let out_port = output
    .ports()
    .into_iter()
    .find(|p| output.port_name(p).is_ok_and(is_wanted));
  let (Some(in_port), Some(out_port)) = (in_port, out_port) else {
    // No dongle on USB: classic mode (left half = central over Bluetooth).
    return classic_mode(wanted[0]);
  };

  if diag_mode {
    return run_diag(input, output, &in_port, &out_port);
  }

  let (tx, rx) = mpsc::channel();
  let _in_conn = input.connect(
    &in_port,
    "zmk-battery",
    move |_stamp, bytes, _| {
      if let Some(halves) = parse(bytes) {
        let _ = tx.send(halves);
      }
    },
    (),
  )?;
  let mut out_conn = output.connect(&out_port, "zmk-battery")?;
  out_conn.send(&REQUEST)?;

  let Ok(mut halves) = rx.recv_timeout(Duration::from_secs(2)) else {
    eprintln!("The dongle did not answer (firmware without the battery request?).");
    std::process::exit(1);
  };

  // Left first, then right, then any not yet identified.
  let mut rows: Vec<(usize, Half)> = halves.drain(..).enumerate().collect();
  rows.sort_by_key(|(slot, h)| (if h.side == 0 { 3 } else { h.side }, *slot));
  let mut any_unknown_side = false;
  for (slot, h) in &rows {
    any_unknown_side |= h.side == 0;
    let level = if h.level == LEVEL_UNKNOWN {
      "no reading yet".to_string()
    } else {
      format!("{:>3}%", h.level)
    };
    let state = match (h.connected, h.level == LEVEL_UNKNOWN) {
      (true, _) => "",
      (false, true) => "  (not connected)",
      (false, false) => "  (not connected; last known value)",
    };
    println!("{}  {level}{state}", label(h.side, *slot));
  }
  if any_unknown_side {
    println!("(press any key on each half once so the dongle learns which is left/right)");
  }
  Ok(())
}

/// Classic mode (branch `main`): no XIAO on USB, the left half is connected
/// to this Mac by Bluetooth. Read its two battery services directly.
/// Same output lines as dongle mode, so battery-log scripts keep working.
fn classic_mode(wanted: &str) -> Result<(), Box<dyn std::error::Error>> {
  let levels = match bt_battery::read(wanted) {
    Ok(l) => l,
    Err(msg) => {
      eprintln!("No \"{wanted}\" MIDI port (XIAO dongle not on USB), and Bluetooth: {msg}");
      std::process::exit(1);
    }
  };
  let mut rows: Vec<_> = levels.iter().collect();
  rows.sort_by_key(|l| l.is_peripheral);
  for l in rows {
    let side = if l.is_peripheral {
      "Right half"
    } else {
      "Left half "
    };
    let level = l
      .level
      .map_or("no reading yet".to_string(), |v| format!("{v:>3}%"));
    println!("{side}  {level}  (Bluetooth, classic mode)");
  }
  Ok(())
}

/// `--diag`: ask the dongle for each half's link diagnostics.
fn run_diag(
  input: MidiInput,
  output: MidiOutput,
  in_port: &midir::MidiInputPort,
  out_port: &midir::MidiOutputPort,
) -> Result<(), Box<dyn std::error::Error>> {
  let (tx, rx) = mpsc::channel();
  let _in_conn = input.connect(
    in_port,
    "zmk-battery-diag",
    move |_stamp, bytes, _| {
      if let Some(d) = diag::parse(bytes) {
        let _ = tx.send(d);
      }
    },
    (),
  )?;
  let mut out_conn = output.connect(out_port, "zmk-battery-diag")?;
  out_conn.send(&diag::REQUEST)?;
  let Ok(d) = rx.recv_timeout(Duration::from_secs(2)) else {
    eprintln!("The dongle did not answer the diagnostics request (older XIAO firmware?).");
    std::process::exit(1);
  };
  diag::print(&d);
  Ok(())
}
