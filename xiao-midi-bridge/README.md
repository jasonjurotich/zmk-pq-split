# XIAO MIDI bridge (BLE-MIDI keyboard -> USB MIDI on the Mac)

Standalone Zephyr firmware for a **Seeed XIAO nRF52840** (BLE or Sense). The ZMK
keyboard connects to this board over Bluetooth LE as one of its profiles
(profile 2), and the board shows up on the Mac as a plain USB MIDI device called
**"XIAO MIDI Bridge"** (class compliant, no driver).

Why: macOS forces a 15 ms BLE interval on direct BLE-MIDI (see the top-level
README). Here the XIAO is the BLE **central**, so it picks the interval:
**7.5 ms (interval 6, latency 0)** from the very first connection, and it rewrites
any later parameter request from the keyboard to the same values. USB adds about
1 ms. Expected total: about 1 to 9 ms, never the 15 ms Mac interval.

## What it does

- **USB**: our own minimal USB MIDI 1.0 class (`src/usb_midi1.c`) on Zephyr's new
  device stack: Audio Control + MIDIStreaming interfaces, one External IN jack ->
  Embedded OUT jack pair, one bulk IN endpoint, 4-byte USB-MIDI event packets.
  Zephyr 4.1 only has `usbd_midi2`, whose MIDI 1.0 alternate setting is an empty
  stub, so a host using MIDI 1.0 would see no ports. VID:PID = `1209:0001`
  (pid.codes test PID, fine for a private device).
- **BLE central**: scans for a connectable advertiser with the BLE-MIDI service
  UUID `03B80E5A-EDE8-4B33-A751-6CE34EC4C700` in its advertising data, connects at
  7.5 ms, pairs (Just Works) and bonds (keys kept in flash, survive power cycles
  and reflashing). Once bonded it only connects to that keyboard's address. It
  discovers characteristic `7772E5DB-3868-4112-A1A9-F2669D106BF3`, enables
  notifications, decodes BLE-MIDI (header, timestamps, running status, several
  messages per packet, SysEx) and sends every message to USB at once.
- **Reconnects forever** after any disconnect or failed setup (20 s deadline).
- **No stuck notes**: on BLE disconnect it sends Note Off for every note it saw
  start, then All Notes Off (CC 123) on all 16 channels.
- If USB is not configured by a host, MIDI is dropped silently.
- **Keyboard forgot the bridge** (you cleared profile 2 on the keyboard): the
  bridge sees "key missing", erases its old bond and pairs again by itself.

### Status LED

| LED | Meaning |
|---|---|
| blue blinking | scanning / connecting |
| purple (red+blue) blinking | connected, encrypting / pairing / discovering |
| solid blue | subscribed: MIDI flows to USB |
| 3 red blinks at boot | bonds erased (`CONFIG_BRIDGE_CLEAR_BONDS_ON_BOOT`) |

## Build (local, never in the cloud)

Workspace `~/Documents/zmk-workspace` (Zephyr 4.1 + SDK 0.16.9), board `xiao_ble`
(= `xiao_ble/nrf52840`; the Sense variant runs the same image). From a POSIX shell
(zsh), not Nushell:

```
W=~/Documents/zmk-workspace; R=~/Documents/RUSTDEV/zmk-ble-midi
cd $W && . .venv/bin/activate && export ZEPHYR_BASE=$W/zephyr ZEPHYR_SDK_INSTALL_DIR=$W/zephyr-sdk-0.16.9 ZEPHYR_TOOLCHAIN_VARIANT=zephyr

# Release: USB = MIDI only, no logs
west build -p -s $R/xiao-midi-bridge -d build/xiao-bridge -b xiao_ble -- -DZephyr_DIR=$W/zephyr/share/zephyr-package/cmake

# Logging variant: USB MIDI + a CDC-ACM serial port with logs (PID 1209:0002)
west build -p -s $R/xiao-midi-bridge -d build/xiao-bridge-log -b xiao_ble -- -DEXTRA_CONF_FILE=log.conf -DZephyr_DIR=$W/zephyr/share/zephyr-package/cmake
```

Output: `build/xiao-bridge/zephyr/zephyr.uf2` (or `build/xiao-bridge-log/...`).

The logging build prints connection events, pairing, the parameters the keyboard
asked for and the **interval actually in effect** (`params in effect: interval 6
(7.50 ms)`). Read it with any serial terminal on `/dev/cu.usbmodem*`
(`screen /dev/cu.usbmodemXXXX 115200`); logs start about 2 s after boot.

### UF2 / bootloader layout

The XIAO ships the Adafruit nRF52 UF2 bootloader with **SoftDevice S140 7.3.0**,
so the app starts at **0x27000** (Zephyr's `nrf52840_partition_uf2_sdv7.dtsi`,
used by the `xiao_ble` board). The UF2 family ID is **0xADA52840** (nRF52840).
Both were checked in the built file: every UF2 block has flags `0x2000` (family ID
present), family `0xada52840`, first target address `0x27000`; the vector table at
the start of `zephyr.bin` has the reset handler inside the app area. Bonds live in
the storage partition (0xEC000), which a UF2 app update does not touch.
Check on the board: the bootloader drive's `INFO_UF2.TXT` should say
`SoftDevice: S140 7.3.0`. (The nice!nano is different: S140 6.1.1, app at 0x26000.)

## Flash and pair (step by step)

