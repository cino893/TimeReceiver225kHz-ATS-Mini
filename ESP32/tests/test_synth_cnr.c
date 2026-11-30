#include "check.h"
#include "synth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void fft_dit(double *re, double *im, int n)
{
    int i, j, m;

    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            double tr = re[i], ti = im[i];
            re[i] = re[j];
            im[i] = im[j];
            re[j] = tr;
            im[j] = ti;
        }
    }

    for (m = 2; m <= n; m <<= 1) {
        int mh = m >> 1;
        int k;
        double ang = -2.0 * M_PI / (double)m;

        for (k = 0; k < n; k += m) {
            for (j = 0; j < mh; j++) {
                double a = ang * (double)j;
                double wr = cos(a);
                double wi = sin(a);
                int i1 = k + j;
                int i2 = i1 + mh;
                double tr = wr * re[i2] - wi * im[i2];
                double ti = wr * im[i2] + wi * re[i2];

                re[i2] = re[i1] - tr;
                im[i2] = im[i1] - ti;
                re[i1] += tr;
                im[i1] += ti;
            }
        }
    }
}

static int next_pow2(int n)
{
    int p = 1;
    while (p < n)
        p <<= 1;
    return p;
}

/* One-sided power in a band of width bw centred on f0.
 * X is the unnormalized FFT of the zero-padded length-nfft buffer;
 * ntime is the number of real samples before padding.
 */
static double band_power(const double *re, const double *im, int nfft, int ntime,
                         double fs, double f0, double bw)
{
    double p = 0.0;
    int k;
    int kmax = nfft / 2;

    for (k = 1; k < kmax; k++) {
        double f = (double)k * fs / (double)nfft;
        double mag2;

        if (f < f0 - bw * 0.5 || f >= f0 + bw * 0.5)
            continue;
        mag2 = re[k] * re[k] + im[k] * im[k];
        p += 2.0 * mag2 / ((double)nfft * (double)ntime);
    }
    return p;
}

static double measure_cnr_db(const int16_t *x, size_t n, double fs, double fif)
{
    int nfft = next_pow2((int)n);
    double *re;
    double *im;
    double pc, pn, ratio;
    size_t i;

    re = (double *)calloc((size_t)nfft, sizeof(double));
    im = (double *)calloc((size_t)nfft, sizeof(double));
    if (!re || !im) {
        free(re);
        free(im);
        return -999.0;
    }
    for (i = 0; i < n; i++)
        re[i] = (double)x[i];
    fft_dit(re, im, nfft);
    pc = band_power(re, im, nfft, (int)n, fs, fif, 100.0);
    pn = band_power(re, im, nfft, (int)n, fs, fif + 500.0, 100.0);
    free(re);
    free(im);
    if (pn <= 0.0)
        return -999.0;
    ratio = (pc - pn) / pn;
    if (ratio < 1e-12)
        ratio = 1e-12;
    return 10.0 * log10(ratio);
}

static void test_fft_impulse(void)
{
    double re[8], im[8];
    int k;

    memset(re, 0, sizeof re);
    memset(im, 0, sizeof im);
    re[0] = 1.0;
    fft_dit(re, im, 8);
    for (k = 0; k < 8; k++) {
        CHECK_NEAR(re[k], 1.0, 1e-9);
        CHECK_NEAR(im[k], 0.0, 1e-9);
    }
}

static void test_one(double cnr_db, uint64_t seed)
{
    eczas_synth_config_t cfg;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double meas;

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    cfg.fs = 8000.0;
    cfg.f_if = 988.7;
    cfg.duration_s = 10.0;
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.awgn = 1;
    cfg.cnr_db = cnr_db;
    cfg.am_rms = 0.0;
    cfg.dcc_db = 0.0;
    cfg.image_on = 0;
    cfg.seed = seed;
    cfg.freq_offset_hz = 0.0;
    cfg.freq_drift_hz_s = 0.0;
    cfg.clock_ppm = 0.0;
    cfg.delay_us = 0.0;

    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK_EQ_INT(n, 80000);
    CHECK(pcm != NULL);
    if (pcm && n == 80000) {
        meas = measure_cnr_db(pcm, n, cfg.fs, cfg.f_if);
        printf("cnr req %.1f meas %.3f dB\n", cnr_db, meas);
        CHECK_NEAR(meas, cnr_db, 1.0);
    }
    free(pcm);
    eczas_truth_free(&tr);
}

int main(void)
{
    test_fft_impulse();
    test_one(10.0, 11);
    test_one(20.0, 22);
    test_one(30.0, 33);
    return check_summary("synth_cnr");
}
