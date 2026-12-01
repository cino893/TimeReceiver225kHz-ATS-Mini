#ifndef ECZAS_APP_TIMEKEEPER_H
#define ECZAS_APP_TIMEKEEPER_H

#include <stdint.h>

/* Local (GPTimer) microseconds → POSIX microseconds.
 *
 * Points are (corrected t0, frame POSIX). The fit is an unweighted
 * straight line over the last two hours. Slope is clamped to ±200 ppm.
 * Applying the fit steps the output clock when the error is above 50 ms
 * and slews it otherwise (10 ms/s). The regression itself is the sanity
 * reference; the slewed line is what 1PPS follows.
 */

#define ECZAS_TK_MAX_POINTS 2400

typedef struct eczas_tk_point {
    int64_t local_us;
    int64_t posix_us;
} eczas_tk_point_t;

typedef struct eczas_tk {
    eczas_tk_point_t pt[ECZAS_TK_MAX_POINTS];
    int n;

    int model_have;
    double model_slope;
    double model_posix_at_ref;
    int64_t model_ref_local;

    int out_have;
    double out_slope;
    double out_posix_at_ref;
    int64_t out_ref_local;

    int slew;
    int64_t slew_from;
    int64_t slew_end;
    double slew_full;
} eczas_tk_t;

void eczas_tk_init(eczas_tk_t *tk);
void eczas_tk_clear_points(eczas_tk_t *tk);
void eczas_tk_add_point(eczas_tk_t *tk, int64_t local_us, int64_t posix_us);

/* Fit and push the line into the output clock.
 * Returns 1 if the output stepped, 0 if it slewed or snapped, -1 if no points.
 * err_us may be NULL. force_step is the initial lock and a sanity resync.
 */
int eczas_tk_apply(eczas_tk_t *tk, int64_t now_local, int force_step, int64_t *err_us);

int eczas_tk_have(const eczas_tk_t *tk);

/* Fold a finished slew. Call before reading the clock. */
void eczas_tk_service(eczas_tk_t *tk, int64_t now_local);

int64_t eczas_tk_model_posix_us(const eczas_tk_t *tk, int64_t local_us);
int64_t eczas_tk_applied_posix_us(const eczas_tk_t *tk, int64_t local_us);
int64_t eczas_tk_local_for_posix_us(const eczas_tk_t *tk, int64_t posix_us);

/* Oldest POSIX among the points the fit uses (local within two hours of
 * the newest point). INT64_MIN if there are no points.
 */
int64_t eczas_tk_window_oldest_posix_us(const eczas_tk_t *tk);

/* Relabel the local axis by delta_us: points, both lines and a running
 * slew move together. Afterwards the model and applied clocks at
 * L + delta_us read exactly what they read at L before, and
 * local_for_posix returns delta_us more.
 */
void eczas_tk_shift_local(eczas_tk_t *tk, int64_t delta_us);

#endif
