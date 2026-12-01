#include "check.h"
#include "hal_math.h"
#include "xorshift.h"

#include <stdint.h>

static uint64_t split_u64(uint32_t lo, uint32_t hi)
{
    return ((uint64_t)hi << 32) | lo;
}

static void test_split_add(void)
{
    uint32_t lo;
    uint32_t hi;
    uint64_t ref;
    uint64_t state = 0x9E3779B97F4A7C15ULL;
    long i;

    lo = 0xFFFFFFFFu;
    hi = 0u;
    eczas_u64_split_add(&lo, &hi, 1u);
    CHECK_EQ_INT(lo, 0u);
    CHECK_EQ_INT(hi, 1u);

    lo = 0xFFFFFFFFu;
    hi = 7u;
    eczas_u64_split_add(&lo, &hi, 0u);
    CHECK_EQ_INT(lo, 0xFFFFFFFFu);
    CHECK_EQ_INT(hi, 7u);

    lo = 0u;
    hi = 3u;
    eczas_u64_split_add(&lo, &hi, UINT32_MAX);
    CHECK_EQ_INT(lo, UINT32_MAX);
    CHECK_EQ_INT(hi, 3u);

    lo = 1u;
    hi = 3u;
    eczas_u64_split_add(&lo, &hi, UINT32_MAX);
    CHECK_EQ_INT(lo, 0u);
    CHECK_EQ_INT(hi, 4u);

    lo = 0xFFFFFFFFu;
    hi = 3u;
    eczas_u64_split_add(&lo, &hi, UINT32_MAX);
    CHECK_EQ_INT(lo, 0xFFFFFFFEu);
    CHECK_EQ_INT(hi, 4u);

    /* Full 64-bit wrap, same as uint64_t. */
    lo = 0xFFFFFFFFu;
    hi = 0xFFFFFFFFu;
    eczas_u64_split_add(&lo, &hi, 1u);
    CHECK_EQ_INT(lo, 0u);
    CHECK_EQ_INT(hi, 0u);

    /* 80 minutes of 10 ms GPTimer steps crosses 2^32 us (71.6 min). */
    lo = 0u;
    hi = 0u;
    ref = 0u;
    for (i = 0; i < 80L * 60L * 100L; i++) {
        eczas_u64_split_add(&lo, &hi, 10000u);
        ref += 10000u;
        if (split_u64(lo, hi) != ref)
            break;
    }
    CHECK_EQ_INT(i, 80L * 60L * 100L);
    CHECK(ref > 0xFFFFFFFFull);
    CHECK(split_u64(lo, hi) == ref);

    /* Random deltas from just below the carry. */
    lo = 0xFFFFF000u;
    hi = 0u;
    ref = split_u64(lo, hi);
    for (i = 0; i < 100000L; i++) {
        uint32_t d = (uint32_t)(eczas_xorshift64star(&state) >> 32);

        eczas_u64_split_add(&lo, &hi, d);
        ref += d;
        if (split_u64(lo, hi) != ref)
            break;
    }
    CHECK_EQ_INT(i, 100000L);
}

static void test_split_lt_join(void)
{
    CHECK_EQ_INT(eczas_u64_split_lt(0xFFFFFFFFu, 0u, 0u, 1u), 1);
    CHECK_EQ_INT(eczas_u64_split_lt(0u, 1u, 0xFFFFFFFFu, 0u), 0);
    CHECK_EQ_INT(eczas_u64_split_lt(5u, 2u, 6u, 2u), 1);
    CHECK_EQ_INT(eczas_u64_split_lt(6u, 2u, 6u, 2u), 0);
    CHECK_EQ_INT(eczas_u64_split_lt(7u, 2u, 6u, 2u), 0);
    CHECK_EQ_INT(eczas_u64_join(0u, 0u), 0);
    CHECK_EQ_INT(eczas_u64_join(0xFFFFFFFFu, 0u), 0xFFFFFFFFLL);
    CHECK_EQ_INT(eczas_u64_join(0x89ABCDEFu, 0x01234567u), 0x0123456789ABCDEFLL);
}

#define Q16(n) ((int64_t)(n) * 65536)

static void test_reg_warmup(void)
{
    eczas_hal_reg_t r;

    eczas_hal_reg_init(&r);
    CHECK_EQ_INT(r.ready, 0);
    /* No anchor: nominal 25 us per sample from zero. */
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(400), 0), 10000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(400), 400), 20000);

    eczas_hal_reg_push(&r, 4400, 777000);
    CHECK_EQ_INT(r.ready, 1);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(4440), 0), 778000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(4000), 0), 767000);

    /* Same index again: still no slope, latest stamp wins. */
    eczas_hal_reg_push(&r, 4400, 777010);
    CHECK_EQ_INT(r.ready, 1);
    CHECK_EQ_INT(r.n0, 4400);
    CHECK_EQ_INT(r.t0, 777000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(4400), 0), 777010);

    eczas_hal_reg_push(&r, 4800, 787010);
    CHECK_EQ_INT(r.ready, 2);
    CHECK_EQ_INT(r.n0, 4400);
    CHECK_EQ_INT(r.n1, 4800);
    CHECK_EQ_INT(r.t1, 787010);
}

static void reg_two(eczas_hal_reg_t *r, int64_t n0, int64_t t0, int64_t n1, int64_t t1)
{
    eczas_hal_reg_init(r);
    eczas_hal_reg_push(r, n0, t0);
    eczas_hal_reg_push(r, n1, t1);
}

