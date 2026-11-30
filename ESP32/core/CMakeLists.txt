if(ESP_PLATFORM)
    idf_component_register(
        SRCS
            "src/crc.c"
            "src/rs.c"
            "src/frame.c"
            "src/dsp.c"
            "src/demod.c"
        INCLUDE_DIRS "include"
    )
else()
    add_library(eczas_core STATIC
        src/crc.c
        src/rs.c
        src/frame.c
        src/dsp.c
        src/demod.c
    )
    target_include_directories(eczas_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(eczas_core PUBLIC m)
    target_compile_features(eczas_core PUBLIC c_std_11)
    target_compile_options(eczas_core PRIVATE -Wall -Wextra -Werror)
endif()
