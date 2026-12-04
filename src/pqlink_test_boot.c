/* pqlink test boards only (CONFIG_ZMK_PQLINK_TEST_ISOLATED): typing 'B' on
 * the USB log port restarts the board into its UF2 bootloader, so a test
 * board without a reset button (a bare nice!nano) is reflashed from the Mac.
 * 0x57 in GPREGRET = "enter UF2 mode" for the Adafruit nRF52 bootloader that
 * the nice!nano and XIAO use. Never built into the real keyboard. */

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>
#include <hal/nrf_power.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>

#define UF2_MAGIC 0x57

static void boot_watch(void *a, void *b, void *c) {
    const struct device *console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
    while (!device_is_ready(console)) {
        k_sleep(K_SECONDS(1));
    }
    for (;;) {
        unsigned char ch;
        while (uart_poll_in(console, &ch) == 0) {
            if (ch == 'K' && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)) {
                /* Fake one key tap at position 0 (a bare test board has no keys). */
                raise_zmk_position_state_changed((struct zmk_position_state_changed){
                    .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
                    .position = 0, .state = true, .timestamp = k_uptime_get()});
                k_sleep(K_MSEC(60));
                raise_zmk_position_state_changed((struct zmk_position_state_changed){
                    .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
                    .position = 0, .state = false, .timestamp = k_uptime_get()});
                printk("pqlink test: fake key tap sent\n");
            }
            if (ch == 'B') {
                nrf_power_gpregret_set(NRF_POWER, 0, UF2_MAGIC);
                k_sleep(K_MSEC(50));
                sys_reboot(SYS_REBOOT_WARM);
            }
        }
        k_sleep(K_MSEC(100));
    }
}

K_THREAD_DEFINE(pqlink_test_boot, 1024, boot_watch, NULL, NULL, NULL,
                K_LOWEST_APPLICATION_THREAD_PRIO, 0, 2000);
