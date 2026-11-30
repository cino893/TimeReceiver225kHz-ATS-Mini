#include "check.h"

#include "eczas_app/app.h"
#include "hal_host.h"
#include "synth.h"

#include "eczas/demod.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nmea_checksum_ok(const char *s)
{
    const char *p;
    const char *star;
    unsigned x = 0;
    unsigned got;

    if (!s || s[0] != '$')
        return 0;
    star = strchr(s, '*');
    if (!star)
        return 0;
    for (p = s + 1; p < star; p++)
        x ^= (unsigned char)*p;
    got = (unsigned)strtoul(star + 1, NULL, 16);
    return x == got && star[1] != 0;
}

int main(void)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    eczas_demod_config_t dcfg;
    eczas_demod_t *demod = NULL;
    eczas_app_t *app = NULL;
    eczas_hal_host_t host;
    eczas_hal_t hal;
    eczas_app_config_t cfg;
    int16_t *pcm = NULL;
    size_t n = 0;
    size_t off;
    size_t hop;
    double fs;
    int matched = 0;
    int spurious = 0;
    double max_on_ms = 0.0;
    double max_off_ms = 0.0;
    int led1 = 0;
    int nmea_ok = 0;
    int fix_sample_valid = 0;
    int64_t fix_sample = 0;
    size_t i, j;
    const double tol_s = 0.002;
    int led4 = 0;
    int saw_sts = 0;
    int saw_frm = 0;

    eczas_synth_config_init(&sc);
    sc.fs = 8000.0;
    sc.f_if = 988.7;
    sc.duration_s = 40.0;
    sc.awgn = 1;
    sc.cnr_db = 30.0;
    sc.slots = ECZAS_SLOT_ALL_TIME;
    sc.seed = 3;
    fs = sc.fs;

    eczas_truth_init(&tr);
    CHECK(eczas_synth_render(&sc, &pcm, &n, &tr) == 0);
    CHECK(pcm != NULL);

    eczas_hal_host_init(&host, fs);
    eczas_hal_host_bind(&host, &hal);
    eczas_app_config_init(&cfg);
    app = calloc(1, sizeof *app);
    demod = calloc(1, sizeof *demod);
    CHECK(app && demod);
    CHECK(eczas_app_init(app, &cfg, &hal) == 0);
    eczas_hal_host_attach(&host, app);

    eczas_demod_config_init(&dcfg);
    dcfg.fs_in = (int)(fs + 0.5);
    dcfg.f_if_hz = (float)sc.f_if;
    dcfg.mode = ECZAS_DEMOD_BOTH;
    CHECK(eczas_demod_init(demod, &dcfg, eczas_app_on_dcd, eczas_app_on_frame,
                           eczas_app_on_stats, app) == 0);

    hop = (size_t)(fs / 1000.0);
    if (hop < 1)
        hop = 1;
    for (off = 0; off < n; ) {
        size_t chunk = hop;
        if (off + chunk > n)
            chunk = n - off;
        eczas_demod_process(demod, pcm + off, chunk);
        off += chunk;
        eczas_hal_host_advance(&host, (int64_t)off);
    }
    /* Let the last 100 ms PPS copy and any 500 ms frame lamp finish. */
    eczas_hal_host_advance(&host, (int64_t)n + (int64_t)llround(0.6 * fs));

    CHECK(eczas_app_fix(app) == 1);

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e->kind == ECZAS_HOST_EVT_DIAG && e->text
            && strstr(e->text, "EVT,FIX on")) {
            fix_sample = e->sample;
            fix_sample_valid = 1;
            break;
        }
    }
    CHECK(fix_sample_valid);

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int pps = 0;

        if (e->kind != ECZAS_HOST_EVT_NMEA || !e->text)
            continue;
        CHECK(e->text[0] == '$');
        CHECK(nmea_checksum_ok(e->text));
        for (j = 0; j < eczas_hal_host_nevents(&host); j++) {
            const eczas_host_evt_t *p = eczas_hal_host_event(&host, j);
            double dt;
            if (p->kind != ECZAS_HOST_EVT_PPS)
                continue;
            dt = ((double)e->sample - (double)p->sample) / fs;
            if (dt >= -0.0001 && dt <= 0.002) {
                pps = 1;
                break;
            }
        }
        CHECK(pps);
        nmea_ok++;
    }
    CHECK(nmea_ok >= 2);

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        const eczas_host_evt_t *off_ev = NULL;
        int have_pps = 0;

        if (e->kind != ECZAS_HOST_EVT_LED || e->id != ECZAS_LED_FRM || !e->on)
            continue;
        if (e->sample + (int64_t)(0.002 * fs) < fix_sample)
            continue;
        for (j = 0; j < eczas_hal_host_nevents(&host); j++) {
            const eczas_host_evt_t *p = eczas_hal_host_event(&host, j);
            if (p->kind == ECZAS_HOST_EVT_PPS
                && llabs((long long)(p->sample - e->sample)) <= (long long)(0.002 * fs))
                have_pps = 1;
            if (p->kind == ECZAS_HOST_EVT_LED && p->id == ECZAS_LED_FRM && !p->on
                && p->sample >= e->sample && !off_ev)
                off_ev = p;
        }
        CHECK(have_pps);
        CHECK(off_ev != NULL);
        if (off_ev) {
            double width = ((double)off_ev->sample - (double)e->sample) / fs;
            CHECK(fabs(width - 0.500) <= 0.002);
        }
        led1++;
    }
    CHECK(led1 >= 1);

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        const eczas_host_evt_t *off_ev = NULL;
        double best = 1.0e9;
        double t0 = 0.0;
        int have = 0;
        double dt_on, dt_off;

        if (e->kind != ECZAS_HOST_EVT_LED || e->id != ECZAS_LED_DCD || !e->on)
            continue;
        for (j = i + 1; j < eczas_hal_host_nevents(&host); j++) {
            const eczas_host_evt_t *p = eczas_hal_host_event(&host, j);
            if (p->kind == ECZAS_HOST_EVT_LED && p->id == ECZAS_LED_DCD && !p->on) {
                off_ev = p;
                break;
            }
        }
        for (j = 0; j < tr.n_frames; j++) {
            double ts, err;
            if (tr.frames[j].type != ECZAS_TRUTH_TIME)
                continue;
            ts = (double)tr.frames[j].t0_q16 / 65536.0;
            err = fabs((double)e->sample - (ts + 0.48 * fs));
            if (err < best) {
                best = err;
                t0 = ts;
                have = 1;
            }
        }
        dt_on = best / fs;
        if (!have || dt_on > tol_s) {
            spurious++;
            continue;
        }
        CHECK(off_ev != NULL);
        dt_off = off_ev ? fabs((double)off_ev->sample - (t0 + 1.92 * fs)) / fs : 1.0;
        if (dt_on > max_on_ms)
            max_on_ms = dt_on;
        if (dt_off > max_off_ms)
            max_off_ms = dt_off;
        CHECK(dt_off <= tol_s);
        matched++;
    }
    printf("timing: NMEA %d LED1 %d DCD %d spurious %d max on %.3f ms off %.3f ms\n",
           nmea_ok, led1, matched, spurious, max_on_ms * 1.0e3, max_off_ms * 1.0e3);
    CHECK(matched >= 2);
    CHECK(spurious == 0);

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        const eczas_host_evt_t *off_ev = NULL;
        int have_pps = 0;

        if (e->kind == ECZAS_HOST_EVT_DIAG && e->text && strncmp(e->text, "STS,", 4) == 0) {
            CHECK(strstr(e->text, "\r\n") != NULL);
            saw_sts++;
        }
        if (e->kind == ECZAS_HOST_EVT_DIAG && e->text && strncmp(e->text, "FRM,", 4) == 0) {
            CHECK(strstr(e->text, "\r\n") != NULL);
            saw_frm++;
        }
        if (e->kind != ECZAS_HOST_EVT_LED || e->id != ECZAS_LED_PPS || !e->on)
            continue;
        for (j = 0; j < eczas_hal_host_nevents(&host); j++) {
            const eczas_host_evt_t *p = eczas_hal_host_event(&host, j);
            if (p->kind == ECZAS_HOST_EVT_PPS
                && llabs((long long)(p->sample - e->sample)) <= 1)
                have_pps = 1;
            if (p->kind == ECZAS_HOST_EVT_LED && p->id == ECZAS_LED_PPS && !p->on
                && p->sample >= e->sample && !off_ev)
                off_ev = p;
        }
        CHECK(have_pps);
        CHECK(off_ev != NULL);
        if (off_ev) {
            double width = ((double)off_ev->sample - (double)e->sample) / fs;
            CHECK(fabs(width - 0.100) <= 0.002);
        }
        led4++;
    }
    CHECK(led4 >= 2);
    CHECK(saw_sts >= 10);
    CHECK(saw_frm >= 2);

    free(demod);
    free(pcm);
    eczas_truth_free(&tr);
    eczas_hal_host_free(&host);
    free(app);
    return check_summary("app_pps_nmea_timing");
}
