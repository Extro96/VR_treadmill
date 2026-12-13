idf_component_register(SRCS "calibration_main.c" "calibration_core.c"
    INCLUDE_DIRS "." "${CMAKE_CURRENT_BINARY_DIR}"
    PRIV_REQUIRES esp_driver_i2c esp_driver_uart esp_timer esp_system esp_rom freertos heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11
    -Werror=unused-function -Werror=unused-variable -Werror=unused-but-set-variable
    -Werror=extra -Werror=unused-parameter -Werror=sign-compare -Werror=enum-conversion)
set_target_properties(${COMPONENT_LIB} PROPERTIES C_STANDARD 11 C_EXTENSIONS NO)
# Narrow SDK boundary: Xtensa FreeRTOS uses the GNU spelling asm.
set_property(SOURCE calibration_main.c APPEND PROPERTY COMPILE_DEFINITIONS "asm=__asm__")
idf_build_get_property(idf_path IDF_PATH)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "${idf_path}/components/esp_libc/platform_include"
    "${idf_path}/components/soc/esp32/include"
    "${idf_path}/components/esp_driver_i2c/include"
    "${idf_path}/components/esp_driver_uart/include")

# Reconfigure when a source/build input or the effective generated config changes.
set(provenance_inputs CMakeLists.txt build.ps1 sdkconfig.defaults main/CMakeLists.txt
    main/calibration_main.c main/calibration_main.h main/calibration_core.c
    main/calibration_core.h main/provenance.h.in)
set(source_manifest "")
foreach(relative IN LISTS provenance_inputs)
    set(input "${PROJECT_DIR}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
    file(SHA256 "${input}" digest)
    string(APPEND source_manifest "${relative}:${digest}\n")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/source-manifest.txt" "${source_manifest}")
file(SHA256 "${CMAKE_CURRENT_BINARY_DIR}/source-manifest.txt" SOURCE_SHA256)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SDKCONFIG}")
file(SHA256 "${SDKCONFIG}" SDKCONFIG_SHA256)
configure_file("provenance.h.in" "${CMAKE_CURRENT_BINARY_DIR}/provenance.h" @ONLY)
