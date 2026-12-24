# Port notes: Vial (QMK) Sweep/Unicorne layout → ZMK, 5-column Corne

Source: `boardsource-unicorne-vial/vial-layout/unicorne_28_nov_2026_v2.vil` (since 2026-11-28; Nov 27 / Nov 24 before;
before that `unicorne-2026-10-20-sweep-notes-v8.vil`, see "Nov 24 update" below)
(meanings from `firmware-source/sweep/` and the Sweep repo's README).
Target: shield `corne_left` / `corne_right`, nice!nano v2, ZMK main (Zephyr 4.1), split.

| File | Contents |
|---|---|
| `corne.keymap` | Includes, layer numbers, `&mt`/`&lt`/`&mmv`/`&msc` tuning, `&midi`, `&td0` |
| `layers.dtsi` | The 17 layers |
| `macros.dtsi` | Macros M0–M15 |
| `combos.dtsi` | The 3 combos |
| `corne.conf` | Kconfig |

## Nov 28 update (2026-11-28)

v2 (same day): layer 8 octave keys only. Bottom row ring/middle/index
(pos 27-29) = MI_OCT_1, MI_OCT_2, MI_OCT_3 (were 2, N2, N1); left middle thumb
(37) = MI_OCT_N1 (was MI_OCT_1). Inner thumb (36) stays MI_OCT_0.

Source now `unicorne_28_nov_2026.vil`. Only layers 7-9 changed (thumbs, plus
layer 8 lost `TO(9)` at pos 18, now `&trans`). Owner: on every layer the way
back to base is the LEFT OUTER thumb (38). Layers 7-9 now use the same thumb
rule as base and 1-6 (`(3,3)` -> 36 inner, `(3,4)` -> 37, `(3,5)` -> 38 outer;
`(7,3)` -> 41 inner, `(7,4)` -> 40, `(7,5)` -> 39 outer), which also moves the
layer 7 thumb notes (MI_G 36, MI_A 37, MI_F_3 40, MI_G_3 41).

| Layer | 36 | 37 | 38 (outer) | 39 (outer) | 40 | 41 |
|---|---|---|---|---|---|---|
| 7 | MI_G | MI_A | TO(0) | TO(8) | MI_F_3 | MI_G_3 |
| 8 | MI_OCT_0 | MI_OCT_N1 | TO(0) | TO(9) | TO(7) | none |
| 9 | none | none | TO(0) | TO(8) | USER29 | USER19 |

Combos re-pinned: panic (TO(8)+TO(0)) = 38+39 on layers 7 and 9; MI_G+MI_A = 36+37;
MI_F_3+MI_G_3 = 40+41.

## Nov 27 update (2026-11-27)

Source now `unicorne_27_nov_2026.vil`. Differences from Nov 24: only layer 4 (media)
left F = `M14` (tap F16, 200 ms, tap F18) and left V = `M15` (Alt+Ctrl+Tab); macros
M14/M15 added (M13 empty). Pos 16 = `&m14`, pos 28 = `&m15`.

Right thumbs fixed (owner 2026-11-27: the right OUTER thumb must toggle the mouse
layer): base and layers 1-6 now use the same rule as the left side since Nov 24,
the Unicorne's empty thumb `(7,3)` = physical INNER (41), `(7,4)` = 40,
`(7,5)` = physical OUTER (39). So 39 = `TG(3)` on base. Layers 7-9 unchanged
(they use the measured physical order and were tested).

## Nov 24 update (2026-11-24)

`unicorne_24_nov_2026.vil` differs from v8 ONLY in thumbs and the outer column
(every other section byte-identical):
- Base outer column (`TG(11)`, `TG(9)`, `KC_DELETE`) → `KC_NO`: already `&none` here.
- Base left thumbs: outer empty, middle `TD(0)`, inner `LGUI_T(ESC)`.
- Layers 1-6: the outer thumb of both hands → `KC_NO` (layer 5 lost `ESC` on the
  left and `.` on the right).

Ported, owner's rule: the Bluetooth key stays where it is (pos 36) and counts as
the Unicorne's EMPTY thumb; the other two follow the picture from there. Base:
36 = `&mo L_BT`, 37 = `TD(0)`, 38 = Cmd/Esc. Layers 1-6: 36 = `&none` (the empty
key), 37/38 = `&trans`; right outer (39) = `&none`. Layers 7-9 unchanged.
Layers: BT moved from 16 to **10** (the .vil's 10 is empty); RGB layer 11 dropped
(now empty, like 12-15). 16 layers in total.

## Which .vil (history: v7 → v8)

v8 (saved 21:09) is a **complete** layout: same keys at the top level as v7
(`layout`, `macro`, `tap_dance`, `combo`, `key_override`, `settings`, ...),
16 layers × 8 rows × 6 cols, and `jq '.layout'` works on it. Every section except
`layout` is byte-identical to v7. The `layout` differs only in thumbs, where the
owner moved things toward the inner thumb:

| Layer | Thumb | v7 | v8 |
|---|---|---|---|
| 0 | left outer / inner | `TD(0)` / empty | empty / `TD(0)` |
| 0 | right outer / inner | `TG(3)` / empty | empty / `TG(3)` |
| 1 | right outer / middle / inner | `0` / `:` / trans | empty / `0` / `:` |
| 3 | right outer / middle | `BTN1` / trans | empty / `BTN1` |
| 4 | right outer / middle / inner | `SGUI(5)` / `SGUI(3)` / trans | empty / `SGUI(5)` / `SGUI(3)` |
| 9 | left outer / inner | `TO(8)` / trans | empty / `TO(8)` |

So v8 is newer and used. Because of it, **the Sweep thumbs are no longer simply
"outer + middle"**: they sit wherever v8 puts them, and that is what was ported.

## Position map

Vial matrix (8×6): rows 0–3 left, 4–7 right; column 0 is the OUTER column on
**both** halves; thumbs are `(3|7, 3)` outer, `(…,4)` middle, `(…,5)` inner
(from the Unicorne `vial.json` key coordinates).

ZMK `corne` default transform (42 keys):

```
 0  1  2  3  4  5     6  7  8  9 10 11
12 13 14 15 16 17    18 19 20 21 22 23
24 25 26 27 28 29    30 31 32 33 34 35
         36 37 38    39 40 41
```

- Left `(r, c)` → `12r + c`; right `(r+4, c)` → `12r + 11 − c` (right half reversed).
- Left thumbs `(3,3) (3,4) (3,5)` → 36 37 38; right thumbs `(7,5) (7,4) (7,3)` → 39 40 41.
- Outer column (0 12 24 / 11 23 35) is absent: `&none` on base, `&trans` above
  (the .vil has `KC_TRNS` there on every upper layer anyway).

## Feature table

| Source feature | ZMK mapping |
|---|---|
| 16 layers, same indices 0–15 | 16 layers, same indices (TO/TG numbers line up) |
| New: BT layer | Layer **10** "BT" (since 2026-11-24; was 16), `&mo L_BT` on base pos 36; TD(0) pos 37, Cmd/Esc pos 38 (Nov 24 update) |
| Plain keys `KC_*` | `&kp` (names translated: `BSPACE→BSPC`, `ENTER→RET`, `SCOLON→SEMI`, `QUOTE→SQT`, `SLASH→FSLH`, `BSLASH→BSLH`, `KP_ASTERISK→KP_MULTIPLY`, `PGUP/PGDOWN→PG_UP/PG_DN`, ...) |
| Modified keys `LSFT() LGUI() LCTL() LALT() SGUI() C_S() LSA() LCG()` | `&kp LS() LG() LC() LA()` nested, e.g. `SGUI(KC_N)`→`&kp LS(LG(N))`, `C_S(KC_TAB)`→`&kp LC(LS(TAB))` |
| `LTn(kc)` (12 keys) | `&lt n kc` |
| `*_T(kc)` mod-taps (9 keys) | `&mt MOD kc` (LSFT/RSFT/LCTL/RCTL/LALT/LGUI/RGUI kept exactly, incl. `LALT_T(M)` on the right) |
| QMK setting 7 tapping term 200 | `&mt`/`&lt` `tapping-term-ms = <200>` |
| QMK setting 8 `tapping = 2`: permissive hold off, hold-on-other-key-press off, quick tap term = tapping term, retro tapping off | `flavor = "tap-preferred"` on `&mt` and `&lt`, `quick-tap-ms = <200>`, no retro-tap |
| TD(0): tap `M8`, hold `KC_LGUI`, double/tap-hold `KC_NO`, term 175 | `&td0 LGUI 0`: hold-tap, `tap-preferred`, 175 ms, `bindings = <&kp>, <&m8>` |
| TD(1)–TD(31) | all `KC_NO` in the .vil: nothing to port |
| Combo 0 `TO(8)+TO(0)` → `USER27` (CH_PANIC) | positions 37+36 on layer 9 → `&chord CH_PANIC` |
| Combo 1 `MI_G+MI_A` → `TO(0)` | positions 36+37 on layer 7 → `&to 0` |
| Combo 2 `MI_F_3+MI_G_3` → `TO(8)` | positions 40+41 on layer 7 → `&to 8` |
| QMK setting 2 combo term 50 | `timeout-ms = <50>` on each combo |
| Key overrides (10 slots) | all empty (`KC_NO`→`KC_NO`): nothing to port, no `&mod_morph` needed |
| Alt repeat keys | empty |
| Macros M0–M12 (M13–M31 empty) | `&m0`…`&m12` (`zmk,behavior-macro`), same keys, same press/tap/release order |
| Vial macro delay 10 ms | macro `wait-ms`/`tap-ms` 10 + `CONFIG_ZMK_MACRO_DEFAULT_{WAIT,TAP}_MS=10` |
| MIDI notes `MI_*` (layer 7, 34 keys) | `&midi N` (zmk-ble-midi `zmk,behavior-midi-note`), see formula |
| Octave/transpose `MI_OCT_*` `MI_TRNS_*` (layer 8, 17 keys) | `MI_OCT(n)` / `MI_TRNS(n)` = `&midi_ctl` (zmk-ble-midi `zmk,behavior-midi-ctl`), see "Layers 8 and 9" |
| Chord keys `USER00`–`USER32` (layer 9, 32 keys + combo) | `&chord CH_*` (zmk-ble-midi `zmk,behavior-midi-chord`), see "Layers 8 and 9" |
| QMK MIDI velocity 127, channel 0 | `CONFIG_ZMK_BLE_MIDI_VELOCITY=127`, channel 1 (module default = MIDI channel 0) |
| Mouse `KC_BTN1/2` | `&mkp LCLK` / `&mkp RCLK` |
| Mouse `KC_MS_*` / `KC_WH_*` | `&mmv MOVE_*` / `&msc SCRL_*`, `CONFIG_ZMK_POINTING=y` |
| QMK mouse settings 9–17 | see "Mouse" |
| Media `KC_MPLY VOLU VOLD MFFD MRWD BRIU BRID` | `C_PP C_VOL_UP C_VOL_DN C_FF C_RW C_BRI_UP C_BRI_DN` |
| `TG(n)` / `TO(n)` | `&tog n` / `&to n` (ZMK `&to` = QMK `TO`: activates n, clears all but default) |
| QMK setting 1 grave-esc override 0, 3/4 auto shift off, 5/6 one-shot (unused), 18 tap code delay 0, 19 tap-hold caps delay 80 (no caps mod-tap), 20 tapping toggle 5 (no `TT()` keys), 21 magic 0 | nothing to configure |

## MIDI note formula (layer 7)

QMK (`quantum/process_keycode/process_midi.c`): `midi_init()` sets
`octave = QK_MIDI_OCTAVE_2 − MIDI_OCTAVE_MIN = 4` (MIDI_OCTAVE_MIN = `MI_OCT_N2`),
transpose 0, and `note = 12·octave + (keycode − MI_C) + transpose`.
`MI_C` is QMK's octave-0 C, `MI_C_1` the octave-1 C, etc. So with the defaults:

**note = 48 + 12·k + semitone**, where `MI_<name>_<k>` (no suffix: k = 0) and
semitone C=0 C#=1 D=2 D#=3 E=4 F=5 F#=6 G=7 G#=8 A=9 A#=10 B=11.

`MI_C` = 48, `MI_C_1` = 60 (middle C), `MI_C_2` = 72, `MI_C_3` = 84;
`MI_G` = 55, `MI_A` = 57, `MI_F_3` = 89, `MI_G_3` = 91. Same base the chord
engine documents (`CH_C` on MIDI 48). Layer 7 uses 55–91.

## Layers 8 and 9 (module behaviors, 2026-11-21)

All three MIDI behaviors share one octave/transpose state (`src/midi_state.c`),
the twin of QMK's `midi_config`: octave index 0..9 (default 4 = `MI_OCT_2`),
transpose -6..+6 (default 0). Constants: `include/dt-bindings/zmk/midi.h`.

**Layer 8, `&midi_ctl CMD ARG`** (`zmk,behavior-midi-ctl`, port of the
`QK_MIDI_OCTAVE_*`/`QK_MIDI_TRANSPOSE_*` cases of QMK `process_midi()`).
The keymap writes them as `MI_OCT(n)` = `&midi_ctl MIDI_OCT_SET MIDI_OCTAVE(n)`
and `MI_TRNS(n)` = `&midi_ctl MIDI_TRNS_SET MIDI_SEMITONES(n)` (macros in
`corne.keymap`), so `MI_OCT_N2` → `MI_OCT(-2)`, `MI_TRNS_3` → `MI_TRNS(3)`.
Press only, like QMK. `MIDI_OCT_UP/DOWN` and `MIDI_TRNS_UP/DOWN` (QMK
`MI_OCTU/D`, `MI_TRNSU/D`) exist too, with QMK's limits, but the v8 layout
does not use them.

**`&midi` now follows it** like QMK `MI_*`: note = param + 12·(octave − 4) +
transpose, wrapped to 7 bits like QMK. At the default state every note is the
same number as before. Like QMK `tone_status[]`, the Note Off reuses the note
number sent at Note On even if octave/transpose changed while held, and a
second press of a sounding tone sends nothing.

**Layer 9, `&chord CH_*`** (`zmk,behavior-midi-chord`, param = the `chords.h`
enum index = Vial `USERnn`). `src/chord_engine.c` is `chords.c` ported line
for line (roots, held chord types combining, sus4 > sus2 > min/dim third,
dim/aug/flat5 fifth, the six bass keys incl. b7 following maj7 and b9 two
octaves down, flat9/sharp9, note reference counting, panic) and **follows
layer 8** exactly like `chords.c` (`root = 12·(octave + hi) + pitch + transpose`;
`CH_C` = 48 at default). Legato as in `chords.c` v3: when the last held root is
released its chord keeps sounding for 300 ms
(`CONFIG_ZMK_BLE_MIDI_CHORD_LEGATO_MS`); a new root in that window sends its
Note Ons first, then the old chord's Note Offs (shared notes keep ringing); a
root released while another is held stops at once. Panic = combo 0 (layer 9
thumbs 37+36) → Note Off for every sounding chord note. Host test:
`tests/chord_engine_test.c` (19 cases, command in its header).

Differences from QMK, all plumbing:
- `chords_task()` ran every matrix scan; here a `k_work_delayable` fires at the
  end of the earliest legato window (same 300 ms, ±1 ms; 32-bit ms timer
  instead of QMK's 16-bit one).
- Channel and velocity come from Kconfig (`CONFIG_ZMK_BLE_MIDI_CHANNEL` = 1,
  `CONFIG_ZMK_BLE_MIDI_VELOCITY` = 127), not runtime state: the layout has no
  `MI_CH*` / `MI_VEL*` keys, so QMK's are constant at the same values.
- `&midi` Note Off now carries velocity 127 like QMK's `MI_*` (was 0);
  chord Note Offs carry 0, like `chords.c`.
- Not persisted across reboots: same as QMK (`midi_init()` at boot).

## Chat box keys for the iPhone (2026-12-24, works)

Mouse layer, left hand, 4th letter column. They replaced mouse buttons 5, 3, 4.
One press moves the iPhone's pointer into the chat's text box and clicks:

| Key (QWERTY) | Macro | Points up | Apps |
|---|---|---|---|
| R | `&box_high` | 164 | Claude |
| F | `&box_mid` | 112 | Slack |
| V | `&box_low` | 60 | Messenger, Telegram, WhatsApp, Gemini, Google Chat, Instagram, Discord |

- **iPhone**: Settings > Accessibility > Touch > AssistiveTouch ON; keyboard
  plugged in (so the on-screen keyboard is closed), upright, a chat open. On a
  chat list the same click hits a tab or the search box.
- **How**: push the pointer into the bottom left corner (a known place), then
  right, then up, click (`macros.dtsi`, behavior `&aim`: constant speed). R
  takes ~2 s. An AssistiveTouch custom gesture cannot do this: iOS plays it
  where the pointer is, not where it was recorded.
- **An app moved its box, or another phone**: change only the `AIM_*_MS`
  values. Steps = ms / 10 (keep the final 5). Up: points = 21 + 1.52 x steps.
  Right: 20 steps = x 173, 27 = ~230 (computed; Messenger's box starts at
  188). These depend on the phone's Tracking Speed: leave it as it is.
- **Measured** on the iPhone 16 Pro Max (440 x 956 points) with an Xcode UI
  test that only reads the text boxes; a test screen showed the clicks at
  exactly 60 and 112. R (164) was checked by hand only.
- `dongle`: only the XIAO needs flashing. `main`: the left half.

## Mouse

QMK (non-kinetic mousekeys) moves `MOVE_DELTA × max_speed` = 8 × 10 = 80 units
per 20 ms interval at full speed, ramping linearly over 30 intervals = 600 ms,
after a 10 ms delay. Wheel: 1 × 8 = 8 per 80 ms at full speed, ramp 40 × 80 ms.

ZMK: `ZMK_POINTING_DEFAULT_MOVE_VAL 4000` (units/s = 80 per 20 ms),
`&mmv` trigger 20 ms, delay 10, time-to-max 600, exponent 1;
`ZMK_POINTING_DEFAULT_SCRL_VAL 100` (= 8 per 80 ms), `&msc` trigger 80 ms,
delay 10, time-to-max 3200, exponent 1. Difference: QMK starts at 1 step
(8 px) per interval, ZMK ramps from 0. Speeds may need tuning by feel.

**Scroll changed 2026-11-27 (owner):** no ramp at all. `&msc` trigger 20 ms, delay 0,
time-to-max 0 = full Unicorne max speed (100 units/s = 2 per 20 ms) from the first tick.
**Lowered 2026-11-28 (owner, "something i can control a bit better"):** SCRL_VAL 70, then 60
(60 units/s; fractional steps carry over between 20 ms ticks). Still no ramp.

## Deviations and things NOT ported 1:1

1. **Left thumbs are wired MIRRORED on this board** (measured 2026-11-21 from the
   log: physical outer/middle/inner = positions 38/37/36, the reverse of the stock
   ZMK corne). Every layer's left thumb trio was mirrored (36<->38) and the two
   layer 7/9 combos re-pointed, so each key sits where Unicorne v8 has it physically.
   Base, owner request: physical INNER thumb (36) = BT layer, middle (37) = Cmd/Esc,
   physical OUTER thumb (38) = TD(0). Right thumbs are mirrored too (measured
   2026-11-21: outer/middle/inner = 39/40/41): every layer's right trio was mirrored
   (39<->41) and the layer 7 F3+G3 combo moved to 40+39.
2. **Outer-column keys on base are gone** (no physical key): `TG(11)` (RGB
   layer, pos 12), `TG(9)` (chord layer, pos 24), `KC_DELETE` (pos 11).
   Delete is still on layer 2 (right bottom, pinky); layer 9 is still reachable
   via layer 1 `TG(9)` and layer 8 `TO(9)`; layer 11 is now unreachable (it only
   held RGB keys).
3. **Layers 8 and 9 are ported** as module firmware (`&midi_ctl`, `&chord`);
   see "Layers 8 and 9" for the few plumbing differences from QMK.
4. **BLE, not USB:** each MIDI message is its own BLE-MIDI notification (the
   library's SINGLE_MSG mode), so a chord change is a burst of up to 16
   notifications. `CONFIG_BT_ATT_TX_COUNT=32` (default 10) so none is dropped
   (a dropped Note Off would be a stuck note). The notes of one chord reach the
   host within the same few connection events, not in one USB frame.
5. **RGB layer 11 dropped** (2026-11-24; before: 11 keys → `&none`) (`RGB_TOG RGB_MOD RGB_RMOD RGB_HUI/HUD
   RGB_SAI/SAD RGB_VAI/VAD RGB_SPI/SPD`): this board has no RGB configured.
6. **`CLICKY_TOGGLE`** (layer 2, left F position, pos 16) → `&none` (no audio).
7. **TD(0) on interrupt:** Vial's tap dance resolves as **tap** (M8) as soon as
   another key is pressed; ZMK `tap-preferred` resolves as **hold** (Cmd) if the
   key is still held when 175 ms expire. Same when used alone; differs only for
   fast Cmd+key rolls. No ZMK flavor does "tap on interrupt".
8. **Mod-tap `quick-tap-ms`** is ZMK's equivalent of QMK's quick tap term
   (tap then hold within 200 ms = repeat the tap); identical intent.
9. **Mouse acceleration curve** differs slightly (see "Mouse").
10. **Vial-only features with no ZMK equivalent:** live remapping, Vial unlock
    combo, dynamic macro recording (`DYNAMIC_MACROS_ENABLE`), unicode mode,
    `debug_log.c` console (ZMK has its own USB logging, enabled on the left
    build by the `zmk-usb-logging` snippet), bootmagic. No `QK_BOOT` key exists
    in the v8 layout, so none was added (double-tap reset on the nice!nano).
11. **Source quirks ported literally, not "fixed":** layer 5 right home row has
    `]` twice (`KC_RBRACKET` on both ring and index) next to `{`, there is no `}`;
    `LALT_T(KC_M)` uses LEFT Alt on the right hand.
12. **Macros M6 and M7 type fixed strings that look like passwords.** They are
    ported as-is (they were already in the private boardsource repo's `.vil`),
    so they now also live in plain text in `macros.dtsi` in this repo.

## Self-check (2026-11-21)

Independent re-derivation with `jq`: every key of the v8 `.vil` was translated
to a ZMK binding by a jq table (keycode rules + the position map above, applied
mechanically), and compared position by position with the bindings parsed out
of `layers.dtsi` (layer macros resolved to numbers).

- 16 source layers × 42 positions = **672 compared, 668 identical**.
- The 4 differences are exactly the intended ones: base pos 11 `KC_DELETE`,
  12 `TG(11)`, 24 `TG(9)` → `&none` (outer column), base pos 36 `KC_NO` →
  `&mo 16` (BT).
- Spot checks: base 1–5 = Q W E R T, 6–10 = Y U I O P; layer 7 thumbs 36/37 =
  55/57 (`MI_G`/`MI_A`), 40/41 = 89/91 (`MI_F_3`/`MI_G_3`), layer 9 37/38 =
  `TO(0)`/`TO(8)` → combo positions match. No column shift on any layer.
- Layer 16 (BT): Q–T = `BT_SEL 0/1/2`, `BT_CLR`, `BT_CLR_ALL`; A–G = `OUT_BLE`,
  `OUT_USB`, `BT_PRV`, `BT_NXT`, `&none`; all else `&trans`.

Layers 8 and 9 re-checked after the port (2026-11-21, with the mirrored left
thumbs: .vil outer `(3,3)` → 38, middle → 37, inner `(3,5)` → 36; right thumbs
`(7,5)` → 39 … `(7,3)` → 41): 2 × 42 positions, **84 identical, 0 shifted**.
Layer 8 thumbs: 37 = `MI_OCT(1)`, 38 = `MI_OCT(0)`. Layer 9 thumbs: 36 = `TO(8)`,
37 = `TO(0)`, 38 = `&none`, 40 = `CH_FLAT9`, 41 = `CH_SUS2` (BEFORE the right-thumb
mirroring; after it: 39 = `CH_SUS2`, 40 = `CH_FLAT9`, 41 = `&trans`). The `CH_*` numbers
in `midi.h` were diffed against the `chords.h` enum and `vial.json`
`customKeycodes`: identical order.

## Build (both halves, zero errors)

- Left (central, with BLE-MIDI + USB logging): `~/Documents/zmk-workspace/build/c5-left/zephyr/zmk.uf2`
- Right (peripheral, `-DCONFIG_ZMK_BLE_MIDI=n`): `~/Documents/zmk-workspace/build/c5-right/zephyr/zmk.uf2`

Right-half Kconfig warnings about `ZMK_BLE_MIDI_VELOCITY`/`_TIMING_LOG`/`ZMK_USB`
are expected (those options depend on MIDI/central, which the peripheral lacks).
The right half needs no stub for `&midi`, `&midi_ctl`, `&chord`: ZMK compiles
`keymap.c` and all behavior drivers only on the central
(`app/CMakeLists.txt`: `NOT CONFIG_ZMK_SPLIT OR CONFIG_ZMK_SPLIT_ROLE_CENTRAL`),
so on the peripheral the behavior nodes are just unused devicetree nodes, and
the module compiles nothing there (`CONFIG_ZMK_BLE_MIDI=n`).
