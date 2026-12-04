/*
 * Status LED on the XIAO's RGB LED (three active-low GPIOs: led0 red,
 * led1 green, led2 blue). A delayable work item does the blinking.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#include "led.h"

#define BLINK_MS 250

static const struct gpio_dt_spec red = GPIO_DT_SPEC_GET_OR(DT_ALIAS(led0), gpios, {0});
static const struct gpio_dt_spec blue = GPIO_DT_SPEC_GET_OR(DT_ALIAS(led2), gpios, {0});

static atomic_t cur_state;
static atomic_t phase; /* blink counter, reset on every state change */
static struct k_work_delayable blink_work;

static void set_pin(const struct gpio_dt_spec *led, bool on)
{
    if (led->port != NULL) {
        gpio_pin_set_dt(led, on ? 1 : 0);
    }
}

static void blink_handler(struct k_work *work)
{
    ARG_UNUSED(work);
    atomic_val_t n = atomic_inc(&phase);
    bool on = (n & 1) == 0;

    switch ((enum led_state)atomic_get(&cur_state)) {
    case LED_SCANNING:
        set_pin(&red, false);
        set_pin(&blue, on);
        break;
    case LED_PAIRING:
        set_pin(&red, on);
        set_pin(&blue, on);
        break;
    case LED_STREAMING:
        set_pin(&red, false);
        set_pin(&blue, true);
        return; /* steady: no reschedule */
    case LED_CLEARED:
        set_pin(&blue, false);
        set_pin(&red, on);
        if (n >= 5) {
            atomic_set(&cur_state, LED_SCANNING);
        }
        break;
    }
    k_work_reschedule(&blink_work, K_MSEC(BLINK_MS));
}

int led_init(void)
{
    const struct gpio_dt_spec *leds[] = {&red, &blue};

    for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
        if (leds[i]->port != NULL && gpio_is_ready_dt(leds[i])) {
            gpio_pin_configure_dt(leds[i], GPIO_OUTPUT_INACTIVE);
        }
    }
    k_work_init_delayable(&blink_work, blink_handler);
    led_set(LED_SCANNING);
    return 0;
}

/* Blocking diagnostic code: blue off, red blinks `count` times, repeated
 * `repeats` times with a pause between groups. Used for USB failures (the
 * release build has no logs), before BLE starts or from main's watchdog. */
void led_error_code(int count, int repeats)
{
    k_work_cancel_delayable(&blink_work);
    set_pin(&blue, false);
    for (int r = 0; r < repeats; r++) {
        for (int i = 0; i < count; i++) {
            set_pin(&red, true);
            k_msleep(200);
            set_pin(&red, false);
            k_msleep(250);
        }
        k_msleep(1200);
    }
    led_set(LED_SCANNING);
}

void led_set(enum led_state state)
{
    /* Keep the bond-cleared signal visible until it finishes */
    if (atomic_get(&cur_state) == LED_CLEARED && state == LED_SCANNING) {
        return;
    }
    atomic_set(&cur_state, state);
    atomic_set(&phase, 0);
    k_work_reschedule(&blink_work, K_NO_WAIT);
}
