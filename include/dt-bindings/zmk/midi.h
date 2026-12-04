/*
 * Named constants for the zmk-ble-midi behaviors, usable from a keymap
 * (devicetree preprocessor: the module's dts_root "." makes include/ visible)
 * and from the module's C code (zephyr_include_directories(include)).
 *
 *   &midi_ctl MIDI_OCT_SET  MIDI_OCTAVE(-2)    = QMK MI_OCT_N2
 *   &midi_ctl MIDI_TRNS_SET MIDI_SEMITONES(3)  = QMK MI_TRNS_3
 *   &midi_ctl MIDI_OCT_UP 0                    = QMK MI_OCTU
 *   &chord CH_C / &chord CH_MIN / &chord CH_PANIC
 */

#pragma once

/* &midi_ctl param1: command. Same semantics as QMK process_midi.c. */
#define MIDI_OCT_SET 0   /* param2 = MIDI_OCTAVE(-2..7), QMK MI_OCT_N2..MI_OCT_7 */
#define MIDI_OCT_UP 1    /* QMK MI_OCTU (stops at octave 7) */
#define MIDI_OCT_DOWN 2  /* QMK MI_OCTD (stops at octave -2) */
#define MIDI_TRNS_SET 3  /* param2 = MIDI_SEMITONES(-6..6), QMK MI_TRNS_N6..MI_TRNS_6 */
#define MIDI_TRNS_UP 4   /* QMK MI_TRNSU (stops at +6) */
#define MIDI_TRNS_DOWN 5 /* QMK MI_TRNSD (stops at -6) */

/* &midi_ctl param2 encoders. The stored value is QMK's own midi_config field:
 * octave index 0..9 (MI_OCT_N2 = 0, default MI_OCT_2 = 4) and a transpose
 * offset of -6..+6, carried as 0..12 because binding cells are unsigned. */
#define MIDI_OCTAVE(n) ((n) + 2)
#define MIDI_SEMITONES(n) ((n) + 6)

/* &chord param1: the QMK chords.h enum index (= Vial USERnn). ORDER IS FIXED:
 * a .vil stores these by position, so they match USER00..USER32 exactly. */
#define CH_C 0
#define CH_CS 1
#define CH_D 2
#define CH_DS 3
#define CH_E 4
#define CH_F 5
#define CH_FS 6
#define CH_G 7
#define CH_GS 8
#define CH_A 9
#define CH_AS 10
#define CH_B 11
#define CH_C_HI 12
#define CH_D_HI 13
#define CH_E_HI 14
#define CH_MIN 15
#define CH_7 16
#define CH_MAJ7 17
#define CH_SUS4 18
#define CH_SUS2 19
#define CH_6 20
#define CH_ADD9 21
#define CH_DIM 22
#define CH_AUG 23
#define CH_BASS 24
#define CH_B3 25
#define CH_B5 26
#define CH_PANIC 27
#define CH_FLAT5 28
#define CH_FLAT9 29
#define CH_B7 30
#define CH_B9 31
#define CH_B4 32
