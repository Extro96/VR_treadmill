set(sensor_port_backend "sensor_port_espidf.c")
if(CONFIG_BENCH_SIMULATED)
    set(sensor_port_backend "sensor_port_simulated.c")
endif()

idf_component_register(
    SRCS "sensor_port.c" ${sensor_port_backend}
    INCLUDE_DIRS "include"
    REQUIRES bench_types
    PRIV_REQUIRES esp_driver_i2c esp_timer
)

set_target_properties(${COMPONENT_LIB} PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11)

# Espressif's headers use GCC extensions. Keep pedantic diagnostics on our sources.
idf_build_get_property(idf_path IDF_PATH)
idf_build_get_property(idf_target IDF_TARGET)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "${idf_path}/components/esp_libc/platform_include"
    "${idf_path}/components/soc/${idf_target}/include"
    "${idf_path}/components/esp_driver_i2c/include"
)
