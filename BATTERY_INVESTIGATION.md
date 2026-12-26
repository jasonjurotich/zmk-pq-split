# Battery drain investigation (Corne halves, dongle mode)

Started 2026-11-27. **Read this whole file before touching batteries, sleep,
power or battery readings.** Every step taken, every test, every wrong
conclusion (and why it was wrong), and what is still open.

Hardware: Typeractive Corne Wireless PCBs (the owner soldered the socket
pins), genuine nice!nano v2 controllers (Typeractive), LiPo LITER 301230
110 mAh cells (red/black JST plug). The power switch on the PCB sits between
the battery and the board: switched OFF it disconnects the battery and the
battery does NOT charge. Option B = XIAO nRF52840 dongle on USB, both halves
are BLE peripherals (branch `dongle`, `DONGLE.md`).

## Current status (2026-11-28 ~12:00)

- **A leak exists on the board side of the power switch.** Asleep with the
  switch ON, the left half lost 7 % in ~52 min (roughly 8-9 mA). Asleep
  in deep sleep nothing runs, so firmware cannot draw that. Switched OFF,
  the right half lost ~2 % in ~60 min (within reading noise).
- Expected for a nice!nano v2 in deep sleep: ~20 uA (Typeractive's battery
  guide, kriscables FAQ). We see hundreds of times more.
- Both halves leak. Cause not found yet: nice!nano, PCB, or the owner's
  solder joints (sockets / switch / JST).
- **Owner's plan:** cheap nice!nano clones (SuperMini nRF52840, "Zunate" on
  Amazon MX, MX$192 each) arrive; on **Monday 2026-11-30** build ONE new
  half (new Typeractive PCB + new controller + Typeractive spring pins, NO
  solder; new controllers never go on the old PCBs) as the RIGHT half (changed
  from left 2026-11-28: the right is the worse half), keep the old left half, and run the sleep test side by side.
- Until then: switch the old halves OFF when not in use.

## How battery readings actually work (read before interpreting ANY number)

1. Each half measures its battery voltage (nRF VDDH) and turns it into a %
   with our LiPo curve (`patches/zmk-battery-curve.patch`). It smooths with
   an average (1/4 new sample) but takes a sample as-is when it is >150 mV off
   (USB plugged/unplugged).
2. A half samples every 60 s (`CONFIG_ZMK_BATTERY_REPORT_INTERVAL`).
3. **Stock ZMK STOPS sampling when the half is IDLE** (no key for 30 s,
   `CONFIG_ZMK_IDLE_TIMEOUT`), and in deep sleep. The reported % then stays
   FROZEN at the last value taken while typing, for hours, even while
   charging. This caused three wrong conclusions (below). Fixed by
   `patches/zmk-battery-report-while-idle.patch` (keeps sampling while idle,
   stops only in deep sleep). **Flashed to both halves 2026-11-28 11:58 (left)
   and 11:59 (right).** Log rows before that: a flat line while nobody typed
   means "frozen", not "no drain".
4. A half reports its level when it changes and when it (re)connects. The
   XIAO forgets levels when it restarts (shows "no reading yet").
5. **On USB the reading is meaningless: ~97-100 % whether the switch is ON
   or OFF** (it reads the USB/charger side, not the battery). Measured
   2026-11-28 12:04 with the idle fix: both halves charging, switch ON,
   reported 100 %. Real level = unplug, then read; after unplugging the
   voltage settles 30-50 mV lower in the first 30-60 min (several % at the
   top of the curve).
6. At the top of the curve 1 % = ~6 mV; in the middle (3.80-3.85 V) 1 % =
   ~2-4 mV. Small % changes are within noise.

## Tools

- `zmk-battery`: both halves' % via the XIAO (USB MIDI SysEx). Without the
  XIAO on USB (classic mode, branch `main`) it reads the left half's two
  battery services over Bluetooth (CoreBluetooth).
- `zmk-battery --diag` (XIAO firmware since 2026-11-28 11:47): per half:
  connected, connects since XIAO boot, last disconnect reason (0x08 = link
  timeout: the half slept, reset or lost power), time since last change,
  connection interval / latency / timeout.
