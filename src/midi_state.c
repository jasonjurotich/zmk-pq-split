/*
 * Shared MIDI octave/transpose, the ZMK twin of QMK's midi_config
 * (quantum/process_keycode/process_midi.c). Written only by &midi_ctl,
 * read by &midi and &chord, all on the system work queue thread.
 */

#include "zmk_ble_midi.h"

static uint8_t octave = ZMK_MIDI_OCTAVE_DEFAULT; /* midi_init(): MI_OCT_2 - MI_OCT_N2 */
static int8_t transpose;                         /* midi_init(): 0 */

uint8_t zmk_midi_octave(void) { return octave; }

int8_t zmk_midi_transpose(void) { return transpose; }

void zmk_midi_set_octave(uint8_t value) {
    if (value <= ZMK_MIDI_OCTAVE_MAX) {
        octave = value;
    }
}

void zmk_midi_set_transpose(int8_t value) {
    if (value >= ZMK_MIDI_TRANSPOSE_MIN && value <= ZMK_MIDI_TRANSPOSE_MAX) {
        transpose = value;
    }
}

uint8_t zmk_midi_compute_note(uint8_t default_note) {
    /* QMK: note = 12*octave + tone + transpose, tone = keycode - MI_C, and
     * default_note = 12*4 + tone. Computed in uint8_t and masked to 7 bits
     * like midi_compute_note() + midi_send_noteon() (out-of-range wraps). */
    int16_t note = default_note + 12 * (octave - ZMK_MIDI_OCTAVE_DEFAULT) + transpose;
    return (uint8_t)note & 0x7F;
}
