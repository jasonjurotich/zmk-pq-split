# zmk-ble-midi

> Public copy: [jasonjurotich/zmk-pq-split](https://github.com/jasonjurotich/zmk-pq-split)
> (MIT, synced from the private repo every 5 min by `tools/pubsync`). What it adds to ZMK:
> **post-quantum encryption of the split link** (hybrid ML-KEM-768 + X25519,
> AES-256-GCM; see [`PQLINK.md`](PQLINK.md)), BLE-MIDI and USB-MIDI, and a
> XIAO dongle option (branch `dongle`). Not audited: use at your own risk.

Goal: wireless MIDI from a ZMK keyboard over **Bluetooth LE MIDI** (the standard
macOS/iOS/Windows "Bluetooth MIDI"), not USB MIDI. Status (2026-11-21): **works**
end to end on a nice!nano; macOS forces 15 ms, **iOS holds 7.5 ms (sub-10 ms works on iPhone)**.

QMK already does MIDI perfectly over USB on the Ferris Sweep
(`ferris-sweep-sparkfun-pm2040`). This repo is only about the wireless dream.

**BATTERY DRAIN (2026-11-27/28): read [`BATTERY_INVESTIGATION.md`](BATTERY_INVESTIGATION.md) before
anything about batteries, sleep, power or battery readings.** A ~8 mA leak with the chip
powered off was found on the board side of the switch; stock ZMK freezes the reported %
while a half is idle (patch `zmk-battery-report-while-idle.patch`).

## TODO LATER (open items, newest first)

- **Measure the pqlink stack on the board (added 2026-12-13).** ml-kem 0.3.8
  needs about twice the stack of 0.3.4 for the handshake (Mac test: 20 -> 40 KB,
  `probe_handshake_stack` in `pqlink/src/tests.rs`). The old board measurement
  was 38 KB of 48 KB, so `ZMK_PQLINK_STACK_SIZE` was raised to 96 KB without a
  board measurement and flashed straight to the keyboard (owner had no time for
  the test pair). It works: the handshake ran on every replug. Still to do, only
  to know the real number (and maybe trim the 96 KB): build the test pair
  (spare XIAO + bare nice!nano) as in PQLINK.md "Test pair" (THREAD_ANALYZER,
  USB logging, TEST_ISOLATED), reconnect a few times, read the `pqlink` thread's
  stack use from the log, then set the size to that + 25 % and update
  PQLINK.md's table. Nothing is broken; this is optional.
- **Optional: faster quick swaps (2026-12-13, owner said leave it).** After a
  XIAO replug, keys work in 4-5 s (was 10-20 s before the latency fix in
  PQLINK.md). Part of what is left is the 4 s split supervision timeout: on a
  fast swap a half only notices the XIAO is gone after it. Lowering
  `ZMK_SPLIT_BLE_PREF_TIMEOUT` (400 = 4 s) to 100-200 would save 2-3 s but
  drops the link more easily on short radio glitches.

## TWO FIRMWARE OPTIONS — both kept, never merge them

- **Option A = branch `main`**: left half is the central, talks Bluetooth to each host.
- **Option B = branch `dongle`** (`DONGLE.md`, worktree `~/Documents/zmk-workspace/wt-dongle`):
  XIAO #2 is the central on USB, both halves are peripherals. In use since 2026-11-24.
  Battery of the halves from the terminal: `zmk-battery` (B: via the XIAO over USB MIDI;
  A: with no XIAO on USB it reads both battery services of the left half over Bluetooth).

**FLASHED 2026-11-24 (option B):** XIAO #2 = `dongle-central`, left = `dongle-left`,
right = `dongle-right`, each after a settings_reset; layout = Nov 24 .vil.
**WORKS ON HARDWARE 2026-11-27** (case + keys in): typing, mouse layer, MIDI to the
Mac AND the iPhone by plugging the XIAO into the device over USB (no pairing: the halves
are bonded to the XIAO, the host just sees a USB keyboard + USB MIDI). XIAO reflashed
2026-11-27 with the Nov 27 layout (layout changes = reflash the XIAO only). First use: switch both halves on with the XIAO
on USB (they bond by themselves), press a key on each half, then run `zmk-battery`.
The "STATE WHEN PARKED" table below describes option A as of 2026-11-21.

Layout/keymap commits go to BOTH branches (cherry-pick). Switching = settings_reset + flash.

**Since 2026-12-24 Zephyr and Mbed TLS are our patched forks: read [`ZEPHYR_FORKS.md`](ZEPHYR_FORKS.md)
before `west update`.** The serials in the next table are the OLD controllers; since 2026-11-30
they are left `BE0E7B66AAE8E06B`, right `62B8E72A15353F88`.

## STATE WHEN PARKED (2026-11-21) — read this first when resuming

Everything below was built AND tested on the real boards. Boards are switched off,
waiting for a case.

| Board | USB serial / ID | Firmware on it now | Role |
|---|---|---|---|
| nice!nano v2, left half | `9CF711CA0DD14202` | `main` corne_left (`build/c5-left`) | split central + BLE-MIDI |
| nice!nano v2, right half | `359B86C98D41CE50` | `main` corne_right (`build/c5-right`) | split peripheral |
| XIAO nRF52840 #1 (marked "bridge") | drive XIAO-SENSE | `xiao-midi-bridge` | BLE-MIDI -> USB MIDI for the Mac (profile 2) |
| XIAO nRF52840 #2 (spare) | drive XIAO-SENSE | `dongle` branch `corne_dongle` | only used in dongle mode |
| 3rd nice!nano (dead since 2026-02) | | | not used |

**After the switch-back test, BOTH halves had a settings_reset: all host pairings
are gone.** Before first use: forget "ZMK MIDI"/"Corne" on the Mac and iPhone, then
re-pair: Mac = inner thumb + Q, iPhone = inner thumb + W (connect from the app),
bridge = plug XIAO #1 in, inner thumb + E (it re-pairs by itself; if not, + R then E).

Proven on hardware:
- iPhone/iPad direct BLE-MIDI: iOS holds 7.5 ms, owner heard no latency.
- Mac direct BLE-MIDI works but macOS forces 15 ms (can't be changed).
- XIAO bridge: notes reach macOS over USB MIDI ("XIAO MIDI Bridge").
- Layers 7 (notes), 8 (octave/transpose), 9 (chord engine, legato) all play correctly.
- Dongle mode (`dongle` branch, `DONGLE.md`): typing + USB MIDI from both halves.
  Switching modes = settings_reset + flash, both directions (~2 min, tested).

How to flash (any board): double-tap reset, a drive (`NICENANO` / `XIAO-SENSE`)
appears, copy the `.uf2`. Pick the file by USB serial (table above): both nice!nanos
mount as `NICENANO`. In zsh scripts never glob `/Volumes/XIAO*` next to other paths
(nomatch kills the whole command): use `ls /Volumes | grep -qx NICENANO`.
Workspace + builds: `~/Documents/zmk-workspace` (2.2 GB+, outside RUSTDEV);
dongle worktree: `~/Documents/zmk-workspace/wt-dongle` (branch `dongle`).

**PENDING (do when the case arrives): reflash BOTH halves** with the current `main`
builds. They contain the battery fixes below, which are built but NOT flashed yet.

**CHARGING (2026-11-27): the power switch must be ON while plugged in.** The Corne switch sits
between battery and nice!nano: switched off, USB powers the board but the battery is
disconnected and does not charge (2 h "off + plugged in" gave 0%). The charge LED is
hidden in the case and no MCU pin sees the charger, so firmware cannot show "charging";
on USB a half reads the charger side (~97-100%), switch ON or OFF: meaningless while plugged in. Real level = unplug, wait 30-60 min
(the voltage settles), read. Stock ZMK FREEZES the % while a half is idle (no key for 30 s):
see BATTERY_INVESTIGATION.md "How battery readings actually work".

Battery accuracy (2026-11-21, `patches/zmk-battery-curve.patch` + `corne5-config/corne.conf`):
- ZMK's battery % was a straight line 3450..4200 mV: ~10-20 points too HIGH near empty
  (3.70 V showed 34%, real ~12%). Replaced by a 21-point LiPo discharge curve.
- VDDH readings are smoothed (moving average, 1/4 new sample) so radio bursts don't
  make the % jump.
- `ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING` + `_PROXY`: the right half's battery is
  forwarded, so the Mac/iPhone see BOTH halves (Mac shows the left one in the
  Bluetooth menu; apps/widgets that read all Battery services show both).
- Readings update every 60 s, but stock ZMK stops sampling while a half is idle (30 s
  without a key), so the % freezes; `patches/zmk-battery-report-while-idle.patch` fixes it
  (keeps sampling while idle, stops only in deep sleep).

ZMK patches (apply to a fresh workspace's `zmk/` with `git apply`):
`patches/zmk-ble-midi-advertising.patch` (MIDI UUID in advertising) and
`patches/zmk-battery-curve.patch` (battery curve + smoothing).
`patches/zmk-usb-hid-no-drop.patch` (2026-11-27): ZMK threw a USB key report away when the
endpoint stayed busy past 30 ms (missing letters in the M6/M7 macros); now it retries.
`patches/zmk-battery-report-while-idle.patch` (2026-11-28): keep measuring the battery while
idle (stock ZMK froze the % whenever nobody typed).
`patches/zmk-split-reconnect-watchdog.patch` (2026-12-14, apply after `zmk-pqlink.patch`):
stock ZMK set `is_scanning` before `bt_le_scan_start`, so one failed start (e.g. after a
0x3E "failed to establish" drop) stopped the central from ever scanning for that half
again: the half stayed dead until a reboot. Now the flag is set only on success, and a
1 s watchdog forces a rescan every 3 s while a half is missing, cancels connects stuck
over 5 s and drops a half connected 10 s without a keyed pqlink. Tested on hardware
only in option B (XIAO, see DONGLE.md on branch `dongle`); in option A (left half =
central) it is built in but NOT tested on the boards yet.

Known limits / ideas not done: Mac direct BLE stays 15 ms (use the bridge); constant
~3 ms would need a 2.4 GHz (Nordic ESB) link instead of BLE; halves run `ZMK_SLEEP=n`
(battery: consider enabling sleep once in daily use); `CONFIG_ZMK_BLE_MIDI_TIMING_LOG`
is still on in `corne5-config/corne.conf` (harmless; debug).

## XIAO MIDI bridge (sub-10 ms on the Mac)

[`xiao-midi-bridge/`](xiao-midi-bridge/README.md): standalone Zephyr firmware for a
Seeed XIAO nRF52840. The keyboard pairs with it as **BT profile 2**; the XIAO is
the BLE central, so it holds **7.5 ms**, and it forwards every note to the Mac as
a class-compliant USB MIDI device "XIAO MIDI Bridge". This gets around the 15 ms
macOS forces on direct BLE-MIDI. Status 2026-11-21: **works on hardware** (notes
reach macOS through it). Build, flash and pairing steps are in its README.

## Where the keyboard sends things (Bluetooth profiles)

Hold the **inner left thumb**, then:

| Key | Profile | Goes to |
|---|---|---|
| **Q** | 0 | **Mac directly**: typing, plus MIDI at 15 ms if the Mac's Bluetooth MIDI is connected |
| **W** | 1 | **iPhone/iPad**: MIDI at 7.5 ms (~2.5-10 ms total) |
| **E** | 2 | **XIAO bridge** -> Mac over USB MIDI at 7.5 ms |
| R / T | | clear current profile / clear all |
| A / S | | output over Bluetooth / USB |
| D / F | | previous / next profile |

Each MIDI note goes to exactly ONE host: the active profile's host if it listens for
MIDI, otherwise one other connected host that listens (normally the XIAO bridge).
Best setup for music on the Mac: stay on **Q** (typing to the Mac) with the XIAO
plugged in and the Mac's own Bluetooth MIDI NOT connected; MIDI then flows through
the bridge automatically.

## The real layout: `corne5-config/` (5-column Corne, split)

**Chat box keys (2026-12-24)**: on the mouse layer, R / F / V click into the text
box of the iPhone's chat apps (Claude / Slack / Messenger, WhatsApp and others).
Table, setup and tuning: `corne5-config/PORT_NOTES.md`, "Chat box keys".

The owner's Unicorne v8 Vial layout
(`boardsource-unicorne-vial/vial-layout/unicorne-2026-10-20-sweep-notes-v8.vil`)
ported to ZMK. Details and every mapping decision: `corne5-config/PORT_NOTES.md`.

How to use it:
- **Bluetooth layer = hold the LEFT INNER thumb** (nearest the gap). TD(0) (tap
  Ctrl+Cmd+Tab, hold Cmd) is on the LEFT OUTER thumb (owner, 2026-11-21). NOTE: this
  board's left thumbs are wired mirrored (outer..inner = ZMK pos 38,37,36); the config
  already accounts for it. The right thumbs are mirrored too (outer..inner = 39,40,41).
  While holding the inner thumb, left top row: **Q** = profile 0 (Mac), **W** = profile 1
  (iPhone/iPad), **E** = profile 2, **R** = clear current profile, **T** = clear all.
  Left home row: **A** = output BLE, **S** = output USB, **D/F** = prev/next profile.
- **MIDI single notes = layer 7**: hold **D** (layer 1), tap **Q** (`TG 7`).
  Back to layer 0: press the **left outer + middle thumbs** together (combo, layer 7 only).
  Notes match QMK exactly: note = 48 + 12·octave + semitone (`MI_C_1` = 60), velocity 127.
- iPhone/iPad: iOS has no system Bluetooth-MIDI pairing screen; connect from an app
  (GarageBand: Settings → Advanced → Bluetooth MIDI Devices; or midimittr; or AUM).
- **Layer 8 = octave/transpose** (from layer 7: right outer + middle thumbs combo
  `TO 8`): left keys = QMK `MI_TRNS_N6..5` and `MI_OCT_N2..2` (`&midi_ctl`). They
  shift layer 7 notes AND layer 9 chords, exactly like QMK; a held note stops on
  the number it started on.
- **Layer 9 = chords** (`&chord`, port of the Sweep `chords.c`): left = roots,
  right = hold chord types / bass notes, then strike a root; they combine. Legato:
  a released chord rings 300 ms so a same-finger change does not cut out.
  Panic = layer 9 left inner + middle thumbs together. Reach it from layer 8
  (right index, home row) or layer 1 `TG 9`.
- **Layout source since 2026-11-28**: `unicorne_28_nov_2026_v2.vil` (layers 7-9 thumbs: left outer = back to base everywhere; history in PORT_NOTES.md). Since 2026-11-24: BT layer is now **layer 10**, RGB dropped,
  left thumbs = BT (36) / TD(0) (37) / Cmd-Esc (38). See PORT_NOTES "Nov 24 update".
- **Not ported**: RGB and CLICKY_TOGGLE are `&none`; layer 11 is unreachable (its toggle sat
  on the outer column the 5-column board does not have).
- **Secrets**: macros M6/M7 type private text. They live in
  `corne5-config/private-macros.dtsi`, which is **gitignored**. A fresh clone must copy
  `private-macros.example.dtsi` to `private-macros.dtsi` (and fill it in) or it won't build.

Build (workspace `~/Documents/zmk-workspace`, outside RUSTDEV; left = central with MIDI):
`west build -s zmk/app -d build/c5-left -b nice_nano@2.0.0//zmk -S zmk-usb-logging --
 -DSHIELD=corne_left -DZMK_CONFIG=<repo>/corne5-config "-DZMK_EXTRA_MODULES=<repo>;<ws>/modules/lib/zephyr-ble-midi"
 -DZephyr_DIR=<ws>/zephyr/share/zephyr-package/cmake` (right: `-DSHIELD=corne_right -DCONFIG_ZMK_BLE_MIDI=n`,
no logging snippet). Flash: double-tap reset, copy `zmk.uf2` to `NICENANO`.

## Why BLE, not Wi-Fi

- A note-on is 3 bytes. Bandwidth is irrelevant; latency is set by the BLE
  **connection interval** (how often the two radios talk).
- Spec minimum interval 7.5 ms → ~4–8 ms average added delay. macOS often grants
  11.25–15 ms → ~6–15 ms. Borderline vs. the sub-10 ms target; must be measured.
- BLE-MIDI packets carry a 13-bit millisecond timestamp, so the host can remove
  jitter (uneven timing), which matters more to the ear than a constant delay.
- Bluetooth *audio* is slow because of codecs and buffers, not the radio.
  MIDI has neither.
- Ranking: USB ~1 ms < proprietary 2.4 GHz dongle ~1–2 ms < BLE-MIDI ~5–15 ms
  < RTP-MIDI over Wi-Fi (more jitter).

## History: the previous attempt

`jasonjurotich/zmk-corne-dongle` (Feb 2026) prepared a `mus_layer` with `&kp MI_*`
bindings that depended on ZMK PR #2338. That PR is **USB MIDI only** and is still
unmerged (open since 2024, last touched 2026-04). That is why it "never worked".
Issue #3352 "Please add MIDI support" is also open. Nobody has done BLE MIDI in ZMK.

## Hardware on hand (from zmk-corne-dongle/SESSION_SUMMARY.md, 2026-02-01)

| Board | Role then | State then |
|---|---|---|
| nice!nano v2 | dongle (`corne_dongle_pro_micro`) | worked, bootloader 0.6.0 |
| nice!nano v2 | Corne left half | worked, bootloader upgraded 0.5.0 → 0.6.0 |
| nice!nano v2 | Corne right half | **dead** (accepts UF2, never boots) |

**2026-11-21 check:** one nice!nano (USB serial `9CF711CA0DD14202`) boots its old
ZMK "Corne" firmware and enters the bootloader fine: UF2 Bootloader 0.6.0,
SoftDevice S140 6.1.1, Board-ID nRF52840-nicenano. Ready for the test. (Lesson:
the first USB-C cable was charge-only: LED on, Mac saw nothing.)

Still to check: does the other working nano still boot? (Double-tap
reset → a `NICENANO` drive should mount.) Either one is enough for the test.

## Test plan (one key, one note)

See [PLAN.md](PLAN.md). Short version: one nice!nano, standalone (not split),
one key → Note On/Off C4 over BLE-MIDI. It settles the question either way:

1. Does macOS Audio MIDI Setup → MIDI Studio → Bluetooth find and connect it?
2. Do notes arrive (MIDI Monitor / DAW)?
3. Is the latency acceptable compared side by side with the QMK Sweep over USB?

## Building (later, local only)

No GitHub Actions builds (owner rule: never pay GitHub/GCP to build). A local ZMK
west workspace + Zephyr SDK is several GB and is **not downloaded yet**, on purpose.
`~/Documents/zmk-workspace` exists but is empty.

## RESULT 2026-11-21: it works

One nice!nano v2 (serial 9CF711CA0DD14202) on the old Corne left half,
standalone, firmware = ZMK main + this module + `patches/zmk-ble-midi-advertising.patch`.
- macOS Audio MIDI Setup → Bluetooth lists it (MIDI Input/Output), Connect works
  (pairing prompt "Connection Request from: Corne" → Connect).
- CoreMIDI input "Corne Bluetooth" receives `NOTE ON E4 (64) vel 100 ch 1` etc.
  (verified with `tools/midi-listen`).
- Connection interval: macOS grants 15 ms, briefly 7.5 ms; it keeps flipping
  between the two (to investigate).

Gotchas found:
1. Without the advertising patch macOS never lists the device (ZMK's AD has no
   room for the 128-bit MIDI UUID; scan response was NULL).
2. `CONFIG_ZMK_BLE_CLEAR_BONDS_ON_START` deletes bonds from flash but the profile
   address is already loaded in RAM → "Rejecting pairing request to taken profile 0".
   One extra reboot fixes it. Remove that option once paired.
3. First USB-C cable was charge-only.

Build (workspace ~/Documents/zmk-workspace, outside RUSTDEV):
`west build -s zmk/app -b nice_nano@2.0.0//zmk -S zmk-usb-logging -- -DSHIELD=corne_left
 -DZMK_CONFIG=<repo>/test-config "-DZMK_EXTRA_MODULES=<repo>;<ws>/modules/lib/zephyr-ble-midi"
 -DZephyr_DIR=<ws>/zephyr/share/zephyr-package/cmake`

## LATENCY FINDINGS 2026-11-21 (direct BLE to macOS)

Measured with `CONFIG_ZMK_BLE_MIDI_TIMING_LOG` (board log) on macOS 27:
- Firmware: key event -> note handed to the BT stack = **152-183 us**, constant. Negligible.
- Debounce: ZMK default press debounce is 5 ms; test config uses 1 ms.
- The 7.5 <-> 15 ms flipping was OUR fault: Zephyr's auto param update (ZMK default
  PREF 6-12, latency 30) fought the BLE-MIDI lib's request (6-6, latency 0).
  Fixed by pinning `BT_PERIPHERAL_PREF_MIN/MAX_INT=6`, `LATENCY=0`, `TIMEOUT=200`.
- After that, **macOS itself** settles on 15 ms: it asks 12-12 (15 ms), briefly 6-6,
  then 12-12 again. Same with AirPods disconnected.
- Rejecting the host's 15 ms request (`CONFIG_ZMK_BLE_MIDI_REJECT_SLOW_PARAMS`) does
  nothing: macOS imposes 15 ms with a connection update (cannot be refused).
- => Direct BLE-MIDI to a Mac = fixed 15 ms interval: total ~2-17 ms, avg ~10 ms.
  **Constant sub-10 ms is NOT possible over direct BLE to macOS.**

Path to constant sub-10: **dongle**. Halves -> dongle nice!nano over BLE at 7.5 ms
(nRF<->nRF, we control both ends) -> USB MIDI to the Mac (1 ms frames).
Estimate: 1 ms debounce + 0-7.5 ms radio + ~1 ms USB + ~1 ms host = typical ~5 ms,
worst ~10.5 ms. Needs USB MIDI on the dongle (ZMK PR #2338 or our own).

## iPhone RESULT 2026-11-21: iOS holds 7.5 ms

Same firmware (`corne5-config`, BT profile 1), iPhone over BLE-MIDI:
- iOS connected at 7.5 ms, asked once for 15 ms (12-12, latency 4) during pairing,
  then GRANTED our 7.5 ms request and **held 7.5 ms** for the whole session
  (no further param changes while playing).
- Firmware key -> BT stack: 0.24-0.34 ms.
- => iPhone total ~2.5-10 ms, ~6 ms average: **sub-10 ms over direct BLE works on iOS**
  (the Mac does not: it forces 15 ms). No dongle needed for iPhone/iPad use.
- Constant ~3 ms would still need a 2.4 GHz (Nordic ESB) dongle + USB MIDI.
