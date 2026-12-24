# Dongle mode (branch `dongle`)

A Seeed **XIAO nRF52840** becomes the split **central** (the "brain"); **both**
Corne halves (nice!nano v2) become split **peripherals**. The keymap, combos,
layers 7/8/9 (`&midi`, `&midi_ctl`, `&chord`), the BT profiles and BLE-MIDI all
live on the dongle now. Status 2026-11-27: **works on hardware**: typing, mouse, MIDI over USB to the Mac
and to the iPhone (XIAO plugged into the phone's USB-C: USB keyboard + USB MIDI, no
pairing). Layout = Nov 28 v2 .vil.

**BATTERY DRAIN (2026-11-27/28): read `BATTERY_INVESTIGATION.md` first** (leak of ~8 mA with the
chip off, board side of the switch; stock ZMK freezes the reported % while a half is idle;
`zmk-battery --diag`, `zmk-battery-log` + launchd logger; Monday 2026-11-30 new-half test).

```
left half  --BLE split 7.5 ms-->                 --USB HID + USB MIDI--> Mac
                                  XIAO dongle
right half --BLE split 7.5 ms-->                 --BLE HID + BLE-MIDI--> iPhone/iPad/Mac
```

**Zephyr and Mbed TLS are our patched forks since 2026-12-24: read `ZEPHYR_FORKS.md` before `west update`.**

## Battery of the halves from the terminal (2026-11-24)

On USB the Mac sees a wired keyboard and shows no battery. Run **`zmk-battery`**
(installed with `cargo install --path tools/midi-listen --bin zmk-battery`):

```
Left half    85%
Right half   72%
```

The dongle answers a SysEx request on its "ZMK MIDI" USB MIDI port with the levels
it already fetches from both halves (`src/battery_sysex.c`,
`CONFIG_ZMK_USB_MIDI_BATTERY`, on by default in dongle builds). Left/right is
learned from the first key press of each half and saved, so after a fresh
pairing press one key on each half once. A half that is switched off shows
"(not connected; last known value)". The halves report every 60 s and only on
battery (on their own USB charger they read ~100%).

## Dongle: USB HID never drops a report (2026-11-27)

`patches/zmk-usb-hid-no-drop.patch` (apply to `zmk/` with `git apply`): upstream ZMK
threw a key report away when the USB endpoint stayed busy past 30 ms, so the M6/M7
macros lost letters; now the report is retried (up to ~1 s). Dongle-only effect
(the halves have no USB HID).

## Dongle: a missing half always comes back (2026-12-14)

`patches/zmk-split-reconnect-watchdog.patch` (apply to `zmk/` after `zmk-pqlink.patch`;
XIAO only). Symptom: after moving the XIAO between iPhone and Mac, every few swaps
one half (mostly the right one, weaker signal) stayed dead until the next replug.
The battery log showed why: the half's first connect failed with 0x3E (failed to
establish, normal radio noise) and the XIAO never tried again. Stock ZMK sets
`is_scanning = true` BEFORE `bt_le_scan_start`; one failed start left the flag stuck,
so it never scanned for that half again. Fix: the flag is set only on success, plus a
1 s watchdog: while a half is missing it forces a scan restart every 3 s, cancels a
connect stuck over 5 s, and drops a half connected 10 s without a keyed pqlink.
Tested the same day: 0x3E twice in 4 Mac starts, the half came back ~1 s later both times.

## Halves: power (2026-11-27)

Both halves are built with `corne5-config/dongle-halves.conf` + `dongle-halves.overlay`
(see build commands): VCC pin (P0.13) held OFF from boot (no RGB/OLED on this board,
ext-power node removed), and deep sleep after 20 min without a key (any key wakes;
reconnect ~1-2 s). Measured before this change: ~15 %/h on battery (6 h per charge),
firmware otherwise stock (no logging/serial, kscan interrupts, split latency 30 set by
the dongle). If the drain stays that high, the year-old LiPos are the suspect.
Charging needs the power switch ON. A battery log runs into
`~/Documents/zmk-workspace/battery-log.csv` when started (zmk-battery every 5 min).

## Layout source

Same keymap files as `main` (`corne5-config/`): Unicorne `unicorne_28_nov_2026_v2.vil`,
BT layer = layer 10 on the left thumb at pos 36. A layout change = rebuild and
reflash ONLY the dongle (the keymap runs there); the halves only need a reflash
when their own firmware (kscan, battery, sleep) changes.

