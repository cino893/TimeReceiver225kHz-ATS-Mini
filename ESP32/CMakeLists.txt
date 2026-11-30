cmake_minimum_required(VERSION 3.16)
project(eczas_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Wextra -Werror)

enable_testing()
add_subdirectory(core)
add_subdirectory(host)
add_subdirectory(app)
add_subdirectory(tests)

# Host HAL is not part of the IDF app component. T02 owns host/CMakeLists.txt.
add_library(eczas_hal_host STATIC host/hal_host.c)
target_include_directories(eczas_hal_host PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/host
    ${CMAKE_CURRENT_SOURCE_DIR}/app/include)
target_link_libraries(eczas_hal_host PUBLIC eczas_app)
target_compile_features(eczas_hal_host PUBLIC c_std_11)
target_compile_options(eczas_hal_host PRIVATE -Wall -Wextra -Werror)

function(eczas_app_test name src)
    add_executable(${name} ${CMAKE_SOURCE_DIR}/tests/${src})
    target_link_libraries(${name} PRIVATE eczas_hal_host eczas_hostsim m)
    target_include_directories(${name} PRIVATE
        ${CMAKE_SOURCE_DIR}/tests
        ${CMAKE_SOURCE_DIR}/host)
    target_compile_features(${name} PRIVATE c_std_11)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

eczas_app_test(nmea_format test_app_nmea.c)
eczas_app_test(app_fix_logic test_app_fix.c)
eczas_app_test(app_holdover test_app_holdover.c)
eczas_app_test(app_pps_nmea_timing test_app_timing.c)

# Demodulator tests need the host synthesizer. Registered here so
# host/CMakeLists.txt can stay owned by T02.
function(eczas_demod_test name src)
    add_executable(${name} ${CMAKE_SOURCE_DIR}/tests/${src})
    target_link_libraries(${name} PRIVATE eczas_hostsim m)
    target_include_directories(${name} PRIVATE
        ${CMAKE_SOURCE_DIR}/tests
        ${CMAKE_SOURCE_DIR}/host)
    target_compile_features(${name} PRIVATE c_std_11)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

eczas_demod_test(demod_clean test_demod_clean.c)
eczas_demod_test(demod_snr test_demod_snr.c)
eczas_demod_test(demod_offsets test_demod_offsets.c)
eczas_demod_test(demod_real_wav test_demod_real_wav.c)
eczas_demod_test(demod_speed test_demod_speed.c)
set_tests_properties(demod_real_wav PROPERTIES SKIP_RETURN_CODE 77)
target_compile_definitions(demod_real_wav PRIVATE
    ECZAS_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/.samples")

# T05 host tool. host/CMakeLists.txt stays the T02 simulator library.
add_executable(eczas-host
    host/main.c
    host/cmd_synth.c
    host/cmd_decode.c
    host/cmd_selftest.c
    host/cmd_board.c
    host/scenarios.c)
target_link_libraries(eczas-host PRIVATE eczas_hal_host eczas_hostsim m util)
target_include_directories(eczas-host PRIVATE
    ${CMAKE_SOURCE_DIR}/host
    ${CMAKE_SOURCE_DIR}/app/include)
target_compile_features(eczas-host PRIVATE c_std_11)
target_compile_options(eczas-host PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(eczas-host PRIVATE
    ECZAS_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/.samples")
add_test(NAME cli_pty COMMAND /bin/sh ${CMAKE_SOURCE_DIR}/tests/test_cli_pty.sh
    $<TARGET_FILE:eczas-host>)
