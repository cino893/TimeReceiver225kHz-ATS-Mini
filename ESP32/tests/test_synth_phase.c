#include "check.h"
#include "synth.h"
#include "wavio.h"

#include "eczas/crc.h"
#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 2026-11-30T10:30:00Z, TZ=1, plan §3.10 vector C. */
static const uint8_t VEC_103000[12] = {
    0x55, 0x55, 0x60, 0xA2, 0x37, 0x57, 0x51, 0x6B, 0x17, 0x77, 0xDA, 0xC1
};

static const int64_t UNIX_102959 = 1796034599LL;
static const int64_t UNIX_103000 = 1796034600LL;

enum { FIR_L = 95 };

static void design_lpf(double *h, int L, double fs, double fc)
{
    int k;
    int gd = (L - 1) / 2;
    double sum = 0.0;

    for (k = 0; k < L; k++) {
        double m = (double)k - (double)gd;
        double sinc;
        double w;

        if (m == 0.0)
            sinc = 2.0 * fc / fs;
        else
            sinc = sin(2.0 * M_PI * fc / fs * m) / (M_PI * m);
        w = 0.54 - 0.46 * cos(2.0 * M_PI * (double)k / (double)(L - 1));
        h[k] = sinc * w;
        sum += h[k];
    }
    for (k = 0; k < L; k++)
        h[k] /= sum;
}

/* Mix with the exact IF, linear-phase LPF at 250 Hz, group delay removed. */
static int ideal_demod(const int16_t *x, size_t n, double fs, double fif,
                       double *phase_deg)
{
    double h[FIR_L];
    double *re;
    double *im;
    int gd = (FIR_L - 1) / 2;
    size_t i;
    int k;
    double prev;
    int have = 0;

    re = (double *)malloc(n * sizeof(double));
    im = (double *)malloc(n * sizeof(double));
    if (!re || !im) {
        free(re);
        free(im);
        return -1;
    }
    design_lpf(h, FIR_L, fs, 250.0);

    for (i = 0; i < n; i++) {
        double xr = 0.0;
        double xi = 0.0;

        for (k = 0; k < FIR_L; k++) {
            long idx = (long)i + gd - k;
            double xv, thk, ck, sk;

            if (idx < 0 || (size_t)idx >= n)
                continue;
            thk = 2.0 * M_PI * fif * (double)idx / fs;
            ck = cos(thk);
            sk = sin(thk);
            xv = (double)x[idx];
            xr += h[k] * (xv * ck);
            xi += h[k] * (-xv * sk);
        }
        re[i] = xr;
        im[i] = xi;
    }

    prev = 0.0;
    for (i = 0; i < n; i++) {
        double deg = atan2(im[i], re[i]) * (180.0 / M_PI);
        if (have) {
            while (deg - prev > 180.0)
                deg -= 360.0;
            while (deg - prev < -180.0)
                deg += 360.0;
        }
        phase_deg[i] = deg;
        prev = deg;
        have = 1;
    }
    free(re);
    free(im);
    return 0;
}

static int fit_line(const double *ph, size_t n, double fs,
                    double t0, double t1, double *slope, double *icept, int *count)
{
    double sw = 0, st = 0, sp = 0, stt = 0, stp = 0, det;
    size_t i;

    *count = 0;
    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        if (t < t0 || t > t1)
            continue;
        sw += 1.0;
        st += t;
        sp += ph[i];
        stt += t * t;
        stp += t * ph[i];
        (*count)++;
    }
    det = sw * stt - st * st;
    if (*count < 8 || fabs(det) < 1e-18)
        return -1;
    *slope = (sw * stp - st * sp) / det;
    *icept = (stt * sp - st * stp) / det;
    return 0;
}

