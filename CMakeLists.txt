# ZMK module: BLE-MIDI glue + &midi, &midi_ctl, &chord behaviors.
# The BLE-MIDI GATT service itself comes from the zephyr-ble-midi module
# (perarnia/zephyr-ble-midi, MIT), pulled in as a separate west project.
#
# include/ holds dt-bindings/zmk/midi.h. The devicetree preprocessor already
# sees it through the dts_root "." in zephyr/module.yml (Zephyr adds
# <dts_root>/include); this line makes it visible to the C sources too.
zephyr_include_directories(include)

if(CONFIG_ZMK_BLE_MIDI)
  # `app` is ZMK's own target, which gives these sources ZMK's include paths.
  target_sources(app PRIVATE src/zmk_ble_midi.c src/midi_state.c)
  target_sources_ifdef(CONFIG_ZMK_USB_MIDI app PRIVATE src/usb_midi.c)
  target_sources_ifdef(CONFIG_ZMK_USB_MIDI_BATTERY app PRIVATE src/battery_sysex.c)
  target_sources_ifdef(CONFIG_ZMK_BEHAVIOR_MIDI_NOTE app PRIVATE src/behavior_midi_note.c)
  target_sources_ifdef(CONFIG_ZMK_BEHAVIOR_MIDI_CTL app PRIVATE src/behavior_midi_ctl.c)
  target_sources_ifdef(CONFIG_ZMK_BEHAVIOR_MIDI_CHORD app PRIVATE
    src/chord_engine.c src/behavior_midi_chord.c)
endif()

# pqlink: post-quantum split link (PQLINK.md). The crypto is the Rust crate in
# pqlink/ (RustCrypto ML-KEM-768, X25519, HKDF-SHA-384, AES-256-GCM), built
# here as a no_std static library for the Cortex-M4F and linked into ZMK.
if(CONFIG_ZMK_PQLINK)
  find_program(PQLINK_CARGO cargo HINTS $ENV{HOME}/.cargo/bin REQUIRED)
  set(PQLINK_DIR ${CMAKE_CURRENT_LIST_DIR}/pqlink)
  set(PQLINK_TARGET_DIR ${CMAKE_BINARY_DIR}/pqlink-target)
  set(PQLINK_LIB ${PQLINK_TARGET_DIR}/thumbv7em-none-eabihf/release/libpqlink.a)
  add_custom_command(
    OUTPUT ${PQLINK_LIB}
    # Always the stable compiler (owner 2026-12-05): the Mac default is nightly
    # (parallel compiling for the other repos), and nightly produced a 7 KB
    # different crypto library that never passed the test pair.
    COMMAND ${CMAKE_COMMAND} -E env RUSTUP_TOOLCHAIN=stable
            ${PQLINK_CARGO} build --release --locked --target thumbv7em-none-eabihf
            --manifest-path ${PQLINK_DIR}/Cargo.toml --target-dir ${PQLINK_TARGET_DIR}
    DEPENDS ${PQLINK_DIR}/Cargo.toml ${PQLINK_DIR}/Cargo.lock
            ${PQLINK_DIR}/src/lib.rs ${PQLINK_DIR}/src/ffi.rs
    COMMENT "pqlink: building the Rust crypto library"
    VERBATIM)
  add_custom_target(pqlink_rust DEPENDS ${PQLINK_LIB})
  add_library(pqlink_rs STATIC IMPORTED GLOBAL)
  set_target_properties(pqlink_rs PROPERTIES IMPORTED_LOCATION ${PQLINK_LIB})
  add_dependencies(pqlink_rs pqlink_rust)
  add_dependencies(app pqlink_rust)
  target_link_libraries(app PRIVATE pqlink_rs)
  if(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    target_sources(app PRIVATE src/pqlink_central.c)
  else()
    target_sources(app PRIVATE src/pqlink_peripheral.c)
  endif()
  target_sources_ifdef(CONFIG_ZMK_PQLINK_TEST_ISOLATED app PRIVATE src/pqlink_test_boot.c)
endif()
