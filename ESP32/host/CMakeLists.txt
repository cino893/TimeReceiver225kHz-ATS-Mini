add_library(eczas_hostsim STATIC
    prng.c
    wavio.c
    truth.c
    synth.c
)
target_include_directories(eczas_hostsim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(eczas_hostsim PUBLIC eczas_core m)
target_compile_features(eczas_hostsim PUBLIC c_std_11)

function(eczas_host_test name src)
    add_executable(${name} ${CMAKE_SOURCE_DIR}/tests/${src})
    target_link_libraries(${name} PRIVATE eczas_hostsim m)
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/tests)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

eczas_host_test(synth_phase_shape test_synth_phase.c)
eczas_host_test(synth_cnr test_synth_cnr.c)
eczas_host_test(synth_frames_roundtrip test_synth_frames.c)
eczas_host_test(wav_roundtrip test_synth_wav.c)
