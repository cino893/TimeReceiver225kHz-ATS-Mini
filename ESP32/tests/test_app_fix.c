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

static void make_frame(eczas_demod_frame_t *fr, int64_t unix_sec, int64_t raw_us,
                       int ls, int lss)
{
    eczas_time_fields_t f;
    double sample = (double)raw_us * FS / 1.0e6;

    memset(&f, 0, sizeof f);
    f.n3 = (uint32_t)((unix_sec - ECZAS_UNIX_EPOCH) / 3);
    f.tz = 1;
    f.ls = (uint8_t)ls;
    f.lss = (uint8_t)lss;
    memset(fr, 0, sizeof *fr);
    eczas_frame_encode(&f, fr->bytes);
    fr->t0_q16 = (int64_t)llround(sample * 65536.0);
    fr->D_deg = 36.0f;
    fr->cnr_db = 30.0f;
    fr->detector = ECZAS_DET_COHERENT;
}

static void advance_to_frame(const eczas_demod_frame_t *fr)
{
    eczas_hal_host_advance(&host, (int64_t)llround((double)fr->t0_q16 / 65536.0));
}

static void inject(int64_t unix_sec, int64_t raw_us, int ls, int lss)
{
    eczas_demod_frame_t fr;

    make_frame(&fr, unix_sec, raw_us, ls, lss);
    advance_to_frame(&fr);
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
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP insert") == 1);
    CHECK(!text_has(ECZAS_HOST_EVT_DIAG, "EVT,LEAP delete"));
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

/* Frame damage the decoder reports, plus a foreign 0x1F frame. */
enum { DMG_OTHER1F, DMG_NOT_TIME, DMG_BAD_STATIC, DMG_BAD_RS, DMG_BAD_CRC, DMG_N };

static const char *const dmg_status[DMG_N] = {
    ",OTHER1F,", ",NOT_TIME,", ",BAD_STATIC,", ",BAD_RS,", ",BAD_CRC,"
};

static void inject_damaged(int64_t unix_sec, int64_t raw_us, int dmg)
{
    eczas_demod_frame_t fr;

    make_frame(&fr, unix_sec, raw_us, 0, 0);
    switch (dmg) {
    case DMG_OTHER1F:
        fr.bytes[2] = 0x1F;
        break;
    case DMG_NOT_TIME:
        fr.bytes[0] ^= 0x01;
        break;
    case DMG_BAD_STATIC:
        fr.bytes[3] ^= 0xE0;
        break;
    case DMG_BAD_RS:
        /* Eight nibble errors: far beyond the three RS(15,9) can fix. */
        fr.bytes[4] ^= 0x5A;
        fr.bytes[5] ^= 0xA5;
        fr.bytes[6] ^= 0x3C;
        fr.bytes[8] ^= 0xC3;
        break;
    default:
        fr.bytes[11] ^= 0xFF;
        break;
    }
    advance_to_frame(&fr);
    eczas_app_on_frame(app, &fr);
}

static int64_t pps_sample_of(int64_t unix_sec)
{
    size_t i, n = eczas_hal_host_nevents(&host);

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_PPS && e->aux == unix_sec)
            return e->sample;
    }
    return -1;
}

static int count_pps(int64_t unix_sec)
{
    size_t i, n = eczas_hal_host_nevents(&host);
    int c = 0;

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_PPS && e->aux == unix_sec)
            c++;
    }
    return c;
}

/* Every pair of consecutive locked pulses is lo..hi samples apart. */
static void check_pps_spacing(int64_t lo, int64_t hi)
{
    size_t i, n = eczas_hal_host_nevents(&host);
    int64_t prev = -1;
    int pairs = 0;

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind != ECZAS_HOST_EVT_PPS)
            continue;
        if (e->aux < 0) {
            prev = -1;
            continue;
        }
        if (prev >= 0) {
            int64_t d = e->sample - prev;
            if (d < lo || d > hi) {
                fprintf(stderr, "PPS spacing %lld at unix %lld\n",
                        (long long)d, (long long)e->aux);
                CHECK(0);
            }
            pairs++;
        }
        prev = e->sample;
    }
    CHECK(pairs > 0);
}

