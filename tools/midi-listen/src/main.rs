//! midi-listen: connect to every CoreMIDI input (USB, Bluetooth, network)
//! and print each message with its arrival time. Ctrl+C to stop.
//! Used to prove BLE-MIDI notes from the ZMK board actually reach macOS.

use std::{thread, time::Duration};

use midir::{MidiInput, MidiInputConnection};

const NOTE_NAMES: [&str; 12] = [
  "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
];

fn note_name(n: u8) -> String {
  format!("{}{}", NOTE_NAMES[(n % 12) as usize], (n / 12) as i32 - 1)
}

fn describe(bytes: &[u8]) -> String {
  match bytes {
    [s, n, v] if s & 0xF0 == 0x90 && *v > 0 => {
      format!(
        "NOTE ON  {:<4} ({n}) vel {v} ch {}",
        note_name(*n),
        (s & 0x0F) + 1
      )
    }
    [s, n, _] if s & 0xF0 == 0x80 || s & 0xF0 == 0x90 => {
      format!("note off {:<4} ({n}) ch {}", note_name(*n), (s & 0x0F) + 1)
    }
    other => format!("{other:02X?}"),
  }
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
  let probe = MidiInput::new("midi-listen-probe")?;
  let ports = probe.ports();
  if ports.is_empty() {
    println!("No MIDI inputs found.");
    return Ok(());
  }

  // Keep every connection alive for the life of the program.
  let mut conns: Vec<MidiInputConnection<String>> = Vec::new();
  for port in &ports {
    let name = probe.port_name(port)?;
    let input = MidiInput::new("midi-listen")?;
    match input.connect(
      port,
      "midi-listen-in",
      |_stamp, bytes, src: &mut String| {
        let now = jiff::ZonedDateTime::now().strftime("%H:%M:%S%.3f");
        println!("{now}  [{src}]  {}", describe(bytes));
      },
      name.clone(),
    ) {
      Ok(c) => {
        println!("listening: {name}");
        conns.push(c);
      }
      Err(e) => println!("could not open {name}: {e}"),
    }
  }

  println!("--- press keys (Ctrl+C to stop) ---");
  loop {
    thread::sleep(Duration::from_secs(60));
  }
}
