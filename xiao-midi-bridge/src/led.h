/*
 * XIAO RGB status LED.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LED_H_
#define LED_H_

enum led_state {
    LED_SCANNING,  /* blue blink: looking for / connecting to the keyboard */
    LED_PAIRING,   /* blue + red blink: connected, securing / discovering */
    LED_STREAMING, /* solid blue: subscribed, MIDI flows to USB */
    LED_CLEARED,   /* 3 red blinks: bonds were just erased */
};

int led_init(void);
void led_set(enum led_state state);
/* Blocking: red blinks `count` times, `repeats` groups (USB diagnostics). */
void led_error_code(int count, int repeats);

#endif /* LED_H_ */
