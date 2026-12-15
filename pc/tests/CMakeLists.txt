foreach(test_name IN ITEMS test_datagram test_sequence test_output_state test_freshness test_pipeline test_config_channel test_config_client)
    add_executable(${test_name} "${test_name}.cpp")
    target_link_libraries(${test_name} PRIVATE treadmill_core)
    add_test(NAME pc_${test_name} COMMAND ${test_name})
endforeach()

# TC01 interop: the firmware C codec is compiled on the host against the driver codec.
set(TVR_FW_HUB "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/components")
add_executable(test_config_interop test_config_interop.cpp "${TVR_FW_HUB}/hub_features/src/config_tcp_proto.c"
    "${TVR_FW_HUB}/hub_core/hub_profile.c")
target_include_directories(test_config_interop PRIVATE "${TVR_FW_HUB}/hub_features/include" "${TVR_FW_HUB}/hub_core/include")
target_link_libraries(test_config_interop PRIVATE treadmill_core)
add_test(NAME pc_test_config_interop COMMAND test_config_interop)

# TC01 link over real loopback sockets: firmware-encoded PROF in, PACK out (POSIX only:
# the test server uses BSD sockets; the link itself is the Winsock code on Windows).
if(NOT WIN32)
    add_executable(test_config_link test_config_link.cpp "${TVR_FW_HUB}/hub_features/src/config_tcp_proto.c"
        "${TVR_FW_HUB}/hub_core/hub_profile.c")
    target_include_directories(test_config_link PRIVATE "${TVR_FW_HUB}/hub_features/include" "${TVR_FW_HUB}/hub_core/include")
    target_link_libraries(test_config_link PRIVATE treadmill_core)
    add_test(NAME pc_test_config_link COMMAND test_config_link)
endif()
