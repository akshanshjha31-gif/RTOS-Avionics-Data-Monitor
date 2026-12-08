# rtos-avionics-data-monitor - top-level build
#
# One source tree, two kinds of build (see CMakePresets.json):
#   * Cross build (toolchain file cmake/arm-none-eabi-gcc.cmake):
#       firmware image for the STM32F103C8T6.
#   * Host build (native compiler, no toolchain file):
#       unit tests of the hardware-independent modules, run with CTest.

cmake_minimum_required(VERSION 3.22)

project(rtos_avionics_data_monitor
    VERSION 0.1.0
    DESCRIPTION "Educational RTOS avionics-style data acquisition and monitoring unit"
    LANGUAGES C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # for VS Code IntelliSense

set(THIRD_PARTY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# Strict warnings for project code. Third-party code (HAL, CMSIS, FreeRTOS)
# is built with the toolchain defaults and its headers are included as
# SYSTEM headers, so its warnings do not hide ours.
set(PROJECT_WARNINGS
    -Wall -Wextra -Wpedantic
    -Wshadow -Wconversion -Wsign-conversion
    -Wdouble-promotion          # no FPU on Cortex-M3: catch silent doubles
    -Wundef -Wstrict-prototypes -Wmissing-prototypes
    -Wcast-qual -Wnull-dereference -Wswitch-default
)
option(WARNINGS_AS_ERRORS "Treat warnings in project code as errors" ON)
if(WARNINGS_AS_ERRORS)
    list(APPEND PROJECT_WARNINGS -Werror)
endif()

if(CMAKE_CROSSCOMPILING)
    add_subdirectory(firmware)
else()
    enable_testing()
    add_subdirectory(tests/unit)
endif()
