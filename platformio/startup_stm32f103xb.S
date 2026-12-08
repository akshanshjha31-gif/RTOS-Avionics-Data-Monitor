/*
 * PlatformIO wrapper for the CMSIS startup file.
 *
 * The vendor file has a lowercase .s extension. PlatformIO only runs the C
 * preprocessor on .S files, so this wrapper includes the vendor file to build
 * it the same way CMake does (-x assembler-with-cpp). Not used by the CMake build.
 */
#include "../third_party/cmsis-device-f1/Source/Templates/gcc/startup_stm32f103xb.s"
