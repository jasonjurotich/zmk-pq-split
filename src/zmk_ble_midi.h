#pragma once

#include <stdbool.h>
#include <stdint.h>

/* True once a host has connected AND subscribed to MIDI notifications. */
bool zmk_ble_midi_ready(void);  /* any host link (not a split link) subscribed */

/* Send one 3-byte MIDI message. Returns 0, -ENOTCONN or -EIO. */
int zmk_ble_midi_send3(uint8_t status, uint8_t data1, uint8_t data2);

/* Same, with the k_cycle_get_32() value of the originating key event, so the
 * timing log can measure key event -> radio. 0 = "now". */
int zmk_ble_midi_send3_timed(uint8_t status, uint8_t data1, uint8_t data2,
                             uint32_t event_cycles);

/*
 * Shared MIDI state = QMK's midi_config (process_midi.c), changed by &midi_ctl
 * and read by &midi and &chord. octave is QMK's index 0..9 (MI_OCT_N2 = 0,
 * default MI_OCT_2 = 4), transpose is -6..+6 (default 0).
 */
#define ZMK_MIDI_OCTAVE_DEFAULT 4
#define ZMK_MIDI_OCTAVE_MAX 9
#define ZMK_MIDI_TRANSPOSE_MIN (-6)
#define ZMK_MIDI_TRANSPOSE_MAX 6

uint8_t zmk_midi_octave(void);
int8_t zmk_midi_transpose(void);
void zmk_midi_set_octave(uint8_t octave);
void zmk_midi_set_transpose(int8_t transpose);

/* QMK midi_compute_note() for an &midi param. The param is the note at QMK's
 * default state (48 + 12*k + semitone for MI_<n>_<k>), so at default octave
 * and transpose this returns the param unchanged. */
uint8_t zmk_midi_compute_note(uint8_t default_note);

/* k_cycle_get_32() value at a ZMK key event's timestamp (k_uptime ms), for
 * zmk_ble_midi_send3_timed(). Defined in zmk_ble_midi.c. */
uint32_t zmk_ble_midi_event_cycles(int64_t event_timestamp);
