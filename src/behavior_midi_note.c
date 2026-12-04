/*
 * &midi NOTE: press = Note On, release = Note Off, over BLE-MIDI.
 * NOTE is the MIDI note at QMK's default octave/transpose (60 = middle C);
 * layer 8's &midi_ctl keys shift it exactly like QMK's MI_OCT_* / MI_TRNS_*.
 */

#define DT_DRV_COMPAT zmk_behavior_midi_note

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "zmk_ble_midi.h"

LOG_MODULE_DECLARE(zmk_ble_midi, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#define NOTE_ON (0x90 | (CONFIG_ZMK_BLE_MIDI_CHANNEL - 1))
#define NOTE_OFF (0x80 | (CONFIG_ZMK_BLE_MIDI_CHANNEL - 1))
#define NOT_SOUNDING 0xFF

/* QMK tone_status[]: the note each tone actually sent, so its Note Off uses
 * that number even if the octave/transpose changed while the key was held,
 * and a second press of a tone that is already sounding sends nothing. */
static uint8_t tone_status[128] = {[0 ... 127] = NOT_SOUNDING};

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    uint8_t tone = binding->param1 & 0x7F;
    if (tone_status[tone] != NOT_SOUNDING) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    uint8_t note = zmk_midi_compute_note(tone);
    tone_status[tone] = note;
    LOG_DBG("note on %d", note);
    zmk_ble_midi_send3_timed(NOTE_ON, note, CONFIG_ZMK_BLE_MIDI_VELOCITY,
                             zmk_ble_midi_event_cycles(event.timestamp));
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    uint8_t tone = binding->param1 & 0x7F;
    uint8_t note = tone_status[tone];
    if (note == NOT_SOUNDING) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    tone_status[tone] = NOT_SOUNDING;
    LOG_DBG("note off %d", note);
    /* QMK sends its Note Off with the current velocity, not 0. */
    zmk_ble_midi_send3_timed(NOTE_OFF, note, CONFIG_ZMK_BLE_MIDI_VELOCITY,
                             zmk_ble_midi_event_cycles(event.timestamp));
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_midi_note_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
};

#define MIDI_NOTE_INST(n)                                                                          \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                      \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_midi_note_api);

DT_INST_FOREACH_STATUS_OKAY(MIDI_NOTE_INST)

#endif
