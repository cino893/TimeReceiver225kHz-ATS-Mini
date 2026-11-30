#ifndef ECZAS_LO_CHECK_H
#define ECZAS_LO_CHECK_H

#include <stdint.h>

/* LO divider check shared by the HAL and the host test.
 * No ESP-IDF or FreeRTOS types.
 *
 * div_num is the LEDC Q10.8 divider (low 8 bits are the fraction).
 * duty_res is the timer bit count (1 for a 1-bit timer).
 * tick_sel is 1 for APB and 0 for REF_TICK.
 * Returns 1 only for 177.0, a 1-bit timer, and the APB clock.
 */

static inline int lo_divider_ok(uint32_t div_num, uint32_t duty_res,
                                uint32_t tick_sel)
{
    if (div_num != 0xB100u)
        return 0;
    if (duty_res != 1u)
        return 0;
    if (tick_sel != 1u)
        return 0;
    return 1;
}

#endif
