#ifndef ECZAS_HOST_PRNG_H
#define ECZAS_HOST_PRNG_H

#include <stdint.h>

/* xorshift64* (same recurrence as ESP32/tests/xorshift.h). Seed must be
 * nonzero; eczas_prng_seed replaces 0 with 1.
 */
typedef struct eczas_prng {
    uint64_t s;
} eczas_prng_t;

void eczas_prng_seed(eczas_prng_t *p, uint64_t seed);
uint64_t eczas_prng_u64(eczas_prng_t *p);

/* (0, 1) open at 0 so log() is safe. */
double eczas_prng_uniform(eczas_prng_t *p);

/* Standard normal, mean 0 variance 1 (Box-Muller). */
float eczas_prng_normal(eczas_prng_t *p);

/* Independent stream from a master seed and a small stream id. */
uint64_t eczas_prng_stream(uint64_t seed, uint64_t stream_id);

#endif