## Why (battery)

On `main` the left half is the central: it keeps the host link(s) **and** the
split link, advertises to hosts, runs the keymap, and we pin the host link to
7.5 ms with peripheral latency 0 (for MIDI). That is the half that drains.

In dongle mode each half keeps exactly one link, to the dongle, at 7.5 ms with
ZMK's split peripheral latency 30 (an idle half may skip up to 30 connection
events and still sends a key at the next event). Both halves now behave like
the old right half, which already lasted far longer. The dongle sits on USB
power (the XIAO also has a LiPo charger if you ever run it on a battery).

Latency, honestly:
- **Mac over USB** (the reason for the dongle): key -> dongle 0-7.5 ms, then
  USB MIDI 1 ms frames. Typical ~5 ms, worst ~10 ms, versus macOS's forced
  15 ms interval over direct BLE (see README "LATENCY FINDINGS").
- **iPhone over BLE-MIDI**: there are now two BLE hops (half -> dongle at 7.5 ms,
  dongle -> iPhone at 7.5 ms). Left-half keys get ~3.75 ms slower on average
  than on `main` (right-half keys are unchanged: they were already two hops).
  If the iPhone is the main target, `main` firmware is slightly faster.

## Files

| File | What |
|---|---|
| `corne5-config/boards/shields/corne_dongle/Kconfig.shield` | shield `corne_dongle` |
| `corne5-config/boards/shields/corne_dongle/Kconfig.defconfig` | name "ZMK MIDI", `ZMK_SPLIT=y`, `ZMK_SPLIT_ROLE_CENTRAL=y`, 2 peripherals, `BT_MAX_CONN/PAIRED=7` (= 2 halves + 5 host profiles), halves' battery fetching, `ZMK_USB_MIDI=y` |
| `corne5-config/boards/shields/corne_dongle/corne_dongle.overlay` | mock kscan (no keys) + the corne matrix transforms and physical layouts, same node names as `corne.dtsi`, so positions 0-41 match |
| `src/usb_midi.c`, `src/usb_midi.h` | USB-MIDI 1.0 class (see below) |
| `src/zmk_ble_midi.c` | send path: USB MIDI when USB is the selected output, else BLE-MIDI; per-connection BLE-MIDI readiness |
| `Kconfig`, `CMakeLists.txt` | `CONFIG_ZMK_USB_MIDI`, `CONFIG_ZMK_USB_MIDI_QUEUE_SIZE` |

**No layout duplication:** there is no `corne_dongle.keymap`. ZMK's keymap search
tries `<shield>` and then the shield name minus its last `_part`, in `ZMK_CONFIG`
first, so `corne_dongle` picks up `corne5-config/corne.keymap` (and with it
`layers.dtsi`, `macros.dtsi`, `combos.dtsi`, `private-macros.dtsi`) and
`corne.conf`, exactly like `corne_left`/`corne_right` do. The thumb-mirroring
fixes in layers/combos are therefore shared unchanged. The two Kconfig warnings
about `ZMK_KSCAN_DEBOUNCE_*` in the dongle build are expected: the dongle has no
GPIO kscan; the 1 ms debounce still applies on the halves, which scan the keys.

## How the roles are set

- **Dongle:** `corne_dongle` shield `Kconfig.defconfig` -> `ZMK_SPLIT_ROLE_CENTRAL=y`,
  `ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS=2`.
