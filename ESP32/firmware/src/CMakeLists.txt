idf_component_register(
    SRCS "main.c" "hal_esp32.c"
    INCLUDE_DIRS "."
    REQUIRES core app driver esp_adc soc
)

# -Werror stays on this component only. core/ and app/ keep the flags from
# their own CMakeLists (the IDF branch does not add -Werror), and the IDF
# headers are not built with -Werror.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -std=c11)
