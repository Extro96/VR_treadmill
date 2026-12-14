set(bench_sources "bench_main.c")
if(CONFIG_BENCH_SENSOR_DIAGNOSTIC)
    list(APPEND bench_sources "bench_sensor_diag.c" "bench_sensor_diag_frame.c")
    set(xtensa_sdk_source "bench_sensor_diag.c")
elseif(CONFIG_BENCH_REAL OR CONFIG_BENCH_SIMULATED)
    list(APPEND bench_sources
        "bench_app.c"
        "bench_runtime.c"
        "bench_console.c"
        "bench_sensor_diag_frame.c"
    )
    set(xtensa_sdk_source "bench_runtime.c")
endif()

if(CONFIG_BENCH_HUB)
    list(APPEND bench_sources "hub_app.c")
endif()

set(network_assets "")
if(CONFIG_BENCH_NETWORK)
    list(APPEND bench_sources "bench_network_sdk.c" "bench_network_deadline.c")
    list(APPEND network_assets "web/index.html")
endif()

idf_component_register(
    SRCS ${bench_sources}
    INCLUDE_DIRS "include"
    REQUIRES rotation_core
    PRIV_REQUIRES angle_sensor esp_rom freertos
    EMBED_TXTFILES ${network_assets}
)

set_target_properties(${COMPONENT_LIB} PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11)

if(CONFIG_BENCH_REAL OR CONFIG_BENCH_SIMULATED)
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::bench_snapshot idf::esp_timer idf::esp_hw_support idf::heap)
    # ESP32's SDK clock header declares a C23 attribute.
    idf_build_get_property(idf_path IDF_PATH)
    idf_build_get_property(idf_target IDF_TARGET)
    target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
        "${idf_path}/components/soc/${idf_target}/include"
    )
endif()

if(CONFIG_BENCH_NETWORK)
    # CONFIG_* is unavailable during ESP-IDF's early requirements expansion.
    # The explicit network profiles select these components before project().
    target_link_libraries(${COMPONENT_LIB} PRIVATE
        idf::bench_http idf::esp_netif idf::esp_event idf::esp_wifi idf::esp_http_server idf::nvs_flash idf::lwip)
    # SDK Wi-Fi public ABI declares zero-sized payload arrays as a compiler extension.
    target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE "${idf_path}/components/esp_wifi/include")
    set_property(SOURCE "bench_network_sdk.c" APPEND PROPERTY COMPILE_DEFINITIONS "asm=__asm__")
endif()

if(CONFIG_BENCH_HUB)
    # Listed in COMPONENTS by firmware/CMakeLists.txt for the hub profiles.
    target_link_libraries(${COMPONENT_LIB} PRIVATE
        idf::hub_core idf::hub_features idf::magnet_check idf::wifi_ap_portal idf::status_indicator
        idf::esp_http_server idf::esp_system idf::esp_netif idf::esp_event)
    # The FreeRTOS headers reached through esp_http_server spell the Xtensa intrinsic "asm".
    set_property(SOURCE "hub_app.c" APPEND PROPERTY COMPILE_DEFINITIONS "asm=__asm__")
endif()

if(xtensa_sdk_source)
    # The FreeRTOS headers spell the Xtensa register-access intrinsic "asm".
    set_property(SOURCE "${xtensa_sdk_source}" APPEND PROPERTY COMPILE_DEFINITIONS "asm=__asm__")
    idf_build_get_property(idf_path IDF_PATH)
    target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
        "${idf_path}/components/esp_libc/platform_include"
    )
endif()
