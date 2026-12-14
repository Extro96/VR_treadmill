cmake_minimum_required(VERSION 3.16)

project(treadmill_pc LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS NO)

# MSVC: static C/C++ runtime, so the SteamVR driver DLL needs no redistributable in vrserver.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(-Wall -Wextra -Werror -pedantic)
elseif(MSVC)
    add_compile_options(/W4 /WX)
endif()

# MinGW toolchains: link the C++ runtime statically so executables run outside the toolchain PATH.
if(MINGW)
    add_link_options(-static)
endif()

enable_testing()

# The portable C11 estimator is reused unchanged from the firmware tree.
set(TREADMILL_FIRMWARE_COMPONENTS "${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components")
add_library(treadmill_rotation_core STATIC "${TREADMILL_FIRMWARE_COMPONENTS}/rotation_core/rotation_core.c")
target_include_directories(treadmill_rotation_core PUBLIC
    "${TREADMILL_FIRMWARE_COMPONENTS}/rotation_core/include"
    "${TREADMILL_FIRMWARE_COMPONENTS}/bench_types/include"
)

add_subdirectory(core)
add_subdirectory(tools/treadmill_monitor)
add_subdirectory(tests)
add_subdirectory(steamvr_driver)
