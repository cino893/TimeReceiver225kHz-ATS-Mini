#include "check.h"

#include "eczas_app/app.h"
#include "eczas_app/nmea.h"
#include "hal_host.h"

#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FS 8000.0

static eczas_app_t *app;
static eczas_hal_host_t host;
static eczas_hal_t hal;

static void rig_begin(int64_t analog_us)
{
    eczas_app_config_t cfg;

    eczas_hal_host_init(&host, FS);
    eczas_hal_host_bind(&host, &hal);
    eczas_app_config_init(&cfg);
    cfg.analog_delay_us = analog_us;
    app = calloc(1, sizeof *app);
    CHECK(app != NULL);
    CHECK(eczas_app_init(app, &cfg, &hal) == 0);
    eczas_hal_host_attach(&host, app);
}

static void rig_end(void)
{
    eczas_hal_host_free(&host);
    free(app);
    app = NULL;
}

static int64_t sample_of_us(int64_t us)
{
    return (int64_t)((double)us * FS / 1.0e6 + (us >= 0 ? 0.5 : -0.5));
}

static void inject(int64_t unix_sec, int64_t raw_us, int ls, int lss)
{
    eczas_demod_frame_t fr;
    eczas_time_fields_t f;
    double sample = (double)raw_us * FS / 1.0e6;
    int64_t q16 = (int64_t)llround(sample * 65536.0);

    memset(&f, 0, sizeof f);
    f.n3 = (uint32_t)((unix_sec - ECZAS_UNIX_EPOCH) / 3);
    f.tz = 1;
    f.ls = (uint8_t)ls;
    f.lss = (uint8_t)lss;
    memset(&fr, 0, sizeof fr);
    eczas_frame_encode(&f, fr.bytes);
    fr.t0_q16 = q16;
    fr.D_deg = 36.0f;
    fr.cnr_db = 30.0f;
    fr.detector = ECZAS_DET_COHERENT;
    eczas_hal_host_advance(&host, (int64_t)llround(sample));
    eczas_app_on_frame(app, &fr);
}

static int text_has(int kind, const char *needle)
{
    size_t i, n = eczas_hal_host_nevents(&host);

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == kind && e->text && strstr(e->text, needle))
            return 1;
    }
    return 0;
}

static int count_text(int kind, const char *needle)
{
    size_t i, n = eczas_hal_host_nevents(&host);
    int c = 0;

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == kind && e->text && strstr(e->text, needle))
            c++;
    }
    return c;
}

static int nmea_checksum_ok(const char *s)
{
    const char *p;
    const char *star;
    unsigned x = 0;
    unsigned got;

    if (!s || s[0] != '$')
        return 0;
    star = strchr(s, '*');
    if (!star || star[1] == 0)
        return 0;
    for (p = s + 1; p < star; p++)
        x ^= (unsigned char)*p;
    got = (unsigned)strtoul(star + 1, NULL, 16);
    return x == got;
}

static void test_lock_and_step(void)
{
    const int64_t U = 1796034600LL;
    const char *empty = "$GPRMC,,V,,,,,,,,,,N*53";
    char want[128];
    size_t i, n;
    int empty_n = 0;
    int active = 0;
    int steps_before;
    int64_t posix;

    rig_begin(0);
    inject(U, 0, 0, 0);
    CHECK(eczas_app_fix(app) == 0);
    eczas_hal_host_advance(&host, sample_of_us(2000000));
    CHECK(eczas_app_fix(app) == 0);

    n = eczas_hal_host_nevents(&host);
    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind != ECZAS_HOST_EVT_NMEA || !e->text)
            continue;
        CHECK(strncmp(e->text, empty, strlen(empty)) == 0);
        CHECK(e->text[strlen(empty)] == '\r');
        CHECK(e->text[strlen(empty) + 1] == '\n');
        empty_n++;
    }
    CHECK(empty_n >= 2);

    inject(U + 3, 3000000, 0, 0);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "EVT,FIX on"));
    eczas_hal_host_advance(&host, sample_of_us(5000000));

    CHECK(eczas_nmea_rmc(want, sizeof want, ECZAS_NMEA_ACTIVE, U + 4, 0) > 0);
    n = eczas_hal_host_nevents(&host);
    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_NMEA && e->text
            && strncmp(e->text, want, strlen(want)) == 0)
            active++;
    }
    CHECK(active >= 1);

    /* One hour ahead of the RTC, and not on the same grid as the next pair. */
    inject(U + 7200, 6000000, 0, 0);
    posix = eczas_app_posix_us(app, 6000000);
    CHECK(llabs((long long)(posix / 1000000LL - (U + 6))) <= 1);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT"));

    steps_before = count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP");
    inject(U + 3630, 30000000, 0, 0);
    CHECK(eczas_app_fix(app) == 1);
    posix = eczas_app_posix_us(app, 30000000);
    /* Still the old clock: one new frame is not enough to step. */
    CHECK(llabs((long long)(posix / 1000000LL - (U + 30))) <= 1);
    inject(U + 3633, 33000000, 0, 0);
    posix = eczas_app_posix_us(app, 33000000);
    CHECK(llabs((long long)(posix - (U + 3633) * 1000000LL)) < 1000);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP") == steps_before + 1);
    CHECK(eczas_app_fix(app) == 1);
    rig_end();
}

static void test_leap(void)
{
    const int64_t midnight = 1483228800LL;
    int rejects;
    size_t i, n;
    int saw60 = 0;

    rig_begin(0);
    inject(midnight - 9, 0, 1, 0);
    inject(midnight - 6, 3000000, 1, 0);
    CHECK(eczas_app_fix(app) == 1);
    eczas_hal_host_advance(&host, sample_of_us(12000000));

    n = eczas_hal_host_nevents(&host);
    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind != ECZAS_HOST_EVT_NMEA || !e->text)
            continue;
        if (!strstr(e->text, ",235960,") || !strstr(e->text, ",311216,"))
            continue;
        CHECK(strstr(e->text, ",A,") != NULL);
        CHECK(nmea_checksum_ok(e->text));
        saw60 = 1;
    }
    CHECK(saw60);

    rejects = count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT");
    /* 00:00:03 is 10 s of HAL time after 23:59:54 (the inserted second). */
    inject(midnight + 3, 13000000, 1, 0);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == rejects);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "2017-01-01T00:00:03Z"));
    CHECK(eczas_app_fix(app) == 1);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "EVT,LEAP insert"));
    rig_end();
}

static void test_delay(void)
{
    const int64_t U = 1796034600LL;
    const int64_t analog = 100000;
    size_t i, n;
    int saw = 0;
    int64_t expect = (int64_t)llround(29.9e6 * FS / 1.0e6);

    rig_begin(analog);
    inject(U, 10000000, 0, 0);
    inject(U + 3, 13000000, 0, 0);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "FRM,10000000,"));
    eczas_hal_host_advance(&host, sample_of_us(40000000));
    n = eczas_hal_host_nevents(&host);
    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_PPS && e->aux == U + 20) {
            CHECK(llabs((long long)(e->sample - expect)) <= 8);
            saw = 1;
        }
    }
    CHECK(saw);
    rig_end();
}

int main(void)
{
    test_lock_and_step();
    test_leap();
    test_delay();
    return check_summary("app_fix_logic");
}