static void prep_clean(eczas_synth_config_t *cfg, eczas_synth_slot_t *slot, int invert)
{
    eczas_synth_config_init(cfg);
    memset(slot, 0, sizeof *slot);
    eczas_synth_err_init(&slot->err);
    slot->t0_unix = UNIX_103000;
    cfg->start_unix = UNIX_102959;
    cfg->duration_s = 4.0;
    cfg->fs = 8000.0;
    cfg->f_if = 988.7;
    cfg->depth_deg = 36.0;
    cfg->ramp_ms = 19.0;
    cfg->invert_phase = invert;
    cfg->awgn = 0;
    cfg->am_rms = 0.0;
    cfg->dcc_db = 0.0;
    cfg->image_on = 0;
    cfg->slots = ECZAS_SLOT_EXPLICIT;
    cfg->n_explicit = 1;
    cfg->explicit_slots = slot;
    cfg->tz = 1;
    cfg->seed = 7;
}

static int check_shape(const eczas_synth_config_t *cfg, const eczas_truth_t *tr,
                       const int16_t *pcm, size_t n, int invert)
{
    double *ph;
    double t0_s, idle_mean, idle_min, idle_max;
    double slope, icept, pp_min, pp_max;
    double t_start, t_end, dur, target;
    size_t i, nidle = 0;
    int count = 0;
    int rc = -1;
    const double fs = cfg->fs;
    const double ramp = cfg->ramp_ms * 1e-3;

    CHECK_EQ_INT(tr->n_frames, 1);
    if (tr->n_frames != 1)
        return -1;
    t0_s = (double)tr->frames[0].t0_q16 / 65536.0 / fs;

    ph = (double *)malloc(n * sizeof(double));
    if (!ph)
        return -1;
    if (ideal_demod(pcm, n, fs, cfg->f_if, ph) != 0)
        goto done;

    idle_min = 1e9;
    idle_max = -1e9;
    idle_mean = 0.0;
    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        if (t < t0_s - 0.80 || t > t0_s - 0.15)
            continue;
        if (ph[i] < idle_min)
            idle_min = ph[i];
        if (ph[i] > idle_max)
            idle_max = ph[i];
        idle_mean += ph[i];
        nidle++;
    }
    CHECK(nidle > 100);
    idle_mean /= (double)nidle;
    CHECK(idle_max - idle_min <= 0.5);
    CHECK(fabs(idle_mean) <= 0.5);

    pp_min = 1e9;
    pp_max = -1e9;
    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        if (t < t0_s || t >= t0_s + 16.0 * 0.020)
            continue;
        if (ph[i] < pp_min)
            pp_min = ph[i];
        if (ph[i] > pp_max)
            pp_max = ph[i];
    }
    CHECK_NEAR(pp_max - pp_min, 36.0, 0.5);

    if (fit_line(ph, n, fs, t0_s + 0.30 * ramp, t0_s + 0.70 * ramp,
            &slope, &icept, &count) != 0) {
        CHECK(0);
        goto done;
    }
    CHECK(count > 20);
    if (invert)
        CHECK(slope > 0.0);
    else
        CHECK(slope < 0.0);

    t_start = (idle_mean - icept) / slope;
    target = idle_mean + (invert ? 36.0 : -36.0);
    t_end = (target - icept) / slope;
    dur = t_end - t_start;
    CHECK_NEAR(t_start, t0_s, 0.0001);
    CHECK_NEAR(dur, 0.019, 0.001);

    printf("phase invert=%d idle_pp=%.4f deg preamble_pp=%.4f "
           "start_err_ms=%.4f dur_ms=%.3f\n",
        invert, idle_max - idle_min, pp_max - pp_min,
        (t_start - t0_s) * 1e3, dur * 1e3);
    rc = 0;
done:
    free(ph);
    return rc;
}

static void test_clean_shapes(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slot;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    int inv;
    int i;

    for (inv = 0; inv <= 1; inv++) {
        eczas_truth_init(&tr);
        prep_clean(&cfg, &slot, inv);
        CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
        if (pcm) {
            check_shape(&cfg, &tr, pcm, n, inv);
            if (!inv) {
                CHECK_EQ_INT(tr.n_frames, 1);
                for (i = 0; i < 12; i++)
                    CHECK_EQ_INT(tr.frames[0].bytes[i], VEC_103000[i]);
                CHECK_EQ_INT(tr.frames[0].t0_q16, tr.seconds[1].sample_q16);
                CHECK_EQ_INT(tr.frames[0].unix_sec, UNIX_103000);
            }
        }
        free(pcm);
        pcm = NULL;
        eczas_truth_free(&tr);
    }
}

