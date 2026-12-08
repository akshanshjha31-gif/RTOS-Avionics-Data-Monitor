/**
 * @file    crc16.h
 * @brief   CRC-16/CCITT-FALSE used to protect every UART frame.
 *
 * Parameters (Rocksoft model):
 *   width 16, poly 0x1021, init 0xFFFF, refin false, refout false,
 *   xorout 0x0000, check("123456789") = 0x29B1.
 *
 * Bitwise implementation: no lookup table (saves 512 bytes of flash), and the
 * cost (~8 iterations per byte) is negligible at 115200 baud.
 */
#ifndef CRC16_H
#define CRC16_H

#include <stddef.h>
#include <stdint.h>

#define CRC16_INIT  (0xFFFFU)

/** Continue a CRC over @p len bytes starting from @p crc. */
uint16_t crc16_update(uint16_t crc, const uint8_t *data, size_t len);

/** CRC over a complete buffer (starts from CRC16_INIT). */
uint16_t crc16_compute(const uint8_t *data, size_t len);

#endif /* CRC16_H */
