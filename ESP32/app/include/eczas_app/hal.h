#ifndef ECZAS_APP_HAL_H
#define ECZAS_APP_HAL_H

#include <stddef.h>
#include <stdint.h>

/* Hardware access the application is allowed to use.
 *
 * The firmware fills this with GPTimer / GPIO / UART. The host fills it
 * with a simulated clock. core/ and app/ do not include ESP-IDF headers.
 *
 * sample_to_local_us maps an input-sample index in Q16 (sample * 65536,
 * the same unit the demodulator reports) through the sample-clock
 * regression to local microseconds. Local time is the free-running
 * 64-bit microsecond clock (GPTimer on the device).
 *
 * cfg_get / cfg_set may be NULL. Recognised keys, decimal int64:
 *   digital_delay_us, analog_delay_us, prop_delay_us, t0_offset_us.
 * cfg_get returns 0 and writes a NUL-terminated value, or -1 if absent.
 */

enum {
    ECZAS_LED_FRM = 1, /* LED1, validated frame, 500 ms */
    ECZAS_LED_DCD = 2, /* LED2, marker 0x60 until end of frame */
    ECZAS_LED_FIX = 3, /* LED3 */
    ECZAS_LED_PPS = 4  /* LED4, copy of the 1PPS pulse */
};

typedef int64_t (*eczas_hal_now_us_fn)(void *ctx);
typedef int64_t (*eczas_hal_sample_to_local_us_fn)(void *ctx, int64_t sample_q16);
typedef void (*eczas_hal_pps_schedule_fn)(void *ctx, int64_t local_us_rise, int64_t width_us);
typedef void (*eczas_hal_led_set_fn)(void *ctx, int id, int on);
typedef void (*eczas_hal_uart_fn)(void *ctx, const uint8_t *buf, size_t n);
typedef int (*eczas_hal_cfg_get_fn)(void *ctx, const char *key, char *out, size_t out_n);
typedef int (*eczas_hal_cfg_set_fn)(void *ctx, const char *key, const char *value);

typedef struct eczas_hal {
    eczas_hal_now_us_fn now_us;
    eczas_hal_sample_to_local_us_fn sample_to_local_us;
    eczas_hal_pps_schedule_fn pps_schedule;
    eczas_hal_led_set_fn led_set;
    eczas_hal_uart_fn uart_nmea_write;
    eczas_hal_uart_fn uart_diag_write;
    eczas_hal_cfg_get_fn cfg_get; /* optional */
    eczas_hal_cfg_set_fn cfg_set; /* optional */
    void *ctx;
} eczas_hal_t;

#endif
