# SteamVR driver of the treadmill (D-22).
#
# treadmill_injection: portable injection logic (no OpenVR), unit-tested on every host.
# driver_00treadmill:  the driver module loaded by vrserver. The deliverable is the Windows x64
#                      DLL built with MSVC; other hosts build it only as a compile check.
# OpenVR is pinned: third_party/openvr/PINNED.md (only openvr_driver.h is needed, no import lib).

add_library(treadmill_injection STATIC
    injection/src/stick_injector.cpp
    injection/src/driver_settings.cpp
    injection/src/vtable_patch.cpp
    injection/src/sprint.cpp
)
target_include_directories(treadmill_injection PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/injection/include")
target_link_libraries(treadmill_injection PUBLIC treadmill_core)
if(WIN32)
    target_compile_definitions(treadmill_injection PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_library(treadmill_openvr_headers INTERFACE)
target_include_directories(treadmill_openvr_headers SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openvr/headers")

# Hook layer shared by the driver and its offline test.
add_library(treadmill_input_hook STATIC src/input_hook.cpp)
target_include_directories(treadmill_input_hook PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(treadmill_input_hook PUBLIC treadmill_injection treadmill_openvr_headers)
set_target_properties(treadmill_input_hook treadmill_injection treadmill_core treadmill_rotation_core
    PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(driver_00treadmill MODULE src/driver_main.cpp)
target_link_libraries(driver_00treadmill PRIVATE treadmill_input_hook)
set_target_properties(driver_00treadmill PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
if(WIN32)
    target_compile_definitions(driver_00treadmill PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    set(TREADMILL_DRIVER_PLATFORM win64)
elseif(APPLE)
    set(TREADMILL_DRIVER_PLATFORM osx32)
else()
    set(TREADMILL_DRIVER_PLATFORM linux64)
    find_package(Threads REQUIRED)
    target_link_libraries(driver_00treadmill PRIVATE Threads::Threads)
endif()

# Driver folder ready for vrpathreg: <build>/steamvr_driver/00treadmill
set(TREADMILL_DRIVER_ROOT "${CMAKE_CURRENT_BINARY_DIR}/00treadmill")
add_custom_command(TARGET driver_00treadmill POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/package/00treadmill" "${TREADMILL_DRIVER_ROOT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${TREADMILL_DRIVER_ROOT}/bin/${TREADMILL_DRIVER_PLATFORM}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:driver_00treadmill>" "${TREADMILL_DRIVER_ROOT}/bin/${TREADMILL_DRIVER_PLATFORM}/"
    VERBATIM)

add_subdirectory(tests)
