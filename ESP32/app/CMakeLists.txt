if(ESP_PLATFORM)
    idf_component_register(
        SRCS
            "src/nmea.c"
            "src/diag.c"
            "src/timekeeper.c"
            "src/app.c"
        INCLUDE_DIRS "include"
        REQUIRES core
    )
else()
    add_library(eczas_app STATIC
        src/nmea.c
        src/diag.c
        src/timekeeper.c
        src/app.c
    )
    target_include_directories(eczas_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(eczas_app PUBLIC eczas_core)
    target_compile_features(eczas_app PUBLIC c_std_11)
    target_compile_options(eczas_app PRIVATE -Wall -Wextra -Werror)
endif()
