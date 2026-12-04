/*
 * Chord engine, ported line for line from the QMK Sweep chords.c (see
 * chord_engine.h). Differences are only in plumbing: notes go through a
 * callback, time is passed in (uint32 ms instead of QMK's 16-bit timer), and
 * the channel is fixed (QMK chords.c records midi_config.channel per chord,
 * which nothing on the board ever changes).
 */

#include "chord_engine.h"

#include <string.h>
#include <dt-bindings/zmk/midi.h>

#define NUM_ROOTS 15      /* CH_C .. CH_E_HI */
#define MAX_CHORD_NOTES 10 /* bass + root, 3rd, 5th, 6th, 7th, maj7, 9th */

static chord_send_fn send_note;
static uint16_t legato_ms;

/* held chord-type keys, one bit per index from CH_MIN (CH_B4 is bit 17) */
static uint32_t type_mask;

/* what each root key actually sent, so its release stops exactly those notes
 * even if the chord-type keys or the octave changed meanwhile */
static uint8_t held_notes[NUM_ROOTS][MAX_CHORD_NOTES];
static uint8_t held_count[NUM_ROOTS];

/* how many held chords use each note: a shared note (E in both C and Em)
 * only stops once every chord using it is released */
static uint8_t note_refs[128];

/* one bit per root: physically held down / released but still sounding */
static uint16_t roots_down;
static uint16_t roots_pending;
static uint32_t released_at[NUM_ROOTS];

static bool type_held(uint8_t index) { return type_mask & (1ul << (index - CH_MIN)); }

/* chords.c add_note(): drops out-of-range notes and duplicates */
static void add_note(uint8_t idx, int16_t note) {
    if (note < 0 || note > 127 || held_count[idx] >= MAX_CHORD_NOTES) {
        return;
    }
    for (uint8_t i = 0; i < held_count[idx]; i++) {
        if (held_notes[idx][i] == note) {
            return;
        }
    }
    held_notes[idx][held_count[idx]++] = (uint8_t)note;
}

/* chords.c chord_on() */
static void chord_on(uint8_t idx, uint8_t octave, int8_t transpose) {
    static const uint8_t pitch[NUM_ROOTS] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 2, 4};
    static const uint8_t oct_up[NUM_ROOTS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1};

    /* same formula QMK uses for MI_ notes: default octave 4 puts CH_C on 48 */
    int16_t root = 12 * (octave + oct_up[idx]) + pitch[idx] + transpose;

    /* third: sus4 > sus2 > minor/diminished > major */
    int8_t third = 4;
    if (type_held(CH_MIN) || type_held(CH_DIM)) third = 3;
    if (type_held(CH_SUS2)) third = 2;
    if (type_held(CH_SUS4)) third = 5;

    /* fifth: diminished or augmented, else perfect; FLAT5 last so it wins
     * over aug and keeps the major third (dominant 7b5) */
    int8_t fifth = 7;
    if (type_held(CH_DIM)) fifth = 6;
    if (type_held(CH_AUG)) fifth = 8;
    if (type_held(CH_FLAT5)) fifth = 6;

    held_count[idx] = 0;

    /* one bass note below the chord, fixed priority if several are held */
    if (type_held(CH_B3)) {
        add_note(idx, root + third - 12);
    } else if (type_held(CH_B5)) {
        add_note(idx, root + fifth - 12);
    } else if (type_held(CH_B7)) {
        add_note(idx, root + (type_held(CH_MAJ7) ? 11 : 10) - 12); /* Cmaj7/B, D7/C */
    } else if (type_held(CH_B9)) {
        add_note(idx, root + 14 - 24); /* two octaves down: C/D, G/A */
    } else if (type_held(CH_B4)) {
        add_note(idx, root + 5 - 12); /* Eb7/Ab */
    } else if (type_held(CH_BASS)) {
        add_note(idx, root - 12);
    }

    add_note(idx, root);
    add_note(idx, root + third);
    add_note(idx, root + fifth);
    if (type_held(CH_6)) add_note(idx, root + 9);     /* DIM + 6 = dim7 */
    if (type_held(CH_7)) add_note(idx, root + 10);    /* DIM + 7 = m7b5 */
    if (type_held(CH_MAJ7)) add_note(idx, root + 11);
    /* FLAT9 replaces the ninth; with ADD9 also held it is a sharp ninth */
    if (type_held(CH_FLAT9)) {
        add_note(idx, root + (type_held(CH_ADD9) ? 15 : 13));
    } else if (type_held(CH_ADD9)) {
        add_note(idx, root + 14);
    }

    for (uint8_t i = 0; i < held_count[idx]; i++) {
        uint8_t note = held_notes[idx][i];
        if (note_refs[note] < 255) note_refs[note]++;
        send_note(true, note);
    }
}

