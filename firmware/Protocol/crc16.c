/**
 * @file    crc16.c
 * @brief   CRC-16/CCITT-FALSE implementation. See crc16.h for parameters.
 */
#include "crc16.h"

#define CRC16_POLY  (0x1021U)

uint16_t crc16_update(uint16_t crc, const uint8_t *data, size_t len)
{
    if (data == NULL)
    {
        return crc;
    }

    for (size_t i = 0U; i < len; i++)
    {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 0x8000U) != 0U)
            {
                crc = (uint16_t)((uint16_t)(crc << 1) ^ CRC16_POLY);
            }
            else
            {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

uint16_t crc16_compute(const uint8_t *data, size_t len)
{
    return crc16_update(CRC16_INIT, data, len);
}
