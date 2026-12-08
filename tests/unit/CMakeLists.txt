# Host unit tests for the hardware-independent firmware modules.
#
# These tests run on the PC with a native compiler. They verify logic only
# (parsing, CRC, conversions, filters, fault state machines, timeouts) and do
# NOT verify behaviour on the STM32 (timing, interrupts, I2C electrical
# behaviour) - that requires hardware-in-the-loop tests.

set(FW ${CMAKE_SOURCE_DIR}/firmware)

# ---- Unity test framework ----------------------------------------------
add_library(unity STATIC ${THIRD_PARTY_DIR}/Unity/src/unity.c)
target_include_directories(unity SYSTEM PUBLIC ${THIRD_PARTY_DIR}/Unity/src)
target_compile_definitions(unity PUBLIC UNITY_INCLUDE_DOUBLE)

# ---- Code under test: the same sources as the firmware's app_logic -------
add_library(app_logic_host STATIC
    ${FW}/Protocol/crc16.c
    ${FW}/Protocol/packet.c
    ${FW}/Protocol/msg_codec.c
    ${FW}/Protocol/seq_tracker.c
    ${FW}/Application/sensor_convert.c
    ${FW}/Application/validation.c
    ${FW}/Application/processing.c
    ${FW}/Monitoring/fault_manager.c
    ${FW}/Monitoring/health_eval.c
    ${FW}/Monitoring/fault_injection.c
    ${FW}/Drivers/mpu6050.c
)
target_include_directories(app_logic_host PUBLIC
    ${FW}/Application ${FW}/Protocol ${FW}/Monitoring ${FW}/Drivers)
target_compile_options(app_logic_host PRIVATE ${PROJECT_WARNINGS})
target_link_libraries(app_logic_host PUBLIC m)

# AddressSanitizer + UBSan catch out-of-bounds access and undefined
# behaviour during the tests. Not available with MinGW on Windows.
if(WIN32)
    set(_san_default OFF)
else()
    set(_san_default ON)
endif()
option(HOST_SANITIZERS "Build host tests with ASan/UBSan" ${_san_default})
if(HOST_SANITIZERS)
    set(SAN_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    target_compile_options(app_logic_host PUBLIC ${SAN_FLAGS})
    target_link_options(app_logic_host PUBLIC ${SAN_FLAGS})
endif()

function(add_unit_test name)
    add_executable(${name} ${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE app_logic_host unity)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_unit_test(test_crc16)
add_unit_test(test_packet)
add_unit_test(test_msg_codec)
add_unit_test(test_seq_tracker)
add_unit_test(test_sensor_convert)
add_unit_test(test_validation)
add_unit_test(test_processing)
add_unit_test(test_fault_manager)
add_unit_test(test_health_eval)
add_unit_test(test_fault_injection)
add_unit_test(test_mpu6050 mock_i2c.c)
