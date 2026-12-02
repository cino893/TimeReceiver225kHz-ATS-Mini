function(eczas_add_test name src)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE eczas_core)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(${name} PRIVATE c_std_11)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

eczas_add_test(crc_check_value test_crc.c)
eczas_add_test(frame_encode_vectors test_frame_encode.c)
eczas_add_test(frame_decode_vectors test_frame_decode.c)
eczas_add_test(rs_exhaustive_1_2 test_rs_exhaustive.c)
eczas_add_test(rs_random_3 test_rs_random3.c)
eczas_add_test(rs_false_accept_4_6 test_rs_false.c)
eczas_add_test(demod_stats test_demod_stats.c)

# Needs the host synthesizer. The other demod tests are registered in
# the top-level CMakeLists; this one stays here with them in ctest.
add_executable(demod_clock test_demod_clock.c)
target_link_libraries(demod_clock PRIVATE eczas_hostsim m)
target_include_directories(demod_clock PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(demod_clock PRIVATE c_std_11)
add_test(NAME demod_clock COMMAND demod_clock)

# False OK* times from an unbounded chase / slip search. Links the host
# synthesizer the same way demod_clock does.
add_executable(demod_false_accept test_demod_false.c)
target_link_libraries(demod_false_accept PRIVATE eczas_hostsim m)
target_include_directories(demod_false_accept PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(demod_false_accept PRIVATE c_std_11)
add_test(NAME demod_false_accept COMMAND demod_false_accept)

# Header-only divider check. hal_esp32.c is not part of the host build.
add_executable(lo_check test_lo_check.c)
target_include_directories(lo_check PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(lo_check PRIVATE c_std_11)
add_test(NAME lo_check COMMAND lo_check)

# Header-only HAL arithmetic (split 64-bit adds, sample regression, PPS edges).
add_executable(hal_math test_hal_math.c)
target_include_directories(hal_math PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(hal_math PRIVATE c_std_11)
add_test(NAME hal_math COMMAND hal_math)

# Demodulator parameter validation, defensive no-ops, and chunk-size invariance.
add_executable(core_edge test_core_edge.c)
target_link_libraries(core_edge PRIVATE eczas_hostsim m)
target_include_directories(core_edge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(core_edge PRIVATE c_std_11)
add_test(NAME core_edge COMMAND core_edge)

# Pure-C simultaneous wideband AM radio + clock DDC DSP module tests.
add_executable(am_radio_dsp
    ${CMAKE_SOURCE_DIR}/firmware/test/test_am_radio_dsp.c
    ${CMAKE_SOURCE_DIR}/firmware/src/am_radio_dsp.c)
target_link_libraries(am_radio_dsp PRIVATE m)
target_include_directories(am_radio_dsp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(am_radio_dsp PRIVATE c_std_11)
add_test(NAME am_radio_dsp COMMAND am_radio_dsp)

# Pure-C NTPv4 Stratum-1, streaming WAV, SPSC ringbuf, JSON, and WIFI CLI tests.
add_executable(net_proto
    ${CMAKE_SOURCE_DIR}/firmware/test/test_net_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/net_proto.c)
target_link_libraries(net_proto PRIVATE m)
target_include_directories(net_proto PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(net_proto PRIVATE c_std_11)
add_test(NAME net_proto COMMAND net_proto)

# Pure-C TinyUSB Plug-and-Play USB modes: mode/PID table, USB MODE / BOOTLOADER CLI,
# 1200-baud + esptool line-state triggers, $GPZDA, 2x upsampler, 988.7 Hz notch, SPSC ring.
add_executable(usb_mode_proto
    ${CMAKE_SOURCE_DIR}/firmware/test/test_usb_mode_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/usb_mode_proto.c)
target_link_libraries(usb_mode_proto PRIVATE m)
target_include_directories(usb_mode_proto PRIVATE
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(usb_mode_proto PRIVATE c_std_11)
add_test(NAME usb_mode_proto COMMAND usb_mode_proto)

# Pure-C ATS-Mini V4 SI4732 protocol, Polish UTF-8 font, rotary encoder, battery curve & RGB565 UI tests.
add_executable(ats_mini
    ${CMAKE_SOURCE_DIR}/firmware/test/test_ats_mini.c
    ${CMAKE_SOURCE_DIR}/firmware/src/usb_mode_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/si4732_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_font.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_ui.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_render.c)
target_link_libraries(ats_mini PRIVATE m)
target_include_directories(ats_mini PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(ats_mini PRIVATE c_std_11)
add_test(NAME ats_mini COMMAND ats_mini)

# ATS-Mini V4 web simulator parity harness (site/test_ats_sim.mjs drives it in CI);
# the selfcheck verifies 17-row DMA strips == full frame on all 5 screens.
add_executable(ats_sim_dump
    ${CMAKE_SOURCE_DIR}/firmware/test/sim_dump_frames.c
    ${CMAKE_SOURCE_DIR}/firmware/src/usb_mode_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/si4732_proto.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_font.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_ui.c
    ${CMAKE_SOURCE_DIR}/firmware/src/ats_mini_render.c)
target_link_libraries(ats_sim_dump PRIVATE m)
target_include_directories(ats_sim_dump PRIVATE
    ${CMAKE_SOURCE_DIR}/firmware/src)
target_compile_features(ats_sim_dump PRIVATE c_std_11)
add_test(NAME ats_sim_dump_selfcheck COMMAND ats_sim_dump --selfcheck)