static void test_delay_shifts_ramp(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slot;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double *ph = NULL;
    double t0_s, slope, icept, idle_mean, t_start;
    size_t i, nidle = 0;
    int count = 0;
    const double fs = 8000.0;
    const double ramp = 0.019;

    eczas_truth_init(&tr);
    prep_clean(&cfg, &slot, 0);
    cfg.delay_us = 2000.0;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK(tr.n_frames == 1);
    if (!pcm || tr.n_frames != 1)
        goto done;

    t0_s = (double)tr.frames[0].t0_q16 / 65536.0 / fs;
    CHECK_NEAR(t0_s, 1.002, 1e-6);

    ph = (double *)malloc(n * sizeof(double));
    if (!ph || ideal_demod(pcm, n, fs, cfg.f_if, ph) != 0)
        goto done;

    idle_mean = 0.0;
    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        if (t < t0_s - 0.70 || t > t0_s - 0.15)
            continue;
        idle_mean += ph[i];
        nidle++;
    }
    CHECK(nidle > 50);
    idle_mean /= (double)nidle;
    CHECK_EQ_INT(fit_line(ph, n, fs, t0_s + 0.30 * ramp, t0_s + 0.70 * ramp,
            &slope, &icept, &count), 0);
    t_start = (idle_mean - icept) / slope;
    CHECK_NEAR(t_start, t0_s, 0.0001);
    printf("delay ramp start_err_ms=%.4f\n", (t_start - t0_s) * 1e3);

done:
    free(ph);
    free(pcm);
    eczas_truth_free(&tr);
}

static void test_ppm_and_delay_index(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slot;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double fs_eff, sample;
    int64_t q;

    eczas_truth_init(&tr);
    prep_clean(&cfg, &slot, 0);
    cfg.clock_ppm = 1000.0;
    cfg.delay_us = 500.0;
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.n_explicit = 0;
    cfg.explicit_slots = NULL;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    fs_eff = cfg.fs * (1.0 + cfg.clock_ppm * 1e-6);
    sample = (1.0 + cfg.delay_us * 1e-6) * fs_eff;
    q = (int64_t)llround(sample * 65536.0);
    CHECK(tr.n_seconds > 2);
    if (tr.n_seconds > 2) {
        CHECK_EQ_INT(tr.seconds[1].sample_q16, q);
        CHECK(tr.seconds[1].sample_q16 > 8000LL * 65536LL);
    }
    free(pcm);
    eczas_truth_free(&tr);
}

static void test_bit_slip(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slot;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double *ph = NULL;
    double nominal, slope, icept, idle_mean, t_start;
    size_t i, nidle = 0;
    int count = 0;
    int found = 0;
    int e;
    const double fs = 8000.0;
    const double ramp = 0.019;

    eczas_truth_init(&tr);
    prep_clean(&cfg, &slot, 0);
    slot.err.bit_slip = 0;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(tr.n_frames, 1);
    if (tr.n_frames == 1) {
        for (e = 0; e < tr.frames[0].n_err; e++) {
            if (strcmp(tr.frames[0].err[e], "bit_slip:0") == 0)
                found = 1;
        }
        CHECK(found);
        nominal = (double)tr.frames[0].t0_q16 / 65536.0 / fs;
        ph = (double *)malloc(n * sizeof(double));
        if (ph && pcm && ideal_demod(pcm, n, fs, cfg.f_if, ph) == 0) {
            double t_exp = nominal + 0.010;
            idle_mean = 0.0;
            for (i = 0; i < n; i++) {
                double t = (double)i / fs;
                if (t < nominal - 0.70 || t > nominal - 0.15)
                    continue;
                idle_mean += ph[i];
                nidle++;
            }
            CHECK(nidle > 50);
            idle_mean /= (double)nidle;
            CHECK_EQ_INT(fit_line(ph, n, fs,
                    t_exp + 0.30 * ramp, t_exp + 0.70 * ramp,
                    &slope, &icept, &count), 0);
            t_start = (idle_mean - icept) / slope;
            CHECK_NEAR(t_start, t_exp, 0.0001);
            printf("bit_slip start_err_ms=%.4f\n", (t_start - t_exp) * 1e3);
        }
    }
    free(ph);
    free(pcm);
    eczas_truth_free(&tr);
}

