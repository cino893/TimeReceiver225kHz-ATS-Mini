#include "test_demod_util.h"

#include <stdint.h>

/* Real on-air recordings. Absent files are a skip (exit 77), not a failure.
 * OK* frames must sit on one 3 s grid to within 0.1 s of their median. */

#ifndef ECZAS_SAMPLES_DIR
#define ECZAS_SAMPLES_DIR ".samples"
#endif

static int run_wav(const char *name, int expect_ok)
{
    char path[512];
    int16_t *x = NULL;
    size_t n = 0;
    int32_t fs = 0;
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    demod_grab_t g;
    double res[128];
    int nres = 0;
    int i;
    double med;
    double worst = 0.0;

    snprintf(path, sizeof path, "%s/%s", ECZAS_SAMPLES_DIR, name);
    if (eczas_wav_read(path, &fs, &x, &n) != 0) {
        printf("demod_real_wav: %s not available\n", path);
        return 77;
    }
    CHECK(demod_grab_init(&g, 256) == 0);
    d = calloc(1, sizeof *d);
    CHECK(d != NULL);
    eczas_demod_config_init(&cfg);
    cfg.fs_in = fs;
    cfg.f_if_hz = 1000.0f;
    cfg.acq_hz = 60.0f;
    cfg.mode = ECZAS_DEMOD_BOTH;
    CHECK(eczas_demod_init(d, &cfg, NULL, demod_on_frame, demod_on_stats, &g) == 0);
    eczas_demod_process(d, x, n);
    free(d);
    free(x);

    for (i = 0; i < g.n; i++) {
        int64_t unix_sec = 0;
        if (g.fr[i].foreign)
            continue;
        if (!demod_ok_star(g.fr[i].bytes, &unix_sec))
            continue;
        if (nres < 128) {
            res[nres++] = (double)unix_sec - (double)g.fr[i].t0_q16 / 65536.0 / (double)fs;
        }
    }
    printf("wav %s fs %d OK* %d (need %d)\n", name, fs, nres, expect_ok);
    CHECK(nres >= expect_ok);
    if (nres > 0) {
        double sorted[128];
        memcpy(sorted, res, (size_t)nres * sizeof sorted[0]);
        for (i = 1; i < nres; i++) {
            double v = sorted[i];
            int j = i;
            while (j > 0 && sorted[j - 1] > v) {
                sorted[j] = sorted[j - 1];
                j--;
            }
            sorted[j] = v;
        }
        med = sorted[nres / 2];
        for (i = 0; i < nres; i++) {
            double e = res[i] - med;
            if (e < 0.0)
                e = -e;
            if (e > worst)
                worst = e;
            CHECK(e <= 0.1);
        }
        printf("  median residual %.3f s, worst |dev| %.4f s\n", med, worst);
    }
    demod_grab_free(&g);
    return 0;
}

int main(void)
{
    int a = run_wav("224k_2102.wav", 36);
    int b;
    if (a == 77)
        return 77;
    b = run_wav("224k_1836.wav", 3);
    if (b == 77)
        return 77;
    return check_summary("demod_real_wav");
}
