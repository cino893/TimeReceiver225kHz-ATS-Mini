#ifndef ECZAS_APP_APP_H
#define ECZAS_APP_APP_H

#include "eczas_app/hal.h"
#include "eczas_app/timekeeper.h"

#include "eczas/demod.h"

#include <stdint.h>

/* Application: frame sanity, FIX, timekeeper, 1PPS, NMEA, diag, LEDs.
 * Feed it the demodulator callbacks. Call eczas_app_poll when local time
 * moves; eczas_app_next_event_us is the next local instant that must be
 * polled so pulses land on the exact microsecond.
 */

#define ECZAS_APP_LAT "5214.5098"
#define ECZAS_APP_LON "02100.0504"

typedef struct eczas_app_config {
    int64_t digital_delay_us; /* extra, on top of the demodulator's t0 */
    int64_t analog_delay_us;
    int64_t prop_delay_us;
    int64_t t0_offset_us;     /* subtracted as part of D_total (plan §4.5) */
    char lat[16];
    char lat_hem;
    char lon[16];
    char lon_hem;
} eczas_app_config_t;

typedef struct eczas_app_cand {
    int valid;
    int64_t posix_us;
    int64_t raw_local_us;
    int64_t fit_local_us;
    int64_t unix_sec;
} eczas_app_cand_t;

typedef struct eczas_app {
    eczas_hal_t hal;
    eczas_app_config_t cfg;
    int64_t d_total_us;
    eczas_tk_t tk;

    int64_t polled_us;
    int ever_fix;
    int fix;
    int have_last;
    int64_t last_posix_us;
    int64_t fix_drop_local;
    int have_fix_drop;

    eczas_app_cand_t pending; /* first frame before FIX */
    eczas_app_cand_t reject;  /* last sanity reject awaiting a partner */

    int leap_insert;
    int leap_delete;
    int leap_passed;
    int64_t leap_posix; /* POSIX midnight of the announced insert or delete */
    int leap_evt_sent;

    int pulse_valid;
    int64_t pulse_local;
    int64_t pulse_unix; /* POSIX second that starts; -1 if the clock is unset */
    int pulse_leap60;

    int led1_pending;
    int led1_lit;
    int64_t led1_on_local;
    int64_t led1_off_local;
    int led3_lit;
    int led4_lit;
    int64_t led4_off_local;

    int64_t emit_unix; /* unix logged with the PPS edge currently being emitted */
    int have_sent_pulse;
    int64_t sent_pulse_local; /* local of the last 1PPS edge sent */

    char lat[16];
    char lat_hem;
    char lon[16];
    char lon_hem;

    int16_t adc_min;
    int16_t adc_max;
    float adc_rms;
    float f_if_hz;
    float cnr_db;
    float phase_rms;
} eczas_app_t;

void eczas_app_config_init(eczas_app_config_t *cfg);

/* 0 on success, -1 if now_us or sample_to_local_us is missing. */
int eczas_app_init(eczas_app_t *app, const eczas_app_config_t *cfg, const eczas_hal_t *hal);

void eczas_app_on_dcd(void *user, int on, int64_t sample_q16);
void eczas_app_on_frame(void *user, const eczas_demod_frame_t *frame);
void eczas_app_on_stats(void *user, const eczas_demod_stats_t *stats);

void eczas_app_poll(eczas_app_t *app);

/* Next local_us strictly after the last poll, or INT64_MAX. */
int64_t eczas_app_next_event_us(const eczas_app_t *app);

int eczas_app_fix(const eczas_app_t *app);

/* POSIX microseconds of a HAL local instant. 0 if the clock is not set.
 * During an inserted leap second this stays on 23:59:59.
 */
int64_t eczas_app_posix_us(const eczas_app_t *app, int64_t raw_local_us);

/* Unix second the app is about to (or just did) emit on 1PPS. -1 if none. */
int64_t eczas_app_emit_unix(const eczas_app_t *app);

#endif