static void test_preamble_and_gap(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slot;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double *ph = NULL;
    double t0_s, pmin, pmax;
    size_t i;
    int nonzero = 0;
    int zeros = 0;
    int gap_n = 0;

    eczas_truth_init(&tr);
    prep_clean(&cfg, &slot, 0);
    cfg.preamble_680c = 1;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(tr.n_frames, 1);
    if (pcm && tr.n_frames == 1) {
        CHECK_EQ_INT(tr.frames[0].preamble_680c, 1);
        t0_s = (double)tr.frames[0].t0_q16 / 65536.0 / cfg.fs;
        ph = (double *)malloc(n * sizeof(double));
        if (ph && ideal_demod(pcm, n, cfg.fs, cfg.f_if, ph) == 0) {
            double imin = 1e9, imax = -1e9;
            pmin = 1e9;
            pmax = -1e9;
            for (i = 0; i < n; i++) {
                double t = (double)i / cfg.fs;
                if (t >= 0.15 && t <= 0.55) {
                    if (ph[i] < imin)
                        imin = ph[i];
                    if (ph[i] > imax)
                        imax = ph[i];
                }
                if (t >= t0_s - 0.30 && t < t0_s - 0.01) {
                    if (ph[i] < pmin)
                        pmin = ph[i];
                    if (ph[i] > pmax)
                        pmax = ph[i];
                }
            }
            CHECK(imax - imin <= 0.5);
            CHECK(pmax - pmin > 20.0);
            printf("preamble window pp=%.3f deg\n", pmax - pmin);
        }
    }
    free(ph);
    free(pcm);
    pcm = NULL;
    eczas_truth_free(&tr);

    eczas_truth_init(&tr);
    prep_clean(&cfg, &slot, 0);
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.n_explicit = 0;
    cfg.explicit_slots = NULL;
    cfg.n_gaps = 1;
    cfg.gap_s0[0] = 0.20;
    cfg.gap_s1[0] = 0.50;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(tr.n_gaps, 1);
    if (pcm) {
        for (i = 0; i < n; i++) {
            double t = (double)i / cfg.fs;
            if (t >= 0.02 && t < 0.15 && pcm[i] != 0)
                nonzero++;
            if (t >= 0.25 && t < 0.45) {
                gap_n++;
                if (pcm[i] == 0)
                    zeros++;
            }
        }
        CHECK(nonzero > 100);
        CHECK_EQ_INT(zeros, gap_n);
    }
    free(pcm);
    eczas_truth_free(&tr);
}

