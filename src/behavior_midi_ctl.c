/*
 * &midi_ctl CMD ARG: layer 8's octave/transpose keys. Port of the
 * QK_MIDI_OCTAVE_* / QK_MIDI_TRANSPOSE_* cases of QMK process_midi()
 * (quantum/process_keycode/process_midi.c). Acts on press only, like QMK;
 * new values apply to the NEXT &midi / &chord press (held notes keep theirs).
 * Constants: include/dt-bindings/zmk/midi.h.
 */

#define DT_DRV_COMPAT zmk_behavior_midi_ctl

#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <dt-bindings/zmk/midi.h>

#include "zmk_ble_midi.h"

LOG_MODULE_DECLARE(zmk_ble_midi, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    uint8_t octave = zmk_midi_octave();
    int8_t transpose = zmk_midi_transpose();

    switch (binding->param1) {
    case MIDI_OCT_SET: /* MI_OCT_N2..MI_OCT_7 */
        zmk_midi_set_octave((uint8_t)binding->param2);
        break;
    case MIDI_OCT_UP: /* QK_MIDI_OCTAVE_UP: only below the top octave */
        if (octave < ZMK_MIDI_OCTAVE_MAX) {
            zmk_midi_set_octave(octave + 1);
        }
        break;
    case MIDI_OCT_DOWN: /* QK_MIDI_OCTAVE_DOWN: only above octave index 0 */
        if (octave > 0) {
            zmk_midi_set_octave(octave - 1);
        }
        break;
    case MIDI_TRNS_SET: /* MI_TRNS_N6..MI_TRNS_6, param2 carried as +6 */
        zmk_midi_set_transpose((int8_t)binding->param2 - 6);
        break;
    case MIDI_TRNS_UP: /* QK_MIDI_TRANSPOSE_UP, clamped to +6 */
        zmk_midi_set_transpose(transpose + 1);
        break;
    case MIDI_TRNS_DOWN: /* QK_MIDI_TRANSPOSE_DOWN, clamped to -6 */
        zmk_midi_set_transpose(transpose - 1);
        break;
    default:
        LOG_WRN("unknown midi_ctl command %u", binding->param1);
        return -ENOTSUP;
    }
    LOG_DBG("midi octave %d transpose %d", zmk_midi_octave(), zmk_midi_transpose());
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_midi_ctl_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
};

#define MIDI_CTL_INST(n)                                                                           \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_midi_ctl_api);

DT_INST_FOREACH_STATUS_OKAY(MIDI_CTL_INST)

#endif
