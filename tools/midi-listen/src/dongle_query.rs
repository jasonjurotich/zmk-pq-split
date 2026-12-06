//! Send one SysEx request to the dongle's USB MIDI port and wait for the
//! first reply that `parse` accepts. Shared by `zmk-battery` and
//! `zmk-battery-log`.

use std::{sync::mpsc, time::Duration};

use midir::{Ignore, MidiInput, MidiOutput};

pub enum QueryError {
  /// No MIDI port whose name contains the wanted text (XIAO not on USB).
  NoPort,
  /// Port found, but no matching reply within the timeout.
  NoReply,
  Other(String),
}

pub fn query<T: Send + 'static>(
  wanted: &str,
  request: &[u8],
  parse: fn(&[u8]) -> Option<T>,
) -> Result<T, QueryError> {
  let other = |e: &dyn std::fmt::Display| QueryError::Other(e.to_string());
  let mut input = MidiInput::new("zmk-battery-in").map_err(|e| other(&e))?;
  input.ignore(Ignore::None); // midir drops SysEx unless told otherwise
  let output = MidiOutput::new("zmk-battery-out").map_err(|e| other(&e))?;
  let in_port = input
    .ports()
    .into_iter()
    .find(|p| input.port_name(p).is_ok_and(|n| n.contains(wanted)));
  let out_port = output
    .ports()
    .into_iter()
    .find(|p| output.port_name(p).is_ok_and(|n| n.contains(wanted)));
  let (Some(in_port), Some(out_port)) = (in_port, out_port) else {
    return Err(QueryError::NoPort);
  };
  let (tx, rx) = mpsc::channel();
  let _in_conn = input
    .connect(
      &in_port,
      "zmk-battery",
      move |_stamp, bytes, _| {
        if let Some(v) = parse(bytes) {
          let _ = tx.send(v);
        }
      },
      (),
    )
    .map_err(|e| other(&e))?;
  let mut out_conn = output
    .connect(&out_port, "zmk-battery")
    .map_err(|e| other(&e))?;
  out_conn.send(request).map_err(|e| other(&e))?;
  rx.recv_timeout(Duration::from_secs(2))
    .map_err(|_| QueryError::NoReply)
}
