#ifndef ECZAS_HAL_HOST_H
#define ECZAS_HAL_HOST_H

#include "eczas_app/hal.h"

#include <stddef.h>
#include <stdint.h>

/* Simulated receiver clock. Local microseconds are
 * sample_index * 1e6 / fs (the sample index may be fractional via Q16).
 * Positive time starts at sample 0. PPS and LED edges are logged at the
 * sample of the scheduled local time:
 *   PPS,<sample>,<unix>     unix is the POSIX second, or -1 before lock
 *   LED,<n>,<0|1>,<sample>
 * NMEA and diag capture the UART bytes.
 *
 * Attach the app before advancing so deadlines are polled on the exact
 * microsecond. Advance is monotonic; a backwards sample only moves the clock.
 */

struct eczas_app;

enum {
    ECZAS_HOST_EVT_PPS = 1,
    ECZAS_HOST_EVT_LED = 2,
    ECZAS_HOST_EVT_NMEA = 3,
    ECZAS_HOST_EVT_DIAG = 4
};

typedef struct eczas_host_evt {
    int kind;
    int id;
    int on;
    int64_t sample;
    int64_t aux;
    char *text;
} eczas_host_evt_t;

typedef struct eczas_hal_host {
    double fs;
    int64_t sample;
    int64_t now_us;
    int stamp_valid;
    int64_t stamp_sample;
    struct eczas_app *app;
    eczas_host_evt_t *evt;
    size_t n;
    size_t cap;
} eczas_hal_host_t;

void eczas_hal_host_init(eczas_hal_host_t *h, double fs_hz);
void eczas_hal_host_free(eczas_hal_host_t *h);
void eczas_hal_host_bind(eczas_hal_host_t *h, eczas_hal_t *hal);
void eczas_hal_host_attach(eczas_hal_host_t *h, struct eczas_app *app);

/* Absolute input-sample index (0 is the first sample). */
void eczas_hal_host_advance(eczas_hal_host_t *h, int64_t sample_index);

size_t eczas_hal_host_nevents(const eczas_hal_host_t *h);
const eczas_host_evt_t *eczas_hal_host_event(const eczas_hal_host_t *h, size_t i);

#endif
