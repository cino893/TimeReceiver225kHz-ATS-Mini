#include "check.h"

#include "eczas_app/app.h"
#include "eczas_app/nmea.h"
#include "hal_host.h"

#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Nominal sample clock. The transmitter's true seconds land on
 * fs * (1 + 30 ppm) samples, so the receiver clock runs 30 ppm fast
 * until the timekeeper measures the rate.
 */
#define FS 8000.0
#define PPM 30.0

static eczas_app_t *app;
static eczas_hal_host_t host;

static int64_t sample_at_dt(double dt_s, double fs_eff)
{
    return (int64_t)llround(dt_s * fs_eff);
}

static void inject_at(int64_t unix_sec, double sample)
{
    eczas_demod_frame_t fr;
    eczas_time_fields_t f;
    int64_t q16 = (int64_t)llround(sample * 65536.0);

    memset(&f, 0, sizeof f);
    f.n3 = (uint32_t)((unix_sec - ECZAS_UNIX_EPOCH) / 3);
    f.tz = 1;
    memset(&fr, 0, sizeof fr);
    eczas_frame_encode(&f, fr.bytes);
    fr.t0_q16 = q16;
    fr.D_deg = 36.0f;
    fr.cnr_db = 30.0f;
    fr.detector = ECZAS_DET_COHERENT;
    eczas_hal_host_advance(&host, (int64_t)llround(sample));
    eczas_app_on_frame(app, &fr);
}

static int rmc_status_mode(const char *s, char *status, char *mode, int *time_digits)
{
    const char *p;
    const char *star;
    int commas = 0;
    int digits = 0;

    if (!s || s[0] != '$')
        return -1;
    star = strchr(s, '*');
    if (!star)
        return -1;
    *status = 0;
    *mode = 0;
    for (p = s; p < star; p++) {
        if (*p == ',') {
            commas++;
            if (commas == 1) {
                const char *q;
                for (q = p + 1; q < star && *q != ','; q++) {
                    if (*q >= '0' && *q <= '9')
                        digits++;
                }
            }
            if (commas == 2 && p + 1 < star)
                *status = p[1];
        }
    }
    p = star;
    while (p > s && p[-1] != ',')
        p--;
    if (p < star)
        *mode = *p;
    if (time_digits)
        *time_digits = digits;
    return (*status && *mode) ? 0 : -1;
}

static double pps_error_s(const eczas_hal_host_t *h, int64_t start, int64_t unix_sec,
                          double fs_eff)
{
    size_t i;
    double truth = (double)(unix_sec - start) * fs_eff;

    for (i = 0; i < eczas_hal_host_nevents(h); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(h, i);
        if (e->kind == ECZAS_HOST_EVT_PPS && e->aux == unix_sec)
            return ((double)e->sample - truth) / fs_eff;
    }
    return 1.0e9;
}

static int count_pps_between(const eczas_hal_host_t *h, int64_t a, int64_t b)
{
    size_t i;
    int n = 0;

    for (i = 0; i < eczas_hal_host_nevents(h); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(h, i);
        if (e->kind == ECZAS_HOST_EVT_PPS && e->aux >= a && e->aux < b)
            n++;
    }
    return n;
}

int main(void)
{
    eczas_hal_t hal;
    eczas_app_config_t cfg;
    double fs_eff = FS * (1.0 + PPM * 1.0e-6);
    const int64_t start = 1796034600LL;
    const int64_t last_dt = 1800;
    int k;
    double err_1h, err_10min;
    int64_t last_unix;
    const eczas_host_evt_t *last_nmea = NULL;
    char status = 0, mode = 0;
    int digits = 0;
    size_t i;

    eczas_hal_host_init(&host, FS);
    eczas_hal_host_bind(&host, &hal);
    eczas_app_config_init(&cfg);
    app = calloc(1, sizeof *app);
    CHECK(app != NULL);
    CHECK(eczas_app_init(app, &cfg, &hal) == 0);
    eczas_hal_host_attach(&host, app);

    for (k = 0; k <= (int)(last_dt / 3); k++) {
        int64_t dt = (int64_t)k * 3;
        inject_at(start + dt, (double)dt * fs_eff);
    }
    CHECK(eczas_app_fix(app) == 1);
    last_unix = start + last_dt;

    eczas_hal_host_advance(&host, sample_at_dt((double)last_dt + 3600.0, fs_eff));
    err_10min = pps_error_s(&host, start, last_unix + 600, fs_eff);
    err_1h = pps_error_s(&host, start, last_unix + 3600, fs_eff);
    printf("holdover 30 ppm: 10 min %.3f ms, 1 h %.3f ms\n",
           err_10min * 1.0e3, err_1h * 1.0e3);
    CHECK(fabs(err_10min) <= 0.010);
    CHECK(fabs(err_1h) <= 0.010);

    eczas_hal_host_advance(&host, sample_at_dt((double)last_dt + 86400.0 - 1.0, fs_eff));
    CHECK(eczas_app_fix(app) == 1);
    eczas_hal_host_advance(&host, sample_at_dt((double)last_dt + 86400.0 + 1.0, fs_eff));
    CHECK(eczas_app_fix(app) == 0);

    eczas_hal_host_advance(&host, sample_at_dt((double)last_dt + 25.0 * 3600.0, fs_eff));
    CHECK(eczas_app_fix(app) == 0);
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_NMEA)
            last_nmea = e;
    }
    CHECK(last_nmea && last_nmea->text);
    CHECK(rmc_status_mode(last_nmea->text, &status, &mode, &digits) == 0);
    CHECK(status == 'V');
    CHECK(mode == 'N');
    CHECK(digits == 6);
    CHECK(strstr(last_nmea->text, "$GPRMC,,V") == NULL);
    CHECK(count_pps_between(&host, last_unix + 24 * 3600, last_unix + 25 * 3600) >= 3500);

    eczas_hal_host_free(&host);
    free(app);
    return check_summary("app_holdover");
}