- **Left half:** the stock `corne_left` defconfig makes it central; the build
  overrides it with `-DCONFIG_ZMK_SPLIT=y -DCONFIG_ZMK_SPLIT_ROLE_CENTRAL=n`
  (the method in ZMK's docs, `docs/docs/hardware-integration/dongle.mdx`).
- **Right half:** already a peripheral; built as before.
- **Both halves:** `-DCONFIG_ZMK_BLE_MIDI=n` (MIDI is sent by the central only;
  behaviors run where the keymap runs). A peripheral cannot have `ZMK_USB`
  either, so `ZMK_USB_MIDI` is off there automatically.

## Build (workspace `~/Documents/zmk-workspace`, outside RUSTDEV)

```
W=~/Documents/zmk-workspace; R=<this repo checkout>
cd $W && . .venv/bin/activate
export ZEPHYR_BASE=$W/zephyr ZEPHYR_SDK_INSTALL_DIR=$W/zephyr-sdk-0.16.9 ZEPHYR_TOOLCHAIN_VARIANT=zephyr
COMMON="-DZMK_CONFIG=$R/corne5-config -DZMK_EXTRA_MODULES=$R;$W/modules/lib/zephyr-ble-midi -DZephyr_DIR=$W/zephyr/share/zephyr-package/cmake"

# dongle (XIAO nRF52840)
nice -n 19 west build -p -s zmk/app -d build/dongle-central -b xiao_ble//zmk -- -DSHIELD=corne_dongle $COMMON
# left half (nice!nano v2), peripheral, no MIDI
nice -n 19 west build -p -s zmk/app -d build/dongle-left -b nice_nano@2.0.0//zmk -- -DSHIELD=corne_left $COMMON -DCONFIG_ZMK_SPLIT=y -DCONFIG_ZMK_SPLIT_ROLE_CENTRAL=n -DCONFIG_ZMK_BLE_MIDI=n -DEXTRA_CONF_FILE=$R/corne5-config/dongle-halves.conf -DEXTRA_DTC_OVERLAY_FILE=$R/corne5-config/dongle-halves.overlay
# right half (nice!nano v2), peripheral, no MIDI
nice -n 19 west build -p -s zmk/app -d build/dongle-right -b nice_nano@2.0.0//zmk -- -DSHIELD=corne_right $COMMON -DCONFIG_ZMK_BLE_MIDI=n -DEXTRA_CONF_FILE=$R/corne5-config/dongle-halves.conf -DEXTRA_DTC_OVERLAY_FILE=$R/corne5-config/dongle-halves.overlay
# settings reset for the XIAO (the nice!nano one is build/settings-reset)
nice -n 19 west build -p -s zmk/app -d build/dongle-settings-reset-xiao -b xiao_ble//zmk -- -DSHIELD=settings_reset -DZephyr_DIR=$W/zephyr/share/zephyr-package/cmake
```

(Quote the `ZMK_EXTRA_MODULES` value if your shell splits on `;`.) Outputs:
`build/dongle-{central,left,right}/zephyr/zmk.uf2`,
`build/dongle-settings-reset-xiao/zephyr/zmk.uf2`.
Add `-S zmk-usb-logging` to the dongle build to watch its log over USB serial.

Flashing: double-tap reset, copy the `zmk.uf2` onto the drive that mounts
(`NICENANO` for the halves; the XIAO's Adafruit bootloader drive, usually
`XIAO-SENSE`).

## Switch-over: main -> dongle (once)

The halves' flash holds bonds to each other (and the left half's host bonds);
flashing new firmware does not clear them. Clear everything once:

1. **Left half:** flash `build/settings-reset/zephyr/zmk.uf2` (nice!nano), let it
   boot ~5 s.
2. **Right half:** same file, same wait.
3. **XIAO:** flash `build/dongle-settings-reset-xiao/zephyr/zmk.uf2`, wait ~5 s.
4. Flash `dongle-left` to the left half, `dongle-right` to the right half,
   `dongle-central` to the XIAO.
5. Power the dongle, then both halves (switches on). The dongle scans and bonds
   the first two split peripherals it sees, so keep any OTHER ZMK split half
   switched off during this step.
6. Hosts: the old "ZMK MIDI" pairing belonged to the left half and is now dead.
   - Mac: System Settings -> Bluetooth -> "ZMK MIDI" -> Forget. Plug the dongle in
     by USB (keyboard + "ZMK MIDI" USB MIDI port) and/or re-pair over BLE on
     profile 0 (hold left inner thumb, **Q**).
   - iPhone/iPad: Settings -> Bluetooth -> forget "ZMK MIDI"; select profile 1
     (hold left inner thumb, **W**), pair, then reconnect BLE-MIDI from the app
     (GarageBand: Settings -> Advanced -> Bluetooth MIDI Devices).

## Switch-back: dongle -> main

1. On `main`, rebuild `corne_left` / `corne_right` as in README.md (left = central
   with MIDI, right = `-DCONFIG_ZMK_BLE_MIDI=n`).
