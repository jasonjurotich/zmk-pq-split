/*
 * &chord CH_*: ZMK glue for chord_engine.c (port of the QMK Sweep chords.c).
 * - process_record_user() -> process_chords()  becomes  binding press/release
 * - housekeeping_task_user() -> chords_task()  becomes  a k_work_delayable that
 *   fires when the next legato window ends (instead of polling every scan).
 * Behaviors, keymap events and the system work queue all run on the same
 * thread, so the engine needs no locking.
 */

#define DT_DRV_COMPAT zmk_behavior_midi_chord

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "chord_engine.h"
#include "zmk_ble_midi.h"

LOG_MODULE_DECLARE(zmk_ble_midi, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#define NOTE_ON (0x90 | (CONFIG_ZMK_BLE_MIDI_CHANNEL - 1))
#define NOTE_OFF (0x80 | (CONFIG_ZMK_BLE_MIDI_CHANNEL - 1))

/* Key event time for the timing log; 0 = "now" (timer-driven Note Offs). */
static uint32_t current_event_cycles;

static void legato_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(legato_work, legato_work_handler);

/* chords.c sends Note On at midi_config.velocity (127) and Note Off at 0. */
static void send_note(bool on, uint8_t note) {
    LOG_DBG("chord note %s %d", on ? "on" : "off", note);
    zmk_ble_midi_send3_timed(on ? NOTE_ON : NOTE_OFF, note, on ? CONFIG_ZMK_BLE_MIDI_VELOCITY : 0,
                             current_event_cycles);
}

/* (Re)arm the timer for the earliest pending legato window, if any. */
static void schedule_legato(void) {
    int32_t ms = chord_engine_next_timeout(k_uptime_get_32());
    if (ms >= 0) {
        k_work_reschedule(&legato_work, K_MSEC(ms));
    }
}

static void legato_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    current_event_cycles = 0;
    chord_engine_task(k_uptime_get_32());
    schedule_legato();
}

static int chord_key(struct zmk_behavior_binding *binding,
                     struct zmk_behavior_binding_event *event, bool pressed) {
    current_event_cycles = zmk_ble_midi_event_cycles(event->timestamp);
    /* Engine time comes from the key event's own timestamp, like QMK's
     * timer_read() at process_record time. */
    if (!chord_engine_key((uint8_t)binding->param1, pressed, (uint32_t)event->timestamp,
                          zmk_midi_octave(), zmk_midi_transpose())) {
        LOG_WRN("unknown chord key %u", binding->param1);
    }
    current_event_cycles = 0;
    schedule_legato();
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    return chord_key(binding, &event, true);
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    return chord_key(binding, &event, false);
}

/* One engine shared by every &chord instance (a keymap normally has one). */
static int midi_chord_init(const struct device *dev) {
    ARG_UNUSED(dev);
    static bool done;
    if (!done) {
        chord_engine_init(send_note, CONFIG_ZMK_BLE_MIDI_CHORD_LEGATO_MS);
        done = true;
    }
    return 0;
}

static const struct behavior_driver_api behavior_midi_chord_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
};

#define MIDI_CHORD_INST(n)                                                                         \
    BEHAVIOR_DT_INST_DEFINE(n, midi_chord_init, NULL, NULL, NULL, POST_KERNEL,                     \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_midi_chord_api);

DT_INST_FOREACH_STATUS_OKAY(MIDI_CHORD_INST)

#endif
