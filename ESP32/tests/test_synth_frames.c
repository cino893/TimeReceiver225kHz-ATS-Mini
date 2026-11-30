#include "check.h"
#include "synth.h"

#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

static int ideal_demod(const int16_t *x, size_t n, double fs, double fif,
                       double *phase_deg)
{
    double h[FIR_L];
    double *re;
    double *im;
    int gd = (FIR_L - 1) / 2;
    size_t i;
    int k;
    double prev = 0.0;
    int have = 0;

    re = (double *)calloc(n, sizeof(double));
    im = (double *)calloc(n, sizeof(double));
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
            double xv, th, c, s;

            if (idx < 0 || (size_t)idx >= n)
                continue;
            th = 2.0 * M_PI * fif * (double)idx / fs;
            c = cos(th);
            s = sin(th);
            xv = (double)x[idx];
            xr += h[k] * (xv * c);
            xi += h[k] * (-xv * s);
        }
        re[i] = xr;
        im[i] = xi;
    }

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

static int bit_of(const uint8_t b[12], int k)
{
    return (b[k >> 3] >> (7 - (k & 7))) & 1;
}

static double phase_at_time(const double *ph, size_t n, double fs, double t)
{
    double idx = t * fs;
    size_t i = (size_t)llround(idx);

    if (i >= n)
        i = n - 1;
    return ph[i];
}

int main(void)
{
    eczas_synth_config_t cfg;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    double *ph = NULL;
    size_t f;
    int n_time = 0;
    int n_decoy = 0;
    int bits_checked = 0;
    const double fs = 8000.0;
    const double depth = 36.0;

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    cfg.fs = fs;
    cfg.f_if = 988.7;
    cfg.start_unix = UNIX_102959;
    cfg.duration_s = 21.0;
    cfg.depth_deg = depth;
    cfg.ramp_ms = 19.0;
    cfg.invert_phase = 0;
    cfg.awgn = 1;
    cfg.cnr_db = 40.0;
    cfg.am_rms = 0.0;
    cfg.dcc_db = 0.0;
    cfg.image_on = 0;
    cfg.slots = ECZAS_SLOT_TIME_AND_DECOY;
    cfg.tz = 1;
    cfg.seed = 1234;
    cfg.preamble_680c = 0;
    cfg.leap = 0;

    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK(tr.n_frames >= 2);
    CHECK(pcm != NULL);
    if (!pcm || tr.n_frames < 2)
        goto done;

    ph = (double *)malloc(n * sizeof(double));
    if (!ph || ideal_demod(pcm, n, fs, cfg.f_if, ph) != 0)
        goto done;

    for (f = 0; f < tr.n_frames; f++) {
        const eczas_truth_frame_t *fr = &tr.frames[f];
        eczas_time_fields_t fields;
        uint8_t encoded[12];
        uint8_t decoded[12];
        int rs_nerr = 0;
        double t0 = (double)fr->t0_q16 / 65536.0 / fs;
        int k;
        int64_t n3;

        memset(&fields, 0, sizeof fields);
        n3 = (fr->unix_sec - ECZAS_UNIX_EPOCH) / 3;
        fields.n3 = (uint32_t)n3;
        fields.tz = 1;
        eczas_frame_encode(&fields, encoded);

        if (fr->type == ECZAS_TRUTH_TIME) {
            eczas_frame_status_t st;
            n_time++;
            for (k = 0; k < 12; k++)
                CHECK_EQ_INT(fr->bytes[k], encoded[k]);
            if (fr->unix_sec == UNIX_103000) {
                for (k = 0; k < 12; k++)
                    CHECK_EQ_INT(fr->bytes[k], VEC_103000[k]);
            }
            st = eczas_frame_decode(fr->bytes, decoded, &fields, &rs_nerr);
            CHECK_EQ_INT(st, ECZAS_FRAME_OK);
            CHECK_EQ_INT(eczas_fields_to_unix(&fields), fr->unix_sec);
        } else {
            eczas_frame_status_t st;
            n_decoy++;
            CHECK_EQ_INT(fr->bytes[2], 0x1F);
            for (k = 0; k < 12; k++) {
                if (k == 2)
                    continue;
                CHECK_EQ_INT(fr->bytes[k], encoded[k]);
            }
            st = eczas_frame_decode(fr->bytes, decoded, &fields, &rs_nerr);
            CHECK_EQ_INT(st, ECZAS_FRAME_NOT_TIME);
        }

        for (k = 0; k < 96; k++) {
            double ts = t0 + (double)(k + 1) * 0.020 - 0.0005;
            double p = phase_at_time(ph, n, fs, ts);
            int expect = bit_of(fr->bytes, k);
            int got = (fabs(p - 0.0) < fabs(p - (-depth))) ? 1 : 0;

            if (got != expect) {
                fprintf(stderr,
                    "bit mismatch frame %zu bit %d got %d expect %d phase %.3f\n",
                    f, k, got, expect, p);
            }
            CHECK_EQ_INT(got, expect);
            bits_checked++;
        }
    }

    CHECK(n_time >= 1);
    CHECK(n_decoy >= 1);
    printf("frames time=%d decoy=%d bits=%d\n", n_time, n_decoy, bits_checked);

done:
    free(ph);
    free(pcm);
    eczas_truth_free(&tr);
    return check_summary("synth_frames_roundtrip");
}
