if(CONFIG_ONBOARD_CAPTURE_UDP)
    set(onboard_stream_source "onboard_udp.c")
else()
    set(onboard_stream_source "onboard_stream.c")
endif()
if(NOT CONFIG_ONBOARD_CAPTURE_UDP_ONLY)
    set(onboard_http_sources "onboard_json.c" "../../../firmware/main/bench_network_deadline.c")
    set(onboard_http_assets EMBED_TXTFILES "web/index.html" "web/dashboard.js")
endif()
idf_component_register(SRCS "onboard.c" "onboard_sdk.c" "onboard_network.c" "onboard_capture.c" "${onboard_stream_source}"
    "../../../firmware/main/bench_sensor_diag_frame.c" ${onboard_http_sources}
    INCLUDE_DIRS "." "${CMAKE_CURRENT_BINARY_DIR}" "../../../firmware/main/include"
    PRIV_REQUIRES rotation_core bench_types esp_driver_i2c esp_driver_uart esp_timer esp_system esp_hw_support esp_rom freertos heap esp_wifi esp_netif esp_event esp_http_server lwip nvs_flash
    ${onboard_http_assets})

idf_build_get_property(dashboard_python PYTHON)
if(NOT CONFIG_ONBOARD_CAPTURE_UDP_ONLY)
    # Keep dashboard payloads within the sizes used for the bench qualification.
    file(SIZE "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html" dashboard_html_bytes)
    file(SIZE "${CMAKE_CURRENT_SOURCE_DIR}/web/dashboard.js" dashboard_js_bytes)
    if(dashboard_html_bytes GREATER 2048 OR dashboard_js_bytes GREATER 10240)
        message(FATAL_ERROR "Dashboard exceeds its per-response payload budget")
    endif()

    # Generate a small immutable gzip response without using ESP32 CPU or heap to compress.
    set(dashboard_gzip "${CMAKE_CURRENT_BINARY_DIR}/dashboard_js.gz")
    execute_process(
        COMMAND "${dashboard_python}" -c
            "import gzip,pathlib,sys; sys.stdout.buffer.write(gzip.compress(pathlib.Path(sys.argv[1]).read_bytes(),mtime=0))"
            "${CMAKE_CURRENT_SOURCE_DIR}/web/dashboard.js"
        OUTPUT_FILE "${dashboard_gzip}"
        COMMAND_ERROR_IS_FATAL ANY)
    file(SIZE "${dashboard_gzip}" dashboard_gzip_bytes)
    if(dashboard_gzip_bytes GREATER 4096)
        message(FATAL_ERROR "Compressed dashboard exceeds its 4 KiB response budget")
    endif()
    target_add_binary_data(${COMPONENT_LIB} "${dashboard_gzip}" BINARY)
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -std=c11
    -Werror=unused-function -Werror=unused-variable -Werror=unused-but-set-variable
    -Werror=extra -Werror=unused-parameter -Werror=sign-compare -Werror=enum-conversion)
set_target_properties(${COMPONENT_LIB} PROPERTIES C_STANDARD 11 C_EXTENSIONS NO)
set_property(SOURCE onboard_sdk.c onboard_network.c onboard_tcp_trace.c "${onboard_stream_source}" APPEND PROPERTY COMPILE_DEFINITIONS "asm=__asm__")
if(CONFIG_ONBOARD_TCP_TRACE)
    target_sources(${COMPONENT_LIB} PRIVATE "onboard_tcp_trace.c")
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=wlanif_input" "-Wl,--wrap=esp_netif_transmit_wrap")
endif()
idf_build_get_property(idf_path IDF_PATH)
if(CONFIG_ONBOARD_LWIP_TRACE)
    set(lwip_src "${idf_path}/components/lwip/lwip/src")
    set(lwip_trace_dir "${CMAKE_CURRENT_BINARY_DIR}/lwip-trace")
    set(lwip_trace_script "${CMAKE_CURRENT_SOURCE_DIR}/instrument_lwip.py")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${lwip_trace_script}" "${lwip_src}/core/tcp_in.c" "${lwip_src}/api/api_msg.c" "${lwip_src}/core/tcp.c")
    execute_process(COMMAND "${dashboard_python}" "${lwip_trace_script}" "${lwip_src}" "${lwip_trace_dir}"
        COMMAND_ERROR_IS_FATAL ANY)
    idf_component_get_property(lwip_target lwip COMPONENT_LIB)
    get_target_property(lwip_sources "${lwip_target}" SOURCES)
    foreach(trace_file IN ITEMS tcp_in.c api_msg.c tcp.c)
        set(original_matches "${lwip_sources}")
        list(FILTER original_matches INCLUDE REGEX "/${trace_file}$")
        list(LENGTH original_matches original_count)
        if(NOT original_count EQUAL 1)
            message(FATAL_ERROR "Expected one lwIP source for ${trace_file}, found ${original_count}")
        endif()
        if(trace_file STREQUAL "tcp.c")
            get_source_file_property(original_flags "${original_matches}" TARGET_DIRECTORY "${lwip_target}" COMPILE_FLAGS)
            if(original_flags)
                set_source_files_properties("${lwip_trace_dir}/${trace_file}" TARGET_DIRECTORY "${lwip_target}"
                    PROPERTIES COMPILE_FLAGS "${original_flags}")
            endif()
        endif()
        list(REMOVE_ITEM lwip_sources ${original_matches})
        list(APPEND lwip_sources "${lwip_trace_dir}/${trace_file}")
    endforeach()
    set_property(TARGET "${lwip_target}" PROPERTY SOURCES "${lwip_sources}")
    target_include_directories("${lwip_target}" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "${idf_path}/components/esp_libc/platform_include" "${idf_path}/components/soc/esp32/include"
    "${idf_path}/components/lwip/include" "${idf_path}/components/lwip/lwip/src/include"
    "${idf_path}/components/esp_wifi/include" "${idf_path}/components/esp_wifi/include/local"
    "${idf_path}/components/esp_driver_i2c/include" "${idf_path}/components/esp_driver_uart/include")
set(provenance_inputs CMakeLists.txt build.ps1 sdkconfig.defaults main/CMakeLists.txt
    main/onboard.c main/onboard.h main/onboard_sdk.c main/onboard_sdk.h main/provenance.h.in
    main/onboard_json.c main/onboard_json.h main/onboard_network.c main/onboard_network.h
    main/onboard_capture.c main/onboard_capture.h
    main/onboard_stream.c main/onboard_udp.c main/onboard_stream.h
    main/onboard_tcp_trace.c main/onboard_tcp_trace.h
    main/onboard_lwip_trace.h main/instrument_lwip.py
    main/Kconfig.projbuild main/web/index.html main/web/dashboard.js
    ../../firmware/main/bench_network_deadline.c ../../firmware/main/include/bench_network_deadline.h
    ../../firmware/components/rotation_core/rotation_core.c
    ../../firmware/components/rotation_core/include/rotation_core.h
    ../../firmware/components/bench_types/include/bench_types.h
    ../../firmware/main/bench_sensor_diag_frame.c ../../firmware/main/include/bench_sensor_diag_frame.h)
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