static void test_injected_errors(void)
{
    eczas_synth_config_t cfg;
    eczas_synth_slot_t slots[3];
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    uint8_t out[12];
    eczas_time_fields_t fields;
    int rs_nerr = 0;
    int i;

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    memset(slots, 0, sizeof slots);
    for (i = 0; i < 3; i++)
        eczas_synth_err_init(&slots[i].err);

    slots[0].t0_unix = UNIX_103000;
    slots[0].err.bad_crc = 1;

    slots[0].err.n_flip = 1;
    slots[0].err.flip_bits[0] = 30;

    slots[1].t0_unix = UNIX_103000 + 3;
    slots[1].err.rs_errors = 4;

    slots[2].t0_unix = UNIX_103000 + 6;
    slots[2].decoy = 1;

    cfg.start_unix = UNIX_102959;
    cfg.duration_s = 12.0;
    cfg.fs = 8000.0;
    cfg.slots = ECZAS_SLOT_EXPLICIT;
    cfg.explicit_slots = slots;
    cfg.n_explicit = 3;
    cfg.leap = 1;
    cfg.tz = 1;
    cfg.awgn = 0;
    cfg.image_on = 0;

    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(tr.n_frames, 3);
    if (tr.n_frames == 3) {
        int e, saw = 0;
        eczas_frame_status_t st;

        CHECK_EQ_INT(tr.frames[0].leap, 1);
        for (e = 0; e < tr.frames[0].n_err; e++) {
            if (strcmp(tr.frames[0].err[e], "bad_crc") == 0)
                saw = 1;
        }
        CHECK(saw);
        saw = 0;
        for (e = 0; e < tr.frames[0].n_err; e++) {
            if (strcmp(tr.frames[0].err[e], "flip:30") == 0)
                saw = 1;
        }
        CHECK(saw);
        st = eczas_frame_decode(tr.frames[0].bytes, out, &fields, &rs_nerr);
        CHECK_EQ_INT(st, ECZAS_FRAME_BAD_CRC);

        st = eczas_frame_decode(tr.frames[1].bytes, out, &fields, &rs_nerr);
        CHECK_EQ_INT(st, ECZAS_FRAME_BAD_RS);

        CHECK_EQ_INT(tr.frames[2].type, ECZAS_TRUTH_DECOY);
        CHECK_EQ_INT(tr.frames[2].bytes[2], 0x1F);
        st = eczas_frame_decode(tr.frames[2].bytes, out, &fields, &rs_nerr);
        CHECK_EQ_INT(st, ECZAS_FRAME_NOT_TIME);
        CHECK_EQ_INT(tr.frames[2].leap, 0);
    }

    if (tr.n_frames >= 1) {
        FILE *f;
        char line[256];
        int saw_frame = 0;
        CHECK_EQ_INT(eczas_truth_write(&tr, "/tmp/eczas_t02_phase.jsonl"), 0);
        f = fopen("/tmp/eczas_t02_phase.jsonl", "r");
        CHECK(f != NULL);
        if (f) {
            while (fgets(line, sizeof line, f)) {
                if (strstr(line, "\"kind\":\"frame\"") && strstr(line, "\"bad_crc\""))
                    saw_frame = 1;
            }
            fclose(f);
        }
        CHECK(saw_frame);
        remove("/tmp/eczas_t02_phase.jsonl");
    }

    free(pcm);
    eczas_truth_free(&tr);
}

static void test_am_dcc_image_render(void)
{
    eczas_synth_config_t cfg;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    size_t i;
    int32_t peak = 0;

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.duration_s = 1.0;
    cfg.am_rms = 0.2;
    cfg.dcc_db = 6.4;
    cfg.image_on = 1;
    cfg.image_dbc = -30.0;
    cfg.rx = ECZAS_RX_DSB;
    cfg.freq_offset_hz = 3.0;
    cfg.freq_drift_hz_s = 0.01;
    cfg.seed = 99;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK(n > 1000);
    if (pcm) {
        for (i = 0; i < n; i++) {
            int32_t a = pcm[i] < 0 ? -(int32_t)pcm[i] : (int32_t)pcm[i];
            if (a > peak)
                peak = a;
        }
        CHECK(peak > 500);
    }
    free(pcm);
    pcm = NULL;
    eczas_truth_free(&tr);

    /* SSB drops the image; still renders. */
    eczas_truth_init(&tr);
    cfg.rx = ECZAS_RX_SSB;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(tr.meta.rx_ssb, 1);
    free(pcm);
    eczas_truth_free(&tr);
}

int main(void)
{
    test_clean_shapes();
    test_delay_shifts_ramp();
    test_ppm_and_delay_index();
    test_bit_slip();
    test_preamble_and_gap();
    test_injected_errors();
    test_am_dcc_image_render();
    return check_summary("synth_phase_shape");
}
