cmake_minimum_required(VERSION 3.16)

# PlatformIO passes this project's `src` component on the cmake command line
# (-DEXTRA_COMPONENT_DIRS=<firmware>/src). Append the portable libraries.
# core/ and app/ register themselves only when ESP_PLATFORM is set.
list(APPEND EXTRA_COMPONENT_DIRS "../core" "../app")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(eczas_esp32)

# See src/no_wifi_stub.h. The Wi-Fi driver is not linked; this only lets the
# IDF stub translation unit compile on a chip whose Kconfig says Wi-Fi exists.
idf_component_get_property(eczas_wifi_lib esp_wifi COMPONENT_LIB)
set_source_files_properties(
    "$ENV{IDF_PATH}/components/esp_wifi/src/wifi_default_ap.c"
    TARGET_DIRECTORY ${eczas_wifi_lib}
    PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/src/no_wifi_stub.h"
)
