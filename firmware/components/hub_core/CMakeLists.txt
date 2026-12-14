idf_component_register(
    SRCS "hub_profile.c" "hub_calib.c" "hub_event.c" "hub_state.c" "hub_profile_store_nvs.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES nvs_flash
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
