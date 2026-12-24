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

**Branch `dongle`:** XIAO nRF52840 as split central, both halves as peripherals,
USB MIDI to the Mac. See [DONGLE.md](DONGLE.md).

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
