# Firmware image for STM32F103C8T6 (Cortex-M3, 64 KB flash, 20 KB RAM)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(FW_FAULT_INJECTION "Compile in PC-triggered fault injection (test builds)" ON)
option(FW_IWDG            "Enable the independent watchdog"                      ON)

set(MCU_FLAGS -mcpu=cortex-m3 -mthumb -mfloat-abi=soft)
set(MCU_DEFINES STM32F103xB USE_HAL_DRIVER)   # xB header covers C8 (same die family)

set(HAL_DIR      ${THIRD_PARTY_DIR}/stm32f1xx-hal-driver)
set(CMSIS_DEV    ${THIRD_PARTY_DIR}/cmsis-device-f1)
set(CMSIS_CORE   ${THIRD_PARTY_DIR}/cmsis-core)
set(RTOS_DIR     ${THIRD_PARTY_DIR}/FreeRTOS-Kernel)

# ------------------------------------------------------------------ flags
add_library(mcu_options INTERFACE)
target_compile_options(mcu_options INTERFACE
    ${MCU_FLAGS}
    -ffunction-sections -fdata-sections -fno-common
    -fstack-usage                   # per-function stack usage (.su files)
    -fno-math-errno                 # libm need not set errno (never read)
    $<$<CONFIG:Debug>:-Og -g3>
    $<$<CONFIG:Release>:-O2 -g>     # keep symbols for debugging release images
)
target_compile_definitions(mcu_options INTERFACE
    ${MCU_DEFINES}
    $<$<CONFIG:Debug>:USE_FULL_ASSERT>
    CFG_ENABLE_FAULT_INJECTION=$<BOOL:${FW_FAULT_INJECTION}>
    CFG_ENABLE_IWDG=$<BOOL:${FW_IWDG}>
)
target_link_options(mcu_options INTERFACE ${MCU_FLAGS})

set(PROJECT_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/Core
    ${CMAKE_CURRENT_SOURCE_DIR}/Drivers
    ${CMAKE_CURRENT_SOURCE_DIR}/Application
    ${CMAKE_CURRENT_SOURCE_DIR}/Protocol
    ${CMAKE_CURRENT_SOURCE_DIR}/Monitoring
    ${CMAKE_CURRENT_SOURCE_DIR}/Diagnostics
)

# ------------------------------------------------------- vendor: CMSIS + HAL
add_library(stm32_hal STATIC
    ${HAL_DIR}/Src/stm32f1xx_hal.c
    ${HAL_DIR}/Src/stm32f1xx_hal_cortex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_dma.c
    ${HAL_DIR}/Src/stm32f1xx_hal_flash.c
    ${HAL_DIR}/Src/stm32f1xx_hal_flash_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_gpio.c
    ${HAL_DIR}/Src/stm32f1xx_hal_gpio_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_i2c.c
    ${HAL_DIR}/Src/stm32f1xx_hal_pwr.c
    ${HAL_DIR}/Src/stm32f1xx_hal_rcc.c
    ${HAL_DIR}/Src/stm32f1xx_hal_rcc_ex.c
    ${CMSIS_DEV}/Source/Templates/system_stm32f1xx.c
)
target_include_directories(stm32_hal SYSTEM PUBLIC
    ${HAL_DIR}/Inc
    ${CMSIS_DEV}/Include
    ${CMSIS_CORE}/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Config   # stm32f1xx_hal_conf.h
)
target_link_libraries(stm32_hal PUBLIC mcu_options)

# ------------------------------------------------------------- vendor: RTOS
add_library(freertos STATIC
    ${RTOS_DIR}/tasks.c
    ${RTOS_DIR}/queue.c
    ${RTOS_DIR}/list.c
    ${RTOS_DIR}/stream_buffer.c
    ${RTOS_DIR}/portable/GCC/ARM_CM3/port.c
)
target_include_directories(freertos SYSTEM PUBLIC
    ${RTOS_DIR}/include
    ${RTOS_DIR}/portable/GCC/ARM_CM3
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Config   # FreeRTOSConfig.h
)
target_link_libraries(freertos PUBLIC mcu_options)

# --------------------------------------------- portable application logic
# Hardware-independent modules; the same sources are unit-tested on the host.
add_library(app_logic STATIC
    Protocol/crc16.c
    Protocol/packet.c
    Protocol/msg_codec.c
    Protocol/seq_tracker.c
    Application/sensor_convert.c
    Application/validation.c
    Application/processing.c
    Monitoring/fault_manager.c
    Monitoring/health_eval.c
    Monitoring/fault_injection.c
    Monitoring/sys_counters.c
    Drivers/mpu6050.c
)
target_include_directories(app_logic PUBLIC ${PROJECT_INCLUDE_DIRS})
target_compile_options(app_logic PRIVATE ${PROJECT_WARNINGS})
target_link_libraries(app_logic PUBLIC mcu_options)

# ------------------------------------------------------------ firmware image
add_executable(firmware
    ${CMSIS_DEV}/Source/Templates/gcc/startup_stm32f103xb.s
    Core/main.c
    Core/system_clock.c
    Core/hal_timebase_tim4.c
    Core/crash_record.c
    Drivers/bsp_board.c
    Drivers/bsp_timing.c
    Drivers/bsp_watchdog.c
    Drivers/bsp_i2c.c
    Drivers/bsp_uart.c
    Application/app_tasks.c
    Application/task_acquisition.c
    Application/task_processing.c
    Protocol/task_comm_rx.c
    Monitoring/task_health.c
    Diagnostics/task_diagnostics.c
)
target_include_directories(firmware PRIVATE ${PROJECT_INCLUDE_DIRS})
# Strict warnings for project C files only (not the vendor startup .s).
set_source_files_properties(
    ${CMSIS_DEV}/Source/Templates/gcc/startup_stm32f103xb.s
    PROPERTIES COMPILE_OPTIONS "-x;assembler-with-cpp")
target_compile_options(firmware PRIVATE $<$<COMPILE_LANGUAGE:C>:${PROJECT_WARNINGS}>)
target_link_libraries(firmware PRIVATE app_logic freertos stm32_hal mcu_options m)

set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/Core/linker/STM32F103C8Tx_FLASH.ld)
target_link_options(firmware PRIVATE
    -T${LINKER_SCRIPT}
    --specs=nano.specs              # newlib-nano: smaller libc
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/firmware.map,--cref
    -Wl,--print-memory-usage
    -Wl,--no-warn-rwx-segments
)
set_target_properties(firmware PROPERTIES LINK_DEPENDS ${LINKER_SCRIPT})

add_custom_command(TARGET firmware POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:firmware> ${CMAKE_CURRENT_BINARY_DIR}/firmware.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:firmware> ${CMAKE_CURRENT_BINARY_DIR}/firmware.bin
    COMMAND ${CMAKE_SIZE} --format=berkeley $<TARGET_FILE:firmware>
    COMMENT "Generating firmware.hex / firmware.bin and size report")
