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
add_subdirectory(tests)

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
