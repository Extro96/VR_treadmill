idf_component_register(
    SRCS "bench_snapshot.c"
    INCLUDE_DIRS "include"
    REQUIRES bench_types angle_sensor sensor_port rotation_core
)

set_target_properties(${COMPONENT_LIB} PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11)

# The SDK stdatomic.h wrapper uses GCC include_next.
idf_build_get_property(idf_path IDF_PATH)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "${idf_path}/components/esp_libc/platform_include"
)