2. Flash `build/settings-reset/zephyr/zmk.uf2` to the left half, then the right
   half (wait ~5 s each).
3. Flash the main `corne_left` uf2 to the left, `corne_right` to the right.
   Power both; they bond to each other.
4. Hosts: forget "ZMK MIDI" (it was the dongle's identity) and re-pair the
   left half on profiles 0/1 as before. The XIAO can simply stay unplugged;
   flash it with its settings_reset if you want its bonds gone.

## BT profiles and outputs in dongle mode

- The **dongle** holds the 5 host profiles now (same BT layer keys: Q/W/E select
  0/1/2, R clear, T clear all, A = output BLE, S = output USB). Every Mac/iPhone
  pairing must be done once on the dongle.
- When the dongle is plugged into a computer, ZMK prefers USB: keys go over USB
  HID **and** MIDI goes over USB MIDI. To play the iPhone over BLE-MIDI while
  the dongle is on USB, press **A** on the BT layer (output BLE). On a USB
  charger/power bank (no USB host) ZMK falls back to BLE by itself.
- The halves have no host profiles; their BT keys do nothing locally (the keymap
  runs on the dongle).

## USB MIDI: what was done

Implemented, behind `CONFIG_ZMK_USB_MIDI` (default n; the dongle shield turns it
on). No ZMK core changes. ZMK PR #2338 (still open) needed core changes only for
its own event/behavior/endpoint plumbing; the USB class itself is self-contained
because Zephyr's legacy USB stack collects classes from linker sections. Our
module adds one Audio Control + one MIDI Streaming interface (USB-MIDI 1.0,
spec Appendix B jack layout, plus an IAD because ZMK builds a composite device)
next to ZMK's HID (and the XIAO's CDC ACM). Fixed vs. the PR: endpoint addresses
are read back after Zephyr assigns them (the PR hardcoded 0x81, which is HID's),
and the AC header's `baInterfaceNr` is renumbered with the interfaces.

Send path (`zmk_ble_midi_send3_timed`): if ZMK's selected endpoint is USB and
the host has configured the device -> USB MIDI (4-byte event packets, queued, up
to 16 per 64-byte bulk transfer, so a 16-message chord change goes in one USB
frame); otherwise BLE-MIDI. Host -> device MIDI on USB is read and ignored.

Also fixed for split builds: the zephyr-ble-midi library keeps one global
"ready" state for all connections, so a split half disconnecting made MIDI stop
until the host re-subscribed. Readiness is now computed per connection: any
host link (we are the BLE peripheral) subscribed to the MIDI characteristic.
This also affects `main`'s left-central build if merged there.

The descriptor chain in the built image was checked (walked byte by byte from
the `usb_descriptor` section: CDC ACM, HID, then IAD + MIDI, MS `wTotalLength`
65). The USB-MIDI timing log (`ZMK_BLE_MIDI_TIMING_LOG`) only covers BLE.

## Untested on hardware (all of it)

- Dongle pairing with both halves; the left half really staying a peripheral.
- macOS enumerating the USB MIDI port (Audio MIDI Setup -> MIDI Studio should
  show "ZMK MIDI"), notes arriving, chords not dropping notes.
- BLE-MIDI to the iPhone through the dongle, incl. after a half
  disconnects/reconnects (the readiness fix).
- Battery gain on the halves (measure: days per charge, left vs. `main`).
- Halves still have `CONFIG_ZMK_SLEEP=n` (from `corne.conf`); enabling sleep on
  the halves only would save more, at the cost of the waking key press.

## Hardware result 2026-11-21: works

Switch-over done on the real boards (XIAO nRF52840 #2 as central, both nice!nano
halves as peripherals, each after a settings_reset):
- The XIAO enumerates on macOS as "ZMK MIDI": USB keyboard (typing from both halves
  works) + USB MIDI input listed by CoreMIDI.
- Notes from BOTH halves arrive over USB MIDI (`tools/midi-listen`): left E4/F4
  (64/65), right E5/F5 (76/77), one message per press.
- Watcher gotcha: in zsh, `ls -d /Volumes/NICENANO /Volumes/XIAO*` FAILS as a whole
  when no XIAO volume exists (nomatch), so the NICENANO drive is never seen. Use
  `ls /Volumes | grep -qx NICENANO` instead.