/* 23:59:58 on `before` is followed directly by 00:00:00 on `after`. */
static void check_deleted_second(const char *before, const char *after)
{
    size_t i, n = eczas_hal_host_nevents(&host);
    int prev58 = 0;
    int seen = 0;

    for (i = 0; i < n; i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        const char *t;

        if (e->kind != ECZAS_HOST_EVT_NMEA || !e->text)
            continue;
        t = e->text;
        CHECK(!(strstr(t, ",235959,") && strstr(t, before)));
        if (prev58) {
            CHECK(strstr(t, ",000000,") != NULL);
            CHECK(strstr(t, after) != NULL);
            CHECK(strstr(t, ",A,") != NULL);
            CHECK(nmea_checksum_ok(t));
            seen = 1;
        }
        prev58 = strstr(t, ",235958,") && strstr(t, before);
    }
    CHECK(seen);
}

static void test_leap_delete(void)
{
    const int64_t midnight = 1491004800LL; /* 2017-04-01 */
    int rejects;

    rig_begin(0);
    inject(midnight - 9, 0, 1, 1);
    inject(midnight - 6, 3000000, 1, 1);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(app->leap_delete == 1 && app->leap_insert == 0);
    CHECK(app->leap_posix == midnight);
    eczas_hal_host_advance(&host, sample_of_us(10500000));

    /* 23:59:58 at local 7 s, 00:00:00 one second later. */
    CHECK(pps_sample_of(midnight - 2) == sample_of_us(7000000));
    CHECK(pps_sample_of(midnight - 1) == -1);
    CHECK(pps_sample_of(midnight) == sample_of_us(8000000));
    CHECK(eczas_app_posix_us(app, 7500000) == (midnight - 2) * 1000000LL + 500000);
    CHECK(eczas_app_posix_us(app, 8000000) == midnight * 1000000LL);
    check_deleted_second(",310317,", ",010417,");
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP delete") == 1);
    CHECK(!text_has(ECZAS_HOST_EVT_DIAG, "EVT,LEAP insert"));
    CHECK(app->leap_passed == 1);

    rejects = count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT");
    /* 00:00:03 is 8 s of HAL time after 23:59:55 (one second deleted). */
    inject(midnight + 3, 11000000, 1, 1);
    inject(midnight + 6, 14000000, 0, 0);
    eczas_hal_host_advance(&host, sample_of_us(20000000));
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == rejects);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP") == 1);
    CHECK(text_has(ECZAS_HOST_EVT_DIAG, "2017-04-01T00:00:03Z"));
    CHECK(eczas_app_fix(app) == 1);
    CHECK(app->last_posix_us == (midnight + 6) * 1000000LL);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP delete") == 1);
    check_pps_spacing(8000, 8000);
    rig_end();
}

/* Frames sit on a 3 s grid, so a real frame never lands 24 h before a
 * deleted 23:59:59. Plant a deletion whose skipped second is exactly the
 * holdover deadline of the next frame; leap_passed keeps adopt_leap from
 * replacing it.
 */
static void test_fix_drop_before_delete(void)
{
    const int64_t U = 1796034600LL;
    const int64_t last_local = 6000000;
    const int64_t deadline = last_local + 86400LL * 1000000LL;

    rig_begin(0);
    inject(U - 3, 0, 0, 0);
    inject(U, 3000000, 0, 0);
    CHECK(eczas_app_fix(app) == 1);

    app->leap_insert = 0;
    app->leap_delete = 1;
    app->leap_posix = U + 3 + 86401;
    app->leap_passed = 1;
    app->leap_evt_sent = 1;
    inject(U + 3, last_local, 0, 0);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(app->have_fix_drop == 1);
    CHECK(llabs((long long)(app->fix_drop_local - deadline)) <= 1);

    eczas_hal_host_advance(&host, sample_of_us(last_local + 1500000));
    CHECK(eczas_app_fix(app) == 1);
    eczas_hal_host_advance(&host, sample_of_us(deadline - 1000000));
    CHECK(eczas_app_fix(app) == 1);
    CHECK(!text_has(ECZAS_HOST_EVT_DIAG, "EVT,FIX off"));
    eczas_hal_host_advance(&host, sample_of_us(deadline + 1000000));
    CHECK(eczas_app_fix(app) == 0);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,FIX off") == 1);
    rig_end();
}