- `zmk-battery-log`: appends ONE CSV row (battery + diag) to
  `~/Documents/zmk-workspace/battery-diag.csv`. Run every 5 min by launchd:
  `tools/launchd/com.jasonjurotich.zmk-battery-log.plist` (install commands
  inside; runs without any Claude session, catches up right after Mac sleep).
  Installation needs the owner to run the command (agent was not allowed to
  install a LaunchAgent).
  Since 2026-12-26 it also saves `keyboard-journal.csv` next to it, if the XIAO
  keeps a journal (our Rust firmware; ZMK does not answer): per connection the
  silence before, signal, time until keys work and time of the first key.
- Older logs: `~/Documents/zmk-workspace/battery-log.csv` (time,left,right;
  `0%` rows = not connected), `~/Documents/zmk-workspace/diag-log.txt`.

## Firmware facts verified (not guesses)

- Halves contain only stock ZMK/Zephyr code (list from
  `build/dongle-left/compile_commands.json`): kscan, split peripheral BLE,
  battery, sleep/activity, USB. Our patches touch only the battery % curve
  and (new) idle sampling. MIDI, scroll, HID patches are XIAO-only.
- VCC (P0.13) is held OFF: `corne5-config/dongle-halves.overlay` deletes the
  EXT_POWER node and hogs P0.13 low; `CONFIG_ZMK_EXT_POWER` not set. No
  display/RGB code is built. No logging in the halves (`CONFIG_LOG` off).
- Deep sleep after 20 min (`CONFIG_ZMK_IDLE_SLEEP_TIMEOUT=1200000`) calls
  `sys_poweroff()` (nRF System OFF). Only `/kscan` (stays armed as wake
  source) and the ADC have PM hooks. On the hardware the halves dropped off
  the XIAO and came back on a key press, as System OFF should.
- ZMK issue #3207 (fake sleep that hangs at high current, `pm_device_slots`
  gated on `CONFIG_PM`) does NOT apply: our Zephyr gates it on
  `CONFIG_PM_DEVICE` and `_pm_device_slots_list_start/_end` exist in
  `build/dongle-right/zephyr/zmk.elf`.
- Link to the XIAO, measured with `--diag` on 2026-11-28 11:47: interval
  7.50 ms, latency 30, timeout 4000 ms for both halves (the halves'
  `BT_PERIPHERAL_PREF_LATENCY=0` is not used: `BT_GAP_AUTO_UPDATE_CONN_PARAMS`
  is off on the halves; the XIAO sets `ZMK_SPLIT_BLE_PREF_LATENCY=30`).
  Latency does not delay key presses (a half sends at the next 7.5 ms event).

## Timeline and data

All % from `zmk-battery` / the logs. "asleep" = disconnected from the XIAO
after 20 min without keys.

### 2026-11-27 evening: original cells (stored ~1 year)

- 18:59 70/61 % -> 21:30 55/31 % (left/right), in use. Right ~3 % per 10 min.
- Halves reflashed during the evening: VCC off, sleep 20 min, faster
  smoothing. Drain rate did not change.
- ~21:25 right at 32 % "went crazy" (repeated/stuck keys). Right lost 41 -> 32 %
  in 20 min. Then switched off.
- 21:45 cells replaced by spares of the same model (owner: the spares were
  unused for a year, the old cells were connected the whole year).
  New cells read 55/45 % at 21:51.

### 2026-11-27 night: charging

- 22:00-04:48 log: left 51 % constant, right 97 % constant.
- WRONG conclusion at the time: "the left never charged". The left was idle,
  so its reading was frozen (see "How readings work" 3). In the morning both
  read 92/93 %, so both charged.

### 2026-11-28 morning: new cells, in use

| time | left | right | note |
|---|---|---|---|
| ~07:59 | 92 | 93 | unplugged |
| 08:04-08:19 | 90 | 90 | |
| 08:24 | 88 | 87 | |
| 08:34 | 85 | 84 | |
| 09:09 | 82 | 80 | |
| 09:09-09:24 | 82 | 80 | owner stopped typing: reading FROZEN (not "no drain") |

In use ~08:19-09:09: left 90 -> 82, right 90 -> 80 in 50 min.

### Test 1: deep sleep, both switches ON (09:2x-10:17)

- Halves fell asleep ~09:29 (disconnected). Woken by a key at 10:17.
- Left 82 -> 78 %, right 80 -> 70 % across the sleep. Readings stable for
  2 min after waking.
