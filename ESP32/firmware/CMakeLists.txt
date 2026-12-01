cmake_minimum_required(VERSION 3.16)

# PlatformIO passes this project's `src` component on the cmake command line
# (-DEXTRA_COMPONENT_DIRS=<firmware>/src). Append the portable libraries.
# core/ and app/ register themselves only when ESP_PLATFORM is set.
list(APPEND EXTRA_COMPONENT_DIRS "../core" "../app")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(eczas_esp32)

# Only inject no_wifi_stub.h if Wi-Fi is explicitly disabled in Kconfig.
if(NOT CONFIG_ESP_WIFI_ENABLED)
    idf_component_get_property(eczas_wifi_lib esp_wifi COMPONENT_LIB)
    set_source_files_properties(
        "$ENV{IDF_PATH}/components/esp_wifi/src/wifi_default_ap.c"
        TARGET_DIRECTORY ${eczas_wifi_lib}
        PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/src/no_wifi_stub.h"
    )
endif()
