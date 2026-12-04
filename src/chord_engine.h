/*
 * One-key MIDI chord engine: pure logic, no ZMK/Zephyr dependencies, so it
 * also builds on the host for tests (tests/chord_engine_test.c).
 * Port of the QMK Sweep firmware's chords.c (boardsource-unicorne-vial/
 * firmware-source/sweep/chords.c). Key indices are the chords.h enum,
 * CH_* in dt-bindings/zmk/midi.h.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Called for every Note On (on = true) / Note Off the engine wants sent. */
typedef void (*chord_send_fn)(bool on, uint8_t note);

/* legato_ms = chords.c CHORD_LEGATO_MS (300 there). Clears all state. */
void chord_engine_init(chord_send_fn send, uint16_t legato_ms);

/* process_chords(): one chord key press/release. octave/transpose are QMK's
 * midi_config values at this moment (octave index 0..9, default 4).
 * Returns false if index is not a chord key. */
bool chord_engine_key(uint8_t index, bool pressed, uint32_t now_ms, uint8_t octave,
                      int8_t transpose);

/* chords_task(): ends expired legato windows. */
void chord_engine_task(uint32_t now_ms);

/* ms until the next legato window ends (>= 1), or -1 if none is pending.
 * Lets the ZMK glue run chord_engine_task() from a timer instead of QMK's
 * every-scan housekeeping. */
int32_t chord_engine_next_timeout(uint32_t now_ms);
