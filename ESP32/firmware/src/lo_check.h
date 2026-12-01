#ifndef ECZAS_LO_CHECK_H
#define ECZAS_LO_CHECK_H

#include <stdint.h>

/* LO divider check shared by the HAL and the host test.
 * No ESP-IDF or FreeRTOS types.
 *
 * div_num is the LEDC Q10.8 divider (low 8 bits are the fraction).
 * duty_res is the timer bit count (1 for a 1-bit timer).
 * tick_sel is 1 for APB and 0 for REF_TICK.
 *
 * Narrowband mode: 80 MHz / (2 * 177) = 225988.7006 Hz -> 0xB100 (IF = 988.70 Hz).
 * Wideband mode:   80 MHz / (2 * 186) = 215053.7634 Hz -> 0xBA00 (IF = 9946.24 Hz).
 */

#define ECZAS_LO_DIV_NARROWBAND 0xB100u
#define ECZAS_LO_DIV_WIDEBAND   0xBA00u

static inline int lo_divider_ok(uint32_t div_num, uint32_t duty_res,
                                uint32_t tick_sel)
{
    if (div_num != ECZAS_LO_DIV_NARROWBAND)
        return 0;
    if (duty_res != 1u)
        return 0;
    if (tick_sel != 1u)
        return 0;
    return 1;
}

static inline int lo_divider_ok_wideband(uint32_t div_num, uint32_t duty_res,
                                         uint32_t tick_sel)
{
    if (div_num != ECZAS_LO_DIV_WIDEBAND)
        return 0;
    if (duty_res != 1u)
        return 0;
    if (tick_sel != 1u)
        return 0;
    return 1;
}

static inline int lo_divider_ok_for_mode(int wideband, uint32_t div_num,
                                         uint32_t duty_res, uint32_t tick_sel)
{
    if (wideband)
        return lo_divider_ok_wideband(div_num, duty_res, tick_sel);
    return lo_divider_ok(div_num, duty_res, tick_sel);
}

#endif
