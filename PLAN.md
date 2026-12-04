# Plan and design notes

## Building blocks that already exist

- **perarnia/zephyr-ble-midi** (MIT, last push 2026-04-08): full BLE-MIDI service
  as a Zephyr module, including packet encoding, running status, timestamps and sysex.
  It requests a 7.5 ms connection interval. API in `ble_midi/include/ble_midi/ble_midi.h`.
  - ZMK uses **upstream Zephyr, not nRF Connect SDK**, so use
    `CONFIG_BLE_MIDI_TX_MODE_SINGLE_MSG` (default). The `CONN_EVENT` mode needs NCS.
  - Its TODO mentions macOS reconnect quirks ("remove device from Audio MIDI Setup
    made it possible to connect again"). Expect the same.
- **ZMK modules**: behaviors and extra code can live out of tree (`zephyr/module.yml`)
  and be pulled in via `west.yml`. No full ZMK fork needed for the behavior.

## What ZMK does today (read from zmkfirmware/zmk main, 2026-11-21)

- `app/src/ble.c`: advertising data `zmk_ble_ad[]` = appearance + flags + HID
  16-bit UUID, name forced into the AD; **scan response is `NULL, 0`**.
- `app/Kconfig`: `BT_PERIPHERAL_PREF_MIN_INT=6` (7.5 ms), `MAX_INT=12` (15 ms).
  This is already the right range for MIDI.

## Design

1. Module `zmk-ble-midi`:
   - pulls in `zephyr-ble-midi` (as a west project or vendored, MIT);
   - behavior `&midi_note NOTE` (`zmk,behavior-midi-note`): press → Note On
     (velocity 100), release → Note Off, channel from Kconfig;
   - later: `&midi_cc`, octave shift, velocity layers, channel switching.
2. **Discovery problem**: Audio MIDI Setup lists devices that *advertise* the
   BLE-MIDI 128-bit service UUID `03B80E5A-EDE8-4B33-A751-6CE34EC4C700`. A 128-bit
   UUID takes 18 bytes and will not fit in the 31-byte AD next to the name +
   HID UUID. Options, in order of preference:
   a. First test without changing advertising: pair as a keyboard, then see whether
      Audio MIDI Setup finds the MIDI service on the existing connection.
   b. Small ZMK patch: pass a scan response with the MIDI UUID in
      `bt_le_adv_start(...)` (ble.c). This is a tiny fork (`jjir` branch); try
      to upstream it as a Kconfig option.
   c. Test-only: a firmware build that advertises MIDI instead of HID.
3. Split boards: behaviors run on the central, so notes from the peripheral half
   go peripheral → central → Mac (+ one more BLE hop, a few ms). The one-key test
   skips this on purpose.
4. Characteristic `7772E5DB-3868-4112-A1A9-F2669D106BF3`: read (empty) /
   write-without-response / notify. The host must subscribe (CCC) before notes flow.

## One-key test

- Board: whichever nice!nano still boots, **standalone shield** (no split roles).
- Key: reuse the old Corne-left matrix for one switch, or simpler: a
  `zmk,kscan-gpio-direct` key on one free pin, triggered by shorting it to GND
  with tweezers.
- Keymap: `&midi_note 60` (C4) on that key. A second build adds a test macro that
  fires a fast burst of notes so you can hear timing jitter.
- Debug: USB logging (`CONFIG_ZMK_USB_LOGGING`), `log-mac.sh`-style capture.
- Flash: double-tap reset, drag `zmk.uf2` to `NICENANO` in Finder (`cp` gave
  I/O errors last time).

Pass/fail:
- macOS shows it under MIDI Studio → Bluetooth and connects.
- MIDI Monitor shows Note On/Off with sane timestamps.
- Feel: no obvious lag next to the QMK Sweep over USB; burst sounds even.

## Open questions

- Does macOS keep a HID and a MIDI GATT client on the same LE link without
  dropping one? (Unknown; first thing the test answers.)
- Which interval does macOS actually grant? Log `le_param_updated` in firmware.
- Battery cost of 7.5 ms intervals while idle (ZMK may relax the interval when idle).
- Does pairing/bonding (`pairing.conf` in the lib) interact badly with ZMK's
  profile/bond management?
