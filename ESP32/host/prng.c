#include "prng.h"

#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void eczas_prng_seed(eczas_prng_t *p, uint64_t seed)
{
    p->s = seed ? seed : 1u;
}

uint64_t eczas_prng_u64(eczas_prng_t *p)
{
    uint64_t x = p->s;

    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    p->s = x;
    return x * 0x2545F4914F6CDD1DULL;
}

double eczas_prng_uniform(eczas_prng_t *p)
{
    uint64_t r = eczas_prng_u64(p) >> 11;
    double u = (double)r * (1.0 / 9007199254740992.0);

    if (u < 1e-16)
        u = 1e-16;
    return u;
}

float eczas_prng_normal(eczas_prng_t *p)
{
    double u1 = eczas_prng_uniform(p);
    double u2 = eczas_prng_uniform(p);
    double mag = sqrt(-2.0 * log(u1));
    double ang = 2.0 * M_PI * u2;

    return (float)(mag * cos(ang));
}

uint64_t eczas_prng_stream(uint64_t seed, uint64_t stream_id)
{
    uint64_t z = (seed ? seed : 1u) + stream_id * 0x9E3779B97F4A7C15ULL;

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return z ? z : 1u;
}
