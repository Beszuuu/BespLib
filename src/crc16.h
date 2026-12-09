#pragma once

#include <stddef.h>
#include <stdint.h>

// BespLib — Warstwa 1 (CRC-16/CCITT-FALSE, zero tablic w RAM)
class Crc16 {
public:
    static uint16_t calculate(const uint8_t* data, size_t length, uint16_t seed = 0xFFFFU) {
        uint16_t crc = seed;
        for (size_t i = 0; i < length; ++i) {
            crc ^= static_cast<uint16_t>(data[i]) << 8;
            for (uint8_t bit = 0; bit < 8U; ++bit) {
                if ((crc & 0x8000U) != 0U) {
                    crc = static_cast<uint16_t>((crc << 1) ^ 0x1021U);
                } else {
                    crc = static_cast<uint16_t>(crc << 1);
                }
            }
        }
        return crc;
    }
};
