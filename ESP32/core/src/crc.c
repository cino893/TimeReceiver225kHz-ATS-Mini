#include "eczas/crc.h"

uint8_t eczas_crc8(const uint8_t *p, size_t n)
{
    uint8_t crc = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        int b;
        crc ^= p[i];
        for (b = 0; b < 8; b++) {
            if (crc & 0x80)
                crc = (uint8_t)((crc << 1) ^ 0x07);
            else
                crc = (uint8_t)(crc << 1);
        }
    }
    return crc;
}
