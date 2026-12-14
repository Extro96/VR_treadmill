# Hub features: magnet test adapter, configuration hub HTTP, TC01 channel.
# The web page is gzip-compressed at build time and embedded as
# _binary_hub_html_gz_* / _binary_hub_js_gz_* (see src/hub_http.c).
idf_component_register(
    SRCS "magnet_test.c"
         "src/hub_http.c"
         "src/hub_http_form.c"
         "src/config_tcp.c"
         "src/config_tcp_proto.c"
         "src/ud01.c"
         "src/udp_stream.c"
    INCLUDE_DIRS "include"
    REQUIRES hub_core magnet_check
    PRIV_REQUIRES esp_http_server esp_wifi esp_timer esp_system freertos lwip
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

idf_build_get_property(hub_python PYTHON)
foreach(asset hub.html hub.js)
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/web/${asset}")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${asset}.gz")
    # mtime=0 and no file name: byte-stable for CONFIG_APP_REPRODUCIBLE_BUILD.
    add_custom_command(OUTPUT "${out}"
        COMMAND "${hub_python}" "${CMAKE_CURRENT_SOURCE_DIR}/web/gzip_asset.py" "${src}" "${out}"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/web/gzip_asset.py"
        VERBATIM)
    add_custom_target(hub_web_${asset}_gz DEPENDS "${out}")
    target_add_binary_data(${COMPONENT_TARGET} "${out}" BINARY DEPENDS hub_web_${asset}_gz)
endforeach()

# /qr.js: jsQR (Apache-2.0, web/vendor/jsqr) + the Wi-Fi QR reader, loaded
# lazily by the Wi-Fi tab only. Embedded as _binary_qr_js_gz_*.
set(qr_sources "${CMAKE_CURRENT_SOURCE_DIR}/web/vendor/jsqr/jsQR.min.js" "${CMAKE_CURRENT_SOURCE_DIR}/web/qr_wifi.js")
set(qr_out "${CMAKE_CURRENT_BINARY_DIR}/qr.js.gz")
add_custom_command(OUTPUT "${qr_out}"
    COMMAND "${hub_python}" "${CMAKE_CURRENT_SOURCE_DIR}/web/gzip_asset.py" ${qr_sources} "${qr_out}"
    DEPENDS ${qr_sources} "${CMAKE_CURRENT_SOURCE_DIR}/web/gzip_asset.py"
    VERBATIM)
add_custom_target(hub_web_qr_js_gz DEPENDS "${qr_out}")
target_add_binary_data(${COMPONENT_TARGET} "${qr_out}" BINARY DEPENDS hub_web_qr_js_gz)