1. Plug the XIAO into the Mac with a **data** USB-C cable. Double-tap its tiny
   reset button: a drive called `XIAO-SENSE` or `XIAO-BLE` mounts. Copy
   `build/xiao-bridge/zephyr/zephyr.uf2` onto it. It reboots by itself.
2. The LED blinks blue (scanning). On the Mac: **Audio MIDI Setup -> Window ->
   Show MIDI Studio**: a **"XIAO MIDI Bridge"** device is there.
3. On the keyboard: hold the **left inner thumb** (Bluetooth layer) and tap
   **E** -> profile 2. If profile 2 was ever paired with something else, keep
   holding the inner thumb and tap **R** (clear current profile) while on profile 2.
4. The keyboard advertises, the bridge connects and pairs by itself (no prompt):
   LED purple for a moment, then **solid blue**. Play: notes arrive on
   "XIAO MIDI Bridge" (check with `cargo run --release --manifest-path
   tools/midi-listen/Cargo.toml` from the repo root, or MIDI Monitor / the DAW).

### Everyday use: which host gets the MIDI

ZMK keeps the links of non-active profiles open. The keyboard module sends each
MIDI message to exactly ONE host (fixed 2026-11-21, `src/zmk_ble_midi.c`):

1. the **active profile's** host, if it is listening for MIDI;
2. otherwise **one** other connected host that is listening (normally this bridge).

So after pairing you can switch the keyboard back to **profile 0 (inner thumb + Q)**
for typing on the Mac while the bridge stays connected in the background and keeps
delivering MIDI (on profile 2 itself the keystrokes go to the bridge, which ignores
them). Notes never arrive twice. One consequence of rule 1: if the Mac on profile 0
is ALSO connected as a Bluetooth MIDI device (Audio MIDI Setup -> Bluetooth), the
MIDI goes there (15 ms) instead of through the bridge, so don't connect the Mac's
Bluetooth MIDI when using the bridge.
- The keyboard only advertises while its active profile is not connected. If the
  bridge link drops while profile 0 is connected to the Mac, the LED blinks blue;
  tap inner thumb + **E** once (the bridge reconnects within a second or two),
  then go back to **Q**.

### Re-pairing / forgetting the keyboard

- **Keyboard side cleared** (inner thumb + R on profile 2): nothing to do on the
  bridge. It notices the missing key, drops its bond and pairs again.
- **Bridge side** (e.g. to pair a different keyboard): the XIAO has no user
  button, so flash a build with bond clearing, let it boot once (3 red blinks),
  then flash the normal build again:

  ```
  west build -p -s $R/xiao-midi-bridge -d build/xiao-bridge -b xiao_ble -- -DCONFIG_BRIDGE_CLEAR_BONDS_ON_BOOT=y -DZephyr_DIR=$W/zephyr/share/zephyr-package/cmake
  ```

  (That image clears the bond at **every** boot, so do not leave it on.) Then clear
  profile 2 on the keyboard too (inner thumb + E, then R) and pair as above.

## Files

| File | Role |
|---|---|
| `src/main.c` | start LED, USB, BLE |
| `src/ble_central.c` | scan, connect at 7.5 ms, security, param forcing, reconnect |
| `src/bonds.c` | the one bond: lookup, clear-on-boot, pairing callbacks |
| `src/gatt_midi.c` | discover + subscribe MIDI I/O, decode notifications |
| `src/midi_out.c` | MIDI -> USB-MIDI packets (CIN), SysEx, stuck-note safety |
| `src/usb_midi1.c`, `src/usb_midi1_desc.c` | USB MIDI 1.0 class + descriptors |
| `src/usb_dev.c` | USB device setup (strings, configuration, VBUS) |
| `src/led.c` | RGB status LED |
| `prj.conf` / `log.conf` | release config / logging overlay |

BLE-MIDI decoding reuses `ble_midi_packet.c` from
`modules/lib/zephyr-ble-midi` (perarnia/zephyr-ble-midi, MIT), compiled in
directly; nothing else from that peripheral-side library is used.

## Not tested on hardware yet

Everything above compiles with zero warnings; nothing has been flashed. To check
on first use: macOS enumeration of the MIDI 1.0 descriptors, pairing with the
ZMK keyboard, the 7.5 ms interval being kept (use the logging build), background
link on profile 2 while typing on profile 0, and the auto re-pair path.

## Hardware result 2026-11-21: works

XIAO nRF52840 (bootloader UF2 0.6.1, drive XIAO-SENSE, SoftDevice S140 7.3.0):
enumerates on macOS as USB MIDI "XIAO MIDI Bridge" (CoreMIDI input listed),
paired with the keyboard on profile 2 (inner thumb + E), and notes arrive
(`tools/midi-listen`: `[XIAO MIDI Bridge] NOTE ON E4 (64) vel 127 ch 1`).
Note: right after flashing, the USB device can take a few seconds to appear.

### LED diagnostic codes (release build has no logs)
- Red blinks N times (x3), right after boot: USB setup step N failed (1 = string
  descriptors, 2 = configuration, 3 = class registration, 4 = code triple,
  5 = message callback, 6 = usbd_init, 7 = usbd_enable without VBUS detect).
- Red 8 (x3) about 3 s after boot: no VBUS event (USB power) seen.
- Red 9 (x3) about 3 s after boot: usbd_enable failed.
