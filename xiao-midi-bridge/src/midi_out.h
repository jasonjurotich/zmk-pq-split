/*
 * MIDI byte stream -> USB-MIDI 1.0 event packets, plus stuck-note safety.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MIDI_OUT_H_
#define MIDI_OUT_H_

#include <stdint.h>

/* One complete non-SysEx MIDI message (1-3 bytes, status byte first). */
void midi_out_message(const uint8_t *bytes, uint8_t len);

/* SysEx: start (emits F0), each data byte, end (emits F7). */
void midi_out_sysex_start(void);
void midi_out_sysex_byte(uint8_t data);
void midi_out_sysex_end(void);

/*
 * Silence everything: Note Off for every note we saw go on, then
 * All Notes Off (CC 123) on all 16 channels. Call on BLE disconnect.
 */
void midi_out_all_notes_off(void);

#endif /* MIDI_OUT_H_ */