/* Receiver clock 30 ppm fast: local µs per true second. */
#define RATE 1.00003

static int64_t raw_at(double real_s)
{
    return (int64_t)llround(real_s * 1.0e6 * RATE);
}

/* Inserted leap at M1, LS cleared a minute later, retirement once the fit
 * holds only post-leap points, then a deletion announced at M2 on the
 * same running app. A twin that keeps LS=1 (so it never retires) checks
 * that retirement moves no output instant.
 */
static void test_two_leaps(void)
{
    const int64_t M1 = 1483228800LL; /* 2017-01-01, 23:59:60 inserted */
    const int64_t M2 = 1491004800LL; /* 2017-04-01, 23:59:59 deleted */
    eczas_app_t *ref;
    eczas_demod_frame_t fr, fr_ls;
    int64_t u;
    int64_t retired_u = -1;
    double real_s = 0.0;
    double t_jump;
    int rejects, steps;

    ref = malloc(sizeof *ref);
    CHECK(ref != NULL);
    if (!ref)
        return;
    rig_begin(0);

    for (u = M1 - 30; u <= M1 + 7500; u += 3) {
        int ls = u < M1 + 60;
        int twin;

        real_s = (double)(u - (M1 - 30)) + (u >= M1 ? 1.0 : 0.0);
        make_frame(&fr, u, raw_at(real_s), ls, 0);
        advance_to_frame(&fr);
        twin = app->leap_insert && app->leap_passed;
        if (u == M1 + 3600) {
            /* LS is clear, but pre-leap points still shape the fit. */
            CHECK(app->leap_insert == 1 && app->leap_passed == 1);
        }
        if (twin) {
            *ref = *app;
            ref->hal.pps_schedule = NULL;
            ref->hal.led_set = NULL;
            ref->hal.uart_nmea_write = NULL;
            ref->hal.uart_diag_write = NULL;
            make_frame(&fr_ls, u, raw_at(real_s), 1, 0);
            eczas_app_on_frame(ref, &fr_ls);
        }
        eczas_app_on_frame(app, &fr);
        if (twin && !app->leap_insert) {
            int64_t now = app->hal.now_us(app->hal.ctx);
            int j;

            retired_u = u;
            CHECK(ref->leap_insert == 1);
            CHECK(app->leap_passed == 0 && app->leap_posix == 0);
            for (j = 0; j < 40; j++) {
                int64_t L = now + (int64_t)j * 250000 + 1234;
                CHECK(eczas_app_posix_us(app, L) == eczas_app_posix_us(ref, L));
                CHECK(eczas_tk_model_posix_us(&app->tk, L)
                      == eczas_tk_model_posix_us(&ref->tk, L - 1000000LL));
            }
            CHECK(eczas_app_posix_us(app, now + 86400LL * 1000000LL)
                  == eczas_app_posix_us(ref, now + 86400LL * 1000000LL));
            CHECK(app->pulse_valid == ref->pulse_valid);
            CHECK(app->pulse_unix == ref->pulse_unix);
            CHECK(llabs((long long)(app->pulse_local - ref->pulse_local)) <= 1);
            CHECK(llabs((long long)(app->fix_drop_local - ref->fix_drop_local)) <= 1);
            CHECK(llabs((long long)(app->led1_on_local - ref->led1_on_local)) <= 1);
        }
    }
    CHECK(retired_u > M1 + 7100 && retired_u < M1 + 7300);
    CHECK(app->leap_insert == 0 && app->leap_delete == 0);
    CHECK(count_pps(M1 - 1) == 2);
    CHECK(text_has(ECZAS_HOST_EVT_NMEA, ",235960,"));
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP insert") == 1);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == 0);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP") == 1);
    CHECK(eczas_app_fix(app) == 1);

    /* Next quarter on the same app: the clock jumps 90 days (one relock),
     * then a deletion is announced and must be honoured. */
    rejects = count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT");
    steps = count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP");
    t_jump = real_s + 3.0;
    for (u = M2 - 30; u <= M2 + 60; u += 3) {
        real_s = t_jump + (double)(u - (M2 - 30)) - (u >= M2 ? 1.0 : 0.0);
        inject(u, raw_at(real_s), u < M2 + 30, 1);
        if (u == M2 - 27) {
            CHECK(app->leap_delete == 1 && app->leap_insert == 0);
            CHECK(app->leap_posix == M2);
        }
    }
    eczas_hal_host_advance(&host, sample_of_us(raw_at(real_s + 1.5)));
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == rejects + 2);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP") == steps + 1);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP delete") == 1);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,LEAP insert") == 1);
    CHECK(count_pps(M2 - 1) == 0);
    CHECK(count_pps(M2) == 1);
    check_deleted_second(",310317,", ",010417,");
    CHECK(eczas_app_fix(app) == 1);
    CHECK(llabs((long long)(eczas_app_posix_us(app, raw_at(real_s))
                            - (M2 + 60) * 1000000LL)) < 1000);
    /* 30 ppm: 8000.24 samples per pulse through both leaps and the relock;
     * a 1 ms jump would be 8 samples. */
    check_pps_spacing(7999, 8002);
    rig_end();
    free(ref);
}

