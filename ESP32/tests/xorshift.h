#ifndef ECZAS_TEST_XORSHIFT_H
#define ECZAS_TEST_XORSHIFT_H

#include <stdint.h>

/* xorshift64*. State must be nonzero. The return value is the full 64-bit word. */
static inline uint64_t eczas_xorshift64star(uint64_t *state)
{
    uint64_t x = *state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

#endif
