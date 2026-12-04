# XIAO nRF52840 BLE-MIDI -> USB MIDI bridge (standalone Zephyr application)
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(xiao_midi_bridge C)

target_sources(app PRIVATE
    src/main.c
    src/ble_central.c
    src/gatt_midi.c
    src/midi_out.c
    src/usb_dev.c
    src/usb_midi1.c
    src/usb_midi1_desc.c
    src/led.c
    src/bonds.c
)

# BLE-MIDI packet parser from perarnia/zephyr-ble-midi (MIT). Only the
# packet encode/decode file is used; the rest of that library is a
# peripheral-side GATT service we do not need.
if(DEFINED ZEPHYR_ZEPHYR_BLE_MIDI_MODULE_DIR)
    set(BLE_MIDI_DIR ${ZEPHYR_ZEPHYR_BLE_MIDI_MODULE_DIR})
else()
    set(BLE_MIDI_DIR ${ZEPHYR_BASE}/../modules/lib/zephyr-ble-midi)
endif()
if(NOT EXISTS ${BLE_MIDI_DIR}/ble_midi/src/ble_midi_packet.c)
    message(FATAL_ERROR "zephyr-ble-midi not found at ${BLE_MIDI_DIR}")
endif()
target_sources(app PRIVATE ${BLE_MIDI_DIR}/ble_midi/src/ble_midi_packet.c)
target_include_directories(app PRIVATE ${BLE_MIDI_DIR}/ble_midi/src)