/* Foreign and damaged frames are logged and change nothing. */
static void test_bad_frames(void)
{
    const int64_t U = 1796034600LL;
    int64_t posix_before, drop_before, last_before;
    int rejects;
    int d;

    rig_begin(0);
    inject(U, 0, 0, 0);
    for (d = 0; d < DMG_N; d++)
        inject_damaged(U + 999, 500000 + d * 100000, d);
    for (d = 0; d < DMG_N; d++)
        CHECK(text_has(ECZAS_HOST_EVT_DIAG, dmg_status[d]));
    CHECK(app->pending.valid == 1 && app->pending.unix_sec == U);
    CHECK(eczas_app_fix(app) == 0);
    CHECK(!eczas_tk_have(&app->tk));

    /* The pending frame still pairs with the next good one. */
    inject(U + 3, 3000000, 0, 0);
    CHECK(eczas_app_fix(app) == 1);

    /* A sanity reject waiting for a partner survives them too. */
    inject(U + 3600, 3500000, 0, 0);
    rejects = count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT");
    CHECK(rejects == 1);
    CHECK(app->reject.valid == 1 && app->reject.unix_sec == U + 3600);
    posix_before = eczas_app_posix_us(app, 10000000);
    drop_before = app->fix_drop_local;
    last_before = app->last_posix_us;
    for (d = 0; d < DMG_N; d++)
        inject_damaged(U + 7200, 4000000 + d * 100000, d);
    for (d = 0; d < DMG_N; d++)
        CHECK(count_text(ECZAS_HOST_EVT_DIAG, dmg_status[d]) == 2);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(app->reject.valid == 1 && app->reject.unix_sec == U + 3600);
    CHECK(eczas_app_posix_us(app, 10000000) == posix_before);
    CHECK(app->fix_drop_local == drop_before);
    CHECK(app->last_posix_us == last_before);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == rejects);

    inject(U + 6, 6000000, 0, 0);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "SANITY_REJECT") == rejects);
    CHECK(app->reject.valid == 0);
    CHECK(app->last_posix_us == (U + 6) * 1000000LL);
    CHECK(eczas_app_fix(app) == 1);
    CHECK(count_text(ECZAS_HOST_EVT_DIAG, "EVT,STEP") == 1);
    rig_end();
}

int main(void)
{
    test_lock_and_step();
    test_leap();
    test_delay();
    test_leap_delete();
    test_fix_drop_before_delete();
    test_two_leaps();
    test_bad_frames();
    return check_summary("app_fix_logic");
}
