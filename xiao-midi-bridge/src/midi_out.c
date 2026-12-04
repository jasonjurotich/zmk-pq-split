/*
 * Converts decoded MIDI messages into USB-MIDI 1.0 event packets.
 *
 * A USB-MIDI event packet is 4 bytes: [cable << 4 | CIN, b0, b1, b2].
 * The Code Index Number (CIN, MIDI 1.0 USB spec table 4-1) tells the host
 * how many of the 3 MIDI bytes are valid. We use cable 0 only.
 *
 * It also remembers which notes are sounding, so a BLE drop can never leave
 * a note stuck: midi_out_all_notes_off() sends an explicit Note Off for each
 * (some synths ignore CC 123) and then CC 123 on all 16 channels.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>

#include "midi_out.h"
#include "usb_midi1.h"

LOG_MODULE_REGISTER(midi_out, LOG_LEVEL_INF);

#define CIN_2BYTE_SYSCOMMON 0x2
#define CIN_3BYTE_SYSCOMMON 0x3
#define CIN_SYSEX_START     0x4 /* SysEx start or continue, 3 bytes */
#define CIN_SYSEX_END_1     0x5 /* SysEx end with 1 byte, or 1-byte sys common */
#define CIN_SYSEX_END_2     0x6
#define CIN_SYSEX_END_3     0x7
#define CIN_SINGLE_BYTE     0xF /* real-time messages */

#define CC_ALL_NOTES_OFF 123

/* One bit per (channel, note): set on Note On (velocity > 0), cleared on
 * Note Off. Atomic because disconnects and notifications can race. */
static ATOMIC_DEFINE(sounding, 16 * 128);

/* SysEx bytes waiting to fill a 3-byte packet (only the BLE RX thread
 * touches these, except the cleanup in midi_out_all_notes_off()). */
static uint8_t sysex_buf[3];
static uint8_t sysex_len;
static bool in_sysex;

static void send(uint8_t cin, uint8_t b0, uint8_t b1, uint8_t b2)
{
    const uint8_t pkt[4] = {cin & 0x0F, b0, b1, b2};

    /* Dropped silently when USB is not configured or the queue is full */
    (void)usb_midi1_send_packet(pkt);
}

static void track_note(uint8_t status, uint8_t note, uint8_t velocity)
{
    uint8_t type = status & 0xF0;
    int bit = (status & 0x0F) * 128 + (note & 0x7F);

    if (type == 0x90 && velocity > 0) {
        atomic_set_bit(sounding, bit);
    } else if (type == 0x80 || type == 0x90) {
        atomic_clear_bit(sounding, bit);
    }
}

void midi_out_message(const uint8_t *bytes, uint8_t len)
{
    if (len == 0 || bytes[0] < 0x80) {
        return;
    }

    uint8_t s = bytes[0];
    uint8_t d1 = len > 1 ? bytes[1] : 0;
    uint8_t d2 = len > 2 ? bytes[2] : 0;

    if (s < 0xF0) {
        /* Channel voice: the CIN equals the status high nibble */
        if (len > 2) {
            track_note(s, d1, d2);
        }
        send(s >> 4, s, d1, d2);
        return;
    }

    switch (s) {
    case 0xF1: /* MTC quarter frame */
    case 0xF3: /* song select */
        send(CIN_2BYTE_SYSCOMMON, s, d1, 0);
        break;
    case 0xF2: /* song position pointer */
        send(CIN_3BYTE_SYSCOMMON, s, d1, d2);
        break;
    case 0xF6: /* tune request */
        send(CIN_SYSEX_END_1, s, 0, 0);
        break;
    default:
        if (s >= 0xF8) {
            send(CIN_SINGLE_BYTE, s, 0, 0);
        }
        break;
    }
}

void midi_out_sysex_start(void)
{
    in_sysex = true;
    sysex_buf[0] = 0xF0;
    sysex_len = 1;
}

void midi_out_sysex_byte(uint8_t data)
{
    if (!in_sysex) {
        return;
    }
    sysex_buf[sysex_len++] = data & 0x7F;
    if (sysex_len == 3) {
        send(CIN_SYSEX_START, sysex_buf[0], sysex_buf[1], sysex_buf[2]);
        sysex_len = 0;
    }
}

void midi_out_sysex_end(void)
{
    if (!in_sysex) {
        return;
    }
    /* The final packet carries 1-3 bytes, the last being F7 */
    sysex_buf[sysex_len++] = 0xF7;
    switch (sysex_len) {
    case 1:
        send(CIN_SYSEX_END_1, sysex_buf[0], 0, 0);
        break;
    case 2:
        send(CIN_SYSEX_END_2, sysex_buf[0], sysex_buf[1], 0);
        break;
    default:
        send(CIN_SYSEX_END_3, sysex_buf[0], sysex_buf[1], sysex_buf[2]);
        break;
    }
    in_sysex = false;
    sysex_len = 0;
}

void midi_out_all_notes_off(void)
{
    /* Close a SysEx cut off mid-message so the host parser recovers */
    midi_out_sysex_end();

    int sent = 0;

    for (int bit = 0; bit < 16 * 128; bit++) {
        if (atomic_test_and_clear_bit(sounding, bit)) {
            uint8_t ch = bit / 128;

            send(0x8, 0x80 | ch, bit % 128, 0);
            sent++;
        }
    }

    for (uint8_t ch = 0; ch < 16; ch++) {
        send(0xB, 0xB0 | ch, CC_ALL_NOTES_OFF, 0);
    }

    LOG_INF("all notes off (%d explicit note-offs)", sent);
}