static void test_reg_slopes(void)
{
    eczas_hal_reg_t r;
    int64_t n0 = 4400;
    int64_t t0 = 123456;
    int64_t dn = 400000;
    int64_t n1 = n0 + dn;

    /* Nominal 40 kHz. */
    reg_two(&r, n0, t0, n1, t0 + dn * 25);
    CHECK_EQ_INT(r.ready, 2);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n1 - 1234), 0),
                 t0 + dn * 25 - 1234 * 25);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n1 + 400), 0),
                 t0 + dn * 25 + 10000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n0), 0), t0);

    /* Sample clock 100 ppm slow against the timer: 25.0025 us/sample. */
    reg_two(&r, n0, t0, n1, t0 + 10001000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n1 - 4000), 0),
                 t0 + 10001000 - 100010);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n0), 0), t0);

    /* 100 ppm fast: 24.9975 us/sample. */
    reg_two(&r, n0, t0, n1, t0 + 9999000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n1 - 4000), 0),
                 t0 + 9999000 - 99990);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n0), 0), t0);
}

static void test_reg_q16(void)
{
    eczas_hal_reg_t r;

    reg_two(&r, 0, 1000000, 40000, 2000000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, 0, 0), 1000000);
    /* +0.25 sample = 6.25 us, +0.75 sample = 18.75 us. */
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(100) + 16384, 0), 1002506);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(100) + 49152, 0), 1002519);
    /* Negative Q16 floors to the whole part and keeps a positive fraction. */
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, -49152, 0), 999981);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, -16384, 0), 999994);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, -1, 0), 1000000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(-3) + 16384, 0), 999931);
}

static void test_reg_bias(void)
{
    eczas_hal_reg_t r;
    int64_t k = 81234;
    int64_t bias = 4000 + 3 * 400; /* warmup plus three dropped frames */

    reg_two(&r, 4400, 50000, 404400, 10050000);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(k), bias),
                 eczas_hal_reg_sample_to_us(&r, Q16(k + bias), 0));
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(k) + 32768 + 16384, bias),
                 eczas_hal_reg_sample_to_us(&r, Q16(k + bias) + 49152, 0));
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(k), bias),
                 50000 + (k + bias - 4400) * 25);
    /* The fit itself is unchanged by a later bias step. */
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(k), bias + 400) -
                 eczas_hal_reg_sample_to_us(&r, Q16(k), bias), 10000);
}

static void test_reg_high_uptime(void)
{
    eczas_hal_reg_t r;
    /* 10^12 samples at 40 kHz is about 290 days; 37 ppm slow clock. */
    int64_t n0 = 4400;
    int64_t t0 = 110123;
    int64_t n1 = 1000000000000LL;
    int64_t dn = n1 - n0;
    int64_t dt = dn * 25 + (dn * 25 / 1000000) * 37;
    int64_t t1 = t0 + dt;
    double slope = (double)dt / (double)dn;
    int64_t bias = 4000 + 400 * 1234;
    int64_t demod = n1 - bias - 400;
    int64_t got;
    double want;

    reg_two(&r, n0, t0, n1, t1);
    CHECK(t1 > 25000000000000LL);

    got = eczas_hal_reg_sample_to_us(&r, Q16(demod) + 32768, bias);
    want = (double)t1 - 399.5 * slope;
    CHECK_NEAR((double)got, want, 0.5 + 1e-3);

    got = eczas_hal_reg_sample_to_us(&r, Q16(demod) + 16384, bias);
    want = (double)t1 - 399.75 * slope;
    CHECK_NEAR((double)got, want, 0.5 + 1e-3);

    /* Whole-sample steps stay exactly one slope apart (no lost bits). */
    CHECK_NEAR((double)(eczas_hal_reg_sample_to_us(&r, Q16(demod + 40), bias) -
                        eczas_hal_reg_sample_to_us(&r, Q16(demod), bias)),
               40.0 * slope, 1.0);
    CHECK_EQ_INT(eczas_hal_reg_sample_to_us(&r, Q16(n1), 0), t1);
}

static void test_pps_plan(void)
{
    int64_t rise = 0;
    int64_t fall = 0;

    /* Future rise is kept exactly. */
    eczas_pps_plan_edges(1000, 5000, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 5000);
    CHECK_EQ_INT(fall, 105000);

    /* Late rise moves to now + slack and keeps the full width. */
    eczas_pps_plan_edges(10000, 5000, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 10030);
    CHECK_EQ_INT(fall, 110030);

    /* Boundary: rise == now + slack, and one past it. */
    eczas_pps_plan_edges(10000, 10030, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 10030);
    CHECK_EQ_INT(fall, 110030);
    eczas_pps_plan_edges(10000, 10031, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 10031);
    CHECK_EQ_INT(fall, 110031);
    eczas_pps_plan_edges(10000, 10029, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 10030);

    /* Minimum width. */
    eczas_pps_plan_edges(0, 5000, 10, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 5000);
    CHECK_EQ_INT(fall, 6000);
    eczas_pps_plan_edges(0, 5000, 0, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(fall, 6000);
    eczas_pps_plan_edges(0, 5000, -7, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(fall, 6000);
    eczas_pps_plan_edges(0, 5000, 1000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(fall, 6000);

    /* Across the 32-bit microsecond carry. */
    eczas_pps_plan_edges(0xFFFFFFF0LL, 0xFFFFFFF0LL, 100000, 30, 1000, &rise, &fall);
    CHECK_EQ_INT(rise, 0x10000000ELL);
    CHECK_EQ_INT(fall, 0x10000000ELL + 100000);
}

int main(void)
{
    test_split_add();
    test_split_lt_join();
    test_reg_warmup();
    test_reg_slopes();
    test_reg_q16();
    test_reg_bias();
    test_reg_high_uptime();
    test_pps_plan();
    return check_summary("hal_math");
}
