cmake_minimum_required(VERSION 3.16)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(COMPONENTS main)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components/bench_types"
    "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components/rotation_core")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(as5600_onboard VERSION 1.0.0)
if(NOT IDF_TARGET STREQUAL "esp32" OR NOT IDF_VERSION_MAJOR EQUAL 6 OR
   NOT IDF_VERSION_MINOR EQUAL 1 OR NOT IDF_VERSION_PATCH EQUAL 1)
    message(FATAL_ERROR "Onboard integration requires classic ESP32 and ESP-IDF 6.1.1")
endif()