/* chords.c chord_off(): a note stops only when its last user lets go */
static void chord_off(uint8_t idx) {
    for (uint8_t i = 0; i < held_count[idx]; i++) {
        uint8_t note = held_notes[idx][i];
        if (note_refs[note] == 0) continue;
        if (--note_refs[note] == 0) {
            send_note(false, note);
        }
    }
    held_count[idx] = 0;
}

/* chords.c release_pending(): stop every chord ringing in its legato window */
static void release_pending(void) {
    for (uint8_t i = 0; i < NUM_ROOTS; i++) {
        if (roots_pending & (1u << i)) chord_off(i);
    }
    roots_pending = 0;
}

void chord_engine_task(uint32_t now_ms) {
    if (!roots_pending) return;
    for (uint8_t i = 0; i < NUM_ROOTS; i++) {
        if ((roots_pending & (1u << i)) && now_ms - released_at[i] >= legato_ms) {
            chord_off(i);
            roots_pending &= ~(1u << i);
        }
    }
}

int32_t chord_engine_next_timeout(uint32_t now_ms) {
    int32_t next = -1;
    for (uint8_t i = 0; i < NUM_ROOTS; i++) {
        if (!(roots_pending & (1u << i))) continue;
        uint32_t elapsed = now_ms - released_at[i];
        int32_t left = elapsed >= legato_ms ? 1 : (int32_t)(legato_ms - elapsed);
        if (next < 0 || left < next) next = left;
    }
    return next;
}

/* chords.c chords_panic(): Note Off for every sounding chord note. Like QMK it
 * leaves roots_down and the held chord-type keys alone. */
static void chords_panic(void) {
    for (uint16_t n = 0; n < 128; n++) {
        if (note_refs[n] > 0) {
            send_note(false, (uint8_t)n);
            note_refs[n] = 0;
        }
    }
    memset(held_count, 0, sizeof(held_count));
    roots_pending = 0;
}

/* chords.c process_chords() */
bool chord_engine_key(uint8_t index, bool pressed, uint32_t now_ms, uint8_t octave,
                      int8_t transpose) {
    if (index <= CH_E_HI) {
        uint8_t idx = index - CH_C;
        uint16_t bit = 1u << idx;
        if (pressed) {
            /* a re-strike (or a root still in its legato window) must not
             * stack a second chord on this key */
            chord_off(idx);
            roots_pending &= ~bit;
            /* LEGATO: new notes ON before the old ones go OFF, so there is no
             * gap, and a note both chords share keeps ringing via note_refs */
            chord_on(idx, octave, transpose);
            release_pending();
            roots_down |= bit;
        } else {
            roots_down &= ~bit;
            if (roots_down) {
                /* another root is already sounding (cross-column overlap
                 * played by hand): stop now, ringing on would smear them */
                chord_off(idx);
            } else {
                /* last root up: keep ringing for legato_ms in case the same
                 * finger is moving to the next root (same-column change) */
                roots_pending |= bit;
                released_at[idx] = now_ms;
            }
        }
        return true;
    }

    /* two ranges: the 2026-09-17 keys sit after CH_PANIC in the enum */
    if ((index >= CH_MIN && index <= CH_B5) || (index >= CH_FLAT5 && index <= CH_B4)) {
        uint32_t bit = 1ul << (index - CH_MIN);
        if (pressed) {
            type_mask |= bit;
        } else {
            type_mask &= ~bit;
        }
        return true;
    }

    if (index == CH_PANIC) {
        if (pressed) chords_panic();
        return true;
    }

    return false;
}

void chord_engine_init(chord_send_fn send, uint16_t legato) {
    send_note = send;
    legato_ms = legato;
    type_mask = 0;
    roots_down = 0;
    roots_pending = 0;
    memset(held_count, 0, sizeof(held_count));
    memset(note_refs, 0, sizeof(note_refs));
}