- Meaning: drain continues with the chip powered off.

### Test 2: right switch OFF vs left switch ON asleep (10:27-11:29)

| | before | after | change | state |
|---|---|---|---|---|
| left | 78 % | 71 % | -7 % in ~52 min | switch ON, asleep from ~10:37 |
| right | 70 % | 68 % | -2 % in ~60 min | switch OFF |

- Meaning: the battery holds its charge when disconnected; the drain is on
  the board side of the switch (nice!nano or PCB), with the chip off.
  ~7 % of 110 mAh in 52 min = roughly 8-9 mA.

### 2026-11-28 11:4x: charging again

- Orange charge LEDs on, both switches ON. Readings stayed 71/68 %: frozen
  because the halves were idle (reading 3), NOT "rising slowly", which was
  my wrong explanation at the time.

### Test 3: both halves untouched ~1 h, switches ON, unplugged (from 13:13)

- 13:13:56 baseline right after unplugging (idle-sampling firmware): left 96 %, right 96 %, both connected.
- Expected: live readings while awake (~20 min), then deep sleep (disconnected, % stays at the last value), then a key press wakes them and the real level shows.
- Caveat: the first 30-60 min after unplugging the voltage settles 30-50 mV lower (several % at the top of the curve) even with no load. Compare both halves, and judge the sleep part (after ~13:35) against the awake part.

Result (launchd log, battery-diag.csv; 0 % rows = asleep/disconnected, not a reading):

| phase | left | right |
|---|---|---|
| awake untouched 13:15-13:30 | 95 -> 93 | 96 -> 93 |
| asleep ~13:33-13:58 (~25 min) | 93 -> 90 | 93 -> 88 |
| awake 14:00-14:15 | 90 -> 87 | 88 -> 84 |
| asleep ~14:18-15:08 (~50 min) | 87 -> 83 | 84 -> 80 |
| awake (in use: stayed connected 70 min) 15:10-16:20 | 83 -> 78 | 80 -> 68 |

- Asleep: both halves still lose ~4 % per 50 min with the chip off (confirms Test 1/2: leak on the board side, both halves).
- Awake / in use: the RIGHT drains about twice as fast as the left (-12 % vs -5 % in 70 min). New data point; on the left half this rate is much closer to its sleep rate.
- 16:19 XIAO reflashed (Nov 28 layout); halves reconnected at once.

### 2026-11-28 evening (log, approx. mV from our curve table)

| phase | left | right |
|---|---|---|
| awake 15:10-17:25 (135 min) | 83 -> 71 | 80 -> 59 (~4020 -> 3866 mV) |
| asleep ~17:28-18:28 (~60 min) | 71 -> 66 | 59 -> 42 (~3866 -> 3808 mV) |
| awake 18:30-19:05 (35 min) | 66 -> 64 | 42 -> 33 (~3808 -> 3782 mV) |
| awake 19:05-20:15 (70 min) | 64 -> 57 | 33 -> 27 (~3782 -> 3758 mV) |

- This sleep the RIGHT lost 17 % vs the left 5 %; in Test 3 both lost the same while asleep. The right's leak is not constant (or got worse).
- The % slowing down below ~35 % is mostly the cell, not the drain: % is computed from VOLTAGE, and a LiPo's voltage falls fast near full, slowly in its flat middle (~3.85-3.70 V), then fast again near empty. The same current moves the % at different speeds in different parts of the curve. A % rate is only comparable between halves at similar levels, or between two runs at the same level.
- Owner did not charge the right at 27 % (20:15), to watch what happens.

### 2026-11-29: link check (typing errors on the right, "keyyyyyy")

- XIAO firmware now reports link RSSI (`zmk-battery --diag` shows `signal=`, log columns `L_rssi_dbm,R_rssi_dbm`; needs `CONFIG_BT_CTLR_CONN_RSSI=y` in `corne_dongle.conf`).
- 206 samples, 1-2 s apart: left median -65 dBm (worst -76), right median -61 dBm (worst -66). Signal was good on both; weak signal does not explain the errors.
- Right half: ~17 failed connects (reason 0x3E, "failed to establish") right after the XIAO was plugged in, and one drop at 16:34:34 at strong signal; then no drops 16:36-17:15. Left: 1 connect, no drops.
- Suspects: a USB 3 hub/adapter near the XIAO (2.4 GHz noise; owner suspected the adapter he used) or the old right half's hardware. The diag keeps only the LAST drop reason (a failed reconnect overwrites the first cause).

