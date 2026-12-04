/*
 * Host unit test for src/chord_engine.c (plain C, no Zephyr). Expected notes
 * are derived by hand from the QMK Sweep chords.c. Run from the repo root:
 *   cc -std=c11 -Wall -Wextra -Werror -Iinclude -Isrc -o /tmp/chord_test \
 *      tests/chord_engine_test.c src/chord_engine.c && /tmp/chord_test
 */

#include <stdio.h>
#include <string.h>
#include <dt-bindings/zmk/midi.h>

#include "chord_engine.h"

static char log_buf[512];
static int failures;

static void record(bool on, uint8_t note) {
    char item[16];
    snprintf(item, sizeof(item), "%s%s%u", log_buf[0] ? " " : "", on ? "+" : "-", note);
    strncat(log_buf, item, sizeof(log_buf) - strlen(log_buf) - 1);
}

static void expect(const char *what, const char *want) {
    if (strcmp(log_buf, want) != 0) {
        printf("FAIL %s\n  want: %s\n  got:  %s\n", what, want, log_buf);
        failures++;
    } else {
        printf("ok   %-34s %s\n", what, want);
    }
    log_buf[0] = 0;
}

/* default QMK state: octave index 4 (MI_OCT_2), transpose 0 */
static void key(uint8_t k, bool down, uint32_t t) { chord_engine_key(k, down, t, 4, 0); }

/* press the modifiers, strike root, release root after the legato window */
static void chord(const uint8_t *mods, int n, uint8_t root) {
    chord_engine_init(record, 300);
    for (int i = 0; i < n; i++) key(mods[i], true, 0);
    key(root, true, 0);
}

int main(void) {
    chord(NULL, 0, CH_C);
    expect("C", "+48 +52 +55");
    chord((uint8_t[]){CH_MIN}, 1, CH_C);
    expect("C + min", "+48 +51 +55");
    chord((uint8_t[]){CH_7, CH_BASS}, 2, CH_C);
    expect("C + 7 + bass", "+36 +48 +52 +55 +58");
    chord((uint8_t[]){CH_MAJ7}, 1, CH_G);
    expect("G + maj7", "+55 +59 +62 +66");
    chord((uint8_t[]){CH_ADD9}, 1, CH_C_HI);
    expect("C_HI + add9", "+60 +64 +67 +74");
    chord((uint8_t[]){CH_7, CH_FLAT9, CH_ADD9}, 3, CH_C);
    expect("C + 7 + flat9 + add9 (7#9)", "+48 +52 +55 +58 +63");
    chord((uint8_t[]){CH_7, CH_FLAT5}, 2, CH_C);
    expect("C + 7 + flat5 (C7b5)", "+48 +52 +54 +58");
    chord((uint8_t[]){CH_DIM, CH_6}, 2, CH_B);
    expect("B + dim + 6 (Bdim7)", "+59 +62 +65 +68");
    chord((uint8_t[]){CH_B9}, 1, CH_C);
    expect("C + b9 bass (C/D)", "+38 +48 +52 +55");
    chord((uint8_t[]){CH_B7}, 1, CH_D);
    expect("D + b7 bass (D7/C)", "+48 +50 +54 +57");

    /* octave/transpose follow layer 8 exactly like chords.c */
    chord_engine_init(record, 300);
    chord_engine_key(CH_C, true, 0, 4, 3);
    expect("C, transpose +3", "+51 +55 +58");
    chord_engine_init(record, 300);
    chord_engine_key(CH_BASS, true, 0, 0, 0);
    chord_engine_key(CH_C, true, 0, 0, 0);
    expect("C + bass, octave -2 (bass < 0 dropped)", "+0 +4 +7");

    /* release uses the notes sent at press, even after the octave changed */
    chord_engine_key(CH_C, false, 10, 6, 0);
    chord_engine_task(310);
    expect("release after octave change", "-0 -4 -7");

    /* legato: C released, E struck 100 ms later: E on first, then C off;
     * the shared E (52) keeps sounding (Note On again, no Note Off) */
    chord_engine_init(record, 300);
    key(CH_C, true, 0);
    key(CH_C, false, 50);
    chord_engine_task(149);
    key(CH_E, true, 150);
    expect("legato C -> E", "+48 +52 +55 +52 +56 +59 -48 -55");
    if (chord_engine_next_timeout(150) != -1) {
        printf("FAIL nothing should be pending\n");
        failures++;
    }

    /* rest: the window runs out at exactly 300 ms */
    key(CH_E, false, 1000);
    chord_engine_task(1299);
    expect("E still ringing at 299 ms", "");
    if (chord_engine_next_timeout(1299) != 1) {
        printf("FAIL next timeout should be 1 ms\n");
        failures++;
    }
    chord_engine_task(1300);
    expect("E stops at 300 ms", "-52 -56 -59");

    /* cross-column overlap: C held, A struck, C released -> C stops now */
    chord_engine_init(record, 300);
    key(CH_C, true, 0);
    key(CH_A, true, 10);
    key(CH_C, false, 20);
    expect("overlap C + A, C up", "+48 +52 +55 +57 +61 +64 -48 -52 -55");

    /* panic: every sounding chord note off, layer state untouched */
    key(CH_PANIC, true, 30);
    expect("panic", "-57 -61 -64");
    key(CH_A, false, 40);
    chord_engine_task(1000);
    expect("A release after panic sends nothing", "");

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
