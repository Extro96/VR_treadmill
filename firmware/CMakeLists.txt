cmake_minimum_required(VERSION 3.30)

set(COMPONENTS main rotation_core)
foreach(defaults_file IN LISTS SDKCONFIG_DEFAULTS)
    get_filename_component(defaults_path "${defaults_file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/sensor-diag.defaults")
        list(APPEND COMPONENTS vfs)
    elseif(defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/bench_real.defaults"
           OR defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/bench_simulated.defaults"
           OR defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/network_real.defaults"
           OR defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/network_simulated.defaults")
        list(APPEND COMPONENTS vfs bench_snapshot)
    endif()
    if(defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/network_real.defaults"
       OR defaults_path STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/profiles/network_simulated.defaults")
        list(APPEND COMPONENTS bench_http esp_netif esp_event esp_wifi esp_http_server nvs_flash lwip)
    endif()
endforeach()
list(REMOVE_DUPLICATES COMPONENTS)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(treadmill_vr_bench)
