idf_component_register(
    SRCS "main.c" "hal_esp32.c" "am_radio_dsp.c" "net_proto.c" "wifi_server.c" "wifi_services.c"
    INCLUDE_DIRS "."
    REQUIRES core app driver esp_adc hal soc esp_wifi esp_netif esp_event esp_http_server nvs_flash lwip
)

# -Werror stays on this component only. core/ and app/ keep the flags from
# their own CMakeLists (the IDF branch does not add -Werror), and the IDF
# headers are not built with -Werror.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -std=c11)
