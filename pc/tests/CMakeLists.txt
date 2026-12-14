foreach(test_name IN ITEMS test_datagram test_sequence test_output_state test_freshness test_pipeline test_config_channel test_config_client)
    add_executable(${test_name} "${test_name}.cpp")
    target_link_libraries(${test_name} PRIVATE treadmill_core)
    add_test(NAME pc_${test_name} COMMAND ${test_name})
endforeach()

# TC01 interop: the firmware C codec is compiled on the host against the driver codec.
set(TVR_FW_HUB "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/components")
add_executable(test_config_interop test_config_interop.cpp "${TVR_FW_HUB}/hub_features/src/config_tcp_proto.c")
target_include_directories(test_config_interop PRIVATE "${TVR_FW_HUB}/hub_features/include" "${TVR_FW_HUB}/hub_core/include")
target_link_libraries(test_config_interop PRIVATE treadmill_core)
add_test(NAME pc_test_config_interop COMMAND test_config_interop)
