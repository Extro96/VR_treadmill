idf_component_register(
    SRCS "magnet_check.c"
    INCLUDE_DIRS "include"
)

set_target_properties(${COMPONENT_LIB} PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11)

# Espressif's headers use GCC extensions. Keep pedantic diagnostics on our sources.
idf_build_get_property(idf_path IDF_PATH)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "${idf_path}/components/esp_libc/platform_include"
)
