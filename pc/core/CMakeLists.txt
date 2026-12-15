add_library(treadmill_core STATIC
    src/datagram.cpp
    src/sequence_tracker.cpp
    src/speed_estimator.cpp
    src/freshness.cpp
    src/output_state.cpp
    src/pipeline.cpp
    src/clock.cpp
    src/udp_receiver.cpp
    src/config_channel.cpp
    src/config_client.cpp
    src/config_link.cpp
)
target_include_directories(treadmill_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(treadmill_core PUBLIC treadmill_rotation_core)

if(WIN32)
    target_compile_definitions(treadmill_core PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(treadmill_core PUBLIC ws2_32)
endif()
