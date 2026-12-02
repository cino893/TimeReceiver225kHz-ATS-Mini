set(ECZAS_SRCS
    "main.c"
    "hal_esp32.c"
    "am_radio_dsp.c"
    "net_proto.c"
    "wifi_server.c"
    "wifi_services.c"
    "usb_mode_proto.c"
    "usb_device.c"
)
# espressif/tinyusb comes from src/idf_component.yml (component manager adds it
# to this component's requirements); `usb` provides esp_private/usb_phy.h.
set(ECZAS_REQUIRES
    core app driver esp_adc hal soc esp_wifi esp_netif esp_event esp_http_server nvs_flash lwip
    usb esp_timer esp_hw_support
)
set(ECZAS_IS_ATS_MINI FALSE)
if(CMAKE_BINARY_DIR MATCHES "ats_mini" OR "$ENV{PIOENV}" STREQUAL "ats_mini_esp32s3")
    set(ECZAS_IS_ATS_MINI TRUE)
    list(APPEND ECZAS_SRCS
        "si4732_proto.c"
        "ats_mini_font.c"
        "ats_mini_ui.c"
        "ats_mini_render.c"
        "ats_mini_si4732.c"
        "ats_mini_lcd.c"
        "ats_mini_board.c"
    )
    list(APPEND ECZAS_REQUIRES esp_lcd)
endif()

idf_component_register(
    SRCS ${ECZAS_SRCS}
    INCLUDE_DIRS "."
    REQUIRES ${ECZAS_REQUIRES}
)

if(ECZAS_IS_ATS_MINI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BOARD_ATS_MINI_V4=1)
endif()

# TinyUSB reads its configuration from "tusb_config.h": hand it ours (CDC-ACM +
# UAC1 for the four USB modes). PUBLIC so this component sees the same file.
idf_build_get_property(eczas_build_components BUILD_COMPONENTS)
if(tinyusb IN_LIST eczas_build_components)
    set(eczas_tusb_name tinyusb)
else()
    set(eczas_tusb_name espressif__tinyusb)
endif()
idf_component_get_property(eczas_tusb_lib ${eczas_tusb_name} COMPONENT_LIB)
target_include_directories(${eczas_tusb_lib} PUBLIC "${CMAKE_CURRENT_LIST_DIR}/tusb")

# -Werror stays on this component only. core/ and app/ keep the flags from
# their own CMakeLists (the IDF branch does not add -Werror), and the IDF
# headers are not built with -Werror.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -std=c11)