### 2026-11-30: BOTH halves replaced (owner decision, comparison test skipped)

New Typeractive PCBs, spring-pin sockets (no soldering), SuperMini nRF52840
(HW-954 V0.0.5, nice!nano bootloader 0.6.0, S140 6.1.1), same LITER 110 mAh
cells. The old halves are switched OFF and retired.

| half | new controller serial | firmware | old controller serial |
|---|---|---|---|
| left | BE0E7B66AAE8E06B | `build/dongle-left` (md5 d5d162b7...) | 9CF711CA0DD14202 |
| right | 62B8E72A15353F88 | `build/dongle-right` (md5 2a394f51...) | 359B86C98D41CE50 |

- Pinout check: the SuperMini has 13 holes per side, like the nice!nano. The top hole of each side (B+, B-, next to USB) has NO socket on the Typeractive PCB (empty circles). RAW goes on socket 1, and 009/106 on the last sockets (PCB "10/B6" and "B5/9"). Place it face down (labels up). The firmware uses rows 022, 024, 100, 011 and columns 031, 029, 002, 115, 113, 111 (plus 013 power cutoff and 015 LED, on the board itself).
- 07:4x XIAO: `dongle-settings-reset-xiao` then `dongle-central` (Nov 29 RSSI build). Both new halves paired by themselves: left 83 %, right 84 %, 1 connect each, no drops, signal -45/-59 dBm.
- Half firmware power settings (from `.config`, unchanged): idle 30 s, deep sleep after 20 min idle, TX 0 dBm, no display/RGB, battery sampled every 60 s (also while idle, our patch). The connection uses a 7.5 ms interval with latency 30, the ZMK default.
- What this test decides: the PCB, controller and sockets are new, so if the drain repeats, the cause is the cells or the firmware. Log: `battery-diag.csv` (launchd, every 5 min, first row with the new halves 07:48:40).

## Installing a controller (Typeractive Corne, verified 2026-11-30)

This holds for a genuine nice!nano v2 and for the SuperMini nRF52840 (HW-954
V0.0.5): both have the same 13 holes per side, in the same order. Verified
from the owner's photos of the PCB silkscreen, the old nice!nano and the
SuperMini.

- **Face DOWN** (the PCB says "PLACE MICROCONTROLLER FACE DOWN"): the side
  with the pin labels faces up, the USB-C points to the top of the PCB, and
  the RAW/GND/RST side sits on the PCB's RAW/GND/RST column.
- **Top hole of each side (B+ and B-, next to USB): NO pin.** The PCB has only
  an empty circle there (no socket). The battery does NOT use B+/B-: it comes
  from the PCB's JST connector through the power switch to RAW.
- **The other 12 holes per side go into the 12 sockets, one to one, down to
  the last hole (009 and 106).**
- The 3 holes in the middle of the controller (107, 102, 101) get no pin.

| hole (USB end first) | controller, RAW side | PCB socket | controller, other side | PCB socket |
|---|---|---|---|---|
| top | B+ | none (empty circle) | B- | none (empty circle) |
| 1 | RAW | RAW | 006 | D3/TX0 |
| 2 | GND | GND | 008 | D2/RX1 |
| 3 | RST | RST | GND | GND |
| 4 | VCC | VCC | GND | GND |
| 5 | 031 | A3/F4 | 017 | SDA/D1/2 |
| 6 | 029 | A2/F5 | 020 | SCL/D0/3 |
| 7 | 002 | A1/F6 | 022 | D4/4 |
| 8 | 115 | A0/F7 | 024 | C6/5 |
| 9 | 113 | 15/B1 | 100 | D7/6 |
| 10 | 111 | 14/B3 | 011 | E6/7 |
| 11 | 010 | 16/B2 | 104 | B4/8 |
| 12 (last, next to the nice!view header) | 009 | 10/B6 | 106 | B5/9 |

- Pins the firmware uses: rows 022, 024, 100, 011; columns 031, 029, 002,
  115, 113, 111; RAW, GND, RST, VCC. 006, 008, 017, 020, 010, 009, 104 and
  106 are unused without a display, but they still go into their sockets
  (they hold the board in place and keep the count right).
