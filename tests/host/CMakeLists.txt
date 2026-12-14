cmake_minimum_required(VERSION 3.30)

project(treadmill_vr_host_tests LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(-Wall -Wextra -Werror -pedantic)
endif()

enable_testing()

set(BENCH_COMPONENTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/components")
set(ROTATION_CORE_DIR "${BENCH_COMPONENTS_DIR}/rotation_core")
add_library(bench_types INTERFACE)
target_include_directories(bench_types INTERFACE "${BENCH_COMPONENTS_DIR}/bench_types/include")
add_library(rotation_core STATIC "${ROTATION_CORE_DIR}/rotation_core.c")
target_include_directories(rotation_core PUBLIC "${ROTATION_CORE_DIR}/include")
target_link_libraries(rotation_core PUBLIC bench_types)

add_executable(bench_host_smoke test_smoke.c)
add_test(NAME bench_host_smoke COMMAND bench_host_smoke)

foreach(test_kind IN ITEMS component independent)
    set(test_name "rotation_core_${test_kind}")
    set(test_source "test_rotation_${test_kind}.c")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${test_source}")
        add_executable(${test_name} "${test_source}")
        target_link_libraries(${test_name} PRIVATE rotation_core)
        add_test(NAME ${test_name} COMMAND ${test_name})
    else()
        message(STATUS "Skipping ${test_name}: ${test_source} is missing from this checkout")
    endif()
endforeach()

add_library(bench_network STATIC
    "${BENCH_COMPONENTS_DIR}/bench_network/bench_network.c"
    "${BENCH_COMPONENTS_DIR}/bench_http/bench_http.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/main/bench_network_deadline.c"
)
target_include_directories(bench_network PUBLIC
    "${BENCH_COMPONENTS_DIR}/bench_network/include"
    "${BENCH_COMPONENTS_DIR}/bench_http/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/main/include"
)
target_link_libraries(bench_network PUBLIC bench_acquisition)

add_executable(encoder_fixture "${CMAKE_CURRENT_SOURCE_DIR}/../network/encoder_fixture.c")
target_link_libraries(encoder_fixture PRIVATE bench_network)

foreach(test_kind IN ITEMS component independent transport)
    set(test_name "bench_network_${test_kind}")
    set(test_source "test_network_${test_kind}.c")
    add_executable(${test_name} "${test_source}")
    target_link_libraries(${test_name} PRIVATE bench_network)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

set(SENSOR_PORT_DIR "${BENCH_COMPONENTS_DIR}/sensor_port")
set(ANGLE_SENSOR_DIR "${BENCH_COMPONENTS_DIR}/angle_sensor")
add_library(sensor_port STATIC "${SENSOR_PORT_DIR}/sensor_port.c")
target_include_directories(sensor_port PUBLIC "${SENSOR_PORT_DIR}/include")
target_link_libraries(sensor_port PUBLIC bench_types)

add_library(angle_sensor STATIC "${ANGLE_SENSOR_DIR}/angle_sensor.c")
target_include_directories(angle_sensor PUBLIC "${ANGLE_SENSOR_DIR}/include")
target_link_libraries(angle_sensor PUBLIC sensor_port)

foreach(test_kind IN ITEMS component independent)
    set(test_name "angle_sensor_${test_kind}")
    add_executable(${test_name} "test_sensor_${test_kind}.c")
    target_link_libraries(${test_name} PRIVATE angle_sensor)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

add_executable(sensor_port_sdk test_sensor_port_sdk.c "${SENSOR_PORT_DIR}/sensor_port_espidf.c")
target_include_directories(sensor_port_sdk PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/sdk_shim")
target_link_libraries(sensor_port_sdk PRIVATE sensor_port)
add_test(NAME sensor_port_sdk COMMAND sensor_port_sdk)

add_executable(sensor_frame_independent
    test_sensor_frame_independent.c
    "../../firmware/main/bench_sensor_diag_frame.c"
)
target_include_directories(sensor_frame_independent PRIVATE "../../firmware/main/include")
target_link_libraries(sensor_frame_independent PRIVATE bench_types)
add_test(NAME sensor_frame_independent COMMAND sensor_frame_independent)

set(BENCH_MAIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/main")
set(BENCH_SNAPSHOT_DIR "${BENCH_COMPONENTS_DIR}/bench_snapshot")
add_library(bench_acquisition STATIC
    "${BENCH_MAIN_DIR}/bench_app.c"
    "${BENCH_MAIN_DIR}/bench_console.c"
    "${BENCH_MAIN_DIR}/bench_sensor_diag_frame.c"
    "${BENCH_SNAPSHOT_DIR}/bench_snapshot.c"
    "${SENSOR_PORT_DIR}/sensor_port_simulated.c"
)
target_include_directories(bench_acquisition PUBLIC
    "${BENCH_MAIN_DIR}/include"
    "${BENCH_SNAPSHOT_DIR}/include"
)
target_link_libraries(bench_acquisition PUBLIC angle_sensor rotation_core)

foreach(test_kind IN ITEMS component independent)
    set(test_name "bench_acquisition_${test_kind}")
    add_executable(${test_name} "test_bench_acquisition_${test_kind}.c")
    target_link_libraries(${test_name} PRIVATE bench_acquisition)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

set(MAGNET_CHECK_DIR "${BENCH_COMPONENTS_DIR}/magnet_check")
add_library(magnet_check STATIC "${MAGNET_CHECK_DIR}/magnet_check.c")
target_include_directories(magnet_check PUBLIC "${MAGNET_CHECK_DIR}/include")
add_executable(magnet_check_host test_magnet_check.c)
target_link_libraries(magnet_check_host PRIVATE magnet_check m)
add_test(NAME magnet_check_host COMMAND magnet_check_host)

add_library(hub_magnet_test STATIC "${BENCH_COMPONENTS_DIR}/hub_features/magnet_test.c")
target_include_directories(hub_magnet_test PUBLIC "${BENCH_COMPONENTS_DIR}/hub_features/include")
target_link_libraries(hub_magnet_test PUBLIC magnet_check hub_core)
add_executable(hub_magnet_test_host test_hub_magnet_test.c)
target_link_libraries(hub_magnet_test_host PRIVATE hub_magnet_test)
add_test(NAME hub_magnet_test_host COMMAND hub_magnet_test_host)
set(HUB_CORE_DIR "${BENCH_COMPONENTS_DIR}/hub_core")
add_library(hub_core STATIC
    "${HUB_CORE_DIR}/hub_profile.c"
    "${HUB_CORE_DIR}/hub_event.c"
    "${HUB_CORE_DIR}/hub_state.c"
)
target_include_directories(hub_core PUBLIC
    "${HUB_CORE_DIR}/include"
    "${BENCH_COMPONENTS_DIR}/hub_features/include"
)
add_executable(hub_core_component test_hub_core.c)
target_link_libraries(hub_core_component PRIVATE hub_core)
add_test(NAME hub_core_component COMMAND hub_core_component)

set(STATUS_INDICATOR_DIR "${BENCH_COMPONENTS_DIR}/status_indicator")
add_library(status_indicator STATIC
    "${STATUS_INDICATOR_DIR}/status_indicator.c"
    "${STATUS_INDICATOR_DIR}/status_indicator_hub.c"
    "${STATUS_INDICATOR_DIR}/button_fsm_impl.c"
)
target_include_directories(status_indicator PUBLIC "${STATUS_INDICATOR_DIR}/include")
target_link_libraries(status_indicator PUBLIC hub_core)
add_executable(status_indicator_component test_status_indicator.c)
target_link_libraries(status_indicator_component PRIVATE status_indicator)
add_test(NAME status_indicator_component COMMAND status_indicator_component)

add_executable(hub_http_form "${CMAKE_CURRENT_SOURCE_DIR}/../hub/test_hub_form.c"
    "${BENCH_COMPONENTS_DIR}/hub_features/src/hub_http_form.c")
target_link_libraries(hub_http_form PRIVATE hub_core)
add_test(NAME hub_http_form COMMAND hub_http_form)

add_executable(hub_ud01 test_ud01.c "${BENCH_COMPONENTS_DIR}/hub_features/src/ud01.c")
target_include_directories(hub_ud01 PRIVATE "${BENCH_COMPONENTS_DIR}/hub_features/include")
add_test(NAME hub_ud01 COMMAND hub_ud01)

# Wi-Fi QR parser of the hub page (JavaScript): runs when Node.js is installed.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
    add_test(NAME hub_wifi_qr COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../hub/test_wifi_qr.js")
else()
    message(STATUS "Skipping hub_wifi_qr: node not found")
endif()
