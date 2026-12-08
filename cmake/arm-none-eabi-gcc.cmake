# CMake toolchain file: ARM GNU Toolchain (arm-none-eabi) for Cortex-M3.
#
# The compiler is located in this order:
#   1. -DARM_TOOLCHAIN_DIR=<dir containing arm-none-eabi-gcc>
#   2. environment variable ARM_TOOLCHAIN_DIR
#   3. PATH
# No install path is hard-coded: set one of the above on your machine.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

# Cross-compiled test programs cannot run on the host; build static libs.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT ARM_TOOLCHAIN_DIR AND DEFINED ENV{ARM_TOOLCHAIN_DIR})
    set(ARM_TOOLCHAIN_DIR "$ENV{ARM_TOOLCHAIN_DIR}")
endif()
set(ARM_TOOLCHAIN_DIR "${ARM_TOOLCHAIN_DIR}" CACHE PATH "Directory containing arm-none-eabi-gcc")

set(_hints "")
if(ARM_TOOLCHAIN_DIR)
    list(APPEND _hints "${ARM_TOOLCHAIN_DIR}")
endif()

find_program(CMAKE_C_COMPILER   arm-none-eabi-gcc     HINTS ${_hints} REQUIRED)
find_program(CMAKE_CXX_COMPILER arm-none-eabi-g++     HINTS ${_hints})
find_program(CMAKE_OBJCOPY      arm-none-eabi-objcopy HINTS ${_hints} REQUIRED)
find_program(CMAKE_SIZE         arm-none-eabi-size    HINTS ${_hints} REQUIRED)
set(CMAKE_ASM_COMPILER ${CMAKE_C_COMPILER})

set(CMAKE_EXECUTABLE_SUFFIX_C   ".elf")
set(CMAKE_EXECUTABLE_SUFFIX_ASM ".elf")

# Search target libraries/headers only in the toolchain sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