- Quick check before switching on: RST must sit on the PCB's RST socket, and
  the B+/B- holes over the empty circles. Then press every key once. One
  dead row or column = a pin not touching its spring.

## Wrong claims made during this investigation (do not repeat)

1. "The old cells are dead" (2026-11-27): not supported. The new cells
   drain at the same rate; the switch-OFF test shows cells hold charge.
2. "The left never charged overnight": the reading was frozen while idle.
3. "Idle but awake for 15 min, no drop": the reading was frozen while idle.
4. "Charging with the switch ON makes the % rise slowly": unverified guess;
   the reading was frozen while idle. Measured later: on USB it reads ~100 %
   (charger side) with the switch ON too.
5. "1 %/h is healthy": wrong. A healthy 110 mAh half loses ~0.2-0.3 %/h in
   use (~1 % per 4-hour day).
6. "The halves request latency 0 (7.5 ms wake-ups, ~1 mA)": wrong, measured
   latency 30.
7. Said the phone needs Bluetooth pairing: wrong, the XIAO plugs into the
   iPhone by USB-C.
8. Controller pins, 2026-11-30 (owner had the SuperMini on the PCB):
   - I said the SuperMini "runs the nice!nano build" and stopped there. I had
     only checked the firmware and bootloader, never the physical pins
     against the PCB socket.
   - I said it has "an extra pin" compared with a nice!nano. Wrong: both have
     13 holes per side.
   - I said "B+ and B- must be in the socket, the battery reaches the
     controller through them". Wrong: I mixed up B+ with RAW. The Typeractive
     PCB has NO socket under B+/B- (empty circles); the battery reaches the
     controller through RAW, by way of the PCB's JST connector and switch.
   - I told him to "line up RST with the 3rd socket" while also counting B+
     as a socket. Under that wrong count, 009/106 would hang off the end.
   - The truth, all in one place: see "Installing a controller" above. Before
     telling the owner where a pin goes, compare the controller's silkscreen
     with a photo of the PCB's silkscreen, label by label.

## Still to do

1. DONE 2026-11-28 12:04: launchd logger installed (first row 12:04:57);
   the old in-session loops (battery-log.csv, diag-log.txt) were stopped.
2. DONE 2026-11-28 11:58/11:59: both halves flashed with the idle-sampling
   fix (serials checked with `ioreg -p IOUSB -l -w0`, NOT system_profiler,
   which shows nothing on this macOS).
3. **Monday 2026-11-30, new RIGHT half** (new PCB + SuperMini + spring pins).
   Changed from LEFT on 2026-11-28 after Test 3: the right drains ~2x the left
   while awake, so it is the worse half; the old LEFT stays as the control.
   Move the right half's own battery onto the new board (same cell = if the
   drain stops, the cell is cleared too):
   - flash it with `build/dongle-right/zephyr/zmk.uf2` (the SuperMini runs the
     nice!nano v2 build and bootloader);
   - pairing: flash `build/dongle-settings-reset-xiao` to the XIAO and
     `build/settings-reset` to the old LEFT half, then their normal firmware
     again (both must forget the old pairing, or the left refuses to
     reconnect); the new right pairs by itself;
   - charge, then sleep test side by side: note %, ~1 h asleep, switches ON,
     wake, read. New right holds (0-1 %) and old left drops = old hardware.
     New right also drops ~7 %/h = keep looking at firmware (owner: "then it
     is on you").
   - SuperMini caveat: different charger chip; some batches reportedly draw
     more in sleep than a genuine nice!nano. The test shows it.
4. Optional, if the owner gets a multimeter (+ alligator clip leads; his
   probes are large): (a) battery unplugged, controller out: resistance
   between the socket's B+ and GND holes must be open (OL); (b) current: find
   the switch pad pair showing ~3.9 V with the switch OFF (volts first!),
   then mA across them; ~0.02 mA asleep is healthy. A 30-s-sleep test
   firmware can be built so this takes a minute. Owner: no cutting battery
   wires, no unsoldering.
5. Optional classic-mode comparison (branch `main`, left = central):
   `build/classic-{left,right}` built 2026-11-28 without USB logging; needs a
   settings reset of every board both ways. Skipped: the leak happens with
   the chip off, so the mode cannot explain it.
