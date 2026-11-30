#ifndef ECZAS_CRC_H
#define ECZAS_CRC_H

#include <stddef.h>
#include <stdint.h>

/* CRC-8/SMBUS: poly 0x07, init 0, refin/refout false, xorout 0.
 * Check value of "123456789" is 0xF4.
 */
uint8_t eczas_crc8(const uint8_t *p, size_t n);

#endif
