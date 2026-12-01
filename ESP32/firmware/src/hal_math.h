#ifndef ECZAS_HAL_MATH_H
#define ECZAS_HAL_MATH_H

#include <stdint.h>

/* HAL arithmetic shared by hal_esp32.c and the host test.
 * No ESP-IDF or FreeRTOS types.
 *
 * The split-word helpers and eczas_hal_reg_push run inside IRAM ISRs.
 * They are forced inline so no call lands in flash, and they use only
 * 32-bit adds, compares and 64-bit stores (no libgcc multiply/divide).
 * eczas_hal_reg_sample_to_us uses double and runs on a task.
 */

#if defined(__GNUC__)
# define ECZAS_HAL_ISR_INLINE static inline __attribute__((always_inline))
#else
# define ECZAS_HAL_ISR_INLINE static inline
#endif

/* Nominal sample period in microseconds used until the regression has two
 * distinct points: 125.0 us at 8 kS/s (ATS-Mini V4 RTC oneshot), 25.0 us at
 * 40 kS/s (XIAO ESP32-S3 ADC1 DMA and host unit tests). */
#ifdef BOARD_ATS_MINI_V4
#define ECZAS_HAL_REG_NOMINAL_US_PER_SAMPLE 125.0
#else
#define ECZAS_HAL_REG_NOMINAL_US_PER_SAMPLE 25.0
#endif

/* (*hi:*lo) += delta, exact across the 32-bit carry. */
ECZAS_HAL_ISR_INLINE void eczas_u64_split_add(uint32_t *lo, uint32_t *hi,
                                              uint32_t delta)
{
    uint32_t old = *lo;
    uint32_t sum = old + delta;

    *hi += (sum < old) ? 1u : 0u;
    *lo = sum;
}

/* 1 when (a_hi:a_lo) < (b_hi:b_lo) as unsigned 64-bit values. */
ECZAS_HAL_ISR_INLINE int eczas_u64_split_lt(uint32_t a_lo, uint32_t a_hi,
                                            uint32_t b_lo, uint32_t b_hi)
{
    if (a_hi != b_hi)
        return a_hi < b_hi;
    return a_lo < b_lo;
}

ECZAS_HAL_ISR_INLINE int64_t eczas_u64_join(uint32_t lo, uint32_t hi)
{
    return (int64_t)(((uint64_t)hi << 32) | (uint64_t)lo);
}

/* Two-point sample-index -> local-microsecond regression.
 * (n0, t0) is the first kept DMA frame, (n1, t1) the latest one.
 * ready: 0 no point, 1 one point (or no index advance), 2 usable slope. */
typedef struct eczas_hal_reg {
    int64_t n0;
    int64_t t0;
    int64_t n1;
    int64_t t1;
    int ready;
} eczas_hal_reg_t;

ECZAS_HAL_ISR_INLINE void eczas_hal_reg_init(eczas_hal_reg_t *r)
{
    r->n0 = 0;
    r->t0 = 0;
    r->n1 = 0;
    r->t1 = 0;
    r->ready = 0;
}

/* n is the hardware sample count at the end of a frame, t its stamp. */
ECZAS_HAL_ISR_INLINE void eczas_hal_reg_push(eczas_hal_reg_t *r,
                                             int64_t n, int64_t t)
{
    if (r->ready == 0) {
        r->n0 = n;
        r->t0 = t;
        r->ready = 1;
    } else if (r->ready == 1 && n != r->n0) {
        r->ready = 2;
    }
    r->n1 = n;
    r->t1 = t;
}

/* Round half away from zero. */
static inline int64_t eczas_hal_round_i64(double x)
{
    if (x >= 0.0)
        return (int64_t)(x + 0.5);
    return (int64_t)(x - 0.5);
}

/* sample_q16 is a demod sample index in Q16. The hardware index is
 * demod index + bias (bias grows by one frame for each frame the SPSC
 * ring dropped). The offset from the latest anchor is formed in int64
 * first, so the double only carries a small distance even after 10^12
 * samples. Before two distinct points the slope is nominal 25 us. */
static inline int64_t eczas_hal_reg_sample_to_us(const eczas_hal_reg_t *r,
                                                 int64_t sample_q16,
                                                 int64_t bias)
{
    int64_t frac_q16 = (int64_t)((uint64_t)sample_q16 & 0xFFFFu);
    int64_t whole = (sample_q16 - frac_q16) / 65536;
    int64_t d = whole + bias - r->n1;
    double slope = ECZAS_HAL_REG_NOMINAL_US_PER_SAMPLE;

    if (r->ready >= 2 && r->n1 != r->n0)
        slope = (double)(r->t1 - r->t0) / (double)(r->n1 - r->n0);
    return r->t1 + eczas_hal_round_i64(((double)d + (double)frac_q16 / 65536.0) * slope);
}

/* GPTimer edges for one PPS pulse. The rise is kept when it is more
 * than slack_us ahead of now_us, otherwise it moves to now_us + slack_us.
 * The fall is the armed rise plus max(width_us, min_width_us). */
static inline void eczas_pps_plan_edges(int64_t now_us, int64_t rise_us,
                                        int64_t width_us, int64_t slack_us,
                                        int64_t min_width_us,
                                        int64_t *arm_rise_us,
                                        int64_t *arm_fall_us)
{
    int64_t earliest = now_us + slack_us;
    int64_t rise = (rise_us > earliest) ? rise_us : earliest;
    int64_t width = (width_us < min_width_us) ? min_width_us : width_us;

    *arm_rise_us = rise;
    *arm_fall_us = rise + width;
}

#endif
